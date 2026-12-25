// Out-of-process plugin supervision: spawn, handshake, watchdog, RPC, restart policy.
//
// This is the P0 foundation described in docs/HLSD/plugin-process-ui-bridge.md §8.1. It owns one
// child process at a time and guarantees the properties the host relies on:
//
//   * every call has a deadline, and a deadline expires the call, not the process;
//   * a hung child is killed by the watchdog and restarted under the backoff policy;
//   * repeated crashes inside a window disable the plugin instead of looping forever;
//   * no path lets a misbehaving plugin block the caller indefinitely.

#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace ph {

enum class State {
    Stopped,  // never started, or stopped by the host
    Starting, // child spawned, handshake in flight
    Ready,    // handshake done, calls accepted
    Hung,     // watchdog declared the child unresponsive; kill in progress
    Crashed,  // child exited or the connection died
    Disabled, // crash budget exhausted; requires an explicit restart by the user
};

const char* to_string(State state);

struct PluginSpec {
    std::string           id                 = "plugin";
    std::filesystem::path exe;
    std::vector<std::string> args;
    int                   api_version        = 1;
    int                   handshake_timeout_ms = 5000;
    int                   rpc_timeout_ms     = 10000;
    int                   ping_interval_ms   = 2000;
    int                   ping_miss_limit    = 3;
    int                   crash_limit        = 3;
    int                   crash_window_s     = 3600;
    // Delay before each restart attempt; the last entry repeats.
    std::vector<int>      backoff_ms         = {2000, 8000, 30000};
    int                   exit_grace_ms      = 3000;
    size_t                max_frame_bytes    = 8u << 20;
    size_t                max_memory_bytes   = 512ull << 20; // enforced where the OS allows it
};

struct RpcResult {
    bool        ok = false;
    std::string data = "null"; // JSON text of the result payload
    int         code = 0;      // 0 when ok; negative JSON-RPC style code otherwise
    std::string message;
};

// Error codes used by this layer. They mirror the slicer_rpc vocabulary on purpose.
constexpr int kErrNotReady       = -32000;
constexpr int kErrUnavailable    = -32001;
constexpr int kErrProtocol       = -32002;
constexpr int kErrTimeout        = -32006;

class Supervisor {
public:
    explicit Supervisor(PluginSpec spec);
    ~Supervisor();

    Supervisor(const Supervisor&)            = delete;
    Supervisor& operator=(const Supervisor&) = delete;

    // Spawns the child and completes the handshake synchronously. Returns false with `err` set
    // when the first attempt fails; the supervisor stays in Crashed/Disabled in that case.
    bool start(std::string* err = nullptr);

    // Graceful stop with escalation: ctrl exit -> grace -> terminate -> kill.
    void stop();

    // Sends an RPC and waits for the reply. `args_json` and the returned `data` are JSON text.
    // `timeout_ms < 0` uses the spec timeout.
    RpcResult call(const std::string& method, const std::string& args_json, int timeout_ms = -1);

    State       state() const;
    std::string status_json() const;

    int         crash_count() const;
    int         protocol_errors() const;
    std::string last_error() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace ph
