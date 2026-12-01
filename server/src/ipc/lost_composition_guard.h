#pragma once

#include <cstdint>
#include <string>

namespace FanyImeIpc
{
// The Server keeps one input session for every TSF client. Another client's
// activation (a window popping up in a background process, a console handoff
// window) clears it while the user's own field still holds its composition, and
// the next key of that field then lands on an empty session: the candidates are
// gone and the spelling degrades into plain letters.
//
// The guard remembers the spelling an activation change threw away and lets
// the owning client take it back. A key packet carries the client's spelling
// before the key (KeyEvent pinyin_string); the session is rebuilt only from an
// exact match of what was lost, or when the client says it resumed a
// composition the host terminated (FanyImePipeFlags::CompositionResume). Any
// other key of the owner discards the memory, so a stale spelling never comes
// back into a later composition.
//
// Synchronization is supplied by the caller (the Server worker thread).
class LostCompositionGuard
{
  public:
    // An activation change is about to clear `raw`, the composition of `owner`.
    void remember(std::uint64_t owner, const std::string &raw)
    {
        if (owner == 0 || !IsRestorableRaw(raw))
        {
            return;
        }
        owner_ = owner;
        raw_ = raw;
    }

    void forget()
    {
        owner_ = 0;
        raw_.clear();
    }

    // Called for every key of `client` before the Server reads its session.
    // Returns the spelling to rebuild the session from, or empty to keep the
    // session as it is.
    std::string take_for_key(std::uint64_t client, const std::string &server_raw, bool creating_word_active,
                             const std::string &client_raw, bool resume_requested)
    {
        const bool owner_key = client != 0 && client == owner_;
        std::string restored;
        if (server_raw.empty() && !creating_word_active && IsRestorableRaw(client_raw) &&
            (resume_requested || (owner_key && client_raw == raw_)))
        {
            restored = client_raw;
        }
        if (owner_key || !restored.empty())
        {
            forget();
        }
        return restored;
    }

    // Plain pinyin only: special modes (U/K/R prefixes, helpcode markers,
    // uppercase) carry state of their own that a raw string cannot restore.
    static bool IsRestorableRaw(const std::string &raw)
    {
        if (raw.empty() || raw.size() > 64 || raw.front() == '\'')
        {
            return false;
        }
        for (const char ch : raw)
        {
            if (!((ch >= 'a' && ch <= 'z') || ch == '\''))
            {
                return false;
            }
        }
        return true;
    }

  private:
    std::uint64_t owner_ = 0;
    std::string raw_;
};
} // namespace FanyImeIpc
