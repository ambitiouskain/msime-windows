#include "settings/native/native_settings_pages.h"
namespace native_settings
{
VisualPtr BuildShortcutPage(PageContext &context)
{
    PageBuilder page(L"快捷键");
    page.AddSection(MakeTitleBlock(
        L"选词与翻页", L"空格选择首选，数字键选词，Esc 取消组合，Enter 上屏原始字母。Ctrl+Space 由 Windows 管理。"));
    for (const auto &[title, path] : std::vector<std::pair<std::wstring, std::string>>{
             {L"Shift 切换中英文", "keybindings.switch_language_shift"},
             {L"Ctrl 切换中英文", "keybindings.switch_language_ctrl"},
             {L"Ctrl+Alt+Space 切换中英文", "keybindings.switch_language_ctrl_alt_space"},
             {L"PageUp / PageDown 翻页", "general.paging_page_up_down"},
             {L"减号 / 等号翻页", "general.paging_minus_equal"},
             {L"逗号 / 句号翻页", "general.paging_comma_period"},
             {L"方括号翻页", "general.paging_brackets"},
             {L"Tab 翻页", "general.paging_tab"},
             {L"方向键选词", "general.candidate_arrow_navigation"}})
        page.AddSection(MakeRow(title, L"", BindToggle(context, path)));
    return page.Build();
}
} // namespace native_settings
