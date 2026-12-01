#include "engine/english/english_dictionary.h"
#include "tests/includes/test_framework.h"
#include "tests/includes/test_utf8_path.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sqlite3.h>
#include <stdexcept>
#include <string>

namespace
{
class TemporaryEnglishDatabase
{
  public:
    TemporaryEnglishDatabase()
    {
        const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        directory_ = std::filesystem::temp_directory_path() / ("metasequoia_english_test_" + suffix);
        std::filesystem::create_directories(directory_);
        path_ = directory_ / "english.db";

        sqlite3 *db = nullptr;
        if (sqlite3_open(test::Utf8(path_).c_str(), &db) != SQLITE_OK)
        {
            const std::string error = db == nullptr ? "unknown error" : sqlite3_errmsg(db);
            if (db != nullptr)
            {
                sqlite3_close(db);
            }
            throw std::runtime_error("Unable to create English test database: " + error);
        }

        constexpr const char *sql = "CREATE TABLE english_words ("
                                    "word TEXT PRIMARY KEY COLLATE BINARY, display TEXT NOT NULL"
                                    ") WITHOUT ROWID;"
                                    "INSERT INTO english_words VALUES ('hel', 'hel');"
                                    "INSERT INTO english_words VALUES ('held', 'held');"
                                    "INSERT INTO english_words VALUES ('hello', 'hello');"
                                    "INSERT INTO english_words VALUES ('help', 'help');"
                                    "INSERT INTO english_words VALUES ('helpful', 'helpful');"
                                    "INSERT INTO english_words VALUES ('hero', 'hero');";
        char *error_message = nullptr;
        if (sqlite3_exec(db, sql, nullptr, nullptr, &error_message) != SQLITE_OK)
        {
            const std::string error = error_message == nullptr ? "unknown error" : error_message;
            sqlite3_free(error_message);
            sqlite3_close(db);
            throw std::runtime_error("Unable to populate English test database: " + error);
        }
        sqlite3_close(db);
    }

    ~TemporaryEnglishDatabase()
    {
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
    }

    const std::filesystem::path &path() const
    {
        return path_;
    }

    void execute(const char *sql) const
    {
        sqlite3 *db = nullptr;
        if (sqlite3_open(test::Utf8(path_).c_str(), &db) != SQLITE_OK)
        {
            if (db != nullptr)
                sqlite3_close(db);
            throw std::runtime_error("Unable to open English test database.");
        }
        const int result = sqlite3_exec(db, sql, nullptr, nullptr, nullptr);
        sqlite3_close(db);
        if (result != SQLITE_OK)
            throw std::runtime_error("Unable to populate English test database.");
    }

  private:
    std::filesystem::path directory_;
    std::filesystem::path path_;
};
} // namespace

TEST_CASE(JapaneseGlossUsesIndexedChineseKeysAndReusesItsStatement)
{
    TemporaryEnglishDatabase db;
    db.execute("CREATE TABLE zh_en_glosses(chinese TEXT PRIMARY KEY, english_gloss TEXT NOT NULL) WITHOUT ROWID; "
               "INSERT INTO zh_en_glosses VALUES('你好','こんにちは'),('学习','勉強する');");
    EnglishDictionary dictionary(test::Utf8(db.path()));
    REQUIRE(dictionary.ready());
    for (int i = 0; i < 1000; ++i)
    {
        REQUIRE_EQ(dictionary.query_english_gloss("你好"), std::string("こんにちは"));
        REQUIRE_EQ(dictionary.query_english_gloss("学习"), std::string("勉強する"));
        REQUIRE(dictionary.query_english_gloss("本地不存在").empty());
    }
}
TEST_CASE(JapaneseGlossHonorsCustomChineseOverrides)
{
    TemporaryEnglishDatabase db;
    const auto overrides = db.path().parent_path() / "custom_translations.txt";
    std::ofstream text(overrides, std::ios::binary);
    text << "你好\tやあ\n";
    text.close();
    EnglishDictionary dictionary(test::Utf8(db.path()), false, test::Utf8(overrides));
    REQUIRE_EQ(dictionary.query_english_gloss("你好"), std::string("やあ"));
}
