#include "settings_launcher.h"

#include <Windows.h>
#include <filesystem>

#pragma comment(lib, "Shell32.lib")

namespace
{
constexpr wchar_t kSettingsWindowClass[] = L"MetasequoiaImeSettingsWindow";
constexpr wchar_t kKeyboardPanelWindowClass[] = L"msimeui.KeyboardDemo";
constexpr UINT kActivateSettings = WM_APP + 1;
constexpr UINT kOpenSettingsAbout = WM_APP + 2;
constexpr UINT kQuitSettings = WM_APP + 5;

bool OpenSiblingApplication(const wchar_t *executable_name, const wchar_t *window_class)
{
    if (window_class)
    {
        if (const HWND existing_window = FindWindowW(window_class, nullptr))
        {
            ShowWindow(existing_window, SW_SHOWNORMAL);
            return SetForegroundWindow(existing_window) != FALSE;
        }
    }

    std::wstring module_path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, module_path.data(), static_cast<DWORD>(module_path.size()));
    if (length == 0 || length >= module_path.size())
    {
        return false;
    }
    module_path.resize(length);

    const std::filesystem::path application_path = std::filesystem::path(module_path).parent_path() / executable_name;
    const HINSTANCE result = ShellExecuteW(nullptr, L"open", application_path.c_str(), nullptr,
                                           application_path.parent_path().c_str(), SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(result) > 32;
}

bool CloseApplication(const wchar_t *window_class)
{
    const HWND application_window = FindWindowW(window_class, nullptr);
    return !application_window || PostMessageW(application_window, WM_CLOSE, 0, 0) != FALSE;
}

// 由设置窗口恢复自身的显示状态，避免 SW_SHOWNORMAL 把最大化的窗口还原。
bool ActivateSettingsWindow(HWND window, UINT message)
{
    PostMessageW(window, message, 0, 0);
    SetForegroundWindow(window);
    return true;
}
} // namespace

bool OpenSettingsApplication()
{
    if (const HWND existing_window = FindWindowW(kSettingsWindowClass, nullptr))
        return ActivateSettingsWindow(existing_window, kActivateSettings);

    return OpenSiblingApplication(L"MetasequoiaImeSettings.exe", nullptr);
}

bool OpenSettingsAboutApplication()
{
    if (const HWND existing_window = FindWindowW(kSettingsWindowClass, nullptr))
        return ActivateSettingsWindow(existing_window, kOpenSettingsAbout);

    std::wstring module_path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, module_path.data(), static_cast<DWORD>(module_path.size()));
    if (length == 0 || length >= module_path.size())
        return false;
    module_path.resize(length);

    const std::filesystem::path application_path =
        std::filesystem::path(module_path).parent_path() / L"MetasequoiaImeSettings.exe";
    const HINSTANCE result = ShellExecuteW(nullptr, L"open", application_path.c_str(), L"--about",
                                           application_path.parent_path().c_str(), SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(result) > 32;
}

// Server 退出时通知设置窗口完成保存并退出，与用户关闭窗口采用相同的生命周期。
bool CloseSettingsApplication()
{
    const HWND application_window = FindWindowW(kSettingsWindowClass, nullptr);
    return !application_window || PostMessageW(application_window, kQuitSettings, 0, 0) != FALSE;
}
