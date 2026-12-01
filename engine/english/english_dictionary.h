#pragma once
#include <sqlite3.h>
#include <string>
#include <unordered_map>
// The historical filename and class name are retained for the indexed Chinese-Japanese dictionary.
class EnglishDictionary
{
  public:
    explicit EnglishDictionary(std::string db_path, bool initialize_schema = false, std::string translations_path = {});
    ~EnglishDictionary();
    EnglishDictionary(const EnglishDictionary &) = delete;
    EnglishDictionary &operator=(const EnglishDictionary &) = delete;
    std::string query_english_gloss(const std::string &chinese);
    bool ready();

  private:
    void load_custom_translations();
    std::string db_path_;
    std::string translations_path_;
    sqlite3 *db_ = nullptr;
    sqlite3_stmt *zh_en_statement_ = nullptr;
    bool unavailable_ = false;
    std::unordered_map<std::string, std::string> custom_zh_en_;
};
