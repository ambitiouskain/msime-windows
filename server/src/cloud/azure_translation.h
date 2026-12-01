#pragma once
#include <string>
#include <vector>

namespace AzureTranslation
{
struct Config
{
    std::string key;
    std::string region;
};

bool IsUsableConfig(const Config &config);
namespace detail
{
std::string RequestUrl();
std::string BuildRequestBody(const std::vector<std::string> &texts);
std::vector<std::string> ParseResponse(const std::string &response, size_t expected);
} // namespace detail
std::vector<std::string> TextTranslateBatch(const Config &config, const std::vector<std::string> &texts,
                                            const std::string &source, const std::string &target);
} // namespace AzureTranslation
