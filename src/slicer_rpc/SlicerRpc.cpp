#include "slicer_rpc/SlicerRpc.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

#include "libslic3r/Utils.hpp"
#include "libslic3r_version.h"

#ifdef _WIN32
#include <process.h>
#define ORCA_RPC_PID _getpid
#else
#include <unistd.h>
#define ORCA_RPC_PID getpid
#endif

namespace Slic3r {
namespace GUI {

namespace {

namespace beast = boost::beast;
namespace http  = beast::http;
namespace net   = boost::asio;
using tcp       = net::ip::tcp;
using json      = nlohmann::json;

constexpr unsigned short DEFAULT_RPC_PORT = 13619;
constexpr const char    *MCP_PROTOCOL_VERSION = "2025-06-18";

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

std::string make_token()
{
    std::random_device rd;
    const auto now = static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count());
    std::mt19937_64 gen((static_cast<unsigned long long>(rd()) << 32) ^ rd() ^ now);
    static const char *hex = "0123456789abcdef";
    std::string        out;
    out.reserve(32);
    for (int i = 0; i < 32; ++i)
        out.push_back(hex[gen() & 0xF]);
    return out;
}

// Raised by method handlers so JSON-RPC gets a proper error object.
class MethodError : public std::exception
{
public:
    MethodError(int code, std::string message) : m_code(code), m_message(std::move(message)) {}
    const char *what() const noexcept override { return m_message.c_str(); }
    int         code() const { return m_code; }

private:
    int         m_code;
    std::string m_message;
};

bool write_discovery_file(unsigned short port, const std::string &token)
{
    boost::system::error_code ec;
    boost::filesystem::path   dir(Slic3r::data_dir());
    boost::filesystem::create_directories(dir, ec);

    json meta = {
        {"transport", "http"},
        {"port", port},
        {"url", std::string("http://127.0.0.1:") + std::to_string(port) + "/rpc"},
        {"mcp_url", std::string("http://127.0.0.1:") + std::to_string(port) + "/mcp"},
        {"token", token},
        {"pid", static_cast<int>(ORCA_RPC_PID())},
        {"app", "OrcaSlicer"},
        {"version", SLIC3R_VERSION},
    };

    const boost::filesystem::path path = dir / "rpc.json";
    boost::nowide::ofstream       ofs(path.string(), std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
        return false;
    ofs << meta.dump(2);
    return ofs.good();
}

// ---------------------------------------------------------------------------
// Method table
//
// Everything here runs on the HTTP worker thread. Methods that need the GUI
// thread (model loading, slicing, preset switching) will post through
// wxTheApp and wait on a future; they are added in later phases.
// ---------------------------------------------------------------------------

json dispatch_method(const std::string &method, const json &params)
{
    (void)params;

    if (method == "ping")
        return json{{"ok", true}, {"app", "OrcaSlicer"}, {"version", SLIC3R_VERSION}};

    if (method == "server.info")
        return json{
            {"app", "OrcaSlicer"},
            {"version", SLIC3R_VERSION},
            {"data_dir", Slic3r::data_dir()},
            {"pid", static_cast<int>(ORCA_RPC_PID())},
            {"transports", json::array({"jsonrpc", "mcp"})},
        };

    if (method == "echo")
        return params;

    throw MethodError(-32601, "unknown method: " + method);
}

json jsonrpc_success(const json &id, json result)
{
    return json{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}};
}

json jsonrpc_failure(const json &id, int code, const std::string &message)
{
    return json{{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
}

// Returns an empty optional when the request is a notification.
bool handle_jsonrpc_single(const json &request, json &response)
{
    const json id = request.contains("id") ? request.at("id") : json();
    if (!request.is_object())
        return false; // caller already rejected malformed input
    if (!request.contains("method") || !request.at("method").is_string()) {
        if (request.contains("id")) {
            response = jsonrpc_failure(id, -32600, "invalid request");
            return true;
        }
        return false;
    }

    const std::string method = request.at("method").get<std::string>();
    const json        params = request.contains("params") ? request.at("params") : json::object();

    try {
        json result = dispatch_method(method, params);
        if (request.contains("id")) {
            response = jsonrpc_success(id, std::move(result));
            return true;
        }
        return false; // notification: no response
    } catch (const MethodError &e) {
        if (request.contains("id")) {
            response = jsonrpc_failure(id, e.code(), e.what());
            return true;
        }
        return false;
    } catch (const std::exception &e) {
        if (request.contains("id")) {
            response = jsonrpc_failure(id, -32603, e.what());
            return true;
        }
        return false;
    }
}

struct RpcPayloadResult
{
    int         http_status{200};
    std::string body;      // empty means "no content"
    bool        has_body{false};
};

RpcPayloadResult handle_jsonrpc_payload(const std::string &raw)
{
    json request;
    try {
        request = json::parse(raw);
    } catch (const std::exception &e) {
        return {200, jsonrpc_failure(json(), -32700, std::string("parse error: ") + e.what()).dump(), true};
    }

    if (request.is_array()) {
        if (request.empty())
            return {200, jsonrpc_failure(json(), -32600, "empty batch").dump(), true};

        json out = json::array();
        for (const auto &item : request) {
            json response;
            if (handle_jsonrpc_single(item, response))
                out.push_back(std::move(response));
        }
        if (out.empty())
            return {204, std::string(), false};
        return {200, out.dump(), true};
    }

    json response;
    if (!handle_jsonrpc_single(request, response))
        return {204, std::string(), false};
    return {200, response.dump(), true};
}

// ---------------------------------------------------------------------------
// MCP (streamable HTTP, JSON responses)
// ---------------------------------------------------------------------------

json mcp_server_info()
{
    return json{{"name", "orcaslicer"}, {"version", SLIC3R_VERSION}};
}

json mcp_initialize(const json &params)
{
    // Echo the client's protocol version when it is one we speak, otherwise
    // advertise ours; the client decides whether to continue.
    std::string protocol = MCP_PROTOCOL_VERSION;
    if (params.is_object() && params.contains("protocolVersion") && params.at("protocolVersion").is_string())
        protocol = params.at("protocolVersion").get<std::string>();

    return json{
        {"protocolVersion", protocol},
        {"capabilities", {{"tools", json::object()}}},
        {"serverInfo", mcp_server_info()},
    };
}

json mcp_tools_list()
{
    json tools = json::array();

    tools.push_back(json{
        {"name", "server_info"},
        {"description", "Report OrcaSlicer version, data directory, pid and available transports."},
        {"inputSchema", {{"type", "object"}, {"properties", json::object()}}},
    });
    tools.push_back(json{
        {"name", "ping"},
        {"description", "Health check. Returns ok=true when the slicer endpoint is alive."},
        {"inputSchema", {{"type", "object"}, {"properties", json::object()}}},
    });

    return json{{"tools", std::move(tools)}};
}

json mcp_tools_call(const json &params)
{
    const std::string name = params.is_object() && params.contains("name") && params.at("name").is_string()
                                 ? params.at("name").get<std::string>()
                                 : std::string();
    const json args = params.is_object() && params.contains("arguments") ? params.at("arguments") : json::object();

    // MCP tool names mirror internal method names, with server_info mapped to
    // the internal dotted form.
    const std::string method = name == "server_info" ? "server.info" : name;

    try {
        json result = dispatch_method(method, args);
        return json{
            {"content", json::array({{{"type", "text"}, {"text", result.dump()}}})},
            {"isError", false},
        };
    } catch (const MethodError &e) {
        return json{
            {"content", json::array({{{"type", "text"}, {"text", e.what()}}})},
            {"isError", true},
        };
    } catch (const std::exception &e) {
        return json{
            {"content", json::array({{{"type", "text"}, {"text", e.what()}}})},
            {"isError", true},
        };
    }
}

RpcPayloadResult handle_mcp_payload(const std::string &raw)
{
    json request;
    try {
        request = json::parse(raw);
    } catch (const std::exception &e) {
        return {200, jsonrpc_failure(json(), -32700, std::string("parse error: ") + e.what()).dump(), true};
    }

    if (!request.is_object() || !request.contains("method") || !request.at("method").is_string())
        return {200, jsonrpc_failure(json(), -32600, "invalid request").dump(), true};

    const std::string method = request.at("method").get<std::string>();
    const json        params = request.contains("params") ? request.at("params") : json::object();
    const bool        is_notification = !request.contains("id");
    const json        id              = request.contains("id") ? request.at("id") : json();

    // Notifications (notifications/initialized, cancellations, ...) get 202.
    if (is_notification)
        return {202, std::string(), false};

    try {
        json result;
        if (method == "initialize")
            result = mcp_initialize(params);
        else if (method == "ping")
            result = json::object();
        else if (method == "tools/list")
            result = mcp_tools_list();
        else if (method == "tools/call")
            result = mcp_tools_call(params);
        else
            return {200, jsonrpc_failure(id, -32601, "unknown method: " + method).dump(), true};

        return {200, jsonrpc_success(id, std::move(result)).dump(), true};
    } catch (const std::exception &e) {
        return {200, jsonrpc_failure(id, -32603, e.what()).dump(), true};
    }
}

// ---------------------------------------------------------------------------
// HTTP plumbing
// ---------------------------------------------------------------------------

http::response<http::string_body> make_response(http::status status, std::string body,
                                                unsigned http_version, bool keep_alive,
                                                const std::string &content_type = "application/json")
{
    http::response<http::string_body> res{status, http_version};
    res.set(http::field::server, "OrcaSlicer-rpc");
    if (!body.empty())
        res.set(http::field::content_type, content_type + "; charset=utf-8");
    res.keep_alive(keep_alive);
    res.body() = std::move(body);
    res.prepare_payload();
    return res;
}

bool token_matches(const http::request<http::string_body> &req, const std::string &token)
{
    if (token.empty())
        return false;
    const auto it = req.find(http::field::authorization);
    if (it == req.end())
        return false;

    std::string header(it->value());
    const std::string prefix = "Bearer ";
    if (header.size() <= prefix.size() || header.compare(0, prefix.size(), prefix) != 0)
        return false;
    const std::string given = header.substr(prefix.size());
    // Constant-time comparison is overkill for a loopback token, but cheap.
    if (given.size() != token.size())
        return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < token.size(); ++i)
        diff |= static_cast<unsigned char>(given[i] ^ token[i]);
    return diff == 0;
}

std::string request_path(const http::request<http::string_body> &req)
{
    std::string target(req.target());
    const auto  q = target.find('?');
    if (q != std::string::npos)
        target.resize(q);
    if (target.size() > 1 && target.back() == '/')
        target.pop_back();
    return target;
}

http::response<http::string_body> handle_request(const http::request<http::string_body> &req, const std::string &token)
{
    const unsigned version    = req.version();
    const bool     keep_alive = req.keep_alive();
    const std::string path    = request_path(req);

    if (path != "/rpc" && path != "/mcp")
        return make_response(http::status::not_found, R"({"error":"not found"})", version, keep_alive);

    if (!token_matches(req, token))
        return make_response(http::status::unauthorized, R"({"error":"unauthorized"})", version, keep_alive);

    if (req.method() != http::verb::post)
        return make_response(http::status::method_not_allowed, R"({"error":"use POST"})", version, keep_alive);

    const RpcPayloadResult payload = path == "/rpc" ? handle_jsonrpc_payload(req.body()) : handle_mcp_payload(req.body());

    if (!payload.has_body)
        return make_response(static_cast<http::status>(payload.http_status), std::string(), version, keep_alive);
    return make_response(static_cast<http::status>(payload.http_status), payload.body, version, keep_alive);
}

} // namespace

// ---------------------------------------------------------------------------
// SlicerRpcServer
// ---------------------------------------------------------------------------

struct SlicerRpcServer::Impl
{
    std::string    token;
    unsigned short port_requested{DEFAULT_RPC_PORT};
    unsigned short port_actual{0};

    net::io_context               ioc;
    std::unique_ptr<tcp::acceptor> acceptor;
    std::thread                   accept_thread;
    std::atomic<bool>             running{false};

    void serve(tcp::socket sock);
    void accept_loop();
};

void SlicerRpcServer::Impl::serve(tcp::socket sock)
{
    beast::error_code                 ec;
    beast::flat_buffer                buffer;
    http::request<http::string_body>  req;

    // Bounded keep-alive loop: a client may pipeline a few calls on one socket.
    for (int served = 0; served < 16; ++served) {
        req = {};
        ec  = {};
        http::read(sock, buffer, req, ec);
        if (ec)
            break;

        http::response<http::string_body> res = handle_request(req, token);
        const bool close_after = res.need_eof();
        http::write(sock, res, ec);
        if (ec || close_after)
            break;
    }

    sock.shutdown(tcp::socket::shutdown_send, ec);
    sock.close(ec);
}

void SlicerRpcServer::Impl::accept_loop()
{
    while (running.load()) {
        boost::system::error_code ec;
        tcp::socket               sock(ioc);
        acceptor->accept(sock, ec);
        if (ec) {
            if (!running.load() || ec == net::error::operation_aborted)
                break;
            BOOST_LOG_TRIVIAL(warning) << "SlicerRpc: accept failed: " << ec.message();
            continue;
        }
        std::thread([this, s = std::move(sock)]() mutable { serve(std::move(s)); }).detach();
    }
}

SlicerRpcServer::SlicerRpcServer() : m_impl(new Impl()) {}

SlicerRpcServer::~SlicerRpcServer() { stop(); }

bool SlicerRpcServer::start()
{
    Impl &impl = *m_impl;

    if (impl.running.load())
        return true;

    if (const char *env = std::getenv("ORCASLICER_RPC"); env && (std::string(env) == "0" || std::string(env) == "false")) {
        BOOST_LOG_TRIVIAL(info) << "SlicerRpc: disabled via ORCASLICER_RPC=" << env;
        return false;
    }
    if (const char *env = std::getenv("ORCASLICER_RPC_PORT")) {
        const int p = std::atoi(env);
        if (p > 0 && p < 65536)
            impl.port_requested = static_cast<unsigned short>(p);
    }

    impl.token = make_token();

    boost::system::error_code ec;
    impl.acceptor = std::make_unique<tcp::acceptor>(impl.ioc);
    impl.acceptor->open(tcp::v4(), ec);
    if (!ec) {
        // Preferred port first; fall back to an ephemeral port when busy.
        impl.acceptor->bind(tcp::endpoint(net::ip::make_address("127.0.0.1"), impl.port_requested), ec);
        if (ec) {
            BOOST_LOG_TRIVIAL(info) << "SlicerRpc: port " << impl.port_requested << " unavailable (" << ec.message()
                                    << "), trying an ephemeral port";
            ec = {};
            impl.acceptor->bind(tcp::endpoint(net::ip::make_address("127.0.0.1"), 0), ec);
        }
    }
    if (ec) {
        BOOST_LOG_TRIVIAL(error) << "SlicerRpc: cannot bind loopback socket: " << ec.message();
        impl.acceptor.reset();
        return false;
    }

    impl.acceptor->listen(net::socket_base::max_listen_connections, ec);
    if (ec) {
        BOOST_LOG_TRIVIAL(error) << "SlicerRpc: listen failed: " << ec.message();
        impl.acceptor.reset();
        return false;
    }

    impl.port_actual = impl.acceptor->local_endpoint().port();
    impl.running     = true;
    impl.accept_thread = std::thread([&impl]() { impl.accept_loop(); });

    if (!write_discovery_file(impl.port_actual, impl.token))
        BOOST_LOG_TRIVIAL(warning) << "SlicerRpc: could not write rpc.json into " << Slic3r::data_dir();

    BOOST_LOG_TRIVIAL(info) << "SlicerRpc: listening on http://127.0.0.1:" << impl.port_actual
                            << " (/rpc JSON-RPC, /mcp MCP), discovery file: " << Slic3r::data_dir() << "/rpc.json";
    return true;
}

void SlicerRpcServer::stop()
{
    Impl &impl = *m_impl;
    if (!impl.running.exchange(false))
        return;

    boost::system::error_code ec;
    if (impl.acceptor) {
        impl.acceptor->cancel(ec);
        impl.acceptor->close(ec);
    }
    if (impl.accept_thread.joinable() && impl.accept_thread.get_id() != std::this_thread::get_id())
        impl.accept_thread.join();
    impl.acceptor.reset();
    BOOST_LOG_TRIVIAL(info) << "SlicerRpc: stopped";
}

bool SlicerRpcServer::is_running() const { return m_impl->running.load(); }

unsigned short SlicerRpcServer::port() const { return m_impl->port_actual; }

} // namespace GUI
} // namespace Slic3r
