// Drives PluginSupervisor through the failure modes it promises to survive. This is the executable
// form of docs/HLSD/plugin-process-ui-bridge.md §8.1: if a scenario here regresses, the stability
// claim for out-of-process plugins is no longer true.
//
// Usage: plugin_smoke [path-to-chaos_plugin]

#include "PluginSupervisor.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

using namespace std::chrono_literals;

namespace {

int g_failures = 0;
int g_checks   = 0;

void check(bool condition, const std::string& what)
{
    ++g_checks;
    if (condition) {
        std::printf("    ok    %s\n", what.c_str());
    } else {
        std::printf("    FAIL  %s\n", what.c_str());
        ++g_failures;
    }
}

ph::PluginSpec make_spec(const std::filesystem::path& exe, const std::string& mode)
{
    ph::PluginSpec spec;
    spec.id                  = "chaos-" + mode;
    spec.exe                 = exe;
    spec.args                = {"--mode=" + mode};
    spec.handshake_timeout_ms = 3000;
    spec.rpc_timeout_ms      = 1500;
    spec.ping_interval_ms    = 150;
    spec.ping_miss_limit     = 3;
    spec.exit_grace_ms       = 500;
    spec.crash_window_s      = 60;
    spec.crash_limit         = 3;
    spec.backoff_ms          = {100, 150, 200};
    return spec;
}

bool wait_for(const std::function<bool()>& predicate, int timeout_ms)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate())
            return true;
        std::this_thread::sleep_for(25ms);
    }
    return predicate();
}

// Crashes are processed asynchronously by the monitor thread, so a crash must be waited for by
// count, not by "is it ready yet" (it is still ready for a few microseconds after the call fails).
bool wait_for_crash_and_ready(ph::Supervisor& sup, int crashes)
{
    return wait_for([&] {
        return sup.crash_count() >= crashes && sup.state() == ph::State::Ready;
    }, 8000);
}

void scenario_echo(const std::filesystem::path& exe)
{
    std::printf("[echo] handshake and one round trip\n");
    ph::Supervisor sup(make_spec(exe, "echo"));

    std::string err;
    check(sup.start(&err), "start(): " + err);
    check(sup.state() == ph::State::Ready, "state is ready");

    const ph::RpcResult r = sup.call("echo", R"({"v":1,"text":"hi"})");
    check(r.ok, "echo replied: " + r.message);
    check(r.data.find("\"hi\"") != std::string::npos, "payload survived the wire: " + r.data);

    sup.stop();
    check(sup.state() == ph::State::Stopped, "state is stopped after stop()");
}

void scenario_crash_restart(const std::filesystem::path& exe)
{
    std::printf("[crash] plugin dies, supervisor restarts it\n");
    ph::Supervisor sup(make_spec(exe, "crash"));

    std::string err;
    check(sup.start(&err), "start(): " + err);

    const ph::RpcResult r = sup.call("crash", "null");
    check(!r.ok, "the crashing call fails instead of hanging");

    check(wait_for_crash_and_ready(sup, 1), "supervisor brought the plugin back to ready");
    check(sup.crash_count() >= 1, "crash counted: " + std::to_string(sup.crash_count()));

    const ph::RpcResult again = sup.call("echo", R"({"v":2})");
    check(again.ok, "the restarted plugin serves calls: " + again.message);

    sup.stop();
}

void scenario_meltdown(const std::filesystem::path& exe)
{
    std::printf("[meltdown] repeated crashes disable the plugin instead of looping\n");
    ph::PluginSpec spec = make_spec(exe, "crash");
    spec.crash_limit    = 2;
    ph::Supervisor sup(spec);

    std::string err;
    check(sup.start(&err), "start(): " + err);

    check(!sup.call("crash", "null").ok, "first crash fails the call");
    check(wait_for_crash_and_ready(sup, 1), "restarted after first crash");

    check(!sup.call("crash", "null").ok, "second crash fails the call");
    check(wait_for([&] { return sup.state() == ph::State::Disabled; }, 8000),
          "plugin disabled after exceeding the crash budget");
    check(sup.status_json().find("\"disabled\"") != std::string::npos, "status reports disabled");

    sup.stop();
}

void scenario_hang(const std::filesystem::path& exe)
{
    std::printf("[hang] watchdog kills an unresponsive plugin\n");
    ph::Supervisor sup(make_spec(exe, "hang"));

    std::string err;
    check(sup.start(&err), "start(): " + err);

    const auto t0 = std::chrono::steady_clock::now();
    const ph::RpcResult r = sup.call("hang", "null", 5000);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - t0)
                             .count();
    check(!r.ok, "the call into a hung plugin fails: " + r.message);
    check(elapsed < 3000, "caller was released early by the watchdog (" + std::to_string(elapsed) + " ms)");
    check(wait_for([&] { return sup.crash_count() >= 1; }, 5000), "watchdog kill recorded as a crash");

    sup.stop();
}

void scenario_badframe(const std::filesystem::path& exe)
{
    std::printf("[badframe] invalid JSON ends the session and counts as a protocol error\n");
    ph::Supervisor sup(make_spec(exe, "badframe"));

    std::string err;
    check(sup.start(&err), "start(): " + err);

    const ph::RpcResult r = sup.call("badframe", "null", 4000);
    check(!r.ok, "the call does not succeed");

    check(wait_for([&] { return sup.protocol_errors() >= 1; }, 5000),
          "protocol error recorded: " + std::to_string(sup.protocol_errors()));
    check(wait_for([&] { return sup.state() == ph::State::Ready; }, 8000), "plugin restarted afterwards");

    sup.stop();
}

void scenario_bigframe(const std::filesystem::path& exe)
{
    std::printf("[bigframe] oversized frame is rejected without reading it\n");
    ph::Supervisor sup(make_spec(exe, "bigframe"));

    std::string err;
    check(sup.start(&err), "start(): " + err);

    const ph::RpcResult r = sup.call("bigframe", "null", 4000);
    check(!r.ok, "the call does not succeed");
    check(wait_for([&] { return sup.protocol_errors() >= 1; }, 5000), "oversized frame counted");

    sup.stop();
}

void scenario_slow(const std::filesystem::path& exe)
{
    std::printf("[slow] caller timeout does not cost the plugin its life\n");
    ph::Supervisor sup(make_spec(exe, "slow"));

    std::string err;
    check(sup.start(&err), "start(): " + err);

    const ph::RpcResult r = sup.call("slow", "null", 200);
    check(!r.ok, "the slow call times out");
    check(r.code == ph::kErrTimeout, "timeout reported as kErrTimeout");

    std::this_thread::sleep_for(800ms);
    check(sup.state() == ph::State::Ready, "plugin still ready after a timeout");
    check(sup.crash_count() == 0, "no crash recorded for a timeout");

    const ph::RpcResult next = sup.call("echo", R"({"v":3})", 3000);
    check(next.ok, "the plugin answers the next call: " + next.message);

    sup.stop();
}

} // namespace

int main(int argc, char** argv)
{
    std::filesystem::path exe;
    if (argc > 1) {
        exe = argv[1];
    } else {
        exe = std::filesystem::path(argv[0]).parent_path() / "chaos_plugin.exe";
    }
    if (!std::filesystem::exists(exe)) {
        std::printf("chaos plugin not found at %s\n", exe.string().c_str());
        return 2;
    }
    std::printf("using chaos plugin: %s\n\n", exe.string().c_str());

    scenario_echo(exe);
    scenario_crash_restart(exe);
    scenario_meltdown(exe);
    scenario_hang(exe);
    scenario_badframe(exe);
    scenario_bigframe(exe);
    scenario_slow(exe);

    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
