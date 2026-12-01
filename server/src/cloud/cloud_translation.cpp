#include "cloud_translation.h"

#include "ai_translation.h"
#include "azure_translation.h"
#include "config/ime_config.h"
#include "online_translation_cache.h"
#include "translation_gloss.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <curl/curl.h>
#include <filesystem>
#include <mutex>
#include <optional>
#include <sqlite3.h>
#include <thread>
#include <unordered_map>

namespace
{
// Wait until the candidate window has been idle for 500ms before a TMT request.
constexpr auto kIdleDelay = std::chrono::milliseconds(500);
constexpr size_t kMaxSourceChars = 40;
constexpr size_t kMaxCacheEntries = 4096;

std::mutex g_mutex;
std::condition_variable g_cv;
std::thread g_worker;
std::atomic<bool> g_running{false};
std::atomic<uint64_t> g_job{0};
std::vector<EnglishIme::TranslationQuery> g_latest_queries;
uint64_t g_latest_generation = 0;
std::chrono::steady_clock::time_point g_last_request;
std::string g_db_path;
CloudTranslation::ApplyCallback g_callback;

CloudTranslation::OnlineGlossCache g_cache(kMaxCacheEntries);
// Cache is separate from the shipped 248k-word dictionary and survives reinstalls.
// All SQLite accesses occur on the worker thread, except open/close after join.
void CloseOnlineCache()
{
    g_cache.Close();
}

void OpenOnlineCache()
{
    CloseOnlineCache();
    // Prefer the existing per-user config directory, not the installed dictionary path.
    const auto cache_path = GetImeConfigPath().parent_path() / L"zhja_online_cache.db";
    std::error_code ec;
    std::filesystem::create_directories(cache_path.parent_path(), ec);
    if (!ec)
        g_cache.Open(cache_path.u8string());
}

// 提供方对超时、限流、凭据错误和「没有译文」都只回空串，分不清哪次值得马上重试，所以失败项
// 按次数退避：网络恢复后很快能补上，持续失败的词也不会每次刷新候选都被重发、挤占批次预算。
struct FailureBackoff
{
    unsigned failures = 0;
    std::chrono::steady_clock::time_point retry_at;
};
std::unordered_map<std::string, FailureBackoff> g_failures;

std::string TargetLanguage(const TranslationConfig &)
{
    // This fork's english.db is an indexed Chinese-to-Japanese glossary.
    // Even an upgraded user config with target_language="en" must not send English requests.
    return "ja";
}

enum class Provider
{
    Azure,
    Selfhost,
};

// 当前生效的提供方由 [translation].provider 单一决定，服务端与页面不再各写一份优先级。
Provider ActiveProvider(const TranslationConfig &config)
{
    return config.provider == "selfhost" ? Provider::Selfhost : Provider::Azure;
}

std::string ProviderScope(const TranslationConfig &config)
{
    if (config.provider == "selfhost")
        return "selfhost:" + config.selfhost.endpoint + ":" + config.selfhost.model;
    return "azure";
}

std::string Identity(const EnglishIme::TranslationQuery &query, const std::string &target_language,
                     const std::string &provider_scope)
{
    return provider_scope + ":" + target_language + ":" +
           (query.direction == EnglishIme::TranslationDirection::EnglishToChinese ? "e:" : "z:") + query.key;
}

bool TooLong(const std::string &key)
{
    return CloudTranslation::Utf8Length(key) > kMaxSourceChars;
}

void RememberPositive(const std::string &identity, std::string gloss)
{
    g_cache.Store(identity, gloss);
    g_failures.erase(identity);
}

bool IsBackingOff(const std::string &identity)
{
    const auto found = g_failures.find(identity);
    return found != g_failures.end() && std::chrono::steady_clock::now() < found->second.retry_at;
}

void RememberFailure(const std::string &identity)
{
    if (g_failures.size() >= kMaxCacheEntries && g_failures.find(identity) == g_failures.end())
        g_failures.clear();
    auto &entry = g_failures[identity];
    entry.retry_at = std::chrono::steady_clock::now() + CloudTranslation::FailureRetryDelay(++entry.failures);
}

// 一个任务只需要当前生效提供方的配置，其余提供方保持空。
struct ResolvedProvider
{
    Provider provider = Provider::Azure;
    AzureTranslation::Config azure;
    AiTranslation::Config ai;
};

std::optional<ResolvedProvider> ResolveActiveProvider(const TranslationConfig &config)
{
    ResolvedProvider resolved;
    if (config.provider == "azure")
    {
        resolved.provider = Provider::Azure;
        resolved.azure = {CloudTranslation::TrimSecret(config.azure.key),
                          CloudTranslation::TrimSecret(config.azure.region)};
        if (!AzureTranslation::IsUsableConfig(resolved.azure))
            return std::nullopt;
    }
    else if (config.provider == "selfhost")
    {
        resolved.provider = Provider::Selfhost;
        resolved.ai = {"selfhost", CloudTranslation::TrimSecret(config.selfhost.endpoint),
                       CloudTranslation::TrimSecret(config.selfhost.api_key),
                       CloudTranslation::TrimSecret(config.selfhost.model)};
        if (!AiTranslation::IsUsableConfig(resolved.ai))
            return std::nullopt;
    }
    else
        return std::nullopt;
    return resolved;
}

void ApplyTranslatedGroup(const std::vector<EnglishIme::TranslationQuery> &group,
                          const std::vector<std::string> &translated, const std::string &target_language,
                          const std::string &provider_scope, std::vector<EnglishIme::TranslationResult> &out)
{
    for (size_t i = 0; i < group.size(); ++i)
    {
        // 结果数组比请求短，说明提供方的批次预算先用完了，后面的词根本没有发出，不算失败。
        if (i >= translated.size())
            break;
        const std::string identity = Identity(group[i], target_language, provider_scope);
        const std::string gloss = CloudTranslation::FormatGloss(translated[i]);
        if (gloss.empty())
        {
            RememberFailure(identity);
            continue;
        }
        RememberPositive(identity, gloss);
        ;
        out.push_back({group[i].key, group[i].direction, gloss});
    }
}

std::vector<std::string> TranslateWithProvider(const ResolvedProvider &resolved, const std::vector<std::string> &texts,
                                               const std::string &source, const std::string &target)
{
    switch (resolved.provider)
    {
    case Provider::Azure:
        return AzureTranslation::TextTranslateBatch(resolved.azure, texts, source, target);
    case Provider::Selfhost:
        return AiTranslation::TextTranslateBatch(resolved.ai, texts, source, target);
    default:
        return std::vector<std::string>(texts.size());
    }
}

void TranslateGroup(const ResolvedProvider &resolved, const std::vector<EnglishIme::TranslationQuery> &group,
                    const std::string &source, const std::string &target, const std::string &target_language,
                    const std::string &provider_scope, std::vector<EnglishIme::TranslationResult> &out)
{
    std::vector<std::string> texts;
    texts.reserve(group.size());
    for (const auto &query : group)
        texts.push_back(query.key);
    const auto translated = TranslateWithProvider(resolved, texts, source, target);
    ApplyTranslatedGroup(group, translated, target_language, provider_scope, out);
}

void WorkerLoop(uint64_t observed_job)
{
    bool cache_opened = false;
    while (g_running)
    {
        std::unique_lock lock(g_mutex);
        g_cv.wait(lock, [&] { return !g_running || g_job.load() != observed_job; });
        if (!g_running)
            break;
        observed_job = g_job.load();
        auto queries = g_latest_queries;
        auto generation = g_latest_generation;
        if (queries.empty())
            continue;
        auto target = g_last_request + kIdleDelay;
        while (g_running)
        {
            if (g_cv.wait_until(lock, target, [&] { return !g_running || g_job.load() != observed_job; }))
            {
                if (!g_running)
                    return;
                observed_job = g_job.load();
                queries = g_latest_queries;
                generation = g_latest_generation;
                if (queries.empty())
                    break;
                target = g_last_request + kIdleDelay;
                continue;
            }
            break;
        }
        lock.unlock();
        if (!g_running || queries.empty() || !EnglishIme::IsTranslationCurrent(generation))
            continue;

        const auto config = GetConfiguredTranslation();
        if (!config->online_enabled)
            continue;
        const auto resolved = ResolveActiveProvider(*config);
        if (!resolved)
            continue;

        if (!cache_opened)
        {
            OpenOnlineCache();
            cache_opened = true;
        }

        const std::string target_language = TargetLanguage(*config);
        const std::string provider_scope = ProviderScope(*config);
        std::vector<EnglishIme::TranslationQuery> zh_target;
        std::vector<EnglishIme::TranslationResult> results;
        {
            for (const auto &query : queries)
            {
                if (query.direction != EnglishIme::TranslationDirection::ChineseToEnglish || TooLong(query.key) ||
                    !CloudTranslation::IsCloudTranslatableChinese(query.key))
                    continue;
                const std::string identity = Identity(query, target_language, provider_scope);
                const std::string cached = g_cache.Lookup(identity);
                if (!cached.empty())
                {
                    // A previous request may have finished after its candidate
                    // generation became stale. Its result is still valid for
                    // this language, so publish it to the current generation
                    // instead of silently skipping it.
                    results.push_back({query.key, query.direction, cached});
                    continue;
                }
                if (IsBackingOff(identity))
                    continue;
                zh_target.push_back(query);
            }
        }

        if (!zh_target.empty())
            TranslateGroup(*resolved, zh_target, "zh", target_language, target_language, provider_scope, results);
        const auto current_config = GetConfiguredTranslation();
        if (results.empty() || !g_running || !current_config->online_enabled ||
            ProviderScope(*current_config) != provider_scope || g_job.load() != observed_job ||
            !EnglishIme::IsTranslationCurrent(generation) || !g_callback)
            continue;
        g_callback(std::move(results), generation);
    }
}
} // namespace

namespace CloudTranslation
{
void Start(const std::string &db_path, ApplyCallback apply_callback)
{
    std::lock_guard lock(g_mutex);
    if (g_running)
        return;
    g_db_path = db_path;
    g_callback = std::move(apply_callback);
    g_running = true;
}

void Stop()
{
    {
        std::lock_guard lock(g_mutex);
        if (!g_running)
            return;
        g_running = false;
    }
    g_cv.notify_all();
    if (g_worker.joinable())
    {
        g_worker.join();
        curl_global_cleanup();
    }
    CloseOnlineCache();
    g_latest_queries.clear();
    g_failures.clear();
    g_callback = {};
}

void RequestMisses(std::vector<EnglishIme::TranslationQuery> queries, uint64_t generation)
{
    {
        std::lock_guard lock(g_mutex);
        if (!g_running)
            return;
        // Clear still cancels an existing request. Disabled/empty work must not
        // allocate a thread, open SQLite, or schedule a debounce wakeup.
        const bool actionable = !queries.empty() && GetConfiguredTranslation()->online_enabled;
        if (!g_worker.joinable())
        {
            if (!actionable)
                return;
            if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
                return;
            const uint64_t observed_job = g_job.load();
            g_worker = std::thread(WorkerLoop, observed_job);
        }
        if (!actionable)
            queries.clear();
        g_latest_queries = std::move(queries);
        g_latest_generation = generation;
        g_last_request = std::chrono::steady_clock::now();
        g_job.fetch_add(1);
    }
    g_cv.notify_one();
}

void Clear()
{
    RequestMisses({}, 0);
}

std::string ActiveProviderScope()
{
    const auto config = GetConfiguredTranslation();
    return (config->online_enabled ? "online:" : "offline:") + ProviderScope(*config);
}

std::string LookupCache(const std::string &key, EnglishIme::TranslationDirection direction)
{
    const auto config = GetConfiguredTranslation();
    if (!config->online_enabled || direction != EnglishIme::TranslationDirection::ChineseToEnglish)
        return {};
    const std::string identity = Identity({key, direction}, TargetLanguage(*config), ProviderScope(*config));
    return g_cache.LookupMemory(identity);
}
} // namespace CloudTranslation
