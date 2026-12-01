#include "tests/includes/test_http_reply.h"

#include "cloud/cloud_translation.h"
#include "config/ime_config.h"

#include <windows.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>

namespace
{
std::atomic<uint64_t> current_generation{1};

class ScopedEnv
{
  public:
    ScopedEnv(const wchar_t *name, const std::wstring &value) : name_(name)
    {
        wchar_t buffer[32768];
        const DWORD size = GetEnvironmentVariableW(name, buffer, 32768);
        existed_ = size != 0 || GetLastError() != ERROR_ENVVAR_NOT_FOUND;
        previous_.assign(buffer, size);
        SetEnvironmentVariableW(name, value.c_str());
    }
    ~ScopedEnv()
    {
        SetEnvironmentVariableW(name_.c_str(), existed_ ? previous_.c_str() : nullptr);
    }

  private:
    std::wstring name_;
    std::wstring previous_;
    bool existed_ = false;
};

class TranslationWorker
{
  public:
    explicit TranslationWorker(const std::string &endpoint) : previous_config_(GetImeConfigPath())
    {
        static unsigned sequence = 0;
        root_ = std::filesystem::temp_directory_path() /
                (L"msime-translation-worker-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                 std::to_wstring(++sequence));
        std::filesystem::create_directories(root_);
        std::filesystem::copy_file(MSIME_DEFAULT_CONFIG_PATH, root_ / L"config.default.toml",
                                   std::filesystem::copy_options::overwrite_existing);
        data_env_ = std::make_unique<ScopedEnv>(L"METASEQUOIA_IME_DATA_DIR", root_.wstring());
        config_env_ = std::make_unique<ScopedEnv>(L"METASEQUOIA_IME_CONFIG_DIR", root_.wstring());
        InitImeConfig();
        REQUIRE(SetConfiguredTranslationString("provider", "selfhost"));
        REQUIRE(SetConfiguredSelfHostedTranslationString("endpoint", endpoint));
        REQUIRE(SetConfiguredSelfHostedTranslationString("model", "worker-model"));
        REQUIRE(SetConfiguredSelfHostedTranslationString("api_key", ""));
        REQUIRE(SetConfiguredNetworkString("proxy_mode", "none"));
        REQUIRE(!GetConfiguredTranslation()->online_enabled);
        current_generation.store(1);
    }
    ~TranslationWorker()
    {
        CloudTranslation::Stop();
        config_env_.reset();
        data_env_.reset();
        // Restore the prior isolated test config when it exists; do not create a user profile.
        if (std::filesystem::exists(previous_config_))
            InitImeConfig();
        std::error_code error;
        std::filesystem::remove_all(root_, error);
    }
    void Start()
    {
        CloudTranslation::Start("", [this](std::vector<EnglishIme::TranslationResult> results, uint64_t generation) {
            std::lock_guard lock(mutex_);
            ++callbacks_;
            (void)generation;
            last_ = std::move(results);
            ready_.notify_all();
        });
    }
    bool WaitForCallbacks(size_t count)
    {
        std::unique_lock lock(mutex_);
        return ready_.wait_for(lock, std::chrono::seconds(3), [&] { return callbacks_ >= count; });
    }
    size_t CallbackCount() const
    {
        std::lock_guard lock(mutex_);
        return callbacks_;
    }
    std::vector<EnglishIme::TranslationResult> LastResults() const
    {
        std::lock_guard lock(mutex_);
        return last_;
    }

  private:
    std::filesystem::path previous_config_;
    std::filesystem::path root_;
    std::unique_ptr<ScopedEnv> data_env_;
    std::unique_ptr<ScopedEnv> config_env_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    size_t callbacks_ = 0;
    std::vector<EnglishIme::TranslationResult> last_;
};
} // namespace

// The candidate generation comes from EnglishIme in the product. Keep that single boundary
// deterministic here while running the actual cloud worker, config, SQLite and HTTP code.
namespace EnglishIme
{
bool IsTranslationCurrent(uint64_t generation)
{
    return generation == current_generation.load();
}
} // namespace EnglishIme

TEST_CASE(translation_worker_sends_zero_requests_without_explicit_online_opt_in)
{
    test_http::HttpReply reply(R"({"choices":[{"message":{"content":"{\"translations\":[\"こんにちは\"]}"}}]})");
    TranslationWorker worker(reply.endpoint);
    worker.Start();
    CloudTranslation::RequestMisses({{"你好", EnglishIme::TranslationDirection::ChineseToEnglish}}, 1);
    reply.Finish();
    REQUIRE(reply.request.empty());
    REQUIRE_EQ(worker.CallbackCount(), 0u);
    REQUIRE(!std::filesystem::exists(GetImeConfigPath().parent_path() / L"zhja_online_cache.db"));
}

TEST_CASE(translation_worker_debounces_chinese_misses_and_reuses_cache_across_restart)
{
    test_http::HttpReply reply(R"({"choices":[{"message":{"content":"{\"translations\":[\"こんにちは\"]}"}}]})");
    TranslationWorker worker(reply.endpoint);
    REQUIRE(SetConfiguredTranslationBool("online_enabled", true));
    worker.Start();
    const auto start = std::chrono::steady_clock::now();
    CloudTranslation::RequestMisses({{"初始", EnglishIme::TranslationDirection::ChineseToEnglish}}, 1);
    REQUIRE(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(100));
    REQUIRE(!reply.WaitForRequest(std::chrono::milliseconds(150)));
    CloudTranslation::RequestMisses({{"你好", EnglishIme::TranslationDirection::ChineseToEnglish},
                                     {"hello", EnglishIme::TranslationDirection::EnglishToChinese}},
                                    1);
    REQUIRE(worker.WaitForCallbacks(1));
    reply.Finish();
    auto results = worker.LastResults();
    REQUIRE_EQ(results.size(), 1u);
    REQUIRE_EQ(results[0].key, std::string("你好"));
    REQUIRE_EQ(results[0].gloss, std::string("こんにちは"));
    const auto body = nlohmann::json::parse(reply.request.substr(reply.request.find("\r\n\r\n") + 4));
    REQUIRE_EQ(body["messages"][1]["content"].get<std::string>(), std::string("[\"你好\"]"));
    CloudTranslation::RequestMisses({{"你好", EnglishIme::TranslationDirection::ChineseToEnglish}}, 1);
    REQUIRE(worker.WaitForCallbacks(2));
    CloudTranslation::Stop();
    current_generation.store(2);
    worker.Start();
    CloudTranslation::RequestMisses({{"你好", EnglishIme::TranslationDirection::ChineseToEnglish}}, 2);
    REQUIRE(worker.WaitForCallbacks(3));
    const auto restarted = worker.LastResults();
    REQUIRE_EQ(restarted.size(), 1u);
    REQUIRE_EQ(restarted[0].gloss, std::string("こんにちは"));
}

TEST_CASE(translation_worker_does_not_publish_a_stale_candidate_generation)
{
    test_http::HttpReply reply(R"({"choices":[{"message":{"content":"{\"translations\":[\"こんにちは\"]}"}}]})", 200,
                               250);
    TranslationWorker worker(reply.endpoint);
    REQUIRE(SetConfiguredTranslationBool("online_enabled", true));
    worker.Start();
    CloudTranslation::RequestMisses({{"你好", EnglishIme::TranslationDirection::ChineseToEnglish}}, 1);
    REQUIRE(reply.WaitForRequest(std::chrono::seconds(2)));
    current_generation.store(2);
    reply.Finish();
    REQUIRE(!worker.WaitForCallbacks(1));
    CloudTranslation::Stop();
    REQUIRE_EQ(worker.CallbackCount(), 0u);
}

TEST_CASE(translation_worker_does_not_publish_from_a_changed_model)
{
    test_http::HttpReply reply(R"({"choices":[{"message":{"content":"{\"translations\":[\"こんにちは\"]}"}}]})", 200,
                               250);
    TranslationWorker worker(reply.endpoint);
    REQUIRE(SetConfiguredTranslationBool("online_enabled", true));
    worker.Start();
    CloudTranslation::RequestMisses({{"你好", EnglishIme::TranslationDirection::ChineseToEnglish}}, 1);
    REQUIRE(reply.WaitForRequest(std::chrono::seconds(2)));
    REQUIRE(SetConfiguredSelfHostedTranslationString("model", "different-model"));
    reply.Finish();
    REQUIRE(!worker.WaitForCallbacks(1));
    CloudTranslation::Stop();
    REQUIRE_EQ(worker.CallbackCount(), 0u);
}
