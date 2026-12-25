// Fault-injection plugin used by plugin_smoke. Every failure mode the supervisor claims to survive
// has a switch here, so the guarantees in docs/HLSD/plugin-process-ui-bridge.md §8.1 can be checked
// against a real process instead of a mock.
//
// Modes (--mode=...):
//   echo          reply to every rpc with its args
//   crash         exit(3) on rpc "crash"
//   hang          busy-loop without answering on rpc "hang" (watchdog bait, also stops ponging)
//   badframe      send a well-framed but invalid JSON payload, then keep running
//   bigframe      announce a 20 MiB frame and die
//   slow          answer every rpc from a worker thread after 600 ms (caller-timeout bait while
//                 the frame loop keeps answering pings, i.e. a well-behaved long-running plugin)
//   startup_fail  exit(3) before connecting
//
// The process also dies on stdin EOF, which is what happens when the host is killed hard.

#include "PluginWire.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#  include <io.h>
#  define ph_read _read
#  define ph_exit _exit
#else
#  include <unistd.h>
#  define ph_read ::read
#  define ph_exit ::_exit
#endif

using json = nlohmann::json;
using namespace ph;

namespace {

ph_socket   g_sock = ph_invalid_socket;
std::mutex  g_write_mu;

std::string g_mode = "echo";

void log_line(const std::string& text)
{
    std::fprintf(stderr, "[chaos %s] %s\n", g_mode.c_str(), text.c_str());
    std::fflush(stderr);
}

// Frames are written from the loop and from worker threads, so every write takes the lock.
bool emit(const json& frame)
{
    std::lock_guard<std::mutex> lock(g_write_mu);
    return send_frame(g_sock, frame.dump());
}

void emit_result(int id, const json& data)
{
    emit(json{{"kind", "rpc.result"}, {"id", id}, {"ok", true}, {"data", data}});
}

std::string get_mode(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg.rfind("--mode=", 0) == 0)
            return arg.substr(7);
    }
    return "echo";
}

// The host may die at any moment; when the write end of our stdin closes we must leave on our own,
// no matter what the rpc loop is doing.
void watch_stdin_for_hangup()
{
    char buffer[64];
    for (;;) {
        const int got = ph_read(0, buffer, sizeof(buffer));
        if (got <= 0) {
            log_line("stdin closed, exiting");
            ph_exit(0);
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
    g_mode = get_mode(argc, argv);

    if (g_mode == "startup_fail")
        return 3;

    const char* endpoint_env = std::getenv("PH_ENDPOINT");
    const char* token_env    = std::getenv("PH_TOKEN");
    const char* id_env       = std::getenv("PH_PLUGIN_ID");
    if (endpoint_env == nullptr || token_env == nullptr) {
        log_line("missing PH_ENDPOINT/PH_TOKEN");
        return 2;
    }

    const std::string endpoint = endpoint_env;
    const size_t      colon    = endpoint.rfind(':');
    const uint16_t    port     = colon == std::string::npos
                                     ? 0
                                     : static_cast<uint16_t>(std::atoi(endpoint.c_str() + colon + 1));
    if (port == 0) {
        log_line("bad PH_ENDPOINT");
        return 2;
    }

    g_sock = connect_loopback(port, 3000);
    if (g_sock == ph_invalid_socket) {
        log_line("cannot connect back to host");
        return 2;
    }

    if (!emit({{"kind", "hello"},
               {"plugin_id", id_env != nullptr ? id_env : ""},
               {"token", token_env},
               {"api_version", 1},
               {"mode", g_mode}})) {
        log_line("cannot send hello");
        return 2;
    }

    // The host sends hello.ack only after it accepted our hello.
    std::string ack;
    if (!select_readable(g_sock, 5000) || !recv_frame(g_sock, ack, kMaxFrameBytes)) {
        log_line("no hello.ack");
        return 2;
    }

    std::thread(watch_stdin_for_hangup).detach();

    for (;;) {
        if (!select_readable(g_sock, 1000))
            continue;

        std::string payload;
        if (!recv_frame(g_sock, payload, kMaxFrameBytes)) {
            log_line("connection closed by host");
            return 0;
        }

        json frame;
        try {
            frame = json::parse(payload);
        } catch (const std::exception&) {
            log_line("host sent invalid JSON");
            return 0;
        }

        const std::string kind = frame.value("kind", std::string());

        if (kind == "ping") {
            emit({{"kind", "pong"}, {"t", frame.value("t", 0)}});
            continue;
        }
        if (kind == "ctrl") {
            if (frame.value("evt", std::string()) == "exit")
                return 0;
            continue;
        }
        if (kind != "rpc")
            continue;

        const int         id     = frame.value("id", -1);
        const std::string method = frame.value("method", std::string());
        const json        args   = frame.value("args", json(nullptr));

        if (method == "crash") {
            log_line("crash requested");
            ph_exit(3);
        }
        if (method == "hang") {
            log_line("hang requested");
            for (;;)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (method == "badframe") {
            log_line("sending invalid JSON frame");
            {
                std::lock_guard<std::mutex> lock(g_write_mu);
                send_frame(g_sock, "{ this is not json");
            }
            continue;
        }
        if (method == "bigframe") {
            log_line("announcing oversized frame");
            const unsigned char header[4] = {0x01, 0x40, 0x00, 0x00}; // 20 MiB
            {
                std::lock_guard<std::mutex> lock(g_write_mu);
                send_all(g_sock, reinterpret_cast<const char*>(header), sizeof(header));
            }
            ph_exit(0);
        }
        if (g_mode == "slow" || method == "slow") {
            // A slow handler runs on a worker so the frame loop keeps answering pings: this is the
            // "long call, healthy plugin" case, not the hang case.
            std::thread([id] {
                std::this_thread::sleep_for(std::chrono::milliseconds(600));
                emit_result(id, json{{"slept", 600}});
            }).detach();
            continue;
        }
        emit_result(id, args);
    }
}
