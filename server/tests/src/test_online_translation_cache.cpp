#include "cloud/online_translation_cache.h"
#include "tests/includes/test_framework.h"

#include <filesystem>
#include <future>

TEST_CASE(online_translation_cache_reads_persisted_entries_after_memory_eviction)
{
    CloudTranslation::OnlineGlossCache cache(2);
    REQUIRE(cache.Open(":memory:"));
    cache.Store("selfhost:model:ja:z:一", "一つ");
    cache.Store("selfhost:model:ja:z:二", "二つ");
    cache.Store("azure:ja:z:三", "三つ");
    REQUIRE(cache.MemorySize() <= 2u);
    REQUIRE_EQ(cache.Lookup("selfhost:model:ja:z:一"), std::string("一つ"));
    REQUIRE(cache.MemorySize() <= 2u);
    REQUIRE(cache.Lookup("azure:ja:z:一").empty());
}

TEST_CASE(online_translation_cache_survives_reopen_without_loading_the_whole_database)
{
    const auto path = std::filesystem::temp_directory_path() /
                      ("msime-online-gloss-cache-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".db");
    std::error_code error;
    std::filesystem::remove(path, error);
    {
        CloudTranslation::OnlineGlossCache cache(2);
        REQUIRE(cache.Open(path.u8string()));
        for (int i = 0; i < 10; ++i)
            cache.Store("azure:ja:z:" + std::to_string(i), "日本語" + std::to_string(i));
    }
    {
        CloudTranslation::OnlineGlossCache cache(2);
        REQUIRE(cache.Open(path.u8string()));
        REQUIRE(cache.MemorySize() <= 2u);
        REQUIRE_EQ(cache.Lookup("azure:ja:z:0"), std::string("日本語0"));
        REQUIRE_EQ(cache.Lookup("azure:ja:z:9"), std::string("日本語9"));
        REQUIRE(cache.Lookup("unknown").empty());
    }
    std::filesystem::remove(path, error);
}

TEST_CASE(online_translation_hot_cache_does_not_wait_for_sqlite_lock)
{
    const auto path = std::filesystem::temp_directory_path() /
                      ("msime-online-gloss-lock-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".db");
    std::error_code error;
    std::filesystem::remove(path, error);
    CloudTranslation::OnlineGlossCache cache(2);
    REQUIRE(cache.Open(path.u8string()));
    cache.Store("hot", "日本語");
    sqlite3 *blocker = nullptr;
    REQUIRE_EQ(sqlite3_open(path.u8string().c_str(), &blocker), SQLITE_OK);
    REQUIRE_EQ(sqlite3_exec(blocker, "BEGIN EXCLUSIVE", nullptr, nullptr, nullptr), SQLITE_OK);
    auto disk_read = std::async(std::launch::async, [&] { return cache.Lookup("cold"); });
    const auto status = disk_read.wait_for(std::chrono::milliseconds(25));
    const auto start = std::chrono::steady_clock::now();
    const auto hot = cache.LookupMemory("hot");
    const auto elapsed = std::chrono::steady_clock::now() - start;
    sqlite3_exec(blocker, "ROLLBACK", nullptr, nullptr, nullptr);
    sqlite3_close(blocker);
    disk_read.get();
    cache.Close();
    std::filesystem::remove(path, error);
    REQUIRE(status == std::future_status::timeout);
    REQUIRE_EQ(hot, std::string("日本語"));
    REQUIRE(elapsed < std::chrono::milliseconds(100));
}
