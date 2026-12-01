#include "cloud/azure_translation.h"
#include "tests/includes/test_framework.h"

#include <nlohmann/json.hpp>

TEST_CASE(azure_translation_builds_chinese_to_japanese_request)
{
    REQUIRE_EQ(
        AzureTranslation::detail::RequestUrl(),
        std::string("https://api.cognitive.microsofttranslator.com/translate?api-version=3.0&from=zh-Hans&to=ja"));
    const auto body = nlohmann::json::parse(AzureTranslation::detail::BuildRequestBody({"你好", "学习"}));
    REQUIRE_EQ(body.size(), 2u);
    REQUIRE_EQ(body.at(0).at("Text").get<std::string>(), std::string("你好"));
    REQUIRE_EQ(body.at(1).at("Text").get<std::string>(), std::string("学习"));
}

TEST_CASE(azure_translation_rejects_malformed_or_misaligned_responses)
{
    const auto valid = AzureTranslation::detail::ParseResponse(
        R"([{"translations":[{"text":"こんにちは","to":"ja"}]},{"translations":[{"text":"勉強","to":"ja"}]}])", 2);
    REQUIRE_EQ(valid[0], std::string("こんにちは"));
    REQUIRE_EQ(valid[1], std::string("勉強"));
    for (const std::string response :
         {"not-json", "{}", "[]", "[{\"translations\":[]}]", "{\"error\":{\"code\":429,\"message\":\"limit\"}}"})
    {
        const auto parsed = AzureTranslation::detail::ParseResponse(response, 2);
        REQUIRE_EQ(parsed.size(), 2u);
        REQUIRE(parsed[0].empty());
        REQUIRE(parsed[1].empty());
    }
    const auto invalid = AzureTranslation::detail::ParseResponse(R"([{"translations":[{"text":42}]}])", 1);
    REQUIRE(invalid[0].empty());
}
