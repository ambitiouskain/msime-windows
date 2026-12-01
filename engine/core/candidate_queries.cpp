#include "candidate_queries.h"
#include "../contracts/assets/assets.h"
#include "../local_modes/jianpin_query.h"
#include "../local_modes/quick_phrase_query.h"
#include "../local_modes/radical_query.h"
#include "data_path.h"
#include <algorithm>
#include <cctype>
#include <iterator>
#include <unordered_set>
namespace metasequoia
{
local_modes::LocalQueryResult CandidateQueries::local(LocalInputMode mode, const std::string &preedit,
                                                      SchemeType scheme,
                                                      const std::function<local_modes::LocalDateTime()> &clock,
                                                      const std::vector<WordItem> &engine_candidates)
{
    local_modes::LocalQueryResult result;

    switch (mode)
    {
    case LocalInputMode::Radical:
        // 拆字表是会话级资源：按会话的 RuntimePaths 解析，和 other_dictionary、translations 一致。
        result.candidates =
            local_modes::query_radical(paths_.resource(assets::radical_decomposition), preedit.substr(1));
        return result;
    case LocalInputMode::DateTime: {
        const local_modes::LocalDateTime now = clock ? clock() : local_modes::current_local_date_time();
        result.candidates = local_modes::query_date_time(preedit.substr(1), &now);
        return result;
    }
    case LocalInputMode::QuickPhrase: {
        local_modes::QuickPhraseQueryResult query =
            local_modes::query_quick_phrases(preedit.substr(1), paths_.dictionary(assets::main_dictionary));
        result.candidates = std::move(query.candidates);
        result.diagnostic = std::move(query.diagnostic);
        return result;
    }
    case LocalInputMode::SuperJianpin: {
        const std::string code = preedit.substr(1);
        const int limit = code.size() == 1 ? 24 : 100;
        local_modes::LocalQueryResult query = local_modes::query_jianpin(
            code, scheme, paths_.dictionary(assets::main_dictionary), limit, shuangpin_profile_);
        result.candidates = std::move(query.candidates);
        result.diagnostic = std::move(query.diagnostic);
        return result;
    }
    case LocalInputMode::TemporaryJapanese:
        result.candidates = engine_candidates;
        return result;
    case LocalInputMode::None:
        result.candidates.clear();
        return result;
    }
    return result;
}

std::vector<WordItem> CandidateQueries::mixed(std::vector<WordItem> candidates, const std::string &prefix,
                                              SchemeType scheme, EnglishInputOptions english_options,
                                              MixedExpressiveOptions expressive_options, bool dedicated_english,
                                              LocalInputMode local_mode)
{
    return candidates;
}

} // namespace metasequoia
