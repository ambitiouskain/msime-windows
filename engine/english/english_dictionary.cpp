#include "english_dictionary.h"
#include "../contracts/assets/assets.h"
#include "../core/data_path.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <utility>

EnglishDictionary::EnglishDictionary(std::string path, bool, std::string overrides)
    : db_path_(std::move(path)), translations_path_(std::move(overrides))
{
    load_custom_translations();
}
EnglishDictionary::~EnglishDictionary()
{
    sqlite3_finalize(zh_en_statement_);
    if (db_)
        sqlite3_close(db_);
}
bool EnglishDictionary::ready()
{
    if (zh_en_statement_)
        return true;
    if (unavailable_)
        return false;
    if (!db_ &&
        sqlite3_open_v2(db_path_.c_str(), &db_, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK)
    {
        unavailable_ = true;
        return false;
    }
    sqlite3_busy_timeout(db_, 100);
    // A bounded page cache and read-only file mapping keep lookups demand-paged.
    sqlite3_exec(db_, "PRAGMA cache_size=-512; PRAGMA mmap_size=8388608;", nullptr, nullptr, nullptr);
    if (sqlite3_prepare_v2(db_, "SELECT english_gloss FROM zh_en_glosses WHERE chinese=?1 LIMIT 1", -1,
                           &zh_en_statement_, nullptr) != SQLITE_OK)
    {
        unavailable_ = true;
        return false;
    }
    return true;
}
std::string EnglishDictionary::query_english_gloss(const std::string &chinese)
{
    const auto override = custom_zh_en_.find(chinese);
    if (override != custom_zh_en_.end())
        return override->second;
    if (chinese.empty() || !ready())
        return {};
    sqlite3_reset(zh_en_statement_);
    sqlite3_clear_bindings(zh_en_statement_);
    if (sqlite3_bind_text(zh_en_statement_, 1, chinese.c_str(), -1, SQLITE_TRANSIENT) != SQLITE_OK)
        return {};
    std::string result;
    if (sqlite3_step(zh_en_statement_) == SQLITE_ROW)
    {
        const auto value = reinterpret_cast<const char *>(sqlite3_column_text(zh_en_statement_, 0));
        if (value)
            result = value;
    }
    sqlite3_reset(zh_en_statement_);
    return result;
}

void EnglishDictionary::load_custom_translations()
{
    custom_zh_en_.clear();
    if (db_path_.empty())
        return;

    const auto sidecar = translations_path_.empty() ? metasequoia::path_from_utf8(db_path_.c_str()).parent_path() /
                                                          metasequoia::assets::translations
                                                    : metasequoia::path_from_utf8(translations_path_.c_str());
    std::ifstream input(sidecar, std::ios::binary);
    if (!input)
        return;

    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
    {
        text.erase(0, 3);
    }

    size_t begin = 0;
    while (begin < text.size())
    {
        size_t end = text.find_first_of("\r\n", begin);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(begin, end - begin);
        if (end < text.size() && text[end] == '\r' && end + 1 < text.size() && text[end + 1] == '\n')
            begin = end + 2;
        else
            begin = end == text.size() ? text.size() : end + 1;

        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front())))
            line.erase(line.begin());
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back())))
            line.pop_back();
        if (line.empty() || line.front() == '#')
            continue;

        const auto tab = line.find('\t');
        if (tab == std::string::npos || tab == 0 || tab + 1 >= line.size())
            continue;
        std::string source = line.substr(0, tab);
        std::string gloss = line.substr(tab + 1);
        while (!source.empty() && std::isspace(static_cast<unsigned char>(source.back())))
            source.pop_back();
        while (!gloss.empty() && std::isspace(static_cast<unsigned char>(gloss.front())))
            gloss.erase(gloss.begin());
        while (!gloss.empty() && std::isspace(static_cast<unsigned char>(gloss.back())))
            gloss.pop_back();
        if (source.empty() || gloss.empty())
            continue;

        const bool chinese_source =
            std::any_of(source.begin(), source.end(), [](unsigned char ch) { return ch >= 0x80; });
        if (chinese_source)
            custom_zh_en_[std::move(source)] = std::move(gloss);
    }
}
