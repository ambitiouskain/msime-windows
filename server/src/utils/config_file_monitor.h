#pragma once

#include <windows.h>
#include <array>
#include <cstring>
#include <filesystem>
#include <memory>
#include <vector>

// Directory notifications survive atomic replacement of config.toml. The existing
// UI message loop waits on the events, so no polling thread is needed.
class ConfigFileMonitor
{
    struct Directory
    {
        std::filesystem::path path;
        std::vector<std::wstring> files;
        HANDLE handle = INVALID_HANDLE_VALUE;
        HANDLE event = nullptr;
        OVERLAPPED operation{};
        alignas(FILE_NOTIFY_INFORMATION) std::array<unsigned char, 8192> buffer{};
        bool pending = false;

        ~Directory()
        {
            if (pending)
            {
                CancelIoEx(handle, &operation);
                DWORD bytes = 0;
                GetOverlappedResult(handle, &operation, &bytes, TRUE);
            }
            if (handle != INVALID_HANDLE_VALUE)
                CloseHandle(handle);
            if (event)
                CloseHandle(event);
        }

        bool Arm()
        {
            ResetEvent(event);
            operation = {};
            operation.hEvent = event;
            pending = ReadDirectoryChangesW(handle, buffer.data(), static_cast<DWORD>(buffer.size()), FALSE,
                                            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE |
                                                FILE_NOTIFY_CHANGE_SIZE,
                                            nullptr, &operation, nullptr) != FALSE;
            return pending;
        }
    };

  public:
    enum class Result
    {
        Unrelated,
        Changed,
        Failed
    };

    bool Start(const std::vector<std::filesystem::path> &files)
    {
        directories_.clear();
        for (const auto &file : files)
        {
            Directory *directory = nullptr;
            for (auto &existing : directories_)
                if (_wcsicmp(existing->path.c_str(), file.parent_path().c_str()) == 0)
                    directory = existing.get();
            if (!directory)
            {
                auto entry = std::make_unique<Directory>();
                entry->path = file.parent_path();
                entry->handle = CreateFileW(entry->path.c_str(), FILE_LIST_DIRECTORY,
                                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                            OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
                entry->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                if (entry->handle == INVALID_HANDLE_VALUE || !entry->event || !entry->Arm())
                {
                    directories_.clear();
                    return false;
                }
                directory = entry.get();
                directories_.push_back(std::move(entry));
            }
            directory->files.push_back(file.filename().wstring());
        }
        return !directories_.empty() && directories_.size() < MAXIMUM_WAIT_OBJECTS;
    }

    size_t Count() const
    {
        return directories_.size();
    }
    HANDLE Event(size_t index) const
    {
        return directories_[index]->event;
    }

    Result Consume(size_t index)
    {
        auto &directory = *directories_[index];
        DWORD bytes = 0;
        if (!GetOverlappedResult(directory.handle, &directory.operation, &bytes, FALSE))
            return Result::Failed;
        directory.pending = false;
        // Overflow means the exact names were lost; force the existing timestamp
        // check to resynchronize rather than missing a configuration change.
        bool changed = bytes == 0;
        size_t offset = 0;
        while (offset + offsetof(FILE_NOTIFY_INFORMATION, FileName) <= bytes)
        {
            const auto *info = reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(directory.buffer.data() + offset);
            const size_t name_end = offset + offsetof(FILE_NOTIFY_INFORMATION, FileName) + info->FileNameLength;
            if (name_end > bytes || info->FileNameLength % sizeof(wchar_t))
            {
                changed = true;
                break;
            }
            const std::wstring name(info->FileName, info->FileNameLength / sizeof(wchar_t));
            for (const auto &file : directory.files)
                changed = changed || _wcsicmp(file.c_str(), name.c_str()) == 0;
            if (!info->NextEntryOffset)
                break;
            offset += info->NextEntryOffset;
        }
        if (!directory.Arm())
            return Result::Failed;
        return changed ? Result::Changed : Result::Unrelated;
    }

    int RunMessageLoop(HWND window, UINT_PTR config_timer, UINT fallback_ms = 300)
    {
        if (directories_.empty())
            StartFallback(window, config_timer, fallback_ms);
        else
            // Keep a cheap recovery check for notification overflow, external
            // editors leaving a partial write, and temporarily unavailable IO.
            SetTimer(window, config_timer, 30000, nullptr);
        // Covers changes between the initial config load and notification setup.
        PostMessageW(window, WM_TIMER, config_timer, 0);
        for (;;)
        {
            std::vector<HANDLE> events;
            for (const auto &directory : directories_)
                events.push_back(directory->event);
            const DWORD ready = MsgWaitForMultipleObjectsEx(static_cast<DWORD>(events.size()), events.data(), INFINITE,
                                                            QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (ready < WAIT_OBJECT_0 + events.size())
            {
                const Result result = Consume(ready - WAIT_OBJECT_0);
                if (result == Result::Failed)
                {
                    directories_.clear();
                    StartFallback(window, config_timer, fallback_ms);
                }
                if (result != Result::Unrelated)
                    PostMessageW(window, WM_TIMER, config_timer, 0);
            }
            else if (ready == WAIT_FAILED)
                return -1;
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                if (message.message == WM_QUIT)
                    return static_cast<int>(message.wParam);
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
    }

  private:
    static void StartFallback(HWND window, UINT_PTR config_timer, UINT interval)
    {
        OutputDebugStringW(L"MSIME: config directory notifications unavailable; retaining config timer.\n");
        SetTimer(window, config_timer, interval, nullptr);
    }
    std::vector<std::unique_ptr<Directory>> directories_;
};
