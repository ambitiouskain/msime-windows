#include "session_factory.h"

#include "config/ime_config.h"
#include "engine/user_dictionary/user_dictionary_journal.h"
#include "engine_input_session.h"
#include "utils/common_utils.h"
#include <algorithm>
#include <stdexcept>
#include <string>

namespace
{
std::string ToLowerAscii(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

std::string ResolveEffectiveBackend(std::string configured_backend, SchemeType scheme)
{
    // Old installations may still persist "legacy". It is a configuration alias
    // for the shared engine now; keeping a second composition owner is unsafe.
    if (configured_backend.empty() || configured_backend == "legacy" || configured_backend == "engine")
    {
        switch (scheme)
        {
        case SchemeType::Shuangpin:
            return "engine-shuangpin";
        case SchemeType::Quanpin:
            return "engine-quanpin";
        case SchemeType::Wubi:
            return "engine-wubi";
        case SchemeType::JapaneseRomaji:
            return "engine-japanese-romaji";
        default:
            throw std::runtime_error("Unknown input scheme.");
        }
    }

    throw std::runtime_error("Unsupported input session backend: " + configured_backend);
}
} // namespace

std::shared_ptr<IInputSession> CreateInputSessionFromConfig()
{
    (void)user_dictionary::enable_write_ahead_log(CommonUtils::get_ime_data_path() + "\\msime.db");
    return std::make_shared<EngineInputSession>(SchemeType::Quanpin);
}

std::shared_ptr<IInputSession> CreateTemporaryJapaneseInputSession()
{
    return std::make_shared<EngineInputSession>(SchemeType::Quanpin);
}

std::string DescribeConfiguredInputSessionBackendFromConfig()
{
    return ToLowerAscii(GetConfiguredSessionBackend());
}

std::string DescribeEffectiveInputSessionBackendFromConfig()
{
    return ResolveEffectiveBackend(DescribeConfiguredInputSessionBackendFromConfig(), GetConfiguredActiveInputScheme());
}
