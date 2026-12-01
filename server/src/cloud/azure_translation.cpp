#include "azure_translation.h"

#include "utils/network_proxy.h"
#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <string>

namespace
{
constexpr const char *kEndpoint =
    "https://api.cognitive.microsofttranslator.com/translate?api-version=3.0&from=zh-Hans&to=ja";
constexpr size_t kMaxResponseBytes = 256 * 1024;
constexpr size_t kMaxBatchSize = 10;

struct Response
{
    std::string data;
};

size_t OnData(char *data, size_t size, size_t count, void *context)
{
    auto &buffer = static_cast<Response *>(context)->data;
    const size_t bytes = size * count;
    if (buffer.size() > kMaxResponseBytes || bytes > kMaxResponseBytes - buffer.size())
        return 0;
    buffer.append(data, bytes);
    return bytes;
}
} // namespace

namespace AzureTranslation
{
namespace detail
{
std::string RequestUrl()
{
    return kEndpoint;
}

std::string BuildRequestBody(const std::vector<std::string> &texts)
{
    nlohmann::json payload = nlohmann::json::array();
    for (const auto &text : texts)
        payload.push_back({{"Text", text}});
    return payload.dump();
}

std::vector<std::string> ParseResponse(const std::string &response, size_t expected)
{
    std::vector<std::string> result(expected);
    try
    {
        const auto root = nlohmann::json::parse(response);
        if (!root.is_array() || root.size() != expected)
            return result;
        for (size_t i = 0; i < expected; ++i)
        {
            const auto &translations = root.at(i).at("translations");
            if (translations.is_array() && !translations.empty() && translations.at(0).contains("text") &&
                translations.at(0).at("text").is_string())
                result[i] = translations.at(0).at("text").get<std::string>();
        }
    }
    catch (const nlohmann::json::exception &)
    {
        // Malformed upstream results are never surfaced in the candidate window.
    }
    return result;
}
} // namespace detail

bool IsUsableConfig(const Config &config)
{
    return !config.key.empty() && config.key.front() != '<' && config.key.rfind("FAKESECRET_", 0) != 0;
}

std::vector<std::string> TextTranslateBatch(const Config &config, const std::vector<std::string> &texts,
                                            const std::string &source, const std::string &target)
{
    std::vector<std::string> result(texts.size());
    if (texts.empty() || !IsUsableConfig(config) || source != "zh" || target != "ja")
        return result;
    // Limit request size and number of terms; never send the whole composition history.
    for (size_t offset = 0; offset < texts.size(); offset += kMaxBatchSize)
    {
        const size_t end = (std::min)(texts.size(), offset + kMaxBatchSize);
        const std::string body = detail::BuildRequestBody({texts.begin() + offset, texts.begin() + end});

        CURL *curl = curl_easy_init();
        if (!curl)
            break;
        curl_slist *headers = nullptr;
        headers = curl_slist_append(headers, "Content-Type: application/json; charset=UTF-8");
        const std::string key = "Ocp-Apim-Subscription-Key: " + config.key;
        headers = curl_slist_append(headers, key.c_str());
        if (!config.region.empty())
        {
            const std::string region = "Ocp-Apim-Subscription-Region: " + config.region;
            headers = curl_slist_append(headers, region.c_str());
        }
        Response response;
        const std::string endpoint = detail::RequestUrl();
        curl_easy_setopt(curl, CURLOPT_URL, endpoint.c_str());
        NetworkProxy::ApplyToCurl(curl);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, OnData);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 3000L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 8000L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        const CURLcode code = curl_easy_perform(curl);
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
        if (code != CURLE_OK || status < 200 || status >= 300)
            continue;
        const auto translated = detail::ParseResponse(response.data, end - offset);
        std::copy(translated.begin(), translated.end(), result.begin() + offset);
    }
    return result;
}
} // namespace AzureTranslation
