// Verifies the capability layer without the application: registry semantics, the utility group
// (including durable and protected secrets), the HTTP group against a real loopback server, thread
// affinity, and the "declared but not implemented" behaviour of app-facing capabilities.
//
// Usage: capability_smoke

#include "CapabilityRegistry.hpp"
#include "HostPort.hpp"
#include "HttpClient.hpp"
#include "PluginWire.hpp"
#include "SettingsStore.hpp"
#include "capabilities/AppFaceCaps.hpp"
#include "capabilities/HttpCaps.hpp"
#include "capabilities/UtilityCaps.hpp"
#include "download/DownloadProtocol.hpp"
#include "util/Base64.hpp"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace ph;
using json = nlohmann::json;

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

// --- a minimal HTTP/1.1 server, just enough to exercise the client ------------------------------

class TestServer {
public:
    TestServer() = default;
    ~TestServer() { stop(); }

    bool start()
    {
        m_listener = listen_loopback(m_port);
        if (m_listener == ph_invalid_socket)
            return false;
        m_thread = std::thread([this] { loop(); });
        return true;
    }

    void stop()
    {
        m_stopping = true;
        if (m_thread.joinable())
            m_thread.join();
        close_socket(m_listener);
        m_listener = ph_invalid_socket;
    }

    uint16_t port() const { return m_port; }

    // Recorded so the download-protocol scenario can assert what actually went over the wire.
    std::string last_authorization() const
    {
        std::lock_guard<std::mutex> lock(m_record_mutex);
        return m_last_authorization;
    }
    std::string last_body() const
    {
        std::lock_guard<std::mutex> lock(m_record_mutex);
        return m_last_body;
    }

private:
    void loop()
    {
        while (!m_stopping) {
            const ph_socket client = accept_with_timeout(m_listener, 200);
            if (client == ph_invalid_socket)
                continue;
            serve(client);
            close_socket(client);
        }
    }

    static std::string header_value(const std::string& head, const std::string& name)
    {
        const std::string needle = name + ":";
        size_t pos = 0;
        while ((pos = head.find(needle, pos)) != std::string::npos) {
            size_t value_end = head.find("\r\n", pos);
            std::string value = head.substr(pos + needle.size(), value_end - pos - needle.size());
            while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
                value.erase(value.begin());
            return value;
        }
        return {};
    }

    void serve(ph_socket client)
    {
        std::string request;
        char        buffer[4096];
        while (request.find("\r\n\r\n") == std::string::npos) {
            if (!select_readable(client, 2000))
                return;
            const int got = ::recv(client, buffer, sizeof(buffer), 0);
            if (got <= 0)
                return;
            request.append(buffer, static_cast<size_t>(got));
        }

        const std::string head  = request.substr(0, request.find("\r\n\r\n"));
        const std::string line  = head.substr(0, head.find("\r\n"));
        std::string       method, path;
        {
            const size_t first = line.find(' ');
            const size_t last  = line.rfind(' ');
            method = line.substr(0, first);
            path   = line.substr(first + 1, last - first - 1);
        }

        size_t body_len = 0;
        if (const std::string value = header_value(head, "Content-Length"); !value.empty())
            body_len = static_cast<size_t>(std::stoul(value));
        std::string body = request.substr(request.find("\r\n\r\n") + 4);
        while (body.size() < body_len) {
            if (!select_readable(client, 2000))
                break;
            const int got = ::recv(client, buffer, sizeof(buffer), 0);
            if (got <= 0)
                break;
            body.append(buffer, static_cast<size_t>(got));
        }

        std::string status = "200 OK";
        std::string payload;
        if (path == "/hello") {
            payload = "hello";
        } else if (path == "/echo") {
            payload = method + ":" + body;
        } else if (path == "/resolve") {
            payload = json{{"data", "http://127.0.0.1:" + std::to_string(m_port) + "/file.txt"}}
                          .dump();
        } else if (path == "/big") {
            payload.assign(8u << 20, 'x');
        } else {
            status  = "404 Not Found";
            payload = "missing";
        }

        {
            std::lock_guard<std::mutex> lock(m_record_mutex);
            m_last_authorization = header_value(head, "Authorization");
            m_last_body          = body;
        }

        std::string response = "HTTP/1.1 " + status + "\r\nContent-Length: " +
                               std::to_string(payload.size()) +
                               "\r\nContent-Type: text/plain\r\nConnection: close\r\n\r\n" + payload;
        send_all(client, response.data(), response.size());
    }

    ph_socket         m_listener = ph_invalid_socket;
    uint16_t          m_port     = 0;
    std::thread       m_thread;
    std::atomic<bool> m_stopping{false};
    mutable std::mutex m_record_mutex;
    std::string        m_last_authorization;
    std::string        m_last_body;
};

// --- scenarios ---------------------------------------------------------------------------------

void scenario_registry()
{
    std::printf("[registry] names, duplicates and unknown capabilities\n");
    CapabilityRegistry registry;

    registry.add({"data.test.value", Face::Data, ThreadAffinity::Any, false, "fixed value", {},
                  [](const std::string&) { return rpc_ok("42"); }});

    const RpcResult ok = registry.call("data.test.value", "null");
    check(ok.ok && ok.data == "42", "local capability runs");

    const RpcResult missing = registry.call("data.test.nope", "null");
    check(missing.code == kErrNoMethod, "unknown capability is kErrNoMethod");

    bool threw = false;
    try {
        registry.add({"data.test.value", Face::Data, ThreadAffinity::Any, false, "dup", {}, nullptr});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    check(threw, "duplicate registration throws");

    const std::string described = registry.describe_json();
    check(described.find("data.test.value") != std::string::npos, "describe lists the capability");
    check(described.find("\"face\":\"data\"") != std::string::npos, "describe carries the face");
}

void scenario_utility(const std::filesystem::path& dir)
{
    std::printf("[utility] environment, paths and login state\n");
    const auto file = dir / "settings.json";
    std::filesystem::remove(file);

    SettingsStore store(file);
    check(store.load(), "empty store loads");
    check(store.secret_protection() == "dpapi" || store.secret_protection() == "none",
          "secret protection level is reported as " + store.secret_protection());

    CapabilityRegistry registry;
    UtilityContext context;
    context.settings        = &store;
    context.app_name        = "OrcaSlicerPluginTest";
    context.slic3r_version  = "2.5.4";
    context.app_version     = "2.5.4";
    context.app_version_code = 25400;
    register_utility_capabilities(registry, context);

    const RpcResult versions = registry.call("data.app.versions", "null");
    check(versions.ok && versions.data.find("2.5.4") != std::string::npos, "versions reported");

    check(registry.call("data.env.china", "null").data == "false", "Global region is not china env");
    store.set("region", "CN");
    check(registry.call("data.env.china", "null").data == "true", "regional deployment is china env");

    const RpcResult temp = registry.call("data.paths.temp", "null");
    check(temp.ok && std::filesystem::exists(json::parse(temp.data).get<std::string>()),
          "temp dir exists");

    const std::string download_dir = (dir / "downloads").string();
    const RpcResult  set_download =
        registry.call("command.paths.set_download_path", json{{"path", download_dir}}.dump());
    check(set_download.ok, "download path set");
    check(registry.call("data.paths.download", "null").data.find("downloads") != std::string::npos,
          "download path reads back");

    // Durability: a second store instance sees the same value (the old plugin kept it in a member).
    SettingsStore reopened(file);
    check(reopened.load(), "reopened store loads");
    check(reopened.get("download_path") == download_dir, "download path survived a reload");

    const RpcResult bad = registry.call("command.paths.set_download_path", "{}");
    check(bad.code == kErrInvalidParams, "missing argument is kErrInvalidParams");

    check(registry.call("command.user.set_token", json{{"token", "abc123"}}.dump()).ok,
          "token stored");
    check(reopened.load() && reopened.get_secret("user/login_token") == "abc123",
          "token reads back through the secret store");
    check(registry.call("data.user.auto_login", "null").data == "true",
          "storing a token enables auto login");

    check(registry.call("command.user.set_credentials",
                        json{{"username", "u"}, {"password", "p"}}.dump())
              .ok,
          "credentials stored");
    const RpcResult creds = registry.call("data.user.credentials", "null");
    check(creds.data.find("\"u\"") != std::string::npos && creds.data.find("\"p\"") != std::string::npos,
          "credentials read back");

    check(registry.call("command.user.clear_login", "null").ok, "clear_login succeeds");
    check(registry.call("data.user.token", "null").data == "\"\"", "token cleared");
    check(registry.call("data.user.auto_login", "null").data == "false", "auto login cleared");
    check(registry.call("data.user.credentials", "null").data.find("\"u\"") == std::string::npos,
          "credentials cleared");

    // The file must never contain the plaintext secret.
    {
        std::string raw;
        {
            std::FILE* file_handle = std::fopen(file.string().c_str(), "rb");
            if (file_handle != nullptr) {
                char chunk[4096];
                size_t got = 0;
                while ((got = std::fread(chunk, 1, sizeof(chunk), file_handle)) > 0)
                    raw.append(chunk, got);
                std::fclose(file_handle);
            }
        }
        check(!raw.empty() && raw.find("abc123") == std::string::npos,
              "stored file does not contain the plaintext token");
    }
}

void scenario_http()
{
    std::printf("[http] real requests against a loopback server\n");
    TestServer server;
    check(server.start(), "test server started");
    if (server.port() == 0)
        return;

    const std::string base = "http://127.0.0.1:" + std::to_string(server.port());
    HttpClient        client;
    CapabilityRegistry registry;
    register_http_capabilities(registry, client);

    const RpcResult get = registry.call("command.http.get", json{{"url", base + "/hello"}}.dump());
    check(get.ok, "GET succeeded: " + get.message);
    const json get_json = json::parse(get.data);
    check(get_json.value("status", 0) == 200, "GET status 200");
    check(get_json.value("body", std::string()) == "hello", "GET body matches");

    const RpcResult post = registry.call(
        "command.http.post", json{{"url", base + "/echo"}, {"body", "payload"}}.dump());
    check(post.ok, "POST succeeded: " + post.message);
    check(json::parse(post.data).value("body", std::string()) == "POST:payload",
          "POST body reached the server");

    const RpcResult missing =
        registry.call("command.http.get", json{{"url", base + "/nope"}}.dump());
    check(missing.ok && json::parse(missing.data).value("status", 0) == 404,
          "404 is reported as a status, not a transport error");

    const RpcResult limited = registry.call(
        "command.http.get", json{{"url", base + "/big"}, {"max_bytes", 1024}}.dump());
    check(!limited.ok && limited.message.find("limit") != std::string::npos,
          "oversized response is refused: " + limited.message);

    // download streams to a file
    const std::filesystem::path target =
        std::filesystem::temp_directory_path() / "capability_smoke_download.txt";
    std::filesystem::remove(target);
    const RpcResult download = registry.call(
        "command.http.download", json{{"url", base + "/hello"}, {"path", target.string()}}.dump());
    check(download.ok, "download succeeded: " + download.message);
    check(std::filesystem::exists(target) && std::filesystem::file_size(target) == 5,
          "downloaded file has the expected size");
    std::filesystem::remove(target);

    server.stop();
}

void scenario_download_protocols()
{
    std::printf("[download] url protocol resolution\n");

    PlainProtocol plain;
    check(plain.matches("https://example.com/a/b/model.3mf"), "plain matches https");
    check(plain.matches("http://example.com/model.3mf"), "plain matches http");
    check(!plain.matches("acnext://open?jsonvalue=x"), "plain does not claim acnext URLs");

    const ResolvedDownload direct = plain.resolve("https://example.com/a/b/model.3mf", {});
    check(direct.ok && direct.filename == "model.3mf", "plain derives the file name from the path");

    check(sanitize_filename("../../etc/passwd") == ".._.._etc_passwd",
          "path separators are neutralised: " + sanitize_filename("../../etc/passwd"));

    const json payload{{"accessToken", "tok-1"},
                       {"hash", "hash-1"},
                       {"fileName", "model.3mf"},
                       {"userId", "user-1"},
                       {"modelLink", "https://makeronline.com/m/1"},
                       {"fileId", 7},
                       {"fileType", 2}};
    const std::string url = "acnext://open?jsonvalue=" + base64_encode(payload.dump());

    AcNextProtocol protocol;
    WakeUpInfo     info;
    std::string    error;
    check(protocol.matches(url), "acnext matches the wake-up link");
    check(AcNextProtocol::decode_wake_up(url, info, error) && info.hash == "hash-1" &&
              info.file_name == "model.3mf" && info.access_token == "tok-1",
          "wake-up payload decoded: " + error);
    check(!AcNextProtocol::decode_wake_up("acnext://open", info, error),
          "a link without jsonvalue is rejected");

    ResolveContext cn;
    cn.china_env = true;
    cn.test_env  = false;
    ResolveContext global_test;
    global_test.china_env = false;
    global_test.test_env  = true;
    check(AcNextProtocol::endpoint_for(cn) ==
              "https://api.makeronline.cn/file/fileService/download",
          "china endpoint selected");
    check(AcNextProtocol::endpoint_for(global_test) ==
              "https://common-mo-itdev.anycubic.com/file/fileService/download",
          "global test endpoint selected");

    check(AcNextProtocol::request_body(info).find("\"sourceType\":\"9\"") != std::string::npos,
          "resolver body keeps the vendor's fixed fields");

    DownloadProtocolRegistry registry;
    check(registry.names().size() == 2 && registry.names()[0] == "acnext",
          "acnext is tried before plain");

    std::printf("[download] resolver exchange against a loopback server\n");
    TestServer server;
    check(server.start(), "resolver server started");
    if (server.port() == 0)
        return;

    HttpClient     client;
    ResolveContext live;
    live.china_env         = true;
    live.http              = &client;
    live.endpoint_override = "http://127.0.0.1:" + std::to_string(server.port()) + "/resolve";

    const ResolvedDownload resolved = protocol.resolve(url, live);
    check(resolved.ok, "resolver returned a url: " + resolved.error);
    check(resolved.url == "http://127.0.0.1:" + std::to_string(server.port()) + "/file.txt",
          "resolved url is the data field");
    check(resolved.filename == "model.3mf", "file name comes from the wake-up payload");
    check(server.last_authorization() == "tok-1", "raw token sent in Authorization");
    check(server.last_body().find("\"hash\":\"hash-1\"") != std::string::npos,
          "resolver body carries the hash");

    const ResolvedDownload unsupported = registry.resolve("ftp://example.com/x", {});
    check(unsupported.status == DownloadStatus::NotSupported, "unknown scheme is not supported");

    server.stop();
}

void scenario_thread_affinity()
{
    std::printf("[threads] UI-affine capabilities hop to the UI thread\n");
    CapabilityRegistry registry;

    std::thread::id ui_thread_id;
    std::atomic<bool> ui_running{true};
    std::vector<std::function<void()>> queue;
    std::mutex queue_mutex;

    std::thread ui_thread([&] {
        ui_thread_id = std::this_thread::get_id();
        while (ui_running) {
            std::function<void()> task;
            {
                std::lock_guard<std::mutex> lock(queue_mutex);
                if (!queue.empty()) {
                    task = std::move(queue.back());
                    queue.pop_back();
                }
            }
            if (task)
                task();
            else
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    });

    while (ui_thread_id == std::thread::id())
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    registry.add({"command.ui.test_ping", Face::Command, ThreadAffinity::Ui, false,
                  "reports which thread ran it", {}, [ui_thread_id](const std::string&) {
                      return rpc_ok(json(std::this_thread::get_id() == ui_thread_id).dump());
                  }});

    const RpcResult without_dispatch = registry.call("command.ui.test_ping", "null", 500);
    check(without_dispatch.code == kErrWrongThread,
          "UI capability without a dispatcher is refused, not run off-thread");

    registry.set_ui_dispatch(
        [&](std::function<void()> task) {
            std::lock_guard<std::mutex> lock(queue_mutex);
            queue.push_back(std::move(task));
            return true;
        },
        [&] { return std::this_thread::get_id() == ui_thread_id; });

    const RpcResult with_dispatch = registry.call("command.ui.test_ping", "null", 2000);
    check(with_dispatch.ok && with_dispatch.data == "true",
          "UI capability ran on the UI thread and returned its result");

    ui_running = false;
    ui_thread.join();
}

void scenario_forwarded()
{
    std::printf("[forwarded] app capabilities without an app\n");
    CapabilityRegistry registry;
    register_app_face_capabilities(registry);

    const RpcResult no_port = registry.call("command.ui.message",
                                            json{{"kind", "message"}, {"message", "hi"}}.dump());
    check(no_port.code == kErrNotImplemented,
          "declared app capability fails loudly without a host port");

    NullHostPort port;
    registry.set_host_port(&port);
    const RpcResult with_port = registry.call("command.ui.message",
                                              json{{"kind", "message"}, {"message", "hi"}}.dump());
    check(with_port.code == kErrNotImplemented, "NullHostPort answers not-implemented");

    const RpcResult bad_args = registry.call("command.ui.message", json{{"kind", "message"}}.dump());
    check(bad_args.code == kErrInvalidParams, "argument shape is checked before dispatch");

    check(registry.has("data.document.current_plate_index"), "document capabilities are declared");
    check(registry.has("command.download.start"), "download capability is declared");
}

} // namespace

int main()
{
    const auto dir = std::filesystem::temp_directory_path() / "plugin_host_capability_smoke";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    scenario_registry();
    scenario_utility(dir);
    scenario_http();
    scenario_download_protocols();
    scenario_thread_affinity();
    scenario_forwarded();

    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    std::filesystem::remove_all(dir, ec);
    return g_failures == 0 ? 0 : 1;
}
