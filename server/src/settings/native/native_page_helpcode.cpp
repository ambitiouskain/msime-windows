#include "settings/native/native_settings_pages.h"
namespace native_settings
{
VisualPtr BuildHelpcodePage(PageContext &context)
{
    PageBuilder page(L"全拼辅助码");
    page.AddSection(
        MakeRow(L"启用全拼辅助码", L"保留全拼引擎已有的选词辅助", BindToggle(context, "helpcode.quanpin_helpcode")));
    page.AddSection(
        MakeRow(L"候选旁显示辅助码", L"", BindToggle(context, "helpcode.show_qp_helpcode_in_candidate_window")));
    return page.Build();
}
} // namespace native_settings
