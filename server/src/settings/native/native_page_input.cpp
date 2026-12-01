#include "settings/native/native_settings_pages.h"
namespace native_settings
{
VisualPtr BuildInputPage(PageContext &context)
{
    PageBuilder page(L"中文全拼与日语释义");
    page.AddSection(MakeTitleBlock(L"中文全拼", L"支持整句转换、候选排序、词频学习和用户词库。Shift 可切换中英文。"));
    for (const auto &[title, path] : std::vector<std::pair<std::wstring, std::string>>{
             {L"候选词日语释义（离线）", "general.candidate_translations"},
             {L"只显示第一条释义", "general.candidate_translation_single_sense"},
             {L"启用在线日语补译", "translation.online_enabled"},
             {L"全拼纠错：相邻键", "quanpin.autocorrect_neighbor"},
             {L"全拼纠错：字母换位", "quanpin.autocorrect_transposition"},
             {L"模糊音", "input.fuzzy_pinyin"},
             {L"智能标点", "input.smart_punctuation"},
             {L"成对标点", "input.paired_punctuation"}})
        page.AddSection(MakeRow(title, L"", BindToggle(context, path)));
    page.AddSection(MakeTitleBlock(
        L"在线补译", L"默认关闭。仅本地词典未命中的中文候选会发送至所选服务。网络错误时继续使用中文候选。"));
    page.AddSection(
        MakeRow(L"服务", L"目标语言固定为日语",
                BindDropdown(context, "translation.provider",
                             Options({{"azure", L"Azure AI Translator"}, {"selfhost", L"自建 OpenAI 兼容 API"}}))));
    // TextField measures to the full available width, so its labels need a separate vertical slot.
    const auto addTextField = [&](std::wstring title, std::wstring description, std::string path,
                                  TextField::Options options) {
        auto column = std::make_shared<Column>(8.0f);
        column->Add(MakeTitleBlock(std::move(title), std::move(description)));
        column->Add(BindText(context, std::move(path), std::move(options)));
        page.AddSection(column);
    };
    TextField::Options secret;
    secret.password = true;
    secret.revealButton = true;
    addTextField(L"Azure API Key", L"", "azure_translator.key", secret);
    addTextField(L"Azure Region", L"", "azure_translator.region", {});
    TextField::Options endpoint;
    endpoint.placeholder = L"http(s)://host:port/v1/chat/completions";
    addTextField(L"自建 API URL", L"完整 Chat Completions 地址", "selfhost_translation.endpoint", endpoint);
    addTextField(L"模型名称", L"", "selfhost_translation.model", {});
    addTextField(L"自建 API Key", L"可留空", "selfhost_translation.api_key", secret);
    return page.Build();
}
} // namespace native_settings
