#include "ime_session.h"
#include "../quanpin/quanpin_utils.h"
#include "../schemes/quanpin_scheme.h"
#include "../shuangpin/shuangpin_query.h"
#include <algorithm>
#include <stdexcept>
#include <unordered_set>

namespace
{
void ApplyShuangpinHelpcodeSegmentation(QueryRequest &request, const ShuangpinProfile &profile)
{
    if (request.scheme != SchemeType::Shuangpin || !request.enable_shuangpin_helpcode ||
        shuangpin::detect_active_double_helpcode_length(request.raw_input, request.raw_input_with_cases, profile) != 2)
    {
        return;
    }

    const size_t helpcode_length = 2;
    // The detector locates the help codes in delimiter-stripped space, so the split has to be made there too: slicing
    // the last raw bytes would push a pinyin letter into the base and a manual delimiter into the help codes.
    const std::string base_raw_input =
        shuangpin::trim_trailing_letters_preserve_delimiters(request.raw_input, helpcode_length);
    const std::string base_raw_input_with_cases =
        shuangpin::trim_trailing_letters_preserve_delimiters(request.raw_input_with_cases, helpcode_length);
    const std::string base_segmentation = shuangpin::segment_input(base_raw_input, profile);
    const std::string effective_input_with_cases = shuangpin::remove_manual_delimiters(request.raw_input_with_cases);
    const std::string help_codes =
        effective_input_with_cases.substr(effective_input_with_cases.size() - helpcode_length);

    request.raw_segmentation =
        shuangpin::apply_segmentation_cases(base_segmentation, base_raw_input_with_cases) + "'" + help_codes;
    request.normalized_segmentation = shuangpin::to_quanpin_segmentation(base_segmentation, profile) + "'" + help_codes;
    request.segmentation = request.normalized_segmentation;
}
} // namespace

ImeSession::ImeSession(SchemeType scheme_type, const ShuangpinProfile &shuangpin_profile,
                       metasequoia::RuntimePaths paths)
    : provider_registry_(shuangpin_profile, std::move(paths)), shuangpin_profile_(shuangpin_profile),
      scheme_(create_scheme(scheme_type))
{
    bind_wubi_scheme();
    bind_shuangpin_scheme();
    bind_quanpin_scheme();
}

void ImeSession::configure_shuangpin_scheme(IInputScheme *scheme) const
{
    // Retired scheme IDs are accepted only for persisted configuration migration.
}

void ImeSession::configure_quanpin_scheme(IInputScheme *scheme) const
{
    // build_request 在 apply_request_options 之前跑，纠错掩码必须先落到方案上，
    // 否则切分会用方案自己的默认值（关）而不是会话的开关状态。
    if (auto *quanpin_scheme = dynamic_cast<QuanpinScheme *>(scheme))
    {
        quanpin_scheme->set_autocorrect_types(quanpin_autocorrect_types_);
    }
}

void ImeSession::bind_shuangpin_scheme()
{
    // Retired scheme IDs are accepted only for persisted configuration migration.
}

void ImeSession::bind_quanpin_scheme()
{
    configure_quanpin_scheme(scheme_.get());
}

void ImeSession::set_direct_helpcode_enabled(bool enabled)
{
    enable_direct_helpcode_ = enabled;
    bind_shuangpin_scheme();
}

void ImeSession::set_direct_helpcode_markers(bool slash, bool uppercase)
{
    direct_helpcode_slash_marker_ = slash;
    direct_helpcode_uppercase_marker_ = uppercase;
}

void ImeSession::set_mid_sentence_helpcode_enabled(bool enabled)
{
    enable_mid_sentence_helpcode_ = enabled;
    bind_shuangpin_scheme();
}

void ImeSession::set_mid_sentence_uppercase_trigger_enabled(bool enabled)
{
    enable_mid_sentence_uppercase_trigger_ = enabled;
    bind_shuangpin_scheme();
}

void ImeSession::resolve_direct_helpcode(QueryRequest &request)
{
    if (enable_direct_helpcode_ && request.valid && request.scheme == SchemeType::Shuangpin)
    {
        provider_registry_.resolve_direct_helpcode(request);
    }
}

void ImeSession::bind_wubi_scheme()
{
    // Retired scheme IDs are accepted only for persisted configuration migration.
}

void ImeSession::set_wubi_input_options(metasequoia::WubiInputOptions options)
{
    (void)options;
}

void ImeSession::handle_key(ImeKeyCode vk, ImeModifierMask modifiers_down, ImeCharacter wch)
{
    scheme_->handle_key(vk, modifiers_down, wch);
    // 查询并更新候选词列表
    refresh_candidates();
}

void ImeSession::switch_scheme(SchemeType scheme_type)
{
    scheme_ = create_scheme(scheme_type);
    bind_wubi_scheme();
    bind_shuangpin_scheme();
    bind_quanpin_scheme();
    state_ = CompositionState{};
}

void ImeSession::set_shuangpin_helpcode_enabled(bool enabled)
{
    enable_shuangpin_helpcode_ = enabled;
    bind_shuangpin_scheme();
}

void ImeSession::set_shuangpin_helpcode_triggers(bool direct, bool uppercase_trigger)
{
    shuangpin_helpcode_direct_ = direct;
    end_helpcode_uppercase_trigger_ = uppercase_trigger;
    bind_shuangpin_scheme();
}

void ImeSession::set_quanpin_helpcode_enabled(bool enabled)
{
    enable_quanpin_helpcode_ = enabled;
}

void ImeSession::set_quanpin_autocorrect_types(unsigned autocorrect_types)
{
    quanpin_autocorrect_types_ = autocorrect_types;
    bind_quanpin_scheme();
}

void ImeSession::replace_shuangpin_raw_input(const std::string &raw_input, const std::string &raw_input_with_cases)
{
    // Retired scheme IDs are accepted only for persisted configuration migration.
}

void ImeSession::replace_quanpin_raw_input(const std::string &raw_input, const std::string &raw_input_with_cases)
{
    if (scheme_->type() != SchemeType::Quanpin)
    {
        return;
    }

    auto *quanpin_scheme = dynamic_cast<QuanpinScheme *>(scheme_.get());
    if (!quanpin_scheme)
    {
        return;
    }

    quanpin_scheme->set_raw_input(raw_input, raw_input_with_cases);
    refresh_candidates();
}

void ImeSession::replace_wubi_raw_input(const std::string &raw_input, const std::string &raw_input_with_cases,
                                        bool literal_input)
{
    // Retired scheme IDs are accepted only for persisted configuration migration.
}

void ImeSession::reset()
{
    scheme_->reset();
    state_ = CompositionState{};
}

void ImeSession::reset_cache()
{
    provider_registry_.reset_cache(SchemeType::Quanpin);
}

void ImeSession::reset_sentence_cache()
{
    provider_registry_.reset_sentence_cache();
}

int ImeSession::create_word(std::string pinyin, std::string word)
{
    return provider_registry_.create_word(current_scheme_type(), std::move(pinyin), std::move(word));
}

int ImeSession::update_weight_by_pinyin_and_word(SchemeType scheme, std::string pinyin, std::string word)
{
    return provider_registry_.update_weight_by_pinyin_and_word(scheme, std::move(pinyin), std::move(word));
}

int ImeSession::delete_by_pinyin_and_word(SchemeType scheme, std::string pinyin, std::string word)
{
    return provider_registry_.delete_by_pinyin_and_word(scheme, std::move(pinyin), std::move(word));
}

int ImeSession::cache_dynamic_candidate(const std::string &pinyin, const std::string &word, CandidateSource source)
{
    return provider_registry_.cache_dynamic_candidate(current_scheme_type(), pinyin, word, source);
}

std::vector<WordItem> ImeSession::query_raw_candidates(const std::string &raw_input,
                                                       const std::string &raw_input_with_cases)
{
    // A throwaway scheme instance: set_raw_input on the live scheme would clobber its key
    // strokes, and a prefix query must leave the composition exactly as it found it.
    const std::unique_ptr<IInputScheme> query_scheme = create_scheme(scheme_->type());
    // 临时方案要按同样的触发规则解析原串（大写段），否则前缀查询与正式查询切得不一样。
    configure_shuangpin_scheme(query_scheme.get());
    configure_quanpin_scheme(query_scheme.get());
    query_scheme->set_raw_input(raw_input, raw_input_with_cases);
    QueryRequest request = query_scheme->build_request();
    apply_request_options(request);
    ApplyShuangpinHelpcodeSegmentation(request, shuangpin_profile_);
    resolve_direct_helpcode(request);
    if (!request.valid)
    {
        return {};
    }
    return provider_registry_.resolve(request.scheme).query(request);
}

std::vector<WordItem> ImeSession::query_without_syllable_helpcodes()
{
    if (!state_.request.valid || state_.request.syllable_helpcodes.empty() ||
        !state_.request.enable_mid_sentence_helpcode)
    {
        return state_.candidates;
    }
    // 反引号段在请求里已换成分隔符，切分与不敲辅助码时一致；关掉开关，词典层就不再按约束筛。
    QueryRequest request = state_.request;
    request.enable_mid_sentence_helpcode = false;
    return provider_registry_.resolve(request.scheme).query(request);
}

void ImeSession::replace_japanese_raw_input(const std::string &raw_input, const std::string &raw_input_with_cases)
{
    // Retired scheme IDs are accepted only for persisted configuration migration.
}

void ImeSession::replace_active_raw_input(const std::string &raw_input, const std::string &raw_input_with_cases)
{
    replace_quanpin_raw_input(raw_input, raw_input_with_cases);
}

int ImeSession::cache_dynamic_candidate_for_current_request(const std::string &word, CandidateSource source)
{
    return provider_registry_.cache_dynamic_candidate_for_request(state_.request, word, source);
}

int ImeSession::apply_dynamic_candidate(const std::string &word, CandidateSource source)
{
    const int result = cache_dynamic_candidate_for_current_request(word, source);
    if (result == 0)
    {
        refresh_candidates();
    }
    return result;
}

SchemeType ImeSession::current_scheme_type() const
{
    return scheme_->type();
}

const std::string &ImeSession::get_preedit() const
{
    return state_.preedit;
}

const QueryRequest &ImeSession::get_request() const
{
    return state_.request;
}

const std::vector<WordItem> &ImeSession::get_candidates() const
{
    return state_.candidates;
}

std::optional<WordItem> ImeSession::find_candidate(SchemeType scheme, const std::string &key, const std::string &value)
{
    return provider_registry_.find_candidate(scheme, key, value);
}

bool ImeSession::can_expand_initial_candidates() const
{
    return provider_registry_.can_expand_initial_candidates(state_.request, state_.candidates);
}

bool ImeSession::expand_initial_candidates()
{
    return provider_registry_.expand_initial_candidates(state_.request, state_.candidates);
}

void ImeSession::apply_request_options(QueryRequest &request) const
{
    // 末尾辅助码直接触发时按输入形状认辅码；改成引导键触发后，辅码只来自方案层解析出的末尾段。
    request.enable_shuangpin_helpcode = enable_shuangpin_helpcode_ && shuangpin_helpcode_direct_;
    if (!enable_shuangpin_helpcode_ || shuangpin_helpcode_direct_)
    {
        request.end_helpcodes.clear();
    }
    request.enable_mid_sentence_helpcode = enable_mid_sentence_helpcode_;
    if (enable_direct_helpcode_ && request.scheme == SchemeType::Shuangpin)
    {
        // 直接辅助码接管辅码：末尾单码/双码那套判断会把辅码字母当成别的东西，关掉；约束由解析器
        // 改写请求时再打开。
        request.enable_shuangpin_helpcode = false;
        request.end_helpcodes.clear();
        request.enable_mid_sentence_helpcode = false;
        request.enable_direct_helpcode = true;
        request.direct_helpcode_slash_marker = direct_helpcode_slash_marker_;
        request.direct_helpcode_uppercase_marker = direct_helpcode_uppercase_marker_;
    }
    request.enable_quanpin_helpcode = enable_quanpin_helpcode_;
    request.enable_quanpin_autocorrect_transposition =
        (quanpin_autocorrect_types_ & quanpin::kAutocorrectTransposition) != 0;
    request.enable_quanpin_autocorrect_neighbor = (quanpin_autocorrect_types_ & quanpin::kAutocorrectNeighbor) != 0;
    request.fuzzy_pinyin = fuzzy_pinyin_;
    request.sentence_association = sentence_association_;
    request.rescoring_context = rescoring_context_;
}

void ImeSession::refresh_candidates()
{
    state_.preedit = scheme_->get_preedit();
    state_.request = scheme_->build_request();
    apply_request_options(state_.request);
    if (!state_.request.valid)
    {
        state_.candidates.clear();
        return;
    }
    state_.candidates = provider_registry_.resolve(SchemeType::Quanpin).query(state_.request);
}

std::unique_ptr<IInputScheme> ImeSession::create_scheme(SchemeType scheme_type) const
{
    (void)scheme_type;
    return std::make_unique<QuanpinScheme>();
}
