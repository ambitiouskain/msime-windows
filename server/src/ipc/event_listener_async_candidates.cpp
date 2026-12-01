// Merge indexed Japanese glosses and explicitly enabled online fallbacks on the task thread.
#include "cloud/cloud_translation.h"
#include "cloud/translation_gloss.h"
#include "config/ime_config.h"
#include "engine/user_dictionary/user_dictionary_journal.h"
#include "english/english_ime.h"
#include "global/globals.h"
#include "ipc.h"
#include "ipc/candidate_selection_policy.h"
#include "ipc/candidate_ui_owner.h"
#include "ipc/event_listener_internal.h"
#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <iterator>
#include <string>
#include <utility>

using namespace event_listener_detail;

namespace FanyNamedPipe
{
void ApplyCandidateTranslations(std::vector<EnglishIme::TranslationResult> results, uint64_t generation, bool merge)
{
    if (!EnglishIme::IsTranslationCurrent(generation) || !GetConfiguredCandidateTranslationsEnabled() ||
        IsUiLessMode() || g_candidate_translation_signature.empty() || IsCandidateSubPageActive() ||
        (g_inputSession && g_inputSession->current_scheme_type() == SchemeType::JapaneseRomaji))
        return;

    std::vector<EnglishIme::TranslationQuery> misses;
    const bool online_enabled = GetConfiguredTranslation()->online_enabled;
    if (merge && !online_enabled)
        return;
    // The page reads its glosses from g_candidate_translation_glosses when it is
    // built, so an unchanged map means the page on screen is already current.
    // Most lookups on a new keystroke hit words the previous page already
    // glossed; repainting for them cost a full candidate frame per keystroke.
    bool glosses_changed = false;
    for (auto &result : results)
    {
        std::string gloss = std::move(result.gloss);
        // Merged results come from the cloud; an unmerged result carries the english.db
        // gloss unless it was empty and the cloud cache had to fill in.
        const bool from_dictionary = !merge && !gloss.empty();
        if (gloss.empty() && !merge && online_enabled)
            gloss = CloudTranslation::LookupCache(result.key, result.direction);
        const std::string identity = TranslationIdentity({result.key, result.direction});
        if (!gloss.empty())
        {
            auto existing = g_candidate_translation_glosses.find(identity);
            if (existing != g_candidate_translation_glosses.end() && existing->second.text == gloss &&
                existing->second.from_dictionary == from_dictionary)
                continue;
            if (g_candidate_translation_glosses.size() >= kMaxCandidateTranslationGlosses &&
                existing == g_candidate_translation_glosses.end())
                g_candidate_translation_glosses.clear();
            g_candidate_translation_glosses[identity] = {std::move(gloss), from_dictionary};
            glosses_changed = true;
        }
        else if (!merge)
        {
            // The authoritative lookup found nothing: drop what an earlier
            // configuration may have cached for this word.
            if (g_candidate_translation_glosses.erase(identity) > 0)
                glosses_changed = true;
            const bool cloud_translatable = result.direction == EnglishIme::TranslationDirection::ChineseToEnglish &&
                                            CloudTranslation::IsCloudTranslatableChinese(result.key);
            if (online_enabled && cloud_translatable)
                misses.push_back({result.key, result.direction});
        }
    }
    const FanyImeIpc::CandidateUiOwner owner = SnapshotCandidateUiOwner();
    if (glosses_changed && owner && IsPipeActivationCurrent(owner.client_id, owner.activation_epoch))
        RefreshCandidatePageUi(true);
    if (!merge)
        CloudTranslation::RequestMisses(std::move(misses), generation);
}

} // namespace FanyNamedPipe
