#include "PluginSupervisor.hpp"

#include "PluginWire.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <thread>

#ifdef _WIN32
#  include <windows.h>
#else
#  include <csignal>
#  include <sys/prctl.h>
#  include <sys/types.h>
#  include <sys/wait.h>
#endif

using json = nlohmann::json;
using clock_t_ = std::chrono::steady_clock;

namespace ph {
namespace {

struct PendingCall {
    bool      done = false;
    RpcResult result;
};

struct Session {
    ph_socket sock = ph_invalid_socket;

#ifdef _WIN32
    HANDLE proc     = nullptr;
    HANDLE job      = nullptr;
    HANDLE stdin_wr = nullptr;
    DWORD  pid      = 0;
#else
    pid_t pid = 0;
#endif

    std::mutex              write_mu;
    std::atomic<bool>       closing{false};
    std::atomic<bool>       ended{false};
    std::string             end_reason; // guarded by the owning Impl's mutex when set from threads
    std::chrono::steady_clock::time_point last_pong = std::chrono::steady_clock::now();

    std::mutex                              pending_mu;
    std::condition_variable                 pending_cv;
    std::map<int, std::shared_ptr<PendingCall>> pending;
    int                                     next_id = 1;

    std::thread reader;
    std::thread watchdog;
    std::thread waiter;

    bool send_json(const json& frame)
    {
        const std::string payload = frame.dump();
        std::lock_guard<std::mutex> lock(write_mu);
        return send_frame(sock, payload);
    }

    void resolve_all(const RpcResult& result)
    {
        std::lock_guard<std::mutex> lock(pending_mu);
        for (auto& entry : pending) {
            if (!entry.second->done) {
                entry.second->done   = true;
                entry.second->result = result;
            }
        }
        pending.clear();
        pending_cv.notify_all();
    }
};

#ifdef _WIN32

std::wstring widen(const std::string& text)
{
    if (text.empty())
        return std::wstring();
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(static_cast<size_t>(size > 0 ? size - 1 : 0), L'\0');
    if (size > 1)
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), size);
    return out;
}

void close_handle(HANDLE& handle)
{
    if (handle != nullptr) {
        CloseHandle(handle);
        handle = nullptr;
    }
}

bool spawn_child(const PluginSpec& spec, uint16_t port, const std::string& token, Session& session,
                 std::string& err)
{
    const std::wstring exe = spec.exe.wstring();
    std::wstring       cmd = L"\"" + exe + L"\"";
    for (const auto& arg : spec.args)
        cmd += L" \"" + widen(arg) + L"\"";

    SECURITY_ATTRIBUTES sa{};
    sa.nLength        = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE stdin_rd = nullptr;
    HANDLE stdin_wr = nullptr;
    if (!CreatePipe(&stdin_rd, &stdin_wr, &sa, 0)) {
        err = "CreatePipe failed";
        return false;
    }
    SetHandleInformation(stdin_wr, HANDLE_FLAG_INHERIT, 0);

    // The child watches its stdin for EOF; when the host dies the write end closes and the child
    // exits on its own. This is the portable liveness signal that survives a host hard-kill.
    STARTUPINFOW si{};
    si.cb         = sizeof(si);
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdInput  = stdin_rd;
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError  = GetStdHandle(STD_ERROR_HANDLE);

    PROCESS_INFORMATION pi{};

    SetEnvironmentVariableW(L"PH_ENDPOINT", widen("127.0.0.1:" + std::to_string(port)).c_str());
    SetEnvironmentVariableW(L"PH_TOKEN", widen(token).c_str());
    SetEnvironmentVariableW(L"PH_PLUGIN_ID", widen(spec.id).c_str());

    const BOOL created = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr,
                                        nullptr, &si, &pi);
    CloseHandle(stdin_rd);
    if (!created) {
        close_handle(stdin_wr);
        err = "CreateProcess failed: " + std::to_string(GetLastError());
        return false;
    }

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags =
            JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        info.ProcessMemoryLimit = spec.max_memory_bytes;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
        if (!AssignProcessToJobObject(job, pi.hProcess)) {
            // Running inside someone else's job without nested-job support; keep going, the
            // stdin-EOF path still reaps the child.
            CloseHandle(job);
            job = nullptr;
        }
    }

    CloseHandle(pi.hThread);
    session.proc     = pi.hProcess;
    session.pid      = pi.dwProcessId;
    session.job      = job;
    session.stdin_wr = stdin_wr;
    return true;
}

void kill_child(Session& session, bool forced)
{
    if (session.proc == nullptr)
        return;
    if (forced) {
        TerminateProcess(session.proc, 1);
    } else if (session.job != nullptr) {
        // Closing the job kills the tree; used only when the graceful path already timed out.
        TerminateJobObject(session.job, 1);
    }
}

bool wait_child(Session& session, int timeout_ms)
{
    if (session.proc == nullptr)
        return true;
    return WaitForSingleObject(session.proc, timeout_ms < 0 ? INFINITE : DWORD(timeout_ms)) ==
           WAIT_OBJECT_0;
}

int child_exit_code(Session& session)
{
    DWORD code = 0;
    if (session.proc != nullptr && GetExitCodeProcess(session.proc, &code))
        return static_cast<int>(code);
    return -1;
}

#else // !_WIN32

bool spawn_child(const PluginSpec& spec, uint16_t port, const std::string& token, Session& session,
                 std::string& err)
{
    const pid_t pid = ::fork();
    if (pid < 0) {
        err = "fork failed";
        return false;
    }
    if (pid == 0) {
        ::setpgid(0, 0);
#ifdef __linux__
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
#endif
        ::setenv("PH_ENDPOINT", ("127.0.0.1:" + std::to_string(port)).c_str(), 1);
        ::setenv("PH_TOKEN", token.c_str(), 1);
        ::setenv("PH_PLUGIN_ID", spec.id.c_str(), 1);

        std::vector<std::string> argv_storage;
        argv_storage.push_back(spec.exe.string());
        for (const auto& arg : spec.args)
            argv_storage.push_back(arg);
        std::vector<char*> argv;
        for (auto& item : argv_storage)
            argv.push_back(item.data());
        argv.push_back(nullptr);

        ::execv(argv_storage.front().c_str(), argv.data());
        ::_exit(127);
    }
    session.pid = pid;
    return true;
}

void kill_child(Session& session, bool forced)
{
    (void) forced;
    if (session.pid > 0)
        ::kill(-session.pid, SIGKILL);
}

bool wait_child(Session& session, int timeout_ms)
{
    if (session.pid <= 0)
        return true;
    const int step = 20;
    for (int waited = 0; timeout_ms < 0 || waited <= timeout_ms; waited += step) {
        int status = 0;
        if (::waitpid(session.pid, &status, WNOHANG) == session.pid)
            return true;
#ifdef _WIN32
        Sleep(step);
#else
        ::usleep(step * 1000);
#endif
    }
    return false;
}

int child_exit_code(Session& session)
{
    return -1;
}

#endif

} // namespace

// ---------------------------------------------------------------------------------------------
// Supervisor::Impl
// ---------------------------------------------------------------------------------------------

struct Supervisor::Impl {
    PluginSpec spec;

    mutable std::mutex      m;
    std::condition_variable cv;

    State                          state = State::Stopped;
    std::shared_ptr<Session>       session;
    bool                           stopping = false;
    std::thread                    monitor;

    std::vector<clock_t_::time_point> crashes;
    int                               protocol_errors = 0;
    int                               restarts        = 0;
    std::string                       last_error;

    explicit Impl(PluginSpec s) : spec(std::move(s)) { crashes.reserve(16); }

    ~Impl() { stop(); }

    bool session_alive_locked() const { return session && !session->ended.load(); }

    void notify() { cv.notify_all(); }

    // -- crash accounting ---------------------------------------------------------------------

    void record_crash_locked(const std::string& reason)
    {
        const auto now = clock_t_::now();
        crashes.push_back(now);
        const auto window = std::chrono::seconds(spec.crash_window_s);
        crashes.erase(std::remove_if(crashes.begin(), crashes.end(),
                                     [&](const clock_t_::time_point& t) { return now - t > window; }),
                      crashes.end());
        last_error = reason;
    }

    bool crash_budget_exhausted_locked() const
    {
        return static_cast<int>(crashes.size()) >= spec.crash_limit;
    }

    // -- launch -------------------------------------------------------------------------------

    bool launch(std::string& err)
    {
        uint16_t port = 0;
        ph_socket listener = listen_loopback(port);
        if (listener == ph_invalid_socket) {
            err = "cannot bind loopback listener";
            return false;
        }

        auto fresh = std::make_shared<Session>();
        const std::string token = "ph-" + std::to_string(port) + "-" + spec.id;

        {
            std::lock_guard<std::mutex> lock(m);
            state = State::Starting;
        }

        if (!spawn_child(spec, port, token, *fresh, err)) {
            close_socket(listener);
            return false;
        }

        fresh->sock = accept_with_timeout(listener, spec.handshake_timeout_ms);
        close_socket(listener);
        if (fresh->sock == ph_invalid_socket) {
            err = "plugin did not connect back within handshake timeout";
            kill_child(*fresh, true);
            return false;
        }

        // Handshake: the child announces itself; a version or id mismatch is a hard failure.
        if (!select_readable(fresh->sock, spec.handshake_timeout_ms)) {
            err = "handshake frame timed out";
            kill_child(*fresh, true);
            return false;
        }
        std::string payload;
        if (!recv_frame(fresh->sock, payload, spec.max_frame_bytes)) {
            err = "handshake frame unreadable";
            kill_child(*fresh, true);
            return false;
        }
        try {
            const json hello = json::parse(payload);
            if (hello.value("kind", std::string()) != "hello") {
                err = "first frame is not hello";
                kill_child(*fresh, true);
                return false;
            }
            if (hello.value("api_version", 0) != spec.api_version) {
                err = "api_version mismatch: plugin " + std::to_string(hello.value("api_version", 0)) +
                      ", host " + std::to_string(spec.api_version);
                kill_child(*fresh, true);
                return false;
            }
            if (hello.value("plugin_id", std::string()) != spec.id) {
                err = "plugin_id mismatch";
                kill_child(*fresh, true);
                return false;
            }
            if (hello.value("token", std::string()) != token) {
                err = "token mismatch";
                kill_child(*fresh, true);
                return false;
            }
        } catch (const std::exception& e) {
            err = std::string("handshake parse error: ") + e.what();
            kill_child(*fresh, true);
            return false;
        }

        if (!fresh->send_json({{"kind", "hello.ack"}, {"ok", true}, {"api_version", spec.api_version}})) {
            err = "cannot send hello.ack";
            kill_child(*fresh, true);
            return false;
        }

        fresh->last_pong = clock_t_::now();
        {
            std::lock_guard<std::mutex> lock(m);
            session = fresh;
            state   = State::Ready;
        }

        Impl* self = this;
        fresh->reader   = std::thread([self, fresh] { self->reader_loop(fresh); });
        fresh->watchdog = std::thread([self, fresh] { self->watchdog_loop(fresh); });
        fresh->waiter   = std::thread([self, fresh] { self->waiter_loop(fresh); });
        return true;
    }

    // -- session threads ----------------------------------------------------------------------

    void finish_session(const std::shared_ptr<Session>& s, const std::string& reason)
    {
        bool first = !s->ended.exchange(true);
        if (first) {
            std::lock_guard<std::mutex> lock(m);
            if (s->end_reason.empty())
                s->end_reason = reason;
        }
        s->resolve_all(RpcResult{false, "null", kErrUnavailable, "plugin unavailable"});
        notify();
    }

    void reader_loop(const std::shared_ptr<Session>& s)
    {
        for (;;) {
            std::string payload;
            bool        oversized = false;
            if (!recv_frame(s->sock, payload, spec.max_frame_bytes, &oversized)) {
                if (oversized) {
                    {
                        std::lock_guard<std::mutex> lock(m);
                        ++protocol_errors;
                        last_error = "frame exceeds " + std::to_string(spec.max_frame_bytes) + " bytes";
                    }
                    finish_session(s, "protocol error: oversized frame");
                    return;
                }
                if (s->closing.load())
                    finish_session(s, "closed by host");
                else
                    finish_session(s, "connection lost");
                return;
            }

            json frame;
            try {
                frame = json::parse(payload);
            } catch (const std::exception&) {
                {
                    std::lock_guard<std::mutex> lock(m);
                    ++protocol_errors;
                    last_error = "invalid JSON frame from plugin";
                }
                finish_session(s, "protocol error: invalid JSON");
                return;
            }

            const std::string kind = frame.value("kind", std::string());
            if (kind == "pong") {
                s->last_pong = clock_t_::now();
            } else if (kind == "rpc.result") {
                const int id = frame.value("id", -1);
                std::shared_ptr<PendingCall> call;
                {
                    std::lock_guard<std::mutex> lock(s->pending_mu);
                    auto it = s->pending.find(id);
                    if (it != s->pending.end()) {
                        call = it->second;
                        s->pending.erase(it);
                    }
                }
                if (call) {
                    RpcResult result;
                    result.ok = frame.value("ok", false);
                    if (result.ok) {
                        result.data = frame.contains("data") ? frame["data"].dump() : "null";
                    } else {
                        const json err = frame.value("error", json::object());
                        result.code    = err.value("code", kErrUnavailable);
                        result.message = err.value("message", std::string("plugin error"));
                    }
                    {
                        std::lock_guard<std::mutex> lock(s->pending_mu);
                        call->done   = true;
                        call->result = result;
                    }
                    s->pending_cv.notify_all();
                }
            }
            // Other kinds (log, event, notify) are ignored at P0.
        }
    }

    void watchdog_loop(const std::shared_ptr<Session>& s)
    {
        const int tick = std::max(20, spec.ping_interval_ms / 4);
        auto      next_ping = clock_t_::now();

        for (;;) {
            for (int waited = 0; waited < tick; waited += 10) {
                if (s->closing.load() || s->ended.load())
                    return;
#ifndef _WIN32
                ::usleep(10 * 1000);
#else
                Sleep(10);
#endif
            }
            if (s->closing.load() || s->ended.load())
                return;

            const auto now = clock_t_::now();
            if (now >= next_ping) {
                next_ping = now + std::chrono::milliseconds(spec.ping_interval_ms);
                if (!s->send_json({{"kind", "ping"}, {"t", static_cast<long long>(
                                                                  std::chrono::duration_cast<std::chrono::milliseconds>(
                                                                      now.time_since_epoch())
                                                                      .count())}})) {
                    finish_session(s, "ping send failed");
                    return;
                }
            }

            const auto silence = std::chrono::duration_cast<std::chrono::milliseconds>(now - s->last_pong);
            if (silence.count() > static_cast<long long>(spec.ping_interval_ms) * spec.ping_miss_limit) {
                {
                    std::lock_guard<std::mutex> lock(m);
                    state      = State::Hung;
                    last_error = "watchdog: no pong for " + std::to_string(silence.count()) + " ms";
                }
                s->resolve_all(RpcResult{false, "null", kErrTimeout, "plugin hung"});
                kill_child(*s, true);
                finish_session(s, "hung: killed by watchdog");
                return;
            }
        }
    }

    void waiter_loop(const std::shared_ptr<Session>& s)
    {
        wait_child(*s, -1);
        const int code = child_exit_code(*s);
        finish_session(s, "process exited with code " + std::to_string(code));
    }

    // -- teardown -----------------------------------------------------------------------------

    void teardown_session(const std::shared_ptr<Session>& s, bool graceful)
    {
        if (!s)
            return;

        if (graceful && !s->ended.load()) {
            s->send_json({{"kind", "ctrl"}, {"evt", "exit"}});
            if (!wait_child(*s, spec.exit_grace_ms))
                kill_child(*s, true);
        }
        if (!s->ended.load())
            kill_child(*s, true);

        s->closing = true;
        shutdown_socket(s->sock);

        wait_child(*s, 3000);
        if (s->reader.joinable())
            s->reader.join();
        if (s->watchdog.joinable())
            s->watchdog.join();
        if (s->waiter.joinable())
            s->waiter.join();

        close_socket(s->sock);
        s->sock = ph_invalid_socket;

#ifdef _WIN32
        close_handle(s->stdin_wr);
        close_handle(s->proc);
        close_handle(s->job);
#endif
    }

    // -- monitor ------------------------------------------------------------------------------

    void monitor_loop()
    {
        for (;;) {
            std::shared_ptr<Session> ended_session;
            {
                std::unique_lock<std::mutex> lock(m);
                cv.wait(lock, [&] {
                    return stopping || (session && session->ended.load());
                });
                if (stopping)
                    return;
                ended_session = session;
            }

            const std::string reason = ended_session->end_reason;
            teardown_session(ended_session, false);

            bool disabled = false;
            int  delay    = 0;
            {
                std::lock_guard<std::mutex> lock(m);
                if (session == ended_session)
                    session.reset();
                record_crash_locked(reason);
                if (crash_budget_exhausted_locked()) {
                    state      = State::Disabled;
                    last_error = "crash budget exhausted (" + std::to_string(crashes.size()) +
                                 " in " + std::to_string(spec.crash_window_s) + "s); last: " + reason;
                    disabled = true;
                } else {
                    state = State::Crashed;
                    const size_t index = std::min(crashes.size() ? crashes.size() - 1 : 0,
                                                  spec.backoff_ms.empty() ? size_t(0)
                                                                          : spec.backoff_ms.size() - 1);
                    delay = spec.backoff_ms.empty() ? 0 : spec.backoff_ms[index];
                    ++restarts;
                }
            }
            if (disabled)
                return;

            // Interruptible backoff.
            {
                std::unique_lock<std::mutex> lock(m);
                if (cv.wait_for(lock, std::chrono::milliseconds(delay), [&] { return stopping; }))
                    return;
            }

            std::string err;
            if (!launch(err)) {
                std::lock_guard<std::mutex> lock(m);
                record_crash_locked("launch failed: " + err);
                if (crash_budget_exhausted_locked()) {
                    state      = State::Disabled;
                    last_error = "crash budget exhausted; last: " + err;
                    return;
                }
                state = State::Crashed;
                ++restarts;
            }
        }
    }

    // -- public ops ---------------------------------------------------------------------------

    bool start(std::string* err)
    {
        {
            std::lock_guard<std::mutex> lock(m);
            if (state == State::Ready || state == State::Starting)
                return true;
            stopping = false;
            crashes.clear();
            restarts        = 0;
            protocol_errors = 0;
            last_error.clear();
        }

        std::string local_err;
        if (!launch(local_err)) {
            {
                std::lock_guard<std::mutex> lock(m);
                state = State::Crashed;
                record_crash_locked("launch failed: " + local_err);
                last_error = "launch failed: " + local_err;
            }
            if (err != nullptr)
                *err = local_err;
            return false;
        }

        if (monitor.joinable())
            monitor.join();
        monitor = std::thread([this] { monitor_loop(); });
        return true;
    }

    void stop()
    {
        std::shared_ptr<Session> s;
        {
            std::lock_guard<std::mutex> lock(m);
            if (state == State::Stopped && !monitor.joinable())
                return;
            stopping = true;
            state    = State::Stopped;
            s        = session;
            session.reset();
        }
        notify();
        if (monitor.joinable())
            monitor.join();
        teardown_session(s, true);
    }

    RpcResult call(const std::string& method, const std::string& args_json, int timeout_ms)
    {
        std::shared_ptr<Session> s;
        {
            std::lock_guard<std::mutex> lock(m);
            if (state != State::Ready || !session || session->ended.load())
                return RpcResult{false, "null", kErrNotReady, "plugin not ready"};
            s = session;
        }

        json args;
        try {
            args = args_json.empty() ? json(nullptr) : json::parse(args_json);
        } catch (const std::exception& e) {
            return RpcResult{false, "null", kErrProtocol, std::string("bad args json: ") + e.what()};
        }

        auto call_state = std::make_shared<PendingCall>();
        int  id         = 0;
        {
            std::lock_guard<std::mutex> lock(s->pending_mu);
            id = s->next_id++;
            s->pending[id] = call_state;
        }

        if (!s->send_json({{"kind", "rpc"}, {"id", id}, {"method", method}, {"args", args}})) {
            std::lock_guard<std::mutex> lock(s->pending_mu);
            s->pending.erase(id);
            return RpcResult{false, "null", kErrUnavailable, "send failed"};
        }

        const int wait_ms = timeout_ms < 0 ? spec.rpc_timeout_ms : timeout_ms;
        std::unique_lock<std::mutex> lock(s->pending_mu);
        const bool finished = s->pending_cv.wait_for(lock, std::chrono::milliseconds(wait_ms),
                                                     [&] { return call_state->done; });
        if (!finished) {
            s->pending.erase(id);
            return RpcResult{false, "null", kErrTimeout, "rpc timeout after " + std::to_string(wait_ms) + " ms"};
        }
        return call_state->result;
    }

    State state_snapshot() const
    {
        std::lock_guard<std::mutex> lock(m);
        return state;
    }

    std::string status_json() const
    {
        std::lock_guard<std::mutex> lock(m);
        json out{
            {"id", spec.id},
            {"state", to_string(state)},
            {"crashes", crashes.size()},
            {"restarts", restarts},
            {"protocol_errors", protocol_errors},
            {"last_error", last_error},
        };
        return out.dump();
    }
};

const char* to_string(State state)
{
    switch (state) {
    case State::Stopped: return "stopped";
    case State::Starting: return "starting";
    case State::Ready: return "ready";
    case State::Hung: return "hung";
    case State::Crashed: return "crashed";
    case State::Disabled: return "disabled";
    }
    return "unknown";
}

Supervisor::Supervisor(PluginSpec spec) : m_impl(new Impl(std::move(spec))) {}
Supervisor::~Supervisor() = default;

bool Supervisor::start(std::string* err) { return m_impl->start(err); }
void Supervisor::stop() { m_impl->stop(); }
RpcResult Supervisor::call(const std::string& method, const std::string& args_json, int timeout_ms)
{
    return m_impl->call(method, args_json, timeout_ms);
}
State Supervisor::state() const { return m_impl->state_snapshot(); }
std::string Supervisor::status_json() const { return m_impl->status_json(); }

int Supervisor::crash_count() const
{
    std::lock_guard<std::mutex> lock(m_impl->m);
    return static_cast<int>(m_impl->crashes.size());
}
int Supervisor::protocol_errors() const
{
    std::lock_guard<std::mutex> lock(m_impl->m);
    return m_impl->protocol_errors;
}
std::string Supervisor::last_error() const
{
    std::lock_guard<std::mutex> lock(m_impl->m);
    return m_impl->last_error;
}

} // namespace ph
