#include "engine/core/input_session.h"
#include "engine/english/english_dictionary.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <sqlite3.h>
#include <stdexcept>

int main()
{
    try
    {
        const auto missing = std::filesystem::temp_directory_path() /
                             ("msime-missing-gloss-" +
                              std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".db");
        {
            EnglishDictionary dictionary(missing.u8string());
            (void)dictionary.query_english_gloss("你好");
        }
        if (std::filesystem::exists(missing))
        {
            std::filesystem::remove(missing);
            throw std::runtime_error("Gloss lookup must never create or migrate a dictionary");
        }
        sqlite3 *database = nullptr;
        if (sqlite3_open_v2(MSIME_ZHJA_DATABASE_PATH, &database, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
            throw std::runtime_error("Cannot open shipped Japanese dictionary");
        sqlite3_stmt *statement = nullptr;
        if (sqlite3_prepare_v2(database, "SELECT count(*) FROM zh_en_glosses", -1, &statement, nullptr) != SQLITE_OK ||
            sqlite3_step(statement) != SQLITE_ROW || sqlite3_column_int(statement, 0) != 248216)
            throw std::runtime_error("Japanese dictionary row count changed");
        sqlite3_finalize(statement);
        sqlite3_close(database);

        for (const auto legacy : {SchemeType::Shuangpin, SchemeType::Wubi, SchemeType::JapaneseRomaji})
        {
            metasequoia::InputSession session(legacy);
            if (session.current_scheme_type() != SchemeType::Quanpin)
                throw std::runtime_error("Legacy scheme must migrate to quanpin");
        }
        EnglishDictionary dictionary(MSIME_ZHJA_DATABASE_PATH, false);
        struct Example
        {
            const char *pinyin;
            const char *chinese;
            const char *japanese;
        };
        for (const auto &example :
             {Example{"nihao", "你好", "こんにちは"}, Example{"xuexi", "学习", "勉強する(べんきょうする)"},
              Example{"shouji", "手机", "スマートフォン、携帯電話"}})
        {
            metasequoia::InputSession session(SchemeType::Quanpin, 0, false, true, false);
            const auto start = std::chrono::steady_clock::now();
            for (const char character : std::string(example.pinyin))
                session.handle_character(character);
            const auto &candidates = session.candidates();
            const auto candidate = std::find_if(candidates.begin(), candidates.end(),
                                                [&](const auto &item) { return item.word == example.chinese; });
            if (candidate == candidates.end())
                throw std::runtime_error(std::string("Missing Chinese candidate: ") + example.pinyin);
            const auto gloss = dictionary.query_english_gloss(candidate->word);
            if (gloss != example.japanese)
                throw std::runtime_error(std::string("Incorrect Japanese gloss: ") + example.pinyin);
            const auto elapsed =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            std::cout << example.pinyin << " -> " << candidate->word << " -> " << gloss << " (" << elapsed
                      << " ms for full sequence)\n";
        }
        std::cout << "Japanese dictionary and native pinyin mapping passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
