#include "config/ime_config.h"
#include "engine/contracts/webview/validator.h"
#include "engine/core/data_path.h"
#include "global/globals.h"
#include "resource/resource.h"
#include "settings/default_input_method.h"
#include "settings/dictionary_manager.h"
#include "settings/game_compat_name.h"
#include "settings/native/native_settings_window.h"
#include "settings/settings_launcher.h"

#include "msimeui/DeviceResources.h"
#include "settings/serial_task_queue.h"
#include "skin/candidate_skin_catalog.h"
#include "utils/common_utils.h"
#include "utils/config_file_monitor.h"
#include "utils/single_instance.h"
#include "window/candidate_skin_layers.h"
#include <chrono>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>

#include <boost/json.hpp>
#include <dwmapi.h>
#include <nlohmann/json.hpp>
#include <shellapi.h>
#include <windows.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")

namespace json = boost::json;

namespace
{
constexpr wchar_t kWindowClass[] = L"MetasequoiaImeSettingsWindow";
constexpr wchar_t kWindowTitle[] = L"Metasequoia IME Settings";
constexpr wchar_t kSingleInstanceMutex[] = L"Local\\MetasequoiaImeSettings.SingleInstance";
constexpr UINT kActivateExistingWindow = WM_APP + 1;
constexpr UINT kOpenAboutSection = WM_APP + 2;
constexpr UINT kScanSkinCatalog = WM_APP + 3;
constexpr UINT kWorkerCompleted = WM_APP + 4;
// Sent by settings_launcher.cpp (the Server exiting) and by the installer: close for real.
constexpr UINT kQuitSettings = WM_APP + 5;
// Timer 1 is msimeui's caret blink in the Direct2D window, so ours start elsewhere.
constexpr UINT_PTR kConfigReloadTimer = 0x5301;

// The Direct2D settings window (msimeui). Null until wWinMain builds it.
std::unique_ptr<native_settings::SettingsWindow> g_native;

bool g_window_minimized = false;
bool g_open_about_on_ready = false;
HWND g_settings_hwnd = nullptr;
std::optional<CandidateSkinCatalog::ScanResult> g_candidate_skin_catalog;
uint64_t g_candidate_skin_catalog_revision = 0;
std::unique_ptr<SerialTaskQueue> g_worker;
bool g_closing = false;
bool g_reload_pending = false;
bool g_reload_again = false;
bool g_theme_refresh_pending = false;
bool g_settings_light = false;
std::wstring g_last_config_message;
bool g_worker_com_initialized = false; // worker-only
void CloseSettings(HWND hwnd);

// The settings window is ready to receive host messages.
bool FrontendReady()
{
    return static_cast<bool>(g_native);
}

// Host -> window message: the settings window consumes the webview-contract JSON.
bool PostToPage(const std::wstring &message)
{
    if (!g_native)
        return false;
    g_native->OnHostMessage(message);
    return true;
}

// 冷启动打点：设置 METASEQUOIA_IME_SETTINGS_TRACE=1 后，各阶段距进程启动的毫秒数追加到
// %TEMP%\metasequoia-settings-startup.log。UI 线程和 worker 都会调用。
void TraceStartup(const char *stage)
{
    static const bool enabled = [] {
        wchar_t value[8]{};
        return GetEnvironmentVariableW(L"METASEQUOIA_IME_SETTINGS_TRACE", value, 8) > 0 && value[0] == L'1';
    }();
    if (!enabled)
        return;
    static const LONGLONG start = [] {
        FILETIME creation{}, exit{}, kernel{}, user{};
        GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user);
        return static_cast<LONGLONG>((static_cast<ULONGLONG>(creation.dwHighDateTime) << 32) | creation.dwLowDateTime);
    }();
    FILETIME now_ft{};
    GetSystemTimePreciseAsFileTime(&now_ft);
    const LONGLONG now =
        static_cast<LONGLONG>((static_cast<ULONGLONG>(now_ft.dwHighDateTime) << 32) | now_ft.dwLowDateTime);
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    const std::filesystem::path path = std::filesystem::path(temp) / L"metasequoia-settings-startup.log";
    FILE *file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"a") == 0 && file)
    {
        fprintf(file, "%lu %8.1f ms  %s\n", GetCurrentProcessId(), static_cast<double>(now - start) / 10000.0, stage);
        fclose(file);
    }
}

void ShowAboutSection()
{
    if (g_native)
    {
        g_native->ShowPage("about-settings");
    }
}

void ApplySettingsChromeTheme(HWND hwnd = nullptr)
{
    const HWND target = hwnd ? hwnd : g_settings_hwnd;
    const bool light = g_settings_light;
    if (target)
    {
        BOOL dark = light ? FALSE : TRUE;
        DwmSetWindowAttribute(target, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    }
}

void ResetTitlebarHoverAfterVisibilityChange()
{
    if (g_native)
    {
        g_native->ResetTransientState();
    }
}

static nlohmann::json CustomHelpcodeSchemasJson()
{
    nlohmann::json schemas = nlohmann::json::array();
    for (const auto &schema : GetCustomHelpcodeSchemas())
        schemas.push_back({{"id", schema.schema}, {"name", schema.name}, {"name_en", schema.name_en}});
    return schemas;
}

// The provider registry as sent to the settings page: one entry per user-defined service. Built-in
// ids stay config.toml-authoritative, so their endpoint/model come from the parsed config rather
// than a possibly-stale store copy. Every token comes from config.toml; the store holds none.

// Index of the input-state shortcut written by a config path, or Definitions.size().
std::size_t InputStateShortcutIndex(const std::string &path)
{
    using namespace FanyImeInputStateShortcuts;
    for (std::size_t i = 0; i < Definitions.size(); ++i)
        if (path == "keybindings." + std::string(Definitions[i].key))
            return i;
    return Definitions.size();
}

bool IsInputStateShortcutPath(const std::string &path)
{
    return InputStateShortcutIndex(path) < FanyImeInputStateShortcuts::Definitions.size();
}

nlohmann::json BuildInputStateShortcutMetadata()
{
    using namespace FanyImeInputStateShortcuts;
    const auto &configured = GetConfiguredInputStateShortcuts();
    const Values values = InputStateShortcutViews(configured);
    nlohmann::json actions = nlohmann::json::array(), reserved = nlohmann::json::array(),
                   warnings = nlohmann::json::array(), keys = nlohmann::json::array();
    for (std::size_t i = 0; i < Definitions.size(); ++i)
    {
        const auto &d = Definitions[i];
        actions.push_back(
            nlohmann::json{{"key", std::string(d.key)},
                           {"label", std::string(d.label)},
                           {"editor", std::string(d.editor)},
                           {"defaultBinding", std::string(d.defaultBinding)},
                           // A non-string value has no binding to show; problem explains it.
                           {"binding", configured[i] == FanyImeKeyChord::InvalidValue ? std::string() : configured[i]},
                           {"problem", std::string(Validate(i, values[i], values))}});
    }
    for (const auto &rule : Reserved)
        reserved.push_back(nlohmann::json{{"binding", std::string(rule.binding)}, {"label", std::string(rule.label)}});
    for (const auto &rule : Warnings)
        warnings.push_back(nlohmann::json{{"binding", std::string(rule.binding)}, {"label", std::string(rule.label)}});
    for (const auto &key : FanyImeKeyChord::NamedKeys)
        keys.push_back(
            nlohmann::json{{"code", std::string(key.name)}, {"vk", key.key}, {"label", std::string(key.label)}});
    return {{"actions", std::move(actions)},
            {"reserved", std::move(reserved)},
            {"warnings", std::move(warnings)},
            {"keys", std::move(keys)}};
}

std::wstring BuildConfigMessage(bool refresh_skin_catalog)
{

    const AzureTranslatorConfig &azure_translator = GetConfiguredAzureTranslator();
    const SelfHostedTranslationConfig &selfhost_translation = GetConfiguredSelfHostedTranslation();
    const auto translation = GetConfiguredTranslation();
    const NetworkProxyConfig network_proxy = GetConfiguredNetworkProxy();
    const FrequencyAdjustmentConfig &frequency = GetConfiguredFrequencyAdjustment();
    const FloatingToolbarItemsConfig &toolbar = GetConfiguredFloatingToolbarItems();
    const std::filesystem::path skins_root = std::filesystem::path(CommonUtils::get_ime_data_path_w()) / L"skins";
    if (refresh_skin_catalog)
    {
        g_candidate_skin_catalog = CandidateSkinCatalog::Scan(skins_root);
        ++g_candidate_skin_catalog_revision;
    }
    const std::string skin_layout = GetConfiguredCandidateWindowLayout();
    const std::string skin_theme = ResolveConfiguredTheme(GetConfiguredThemeCand());
    nlohmann::json external_skins = nlohmann::json::array();
    if (g_candidate_skin_catalog)
    {
        for (const auto &skin : g_candidate_skin_catalog->packages)
        {
            external_skins.push_back(
                // 设置页只用这些列出皮肤卡片；预览按皮肤清单自己画（CandidateSkinScene），不经这里。
                {{"id", skin.id},
                 {"name", skin.name},
                 {"version", skin.version},
                 {"author", skin.author},
                 {"description", skin.description},
                 {"base", skin.base},
                 {"layouts", skin.layouts},
                 {"themes", skin.themes},
                 {"decorationTopDip", skin.decorationTopDip},
                 {"compatible", CandidateSkinCatalog::Supports(skin, skin_layout, skin_theme)}});
        }
    }
    nlohmann::json skin_issues = nlohmann::json::array();
    if (g_candidate_skin_catalog)
    {
        for (const auto &issue : g_candidate_skin_catalog->issues)
            skin_issues.push_back({{"folder", issue.folder}, {"reason", issue.reason}});
    }
    // 规则位取不门控视图：总开关关闭时复选框仍要展示用户已存的勾选；
    // 总开关本身单独下发。
    const metasequoia::FuzzyPinyinOptions fuzzy_rules = GetConfiguredFuzzyPinyinRuleStates();
    nlohmann::json payload = {
        {"type", "configSnapshot"},
        {"data",
         {{"input",
           {{"mode", GetConfiguredInputMode()},
            {"schema", GetConfiguredInputSchemeName()},
            {"japanese_schema", GetConfiguredJapaneseSchema()},
            {"character_set", GetConfiguredCharacterSet()},
            {"default_ime_mode", GetConfiguredDefaultImeMode()},
            {"ime_mode_scope", GetConfiguredImeModeScope()},

            {"escape_keeps_selected_word", GetConfiguredEscapeKeepsSelectedWord()},
            {"enter_learns_english_word", GetConfiguredEnterLearnsEnglishWord()},

            {"word_to_character", GetConfiguredWordToCharacterEnabled()},
            {"word_to_character_keys", GetConfiguredWordToCharacterKeys()},
            {"smart_punctuation", GetConfiguredSmartPunctuationEnabled()},
            {"smart_punctuation_space_convert", GetConfiguredSmartPunctuationSpaceConvertEnabled()},
            {"smart_punctuation_direct_digit", GetConfiguredSmartPunctuationDirectDigitEnabled()},
            {"smart_punctuation_direct_letter", GetConfiguredSmartPunctuationDirectLetterEnabled()},
            {"smart_punctuation_repeat_to_chinese", GetConfiguredSmartPunctuationRepeatToChineseEnabled()},
            {"paired_punctuation", GetConfiguredPairedPunctuationEnabled()},
            {"enumeration_comma_backslash", GetConfiguredEnumerationCommaBackslashEnabled()},
            {"enumeration_comma_slash", GetConfiguredEnumerationCommaSlashEnabled()},
            {"punctuation_lock", GetConfiguredPunctuationLock()},
            {"fuzzy_pinyin", GetConfiguredFuzzyPinyinEnabled()},
            {"fuzzy_z_zh", fuzzy_rules.enabled(metasequoia::FuzzyPinyinRule::Z_ZH)},
            {"fuzzy_c_ch", fuzzy_rules.enabled(metasequoia::FuzzyPinyinRule::C_CH)},
            {"fuzzy_s_sh", fuzzy_rules.enabled(metasequoia::FuzzyPinyinRule::S_SH)},
            {"fuzzy_n_l", fuzzy_rules.enabled(metasequoia::FuzzyPinyinRule::N_L)},
            {"fuzzy_f_h", fuzzy_rules.enabled(metasequoia::FuzzyPinyinRule::F_H)},
            {"fuzzy_r_l", fuzzy_rules.enabled(metasequoia::FuzzyPinyinRule::R_L)},
            {"fuzzy_an_ang", fuzzy_rules.enabled(metasequoia::FuzzyPinyinRule::AN_ANG)},
            {"fuzzy_en_eng", fuzzy_rules.enabled(metasequoia::FuzzyPinyinRule::EN_ENG)},
            {"fuzzy_in_ing", fuzzy_rules.enabled(metasequoia::FuzzyPinyinRule::IN_ING)},
            {"fuzzy_ian_iang", fuzzy_rules.enabled(metasequoia::FuzzyPinyinRule::IAN_IANG)},
            {"fuzzy_uan_uang", fuzzy_rules.enabled(metasequoia::FuzzyPinyinRule::UAN_UANG)}}},
          {"general",
           {{"diagnostic_log", GetConfiguredDiagnosticLogEnabled()},
            {"candidate_window_diagnostic_log", GetConfiguredDiagnosticLogEnabled()},
            {"tsf_diagnostic_log", GetConfiguredTsfDiagnosticLogEnabled()},
            {"floating_toolbar", GetConfiguredFloatingToolbarEnabled()},
            {"caret_state_indicator", GetConfiguredCaretStateIndicatorEnabled()},
            {"caret_state_indicator_on_focus", GetConfiguredCaretStateIndicatorOnFocus()},
            {"caret_state_indicator_position", GetConfiguredCaretStateIndicatorPosition()},
            {"floating_toolbar_fullwidth", toolbar.fullwidth},
            {"floating_toolbar_punctuation", toolbar.punctuation},
            {"floating_toolbar_character_set", toolbar.character_set},

            {"floating_toolbar_settings", toolbar.settings},
            {"floating_toolbar_scale", GetConfiguredFloatingToolbarScale()},
            {"floating_toolbar_font_size", GetConfiguredFloatingToolbarFontSize()},
            {"floating_toolbar_auto_hide", GetConfiguredFloatingToolbarAutoHide()},
            {"floating_toolbar_auto_hide_delay", GetConfiguredFloatingToolbarAutoHideDelay()},
            {"floating_toolbar_shadow", GetConfiguredFloatingToolbarShadow()},
            {"cn_en_mixed_input", GetConfiguredEnglishCandidatesEnabled()},
            {"candidate_translations", GetConfiguredCandidateTranslationsEnabled()},
            {"candidate_translation_show_pos", GetConfiguredCandidateTranslationShowPos()},
            {"candidate_translation_single_sense", GetConfiguredCandidateTranslationSingleSense()},
            {"cn_en_mixed_input_min_chars", GetConfiguredEnglishMixedInputMinChars()},
            {"cn_en_mixed_input_first_page_count", GetConfiguredEnglishMixedInputFirstPageCount()},

            {"symbol_mixed_input", GetConfiguredSymbolMixedInputEnabled()},
            {"cloud_candidates", GetConfiguredCloudCandidatesEnabled()},
            {"paging_minus_equal", GetConfiguredPagingMinusEqualEnabled()},
            {"paging_comma_period", GetConfiguredPagingCommaPeriodEnabled()},
            {"paging_brackets", GetConfiguredPagingBracketsEnabled()},
            {"paging_tab", GetConfiguredPagingTabEnabled()},
            {"paging_page_up_down", GetConfiguredPagingPageUpDownEnabled()},
            {"paging_mouse_wheel", GetConfiguredPagingMouseWheelEnabled()},
            {"candidate_arrow_navigation", GetConfiguredCandidateArrowNavigationEnabled()},
            {"candidate_horizontal_arrow_navigation", GetConfiguredCandidateHorizontalArrowNavigationEnabled()}}},
          {"association",
           {{"sentence_wordlattice", GetConfiguredAssocSentenceWordLattice()},
            {"sentence_google", GetConfiguredAssocSentenceGoogle()},

            {"sentence_show_next_on_duplicate", GetConfiguredAssocSentenceShowNextOnDuplicate()},
            {"sentence_source_badge", GetConfiguredAssocSentenceSourceBadge()}

           }},
          {"keybindings",
           {{"switch_language_shift", GetConfiguredSwitchLanguageShiftEnabled()},
            {"switch_language_ctrl", GetConfiguredSwitchLanguageCtrlEnabled()},
            {"switch_language_ctrl_alt_space", GetConfiguredSwitchLanguageCtrlAltSpaceEnabled()},
            {"toggle_character_set_ctrl_shift_f", GetConfiguredCharacterSetShortcutEnabled()},
            {"input_state_shortcuts", BuildInputStateShortcutMetadata()},
            {"trilingual_cycle", GetConfiguredTrilingualCycleEnabled()}}},
          {"frequency_adjustment",
           {{"mode", frequency.mode},
            {"trigger_count", frequency.trigger_count},
            {"linear_step", frequency.linear_step}}},
          {"utility",
           {{"radical_mode", GetConfiguredRadicalModeEnabled()},
            {"quick_phrase", GetConfiguredQuickPhraseEnabled()},
            {"quick_phrase_candidates", GetConfiguredQuickPhraseCandidatesEnabled()},
            {"quick_phrase_frequency", GetConfiguredQuickPhraseFrequencyEnabled()},
            {"mixed_candidates", GetConfiguredMixedCandidatesEnabled()},
            {"date_time_candidates", GetConfiguredDateTimeCandidatesEnabled()},
            {"date_time_menu", GetConfiguredDateTimeMenuEnabled()},
            {"date_time_mode", GetConfiguredDateTimeModeEnabled()},

            {"symbol_mode", GetConfiguredSymbolModeEnabled()},
            {"jianpin_mode", GetConfiguredJianpinModeEnabled()},
            {"y_mode", GetConfiguredYModeEnabled()},
            {"r_mode", GetConfiguredRModeEnabled()},
            {"v_mode", GetConfiguredVModeEnabled()}}},
          {"language_bar",
           {{"enabled", GetConfiguredLanguageBarEnabled()},
            {"show_ime_mode", GetConfiguredLanguageBarShowImeMode()},
            {"show_double_single_byte", GetConfiguredLanguageBarShowDoubleSingleByte()},
            {"show_punctuation", GetConfiguredLanguageBarShowPunctuation()}}},
          {"appearance",
           {{"settings_window_linger", GetConfiguredSettingsWindowLinger()},
            {"settings_launch_animation", GetConfiguredSettingsLaunchAnimation()},
            {"candidate_window_layout", GetConfiguredCandidateWindowLayout()},
            {"candidate_window_follow_cursor", GetConfiguredCandidateWindowFollowCursor()},
            {"candidate_window_fit_content", GetConfiguredCandidateWindowFitContent()},
            {"candidate_window_single_line", GetConfiguredCandidateWindowSingleLine()},
            {"candidate_skin", GetConfiguredCandidateSkin()},
            {"candidate_window_preedit_style", GetConfiguredCandidateWindowPreeditStyle()},

            {"candidate_fixed_badge", GetConfiguredCandidateFixedBadge()},
            {"candidate_fixed_badge_style", GetConfiguredCandidateFixedBadgeStyle()},

            {"tsf_preedit_style", GetConfiguredTsfPreeditStyle()},

            {"theme_mode", GetConfiguredThemeMode()},
            {"theme_settings", GetConfiguredThemeSettings()},
            {"theme_cand", GetConfiguredThemeCand()},
            {"theme_ftb", GetConfiguredThemeFtb()},
            {"theme_menu", GetConfiguredThemeMenu()},

            {"page_size", GetConfiguredCandidatePageSize()},
            {"font", GetConfiguredCandidateFont()},
            {"font_css_family", ResolveSystemFontFamilyForCss(GetConfiguredCandidateFont())},
            {"fallback_fonts", GetConfiguredCandidateFallbackFonts()},
            {"fallback_font_css_families", GetConfiguredCandidateFallbackFontFamilies()},
            {"english_font", GetConfiguredCandidateEnglishFont()},
            {"english_font_css_family", ResolveSystemFontFamilyForCss(GetConfiguredCandidateEnglishFont())},
            {"default_font", GetConfiguredCandidateDefaultFont()},
            {"default_font_css_family", ResolveSystemFontFamilyForCss(GetConfiguredCandidateDefaultFont())},
            {"font_size", GetConfiguredCandidateFontSize()},
            {"candidate_window_preedit_font_size", GetConfiguredCandidateWindowPreeditFontSize()},
            {"cand_text_color", GetConfiguredCandidateTextColor()},
            {"system_fonts", GetSystemFontFamilies()},
            {"external_candidate_skins", std::move(external_skins)},
            {"candidate_skin_scan_issues", std::move(skin_issues)},
            {"candidate_skin_catalog_scanned", g_candidate_skin_catalog.has_value()},
            {"candidate_skin_catalog_revision", g_candidate_skin_catalog_revision},
            {"candidate_skin_directory", skins_root.u8string()}}},

          {"azure_translator", {{"key", azure_translator.key}, {"region", azure_translator.region}}},
          {"selfhost_translation",
           {{"endpoint", selfhost_translation.endpoint},
            {"api_key", selfhost_translation.api_key},
            {"model", selfhost_translation.model}}},

          {"translation", {{"provider", translation->provider}, {"online_enabled", translation->online_enabled}}},
          {"network", {{"proxy_mode", network_proxy.mode}, {"proxy_server", network_proxy.server}}},
          {"helpcode",
           {

               {"quanpin_helpcode", GetConfiguredQuanpinHelpcodeEnabled()},
               {"quanpin_helpcode_schema", GetConfiguredQuanpinHelpcodeSchema()},
               {"show_sp_helpcode_in_candidate_window", GetConfiguredShowShuangpinHelpcodeInCandidateWindow()},
               {"show_qp_helpcode_in_candidate_window", GetConfiguredShowQuanpinHelpcodeInCandidateWindow()}}},
          {"quanpin",
           {{"autocorrect_transposition", GetConfiguredQuanpinAutocorrectTransposition()},
            {"autocorrect_neighbor", GetConfiguredQuanpinAutocorrectNeighbor()},
            {"autocorrect_marker", GetConfiguredQuanpinAutocorrectMarker()}}}}}};
    payload["data"]["helpcode"]["custom_schemas"] = CustomHelpcodeSchemasJson();
    payload["data"]["helpcode"]["custom_directory"] = GetCustomHelpcodeDirectory();
    payload["protocolVersion"] = metasequoia::webview::Version;
    const std::string serialized = payload.dump();
    if (!metasequoia::webview::Validate(json::parse(serialized), "server"))
        throw std::runtime_error("Invalid config snapshot");
    return string_to_wstring(serialized);
}

SerialTaskQueue::Completion ConfigCompletion(bool refresh_skin_catalog = false, bool force_snapshot = false)
{
    TraceStartup(refresh_skin_catalog ? "worker: BuildConfigMessage(skins) begin" : "worker: BuildConfigMessage begin");
    auto message = BuildConfigMessage(refresh_skin_catalog);
    TraceStartup("worker: BuildConfigMessage end");
    const bool light = ResolveConfiguredTheme(GetConfiguredThemeSettings()) == "light";
    return [message = std::move(message), light, force_snapshot] {
        g_settings_light = light;
        ApplySettingsChromeTheme();
        if (g_native)
            g_native->SetLightTheme(light);
        if (FrontendReady() && (force_snapshot || message != g_last_config_message))
        {
            if (PostToPage(message))
            {
                g_last_config_message = message;
                TraceStartup("ui: config posted to page");
            }
        }
        else if (!FrontendReady())
        {
            TraceStartup("ui: config dropped (window not ready)");
        }
    };
}

void PostConfig(bool refresh_skin_catalog = false)
{
    if (!g_worker || g_closing)
        return;
    g_worker->Submit([refresh_skin_catalog] { return ConfigCompletion(refresh_skin_catalog); });
}

bool ApplyConfigUpdate(const json::object &data)
{
    const std::string path = json::value_to<std::string>(data.at("path"));
    if (path == "input.mode")
        return SetConfiguredInputMode(json::value_to<std::string>(data.at("value")));
    if (path == "input.schema")
        return SetConfiguredInputScheme(json::value_to<std::string>(data.at("value")));
    if (path == "input.japanese_schema")
        return SetConfiguredJapaneseSchema(json::value_to<std::string>(data.at("value")));
    if (path == "input.character_set")
        return SetConfiguredCharacterSet(json::value_to<std::string>(data.at("value")));
    if (path == "input.default_ime_mode")
        return SetConfiguredDefaultImeMode(json::value_to<std::string>(data.at("value")));
    if (path == "input.ime_mode_scope")
        return SetConfiguredImeModeScope(json::value_to<std::string>(data.at("value")));

    if (path == "input.escape_keeps_selected_word")
        return SetConfiguredEscapeKeepsSelectedWord(json::value_to<bool>(data.at("value")));
    if (path == "input.enter_learns_english_word")
        return SetConfiguredEnterLearnsEnglishWord(json::value_to<bool>(data.at("value")));

    if (path == "input.word_to_character")
        return SetConfiguredWordToCharacterEnabled(json::value_to<bool>(data.at("value")));
    if (path == "input.word_to_character_keys")
        return SetConfiguredWordToCharacterKeys(json::value_to<std::string>(data.at("value")));
    if (path == "input.smart_punctuation")
        return SetConfiguredSmartPunctuationEnabled(json::value_to<bool>(data.at("value")));
    if (path == "input.smart_punctuation_space_convert")
        return SetConfiguredSmartPunctuationSpaceConvertEnabled(json::value_to<bool>(data.at("value")));
    if (path == "input.smart_punctuation_direct_digit")
        return SetConfiguredSmartPunctuationDirectDigitEnabled(json::value_to<bool>(data.at("value")));
    if (path == "input.smart_punctuation_direct_letter")
        return SetConfiguredSmartPunctuationDirectLetterEnabled(json::value_to<bool>(data.at("value")));
    if (path == "input.smart_punctuation_repeat_to_chinese")
        return SetConfiguredSmartPunctuationRepeatToChineseEnabled(json::value_to<bool>(data.at("value")));
    if (path == "input.paired_punctuation")
        return SetConfiguredPairedPunctuationEnabled(json::value_to<bool>(data.at("value")));
    if (path == "input.enumeration_comma_backslash")
        return SetConfiguredEnumerationCommaBackslashEnabled(json::value_to<bool>(data.at("value")));
    if (path == "input.enumeration_comma_slash")
        return SetConfiguredEnumerationCommaSlashEnabled(json::value_to<bool>(data.at("value")));
    if (path == "input.punctuation_lock")
        return SetConfiguredPunctuationLock(json::value_to<std::string>(data.at("value")));
    constexpr std::string_view input_section_prefix = "input.";
    constexpr std::string_view fuzzy_prefix = "input.fuzzy_";
    // 精确分支必须在前：总开关键同样命中 fuzzy_ 前缀，不能靠 prefix setter 拒绝它。
    if (path == "input.fuzzy_pinyin")
        return SetConfiguredFuzzyPinyinEnabled(json::value_to<bool>(data.at("value")));
    if (path.rfind(fuzzy_prefix, 0) == 0)
        return SetConfiguredFuzzyPinyinRule(path.substr(input_section_prefix.size()),
                                            json::value_to<bool>(data.at("value")));
    if (path == "appearance.tsf_preedit_style")
        return SetConfiguredTsfPreeditStyle(json::value_to<std::string>(data.at("value")));

    if (path == "appearance.settings_window_linger")
        return SetConfiguredSettingsWindowLinger(json::value_to<std::string>(data.at("value")));
    if (path == "appearance.settings_launch_animation")
        return SetConfiguredSettingsLaunchAnimation(json::value_to<bool>(data.at("value")));
    if (path == "appearance.candidate_window_layout")
        return SetConfiguredCandidateWindowLayout(json::value_to<std::string>(data.at("value")));
    if (path == "appearance.candidate_window_follow_cursor")
        return SetConfiguredCandidateWindowFollowCursor(json::value_to<bool>(data.at("value")));
    if (path == "appearance.candidate_window_fit_content")
        return SetConfiguredCandidateWindowFitContent(json::value_to<bool>(data.at("value")));
    if (path == "appearance.candidate_window_single_line")
        return SetConfiguredCandidateWindowSingleLine(json::value_to<bool>(data.at("value")));
    if (path == "appearance.candidate_skin")
        return SetConfiguredCandidateSkin(json::value_to<std::string>(data.at("value")));
    if (path == "appearance.candidate_window_preedit_style")
        return SetConfiguredCandidateWindowPreeditStyle(json::value_to<std::string>(data.at("value")));

    if (path == "appearance.candidate_fixed_badge")
        return SetConfiguredCandidateFixedBadge(json::value_to<bool>(data.at("value")));
    if (path == "appearance.candidate_fixed_badge_style")
        return SetConfiguredCandidateFixedBadgeStyle(json::value_to<std::string>(data.at("value")));

    if (path == "appearance.page_size")
        return SetConfiguredCandidatePageSize(static_cast<int>(data.at("value").as_int64()));
    if (path == "appearance.font")
        return SetConfiguredCandidateFont(json::value_to<std::string>(data.at("value")));
    if (path == "appearance.fallback_fonts")
        return SetConfiguredCandidateFallbackFonts(
            json::value_to<std::vector<std::string>>(json::parse(json::value_to<std::string>(data.at("value")))));
    if (path == "appearance.english_font")
        return SetConfiguredCandidateEnglishFont(json::value_to<std::string>(data.at("value")));
    if (path == "appearance.font_size")
        return SetConfiguredCandidateFontSize(static_cast<int>(data.at("value").as_int64()));
    if (path == "appearance.candidate_window_preedit_font_size")
        return SetConfiguredCandidateWindowPreeditFontSize(static_cast<int>(data.at("value").as_int64()));
    if (path == "appearance.cand_text_color")
        return SetConfiguredCandidateTextColor(json::value_to<std::string>(data.at("value")));
    if (path == "appearance.theme_mode")
        return SetConfiguredThemeMode(json::value_to<std::string>(data.at("value")));
    if (path == "appearance.theme_settings")
        return SetConfiguredThemeSettings(json::value_to<std::string>(data.at("value")));
    if (path == "appearance.theme_cand")
        return SetConfiguredThemeCand(json::value_to<std::string>(data.at("value")));
    if (path == "appearance.theme_ftb")
        return SetConfiguredThemeFtb(json::value_to<std::string>(data.at("value")));
    if (path == "appearance.theme_menu")
        return SetConfiguredThemeMenu(json::value_to<std::string>(data.at("value")));

    if (path == "general.floating_toolbar")
        return SetConfiguredFloatingToolbarEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.caret_state_indicator")
        return SetConfiguredCaretStateIndicatorEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.caret_state_indicator_on_focus")
        return SetConfiguredCaretStateIndicatorOnFocus(json::value_to<bool>(data.at("value")));
    if (path == "general.caret_state_indicator_position")
        return SetConfiguredCaretStateIndicatorPosition(json::value_to<std::string>(data.at("value")));
    if (path == "general.diagnostic_log" || path == "general.candidate_window_diagnostic_log")
        return SetConfiguredDiagnosticLogEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.tsf_diagnostic_log")
        return SetConfiguredTsfDiagnosticLogEnabled(json::value_to<bool>(data.at("value")));

    if (path == "general.floating_toolbar_scale")
    {
        const json::value &value = data.at("value");
        const double scale = value.is_double() ? value.as_double() : static_cast<double>(value.as_int64());
        return SetConfiguredFloatingToolbarScale(scale);
    }
    if (path == "general.floating_toolbar_font_size")
        return SetConfiguredFloatingToolbarFontSize(static_cast<int>(data.at("value").as_int64()));
    // Must precede the item prefix below, which would reject these as unknown items.
    if (path == "general.floating_toolbar_auto_hide")
        return SetConfiguredFloatingToolbarAutoHide(json::value_to<bool>(data.at("value")));
    if (path == "general.floating_toolbar_auto_hide_delay")
        return SetConfiguredFloatingToolbarAutoHideDelay(static_cast<int>(data.at("value").as_int64()));
    if (path == "general.floating_toolbar_shadow")
        return SetConfiguredFloatingToolbarShadow(json::value_to<bool>(data.at("value")));
    constexpr std::string_view toolbar_prefix = "general.floating_toolbar_";
    if (path.rfind(toolbar_prefix, 0) == 0)
        return SetConfiguredFloatingToolbarItemEnabled(path.substr(toolbar_prefix.size()),
                                                       json::value_to<bool>(data.at("value")));
    if (path == "general.cn_en_mixed_input")
        return SetConfiguredEnglishCandidatesEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.candidate_translations")
        return SetConfiguredCandidateTranslationsEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.candidate_translation_show_pos")
        return SetConfiguredCandidateTranslationShowPos(json::value_to<bool>(data.at("value")));
    if (path == "general.candidate_translation_single_sense")
        return SetConfiguredCandidateTranslationSingleSense(json::value_to<bool>(data.at("value")));
    if (path == "general.cn_en_mixed_input_min_chars")
        return SetConfiguredEnglishMixedInputMinChars(static_cast<int>(data.at("value").as_int64()));
    if (path == "general.cn_en_mixed_input_first_page_count")
        return SetConfiguredEnglishMixedInputFirstPageCount(static_cast<int>(data.at("value").as_int64()));

    if (path == "general.symbol_mixed_input")
        return SetConfiguredSymbolMixedInputEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.cloud_candidates")
        return SetConfiguredCloudCandidatesEnabled(json::value_to<bool>(data.at("value")));
    if (path == "association.sentence_wordlattice")
        return SetConfiguredAssocSentenceWordLattice(json::value_to<bool>(data.at("value")));
    if (path == "association.sentence_google")
        return SetConfiguredAssocSentenceGoogle(json::value_to<bool>(data.at("value")));

    if (path == "association.sentence_show_next_on_duplicate")
        return SetConfiguredAssocSentenceShowNextOnDuplicate(json::value_to<bool>(data.at("value")));
    if (path == "association.sentence_source_badge")
        return SetConfiguredAssocSentenceSourceBadge(json::value_to<bool>(data.at("value")));

    if (path == "utility.radical_mode")
        return SetConfiguredRadicalModeEnabled(json::value_to<bool>(data.at("value")));
    if (path == "utility.quick_phrase")
        return SetConfiguredQuickPhraseEnabled(json::value_to<bool>(data.at("value")));
    if (path == "utility.quick_phrase_candidates")
        return SetConfiguredQuickPhraseCandidatesEnabled(json::value_to<bool>(data.at("value")));
    if (path == "utility.quick_phrase_frequency")
        return SetConfiguredQuickPhraseFrequencyEnabled(json::value_to<bool>(data.at("value")));
    if (path == "utility.mixed_candidates")
        return SetConfiguredMixedCandidatesEnabled(json::value_to<bool>(data.at("value")));
    if (path == "utility.date_time_candidates")
        return SetConfiguredDateTimeCandidatesEnabled(json::value_to<bool>(data.at("value")));
    if (path == "utility.date_time_menu")
        return SetConfiguredDateTimeMenuEnabled(json::value_to<bool>(data.at("value")));
    if (path == "utility.date_time_mode")
        return SetConfiguredDateTimeModeEnabled(json::value_to<bool>(data.at("value")));

    if (path == "utility.symbol_mode")
        return SetConfiguredSymbolModeEnabled(json::value_to<bool>(data.at("value")));
    if (path == "utility.jianpin_mode")
        return SetConfiguredJianpinModeEnabled(json::value_to<bool>(data.at("value")));
    if (path == "utility.y_mode")
        return SetConfiguredYModeEnabled(json::value_to<bool>(data.at("value")));
    if (path == "utility.r_mode")
        return SetConfiguredRModeEnabled(json::value_to<bool>(data.at("value")));
    if (path == "utility.v_mode")
        return SetConfiguredVModeEnabled(json::value_to<bool>(data.at("value")));
    if (path == "language_bar.enabled")
        return SetConfiguredLanguageBarEnabled(json::value_to<bool>(data.at("value")));
    if (path == "language_bar.show_ime_mode")
        return SetConfiguredLanguageBarShowImeMode(json::value_to<bool>(data.at("value")));
    if (path == "language_bar.show_double_single_byte")
        return SetConfiguredLanguageBarShowDoubleSingleByte(json::value_to<bool>(data.at("value")));
    if (path == "language_bar.show_punctuation")
        return SetConfiguredLanguageBarShowPunctuation(json::value_to<bool>(data.at("value")));
    if (path == "general.paging_minus_equal")
        return SetConfiguredPagingMinusEqualEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.paging_tab")
        return SetConfiguredPagingTabEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.paging_comma_period")
        return SetConfiguredPagingCommaPeriodEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.paging_brackets")
        return SetConfiguredPagingBracketsEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.paging_page_up_down")
        return SetConfiguredPagingPageUpDownEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.paging_mouse_wheel")
        return SetConfiguredPagingMouseWheelEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.candidate_arrow_navigation")
        return SetConfiguredCandidateArrowNavigationEnabled(json::value_to<bool>(data.at("value")));
    if (path == "general.candidate_horizontal_arrow_navigation")
        return SetConfiguredCandidateHorizontalArrowNavigationEnabled(json::value_to<bool>(data.at("value")));
    if (path == "keybindings.switch_language_shift")
        return SetConfiguredSwitchLanguageShiftEnabled(json::value_to<bool>(data.at("value")));
    if (path == "keybindings.switch_language_ctrl")
        return SetConfiguredSwitchLanguageCtrlEnabled(json::value_to<bool>(data.at("value")));
    if (path == "keybindings.switch_language_ctrl_alt_space")
        return SetConfiguredSwitchLanguageCtrlAltSpaceEnabled(json::value_to<bool>(data.at("value")));
    if (path == "keybindings.toggle_character_set_ctrl_shift_f")
        return SetConfiguredCharacterSetShortcutEnabled(json::value_to<bool>(data.at("value")));
    if (path == "keybindings.trilingual_cycle")
        return SetConfiguredTrilingualCycleEnabled(json::value_to<bool>(data.at("value")));
    if (const std::size_t index = InputStateShortcutIndex(path); index < FanyImeInputStateShortcuts::Definitions.size())
        return data.at("value").is_string() &&
               SetConfiguredInputStateShortcut(index, json::value_to<std::string>(data.at("value")));
    if (path.rfind("frequency_adjustment.", 0) == 0)
    {
        const std::string key = path.substr(21);
        const json::value &value = data.at("value");
        if (value.is_string())
            return SetConfiguredFrequencyAdjustmentString(key, json::value_to<std::string>(value));
        if (value.is_int64())
            return SetConfiguredFrequencyAdjustmentInt(key, static_cast<int>(value.as_int64()));
        return false;
    }

    if (path.rfind("azure_translator.", 0) == 0)
    {
        const json::value &value = data.at("value");
        return value.is_string() &&
               SetConfiguredAzureTranslatorString(path.substr(std::string("azure_translator.").size()),
                                                  json::value_to<std::string>(value));
    }
    if (path.rfind("selfhost_translation.", 0) == 0)
    {
        const json::value &value = data.at("value");
        return value.is_string() &&
               SetConfiguredSelfHostedTranslationString(path.substr(std::string("selfhost_translation.").size()),
                                                        json::value_to<std::string>(value));
    }

    if (path == "translation.provider")
    {
        const json::value &value = data.at("value");
        return value.is_string() && SetConfiguredTranslationString("provider", json::value_to<std::string>(value));
    }
    if (path == "translation.online_enabled")
    {
        const json::value &value = data.at("value");
        return value.is_bool() && SetConfiguredTranslationBool("online_enabled", value.as_bool());
    }
    if (path.rfind("network.", 0) == 0)
    {
        const json::value &value = data.at("value");
        return value.is_string() && SetConfiguredNetworkString(path.substr(std::string("network.").size()),
                                                               json::value_to<std::string>(value));
    }
    if (path == "helpcode.show_sp_helpcode_in_candidate_window")
        return SetConfiguredShowShuangpinHelpcodeInCandidateWindow(json::value_to<bool>(data.at("value")));

    if (path == "helpcode.quanpin_helpcode")
        return SetConfiguredQuanpinHelpcodeEnabled(json::value_to<bool>(data.at("value")));
    if (path == "helpcode.quanpin_helpcode_schema")
        return SetConfiguredQuanpinHelpcodeSchema(json::value_to<std::string>(data.at("value")));
    if (path == "helpcode.show_qp_helpcode_in_candidate_window")
        return SetConfiguredShowQuanpinHelpcodeInCandidateWindow(json::value_to<bool>(data.at("value")));
    if (path == "quanpin.autocorrect_transposition")
        return SetConfiguredQuanpinAutocorrectTransposition(json::value_to<bool>(data.at("value")));
    if (path == "quanpin.autocorrect_neighbor")
        return SetConfiguredQuanpinAutocorrectNeighbor(json::value_to<bool>(data.at("value")));
    if (path == "quanpin.autocorrect_marker")
        return SetConfiguredQuanpinAutocorrectMarker(json::value_to<bool>(data.at("value")));
    return false;
}

bool CopyTextToClipboard(HWND hwnd, const std::wstring &text)
{

    EmptyClipboard();

    const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory)
    {
        CloseClipboard();
        return false;
    }

    void *destination = GlobalLock(memory);
    if (!destination)
    {
        GlobalFree(memory);
        CloseClipboard();
        return false;
    }

    memcpy(destination, text.c_str(), bytes);
    GlobalUnlock(memory);

    CloseClipboard();
    return true;
}

// The local calendar day "today" is bucketed into. GetLocalTime resolves the
// current timezone and DST, matching the Server-side aggregator's resolver.

// Handles one statistics request on the worker thread. Each request opens the
// store, uses it and closes it: the settings process can exit at any time, the
// store carries no cross-request state, and all requests are serialised by the
// single serial task queue, so no in-process lock is needed. WAL plus the
// store's busy timeout arbitrate with the Server process that writes the same
// file.

// The settings window posts its requests as webview-contract client messages, validated here
// against the same contract as every other surface.
void HandleClientMessage(HWND hwnd, const std::string &raw)
{
    if (g_closing || !g_worker)
        return;

    try
    {
        json::value value = json::parse(raw);
        if (!metasequoia::webview::Validate(value, "client", "settings"))
            return;
        const std::string type = json::value_to<std::string>(value.at("type"));
        if (type == "configRequest")
        {
            TraceStartup("ui: configRequest");
            // A snapshot sent before the new document installed its listener may be lost.
            g_last_config_message.clear();
            PostConfig(false);
            PostMessageW(hwnd, kScanSkinCatalog, 0, 0);
        }
        else if (type == "skinCatalogRequest")
        {
            g_worker->Submit([] {
                auto completion = ConfigCompletion(true);
                NotifyImeServerCandidateSkinRefresh();
                return completion;
            });
        }
        else if (type == "openSkinDirectory")
        {
            const std::filesystem::path skins = std::filesystem::path(CommonUtils::get_ime_data_path_w()) / L"skins";
            std::error_code ec;
            std::filesystem::create_directories(skins, ec);
            if (!ec)
                ShellExecuteW(hwnd, L"open", skins.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        else if (type == "openHelpcodeDirectory")
        {
            const std::filesystem::path directory = metasequoia::path_from_utf8(GetCustomHelpcodeDirectory().c_str());
            std::error_code ec;
            std::filesystem::create_directories(directory, ec);
            if (!ec)
                ShellExecuteW(hwnd, L"open", directory.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }

        else if (type == "configUpdate")
        {
            const auto data = value.at("data").as_object();
            g_worker->Submit([data] {
                const bool saved = ApplyConfigUpdate(data);
                const std::string path = json::value_to<std::string>(data.at("path"));
                // The shortcut editor waits for persisted state even for a failed/no-op write.
                const bool force_snapshot = IsInputStateShortcutPath(path);
                auto completion = ConfigCompletion(false, force_snapshot);
                return [saved, completion = std::move(completion)] {
                    completion();
                    if (!saved)
                        MessageBoxW(g_settings_hwnd, L"设置保存失败，请重试。", L"水杉输入法", MB_OK | MB_ICONWARNING);
                };
            });
        }

        else if (type == "restartServer")
        {
            if (!NotifyImeServerRestart())
            {
                MessageBoxW(g_settings_hwnd, L"未能重启输入法进程，请稍后重试。", L"水杉输入法",
                            MB_OK | MB_ICONWARNING);
            }
        }
        else if (type == "openExternalUrl")
        {
            const std::string url = json::value_to<std::string>(value.at("data"));
            if (url.rfind("https://", 0) == 0)
                ShellExecuteW(hwnd, L"open", string_to_wstring(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        else if (type == "copyText")
        {
            CopyTextToClipboard(hwnd, string_to_wstring(json::value_to<std::string>(value.at("data"))));
        }
        else if (type == "dictionaryRequest")
        {
            const auto data = value.at("data").as_object();
            g_worker->Submit([data]() -> SerialTaskQueue::Completion {
                json::value response;
                try
                {
                    response = SettingsDictionary::HandleRequest(data);
                }
                catch (...)
                {
                    response =
                        json::object{{"ok", false}, {"message", "词库操作失败，请重试"}, {"rows", json::array{}}};
                }
                auto &object = response.as_object();
                object["type"] = "dictionaryResponse";
                object["requestId"] = data.at("requestId");
                object["action"] = data.at("action");
                object["dictionary"] = data.at("dictionary");
                object["protocolVersion"] = metasequoia::webview::Version;
                if (!metasequoia::webview::Validate(response, "server"))
                    throw std::runtime_error("Invalid dictionary response");
                auto message = string_to_wstring(json::serialize(response));
                return [message = std::move(message)] { PostToPage(message); };
            });
        }
        else if (type == "defaultImeRequest")
        {
            const auto &data = value.at("data").as_object();
            const std::string request_id = json::value_to<std::string>(data.at("requestId"));
            const std::string action = json::value_to<std::string>(data.at("action"));
            if (action == "openSystemSettings")
                default_input_method::OpenSystemSettings(hwnd);
            // 设为默认会调用 input.dll 并复核注册表，放到工作线程，避免卡住设置窗口。
            g_worker->Submit([request_id, action]() -> SerialTaskQueue::Completion {
                bool ok = true;
                std::string message;
                if (action == "setDefault")
                {
                    ok = default_input_method::SetAsDefault(message);
                    if (ok)
                        message = "已设为默认输入法，水杉输入法在中文（简体）中排第一位。";
                }
                const default_input_method::Status status = default_input_method::QueryStatus();
                json::value response = {{"type", "defaultImeResponse"},
                                        {"requestId", request_id},
                                        {"action", action},
                                        {"ok", ok},
                                        {"message", message},
                                        {"enabled", status.enabled},
                                        {"isDefault", status.is_default},
                                        {"protocolVersion", metasequoia::webview::Version}};
                if (!metasequoia::webview::Validate(response, "server"))
                    throw std::runtime_error("Invalid default IME response");
                auto serialized = string_to_wstring(json::serialize(response));
                return [serialized = std::move(serialized)] { PostToPage(serialized); };
            });
        }
        else if (type == "gameCompatRequest")
        {
            const auto &data = value.at("data").as_object();
            const std::string request_id = json::value_to<std::string>(data.at("requestId"));
            const std::string action = json::value_to<std::string>(data.at("action"));
            const bool enabled = data.contains("enabled") && data.at("enabled").as_bool();
            const std::wstring name =
                data.contains("name") ? string_to_wstring(json::value_to<std::string>(data.at("name"))) : L"";
            // Apply waits for the UAC prompt and the elevated instance; keep it off the window thread.
            g_worker->Submit([request_id, action, enabled, name, hwnd]() -> SerialTaskQueue::Completion {
                bool ok = true;
                std::string message;
                if (action == "apply")
                {
                    ok = game_compat_name::Apply(hwnd, enabled, name, message);
                    if (ok)
                        message = enabled ? "已应用。请完全退出并重新启动游戏后生效。"
                                          : "已恢复原名称。请重新启动游戏后生效。";
                }
                const game_compat_name::Status status = game_compat_name::QueryStatus();
                json::value response = {
                    {"type", "gameCompatResponse"},
                    {"requestId", request_id},
                    {"action", action},
                    {"ok", ok},
                    {"message", message},
                    {"enabled", status.enabled},
                    {"name", wstring_to_string(status.name)},
                    {"registeredName", wstring_to_string(status.registeredName)},
                    {"defaultName", wstring_to_string(std::wstring(game_compat_name::kDefaultName))},
                    {"protocolVersion", metasequoia::webview::Version}};
                if (!metasequoia::webview::Validate(response, "server"))
                    throw std::runtime_error("Invalid game compat response");
                auto serialized = string_to_wstring(json::serialize(response));
                return [serialized = std::move(serialized)] { PostToPage(serialized); };
            });
        }
    }
    catch (const std::exception &)
    {
        // Ignore malformed messages from the page; the next snapshot restores its state.
    }
}

// 隐藏或关闭窗口时按着的键不会再有抬起送到这里，不放掉抓取的话下一次抬起会落到隐藏的窗口上。
void ReleaseMouseCapture(HWND hwnd)
{
    if (GetCapture() == hwnd)
        ReleaseCapture();
}

int TopNonClientInset(HWND hwnd)
{
    const UINT dpi = GetDpiForWindow(hwnd);
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
    const DWORD ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
    RECT caption{}, no_caption{};
    AdjustWindowRectExForDpi(&caption, style, FALSE, ex_style, dpi);
    AdjustWindowRectExForDpi(&no_caption, style & ~WS_CAPTION, FALSE, ex_style, dpi);
    return no_caption.top - caption.top + GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) +
           GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

void ActivateWindow(HWND hwnd)
{
    if (g_closing)
        return;
    if (IsIconic(hwnd))
        ShowWindow(hwnd, SW_RESTORE);
    else
        ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
}

void CloseSettings(HWND hwnd)
{
    if (g_closing)
        return;
    g_closing = true;
    KillTimer(hwnd, kConfigReloadTimer);
    ReleaseMouseCapture(hwnd);
    ShowWindow(hwnd, SW_HIDE);
    if (g_worker)
        g_worker->Stop();
    else
        DestroyWindow(hwnd);
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM w_param, LPARAM l_param)
{
    // The Direct2D window paints and takes input itself; activation, the worker
    // and config notifications are handled below.
    if (g_native)
    {
        LRESULT result = 0;
        if (g_native->HandleMessage(message, w_param, l_param, result))
            return result;
    }
    switch (message)
    {
    case kActivateExistingWindow:
        ActivateWindow(hwnd);
        return 0;
    case kOpenAboutSection:
        ActivateWindow(hwnd);
        ShowAboutSection();
        return 0;
    case kScanSkinCatalog:
        PostConfig(true);
        return 0;
    case WM_SETTINGCHANGE:
        if (l_param && lstrcmpiW(reinterpret_cast<LPCWSTR>(l_param), L"ImmersiveColorSet") == 0 && g_worker &&
            !g_closing && !g_theme_refresh_pending)
        {
            // 系统主题变化不会修改 config.toml，必须主动重算主题并在 UI 线程应用。
            // 快照里只有 theme_* 原始值，跟随系统时切换前后内容相同，必须强制推给页面才会重算预览。
            // 一次切换会连发几条广播，在途期间只排一次。
            g_theme_refresh_pending = true;
            g_worker->Submit([] {
                SerialTaskQueue::Completion completion;
                try
                {
                    completion = ConfigCompletion(false, true);
                }
                catch (...)
                { /* 不是用户操作，失败不弹框，下次广播或配置变化再同步。 */
                }
                return [completion = std::move(completion)] {
                    g_theme_refresh_pending = false;
                    if (completion)
                        completion();
                };
            });
        }
        break;
    case WM_NCCALCSIZE:
        if (w_param)
        {
            auto *params = reinterpret_cast<NCCALCSIZE_PARAMS *>(l_param);
            const LRESULT result = DefWindowProcW(hwnd, message, w_param, l_param);
            params->rgrc[0].top -= IsZoomed(hwnd) ? GetSystemMetrics(SM_CYCAPTION) : TopNonClientInset(hwnd);
            return result;
        }
        break;
    case WM_ERASEBKGND: {
        RECT client{};
        GetClientRect(hwnd, &client);
        const bool light = g_settings_light;
        HBRUSH brush = CreateSolidBrush(light ? RGB(243, 243, 243) : RGB(32, 32, 32));
        FillRect(reinterpret_cast<HDC>(w_param), &client, brush);
        DeleteObject(brush);
        return 1;
    }
    case WM_GETMINMAXINFO: {
        auto *info = reinterpret_cast<MINMAXINFO *>(l_param);
        const UINT dpi = GetDpiForWindow(hwnd);
        info->ptMinTrackSize = {MulDiv(600, dpi, 96), MulDiv(400, dpi, 96)};
        return 0;
    }
    case WM_SIZE: {
        const bool minimized = w_param == SIZE_MINIMIZED;
        if (minimized || g_window_minimized)
            ResetTitlebarHoverAfterVisibilityChange();
        g_window_minimized = minimized;
        break;
    }
    case WM_TIMER:
        if (w_param == kConfigReloadTimer && g_worker && !g_closing)
        {
            if (g_reload_pending)
            {
                g_reload_again = true;
                return 0;
            }
            g_reload_pending = true;
            g_worker->Submit([] {
                SerialTaskQueue::Completion completion;
                try
                {
                    if (ReloadImeConfigIfChanged())
                        completion = ConfigCompletion();
                }
                catch (...)
                { /* Retry on the next timer tick; do not poison the queue. */
                }
                return [completion = std::move(completion)] {
                    g_reload_pending = false;
                    if (completion)
                        completion();
                    if (g_reload_again)
                    {
                        g_reload_again = false;
                        PostMessageW(g_settings_hwnd, WM_TIMER, kConfigReloadTimer, 0);
                    }
                };
            });
        }
        return 0;
    case kWorkerCompleted:
        if (g_worker)
        {
            g_worker->Drain(!g_closing);
            if (g_closing && g_worker->Stopped())
            {
                // The settings window leaves without destroying its window: see the
                // end of wWinMain for why the process must skip the TSF teardown.
                PostQuitMessage(0);
            }
        }
        return 0;
    case WM_CLOSE:
        CloseSettings(hwnd);
        return 0;
    case kQuitSettings:
        CloseSettings(hwnd);
        return 0;
    case WM_DESTROY:
        g_closing = true;
        if (g_worker)
            g_worker->Stop();
        KillTimer(hwnd, kConfigReloadTimer);
        g_native.reset();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, w_param, l_param);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR command_line, int show_command)
{
    TraceStartup("wWinMain");
    // The elevated half of the game-compat switch: write HKLM and exit, no window, no single-instance check.
    if (const int elevated_result = game_compat_name::RunElevatedApplyIfRequested(command_line); elevated_result >= 0)
        return elevated_result;
    const std::wstring arguments = command_line ? command_line : L"";
    g_open_about_on_ready = arguments.find(L"--about") != std::wstring::npos;
    // Older shortcuts may still pass --d2d / --webview2, which used to pick the renderer
    // for one run. There is only the Direct2D window now; both are ignored.
    // The Direct2D window's first frame spends ~200ms bringing up the GPU driver. Start
    // that now, alongside the config load and the page build; the window takes the
    // device when it first paints.
    msimeui::DeviceResources::PrewarmComposition();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT com_result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com_result))
        return 1;

    // METASEQUOIA_IME_SETTINGS_INSTANCE gives a development build its own instance slot,
    // so it can run next to an installed copy that is open at the same time.
    std::wstring mutex_name = kSingleInstanceMutex;
    if (wchar_t suffix[64]{}; GetEnvironmentVariableW(L"METASEQUOIA_IME_SETTINGS_INSTANCE", suffix, 64) > 0)
        mutex_name += std::wstring(L".") + suffix;
    CommonUtils::SingleInstanceGuard single_instance(mutex_name.c_str());
    if (!single_instance.is_valid())
        return 1;
    if (single_instance.already_running())
    {
        HWND existing = FindWindowW(kWindowClass, nullptr);
        if (existing)
        {
            PostMessageW(existing, g_open_about_on_ready ? kOpenAboutSection : kActivateExistingWindow, 0, 0);
            SetForegroundWindow(existing);
        }
        return 0;
    }

    WNDCLASSEXW window_class{sizeof(window_class)};
    window_class.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    window_class.lpfnWndProc = WindowProc;
    window_class.hInstance = instance;
    window_class.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_IME_ICON));
    window_class.hIconSm = LoadIconW(instance, MAKEINTRESOURCEW(IDI_SETTINGS_ICON));
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    window_class.lpszClassName = kWindowClass;
    if (!RegisterClassExW(&window_class))
        return 1;

    const UINT dpi = GetDpiForSystem();
    const int width = MulDiv(900, dpi, 96);
    const int height = MulDiv(710, dpi, 96);
    const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;
    HWND hwnd = CreateWindowExW(0, kWindowClass, kWindowTitle, WS_OVERLAPPEDWINDOW, x, y, width, height, nullptr,
                                nullptr, instance, nullptr);
    if (!hwnd)
        return 1;
    g_settings_hwnd = hwnd;
    g_worker = std::make_unique<SerialTaskQueue>(
        [hwnd] { PostMessageW(hwnd, kWorkerCompleted, 0, 0); },
        [] { MessageBoxW(g_settings_hwnd, L"设置操作失败，请重试。", L"水杉输入法", MB_OK | MB_ICONWARNING); },
        [] {
            if (g_worker_com_initialized)
                CoUninitialize();
        });
    auto initial_config = std::make_shared<std::promise<bool>>();
    std::future<bool> initial_light = initial_config->get_future();
    g_worker->Submit([initial_config] {
        g_worker_com_initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        TraceStartup("worker: InitImeConfig begin");
        InitImeConfig();
        TraceStartup("worker: InitImeConfig end");
        initial_config->set_value(ResolveConfiguredTheme(GetConfiguredThemeSettings()) == "light");
        return ConfigCompletion();
    });
    // 配置加载通常只要几毫秒，先等它拿到主题再画窗口，免得浅色主题先闪一下深色。
    // 等不到就按深色先亮出来，之后由 ConfigCompletion 切换。
    bool launch_animation = true;
    if (initial_light.wait_for(std::chrono::milliseconds(1000)) == std::future_status::ready)
    {
        try
        {
            g_settings_light = initial_light.get();
            // 拿到主题时 worker 上的 InitImeConfig 已经跑完，这里读配置全局量是安全的。
            launch_animation = GetConfiguredSettingsLaunchAnimation();
        }
        catch (...)
        {
        }
    }

    DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
    DWM_SYSTEMBACKDROP_TYPE backdrop = DWMSBT_NONE;
    ApplySettingsChromeTheme(hwnd);
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
    MARGINS margins{};
    DwmExtendFrameIntoClientArea(hwnd, &margins);

    // CreateWindow sends the initial WM_NCCALCSIZE before the DWM/custom-frame
    // attributes above are installed. Force a second frame calculation now;
    // otherwise the native caption remains until the first minimize/restore.
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    ConfigFileMonitor config_monitor;
    config_monitor.Start({GetImeConfigPath()});
    // The Direct2D window draws its first frame at once, so there is no splash.
    native_settings::SettingsWindow::Callbacks callbacks;
    callbacks.postToHost = [hwnd](const std::string &message) { HandleClientMessage(hwnd, message); };
    g_native = std::make_unique<native_settings::SettingsWindow>(hwnd, std::move(callbacks),
                                                                 g_open_about_on_ready ? "about-settings" : "");
    g_native->SetLightTheme(g_settings_light);
    g_native->SetLaunchAnimation(launch_animation);
    TraceStartup("ui: native window built");
    g_open_about_on_ready = false;
    // Cloaked until the first frame is drawn, so the compositor never shows the
    // surface before it is painted (white, whatever the theme).
    BOOL cloak = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
    ShowWindow(hwnd, show_command == SW_HIDE ? SW_SHOWNORMAL : show_command);
    UpdateWindow(hwnd);
    cloak = FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
    TraceStartup("ui: native window shown");

    const int result = config_monitor.RunMessageLoop(hwnd, kConfigReloadTimer);
    g_worker.reset(); // Drain accepted writes even if the window was destroyed externally.
    // The Direct2D window is a focused Win32 window, so this thread is an ordinary
    // input client of the IME. Destroying the window or uninitializing COM lets TSF
    // deactivate the text service here, which reports a terminal deactivation, and
    // the Server hides the floating toolbar as if the user had switched input
    // methods. The window the user returns to may not re-activate, so the toolbar
    // stayed hidden until they clicked elsewhere. Every write has been drained
    // above; end the process without that teardown (no DestroyWindow, no
    // CoUninitialize), so the Server only sees the pipes close (a route suspension,
    // which leaves the toolbar alone).
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(result));
    return result;
}
