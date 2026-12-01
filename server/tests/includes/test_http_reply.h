#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>

#include "test_framework.h"

#include <chrono>
#include <future>
#include <thread>

namespace test_http
{
// One loopback request, with real HTTP/curl serialization and no external service.
class HttpReply
{
  public:
    explicit HttpReply(std::string body, int status = 200, unsigned delay_ms = 0)
        : ready_(request_arrived_.get_future().share())
    {
        WSADATA data{};
        REQUIRE(WSAStartup(MAKEWORD(2, 2), &data) == 0);
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        REQUIRE(listener_ != INVALID_SOCKET);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        REQUIRE(bind(listener_, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0);
        int size = sizeof(address);
        REQUIRE(getsockname(listener_, reinterpret_cast<sockaddr *>(&address), &size) == 0);
        endpoint = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port)) + "/custom/v1/chat/completions";
        REQUIRE(listen(listener_, 1) == 0);
        worker_ = std::thread([this, body = std::move(body), status, delay_ms] {
            fd_set ready;
            FD_ZERO(&ready);
            FD_SET(listener_, &ready);
            timeval timeout{3, 0};
            if (select(0, &ready, nullptr, nullptr, &timeout) <= 0)
                return;
            const SOCKET client = accept(listener_, nullptr, nullptr);
            if (client == INVALID_SOCKET)
                return;
            const DWORD receive_timeout = 3000;
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&receive_timeout),
                       sizeof(receive_timeout));
            char buffer[4096];
            while (request.size() < 1024 * 1024)
            {
                const int received = recv(client, buffer, sizeof(buffer), 0);
                if (received <= 0)
                    break;
                request.append(buffer, received);
                const auto headers_end = request.find("\r\n\r\n");
                const auto length_at = request.find("Content-Length:");
                if (headers_end != std::string::npos && length_at != std::string::npos &&
                    request.size() >= headers_end + 4 + std::stoul(request.substr(length_at + 15)))
                    break;
            }
            request_arrived_.set_value();
            std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
            const std::string response =
                "HTTP/1.1 " + std::to_string(status) +
                " Response\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " +
                std::to_string(body.size()) + "\r\n\r\n" + body;
            size_t sent = 0;
            while (sent < response.size())
            {
                const int count = send(client, response.data() + sent, static_cast<int>(response.size() - sent), 0);
                if (count <= 0)
                    break;
                sent += count;
            }
            closesocket(client);
        });
    }
    ~HttpReply()
    {
        Finish();
        closesocket(listener_);
        WSACleanup();
    }
    void Finish()
    {
        if (worker_.joinable())
            worker_.join();
    }
    bool WaitForRequest(std::chrono::milliseconds timeout) const
    {
        return ready_.wait_for(timeout) == std::future_status::ready;
    }
    std::string endpoint;
    std::string request;

  private:
    std::promise<void> request_arrived_;
    std::shared_future<void> ready_;
    SOCKET listener_ = INVALID_SOCKET;
    std::thread worker_;
};
} // namespace test_http
