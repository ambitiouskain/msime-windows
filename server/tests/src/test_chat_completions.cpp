#include "tests/includes/test_http_reply.h"

#include "cloud/ai_translation.h"
#include "cloud/chat_completions.h"
#include "tests/includes/test_framework.h"

#include <algorithm>
#include <chrono>
#include <thread>

using test_http::HttpReply;

TEST_CASE(selfhost_translation_posts_full_url_model_and_chinese_to_japanese_without_key)
{
    HttpReply reply(R"({"choices":[{"message":{"content":"{\"translations\":[\"こんにちは\"]}"}}]})");
    AiTranslation::Config config{"selfhost", reply.endpoint, "", "local-test-model"};
    const auto translated = AiTranslation::TextTranslateBatch(config, {"你好"}, "zh", "ja");
    reply.Finish();
    REQUIRE_EQ(translated.at(0), std::string("こんにちは"));
    REQUIRE(reply.request.find("POST /custom/v1/chat/completions HTTP/1.1") != std::string::npos);
    REQUIRE(reply.request.find("Authorization:") == std::string::npos);
    const auto body = nlohmann::json::parse(reply.request.substr(reply.request.find("\r\n\r\n") + 4));
    REQUIRE_EQ(body["model"].get<std::string>(), std::string("local-test-model"));
    REQUIRE_EQ(body["messages"][1]["content"].get<std::string>(), std::string("[\"你好\"]"));
    REQUIRE(body["messages"][0]["content"].get<std::string>().find("目标语言是日语") != std::string::npos);
}

TEST_CASE(chat_completions_rejects_429_and_malformed_provider_envelopes)
{
    for (const auto &example :
         std::vector<std::pair<int, std::string>>{{429, R"({"error":{"message":"rate limited"}})"},
                                                  {200, "not-json"},
                                                  {200, R"({"choices":[{"message":{"content":null}}]})"}})
    {
        HttpReply reply(example.second, example.first);
        REQUIRE(!ChatCompletions::FetchContent(reply.endpoint, "", "{}", 1500));
    }
}

TEST_CASE(chat_completions_enforces_request_timeout)
{
    HttpReply reply(R"({"choices":[{"message":{"content":"late"}}]})", 200, 400);
    const auto start = std::chrono::steady_clock::now();
    REQUIRE(!ChatCompletions::FetchContent(reply.endpoint, "", "{}", 50));
    REQUIRE(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
}
