#pragma once

#include <sqlite3.h>
#include <mutex>
#include <string>
#include <unordered_map>

namespace CloudTranslation
{
// SQLite is worker-owned; the bounded hot map has its own short lock so UI reads never wait for disk I/O.
class OnlineGlossCache
{
  public:
    explicit OnlineGlossCache(size_t max_entries = 4096) : max_entries_(max_entries)
    {
    }
    ~OnlineGlossCache()
    {
        Close();
    }
    OnlineGlossCache(const OnlineGlossCache &) = delete;
    OnlineGlossCache &operator=(const OnlineGlossCache &) = delete;

    bool Open(const std::string &path)
    {
        Close();
        if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                            nullptr) != SQLITE_OK)
        {
            Close();
            return false;
        }
        sqlite3_busy_timeout(db_, 200);
        if (sqlite3_exec(db_,
                         "CREATE TABLE IF NOT EXISTS glosses(identity TEXT PRIMARY KEY, text TEXT NOT NULL, "
                         "updated_at INTEGER NOT NULL DEFAULT (unixepoch())) WITHOUT ROWID",
                         nullptr, nullptr, nullptr) != SQLITE_OK)
        {
            Close();
            return false;
        }
        if (sqlite3_prepare_v2(db_, "SELECT text FROM glosses WHERE identity=?1", -1, &lookup_statement_, nullptr) !=
                SQLITE_OK ||
            sqlite3_prepare_v2(db_,
                               "INSERT OR REPLACE INTO glosses(identity,text,updated_at) VALUES(?1,?2,unixepoch())", -1,
                               &store_statement_, nullptr) != SQLITE_OK)
        {
            Close();
            return false;
        }
        return true;
    }

    void Close()
    {
        sqlite3_finalize(lookup_statement_);
        sqlite3_finalize(store_statement_);
        lookup_statement_ = nullptr;
        store_statement_ = nullptr;
        if (db_)
            sqlite3_close(db_);
        db_ = nullptr;
        std::lock_guard lock(memory_mutex_);
        memory_.clear();
    }

    std::string LookupMemory(const std::string &identity) const
    {
        std::lock_guard lock(memory_mutex_);
        const auto found = memory_.find(identity);
        return found == memory_.end() ? std::string{} : found->second;
    }

    std::string Lookup(const std::string &identity)
    {
        std::string text = LookupMemory(identity);
        if (!text.empty() || !db_)
            return text;
        sqlite3_stmt *statement = lookup_statement_;
        if (sqlite3_bind_text(statement, 1, identity.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
            sqlite3_step(statement) == SQLITE_ROW)
        {
            const char *value = reinterpret_cast<const char *>(sqlite3_column_text(statement, 0));
            if (value)
                text = value;
        }
        sqlite3_reset(statement);
        sqlite3_clear_bindings(statement);
        if (!text.empty())
            Remember(identity, text);
        return text;
    }

    void Store(const std::string &identity, const std::string &text)
    {
        if (text.empty())
            return;
        Remember(identity, text);
        if (!db_)
            return;
        sqlite3_stmt *statement = store_statement_;
        if (sqlite3_bind_text(statement, 1, identity.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
            sqlite3_bind_text(statement, 2, text.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK)
            (void)sqlite3_step(statement);
        sqlite3_reset(statement);
        sqlite3_clear_bindings(statement);
    }

    size_t MemorySize() const
    {
        std::lock_guard lock(memory_mutex_);
        return memory_.size();
    }

  private:
    void Remember(const std::string &identity, const std::string &text)
    {
        std::lock_guard lock(memory_mutex_);
        if (max_entries_ == 0)
            return;
        if (memory_.size() >= max_entries_ && memory_.find(identity) == memory_.end())
            memory_.clear();
        memory_[identity] = text;
    }

    sqlite3 *db_ = nullptr;
    sqlite3_stmt *lookup_statement_ = nullptr;
    sqlite3_stmt *store_statement_ = nullptr;
    size_t max_entries_;
    mutable std::mutex memory_mutex_;
    std::unordered_map<std::string, std::string> memory_;
};
} // namespace CloudTranslation
