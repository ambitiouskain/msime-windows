#include "english_ime.h"
#include "engine/english/english_dictionary.h"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace
{
std::mutex mutex;
std::condition_variable changed;
std::thread worker;
bool running = false;
std::atomic<uint64_t> generation{0};
std::vector<EnglishIme::TranslationQuery> pending;
EnglishIme::TranslationCallback callback;

void Run(const std::string &path)
{
    EnglishDictionary dictionary(path, false);
    uint64_t observed = 0;
    std::unique_lock lock(mutex);
    while (running)
    {
        changed.wait(lock, [&] { return !running || observed != generation.load(); });
        if (!running)
            break;
        observed = generation.load();
        auto queries = std::move(pending);
        lock.unlock();
        std::vector<EnglishIme::TranslationResult> results;
        results.reserve(queries.size());
        for (auto &query : queries)
        {
            if (generation.load() != observed)
                break;
            auto gloss = dictionary.query_english_gloss(query.key);
            results.push_back({std::move(query.key), query.direction, std::move(gloss)});
        }
        if (generation.load() == observed && callback)
            callback(std::move(results), observed);
        lock.lock();
    }
}
} // namespace

void EnglishIme::Start(const std::string &path, TranslationCallback apply)
{
    Stop();
    std::lock_guard lock(mutex);
    callback = std::move(apply);
    running = true;
    worker = std::thread(Run, path);
}
void EnglishIme::Stop()
{
    {
        std::lock_guard lock(mutex);
        running = false;
        ++generation;
    }
    changed.notify_one();
    if (worker.joinable())
        worker.join();
    callback = {};
}
void EnglishIme::RequestTranslations(std::vector<TranslationQuery> queries, bool)
{
    {
        std::lock_guard lock(mutex);
        pending = std::move(queries);
        ++generation;
    }
    changed.notify_one();
}
void EnglishIme::ClearTranslations()
{
    {
        std::lock_guard lock(mutex);
        pending.clear();
        ++generation;
    }
}
bool EnglishIme::IsTranslationCurrent(uint64_t value)
{
    return generation.load() == value;
}
