#include "ipc_negotiation.h"
#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>
#include <thread>
#include <atomic>

class Pipe
{
  public:
    explicit Pipe(const wchar_t *name)
    {
        const auto deadline = GetTickCount64() + 15000;
        while (GetTickCount64() < deadline)
        {
            handle_ = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (handle_ != INVALID_HANDLE_VALUE)
            {
                DWORD mode = PIPE_READMODE_MESSAGE | PIPE_NOWAIT;
                if (SetNamedPipeHandleState(handle_, &mode, nullptr, nullptr))
                    return;
                CloseHandle(handle_);
                handle_ = INVALID_HANDLE_VALUE;
                throw std::runtime_error("Could not configure probe pipe");
            }
            Sleep(10);
        }
        throw std::runtime_error("Server did not open its pipe within 15 seconds");
    }
    ~Pipe()
    {
        if (handle_ != INVALID_HANDLE_VALUE)
            CloseHandle(handle_);
    }
    Pipe(const Pipe &) = delete;
    Pipe &operator=(const Pipe &) = delete;

    template <typename T> void Write(const T &packet)
    {
        DWORD written = 0;
        if (!WriteFile(handle_, &packet, sizeof(packet), &written, nullptr) || written != sizeof(packet))
            throw std::runtime_error("Could not write a complete probe frame");
    }

    template <typename T> T Read()
    {
        const auto deadline = GetTickCount64() + 5000;
        while (GetTickCount64() < deadline)
        {
            T packet{};
            DWORD read = 0;
            if (ReadFile(handle_, &packet, sizeof(packet), &read, nullptr))
            {
                if (read == sizeof(packet))
                    return packet;
                if (read != 0)
                    throw std::runtime_error("Truncated probe frame");
            }
            else if (GetLastError() != ERROR_NO_DATA)
                throw std::runtime_error("Probe pipe disconnected before its expected reply");
            SwitchToThread();
        }
        throw std::runtime_error("Server did not acknowledge the probe within 5 seconds");
    }

    DWORD DrainWorker()
    {
        FanyImeNamedpipeDataToTsfWorkerThread packet{};
        DWORD read = 0;
        if (ReadFile(handle_, &packet, sizeof(packet), &read, nullptr))
            return read == sizeof(packet) || read == 0 ? ERROR_SUCCESS : ERROR_INVALID_DATA;
        const DWORD error = GetLastError();
        return error == ERROR_NO_DATA ? ERROR_SUCCESS : error;
    }

  private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

class WorkerDrain
{
  public:
    explicit WorkerDrain(Pipe &pipe) : thread_([this, &pipe] {
        while (running_) {
            const DWORD status = pipe.DrainWorker();
            if (status != ERROR_SUCCESS) { error = status; return; }
            Sleep(1);
        }
    }) {}
    ~WorkerDrain() { running_ = false; thread_.join(); }
    std::atomic<DWORD> error{ERROR_SUCCESS};
  private:
    std::atomic<bool> running_{true};
    std::thread thread_;
};

void Require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void Probe(unsigned sequence, bool legacy, bool incompatible, bool character_set_shortcut = false, int repetitions = 0)
{
    const auto client = (static_cast<std::uint64_t>(GetCurrentProcessId()) << 32) | sequence;
    Pipe replies(FANY_IME_TO_TSF_NAMED_PIPE);
    FanyImePipeHello endpoint{};
    endpoint.client_id = client;
    endpoint.pipe_role = FanyImePipeRole::ToTsf;
    replies.Write(endpoint);
    Require(replies.Read<FanyImeNamedpipeDataToTsf>().msg_type == FanyImeReplyType::PipeReady,
            "Reply endpoint was not registered");
    Pipe workers(FANY_IME_TO_TSF_WORKER_THREAD_NAMED_PIPE);
    endpoint.pipe_role = FanyImePipeRole::ToTsfWorkerThread;
    workers.Write(endpoint);
    Require(workers.Read<FanyImeNamedpipeDataToTsfWorkerThread>().msg_type == FanyImeWorkerReplyType::PipeReady,
            "Worker endpoint was not registered");

    Pipe main(FANY_IME_NAMED_PIPE);
    auto hello = FanyImeProtocol::Hello(client, sequence,
                                        FanyImeProtocol::Capabilities |
                                            (character_set_shortcut ? FanyImeProtocol::CharacterSetShortcut : 0u));
    if (legacy)
    {
        hello = {};
        hello.client_id = client;
        hello.event_type = FanyImePipeEventType::ClientHello;
    }
    if (incompatible)
        ++hello.wch;
    main.Write(hello);
    if (!legacy)
    {
        const auto acknowledgement = replies.Read<FanyImeNamedpipeDataToTsf>();
        Require(acknowledgement.request_id == sequence, "Registration correlation was lost");
        if (incompatible)
        {
            Require(acknowledgement.msg_type == FanyImeReplyType::ProtocolMismatch,
                    "Server accepted an incompatible major protocol");
            return;
        }
        Require(FanyImeProtocol::AcceptReply(acknowledgement, sequence), "Versioned registration failed");
        Require(((FanyImeProtocol::ReplyCapabilities(acknowledgement) & FanyImeProtocol::CharacterSetShortcut) != 0) ==
                    character_set_shortcut,
                "Character-set shortcut capability was not negotiated correctly");
    }

    FanyImeNamedpipeData activation{};
    activation.event_type = FanyImePipeEventType::ClientActivated;
    activation.client_id = client;
    activation.request_id = sequence + 100;
    main.Write(activation);
    bool activated = false;
    for (int count = 0; count < 32; ++count)
    {
        const auto reply = workers.Read<FanyImeNamedpipeDataToTsfWorkerThread>();
        if (reply.msg_type == FanyImeWorkerReplyType::FocusSessionReady)
        {
            Require(std::wstring(reply.data) == std::to_wstring(activation.request_id), "Focus token changed");
            activated = true;
            break;
        }
    }
    Require(activated, "Compatible client did not reach the active session barrier");
    if (repetitions > 0)
    {
        WorkerDrain drain(workers);
        std::vector<double> elapsed;
        std::uint64_t next_request = 1000;
        for (int run = 0; run < repetitions; ++run)
        {
            std::wstring raw;
            for (wchar_t key : std::wstring(L"nihaoma"))
            {
                FanyImeNamedpipeData packet{};
                packet.event_type = FanyImePipeEventType::KeyEvent;
                packet.client_id = client;
                packet.request_id = next_request++;
                packet.keycode = key == L' ' ? VK_SPACE : key - L'a' + L'A';
                packet.wch = key;
                if (key != L' ') raw += key;
                packet.pinyin_length = static_cast<int>(raw.size());
                wcscpy_s(packet.pinyin_string, raw.c_str());
                const auto start = std::chrono::steady_clock::now();
                main.Write(packet);
                FanyImeNamedpipeDataToTsf reply{};
                try { reply = replies.Read<FanyImeNamedpipeDataToTsf>(); }
                catch (const std::exception &error) { throw std::runtime_error(std::string(error.what()) + " key=" + std::to_string(key) + " sample=" + std::to_string(elapsed.size()) + " worker_error=" + std::to_string(drain.error.load())); }
                Require(reply.request_id == packet.request_id, "Key response correlation changed");
                elapsed.push_back(
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            }
            // Escape clears composition without a synchronous reply in the TSF protocol.
            FanyImeNamedpipeData cancel{};
            cancel.event_type = FanyImePipeEventType::KeyEvent;
            cancel.client_id = client;
            cancel.request_id = next_request++;
            cancel.keycode = VK_ESCAPE;
            main.Write(cancel);
        }
        Require(drain.error == ERROR_SUCCESS, "Worker reverse-pipe drain failed");
        const double mean = std::accumulate(elapsed.begin(), elapsed.end(), 0.0) / elapsed.size();
        std::sort(elapsed.begin(), elapsed.end());
        const auto percentile = [&](double q) { return elapsed[static_cast<size_t>(q * (elapsed.size() - 1))]; };
        std::cout << "{\"samples\":" << elapsed.size() << ",\"mean_ms\":" << mean << ",\"p50_ms\":" << percentile(.50)
                  << ",\"p95_ms\":" << percentile(.95) << ",\"p99_ms\":" << percentile(.99)
                  << ",\"max_ms\":" << elapsed.back() << "}\n";
    }
    activation.event_type = FanyImePipeEventType::ClientDeactivated;
    main.Write(activation);
}

int main(int argc, char **argv)
{
    try
    {
        if (argc == 3 && std::string(argv[1]) == "--latency")
        {
            const int repetitions = std::stoi(argv[2]);
            Require(repetitions > 0 && repetitions <= 100000, "Invalid repetition count");
            Probe(10, false, false, false, repetitions);
            return 0;
        }
        Probe(1, false, false);
        Probe(2, true, false);
        Probe(3, false, true);
        Probe(4, false, false); // reconnect after the rejected client
        Probe(5, false, false, true);
        std::cout << "Real Server: new client, legacy client, version rejection, "
                     "reconnect and optional shortcut capability passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
