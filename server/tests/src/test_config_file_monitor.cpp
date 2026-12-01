#include "tests/includes/test_framework.h"
#include "utils/config_file_monitor.h"
#include <fstream>

namespace
{
class MonitorFiles
{
  public:
    MonitorFiles()
    {
        path = std::filesystem::temp_directory_path() /
               (L"msime-monitor-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        std::filesystem::create_directories(path / L"data");
    }
    ~MonitorFiles()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
    std::filesystem::path path;
};

bool AwaitChange(ConfigFileMonitor &monitor, size_t index = 0)
{
    const auto deadline = GetTickCount64() + 3000;
    while (GetTickCount64() < deadline)
    {
        if (WaitForSingleObject(monitor.Event(index), 100) == WAIT_OBJECT_0)
        {
            const auto result = monitor.Consume(index);
            REQUIRE(result != ConfigFileMonitor::Result::Failed);
            if (result == ConfigFileMonitor::Result::Changed)
                return true;
        }
    }
    return false;
}
} // namespace

TEST_CASE(config_monitor_handles_create_atomic_replace_delete_and_recreate)
{
    MonitorFiles files;
    const auto config = files.path / L"config.toml";
    ConfigFileMonitor monitor;
    REQUIRE(monitor.Start({config}));
    std::ofstream(config) << "first";
    REQUIRE(AwaitChange(monitor));
    std::ofstream(files.path / L"config.incoming") << "second";
    REQUIRE(MoveFileExW((files.path / L"config.incoming").c_str(), config.c_str(), MOVEFILE_REPLACE_EXISTING));
    REQUIRE(AwaitChange(monitor));
    std::filesystem::remove(config);
    REQUIRE(AwaitChange(monitor));
    std::ofstream(config) << "third";
    REQUIRE(AwaitChange(monitor));
}

TEST_CASE(config_monitor_ignores_dictionary_writes_and_watches_separate_provider_directory)
{
    MonitorFiles files;
    ConfigFileMonitor monitor;
    REQUIRE(monitor.Start({files.path / L"config.toml", files.path / L"data" / L"ai_providers.json"}));
    REQUIRE_EQ(monitor.Count(), 2u);
    std::ofstream(files.path / L"msime_user.db-wal") << "unrelated";
    REQUIRE(WaitForSingleObject(monitor.Event(0), 3000) == WAIT_OBJECT_0);
    REQUIRE(monitor.Consume(0) == ConfigFileMonitor::Result::Unrelated);
    std::ofstream(files.path / L"data" / L"ai_providers.json") << "{}";
    REQUIRE(AwaitChange(monitor, 1));
}

TEST_CASE(config_monitor_cancels_pending_io_and_reports_unavailable_directories)
{
    MonitorFiles files;
    DWORD before = 0, after = 0;
    REQUIRE(GetProcessHandleCount(GetCurrentProcess(), &before));
    {
        ConfigFileMonitor monitor;
        REQUIRE(monitor.Start({files.path / L"config.toml", files.path / L"ai_providers.json"}));
        REQUIRE_EQ(monitor.Count(), 1u);
        REQUIRE(!monitor.Start({files.path / L"absent" / L"config.toml"}));
        REQUIRE_EQ(monitor.Count(), 0u);
        REQUIRE(monitor.Start({files.path / L"config.toml"}));
    }
    REQUIRE(GetProcessHandleCount(GetCurrentProcess(), &after));
    REQUIRE_EQ(after, before);
}
