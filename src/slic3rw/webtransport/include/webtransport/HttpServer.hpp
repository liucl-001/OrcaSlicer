#pragma once

// The one HTTP service. Every part of the program — workbench, plugin panel, plugin process, CLI —
// is a client of this. Nothing else opens a port, which is why the ownership checks below are the
// whole security story rather than one layer of it.

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include "webtransport/RouteTable.hpp"
#include "webtransport/SseHub.hpp"

namespace httplib {
class Server;
}

namespace wt {

struct Config {
    std::string bind_host = "127.0.0.1";
    int port = 0;  // 0 = let the OS pick; read it back with HttpServer::port()
    size_t payload_max = 16ull << 20;
    std::chrono::milliseconds sse_throttle{100};
    int sse_ping_ms = 1000;
    int sse_max_clients = 16;
};

class HttpServer {
public:
    explicit HttpServer(Config cfg = {});
    ~HttpServer();
    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

    bool start(std::string* error = nullptr);
    // Set before start(); 0 means let the OS choose.
    void config_port(int port) { cfg_.port = port; }
    void stop();
    bool running() const;
    int port() const;
    std::string base_url() const;  // "http://127.0.0.1:PORT"

    RouteTable& routes();
    SseHub& hub();

    // Tokens are the only identity in the system: a token maps to exactly one owner, and the owner
    // decides which routes it may reach.
    std::string issue_token(const std::string& owner_id);
    void revoke_token(const std::string& token);
    std::string owner_of(const std::string& token) const;

    // GET <prefix>/events — an SSE stream, filtered to topics the owner may read.
    bool mount_events(const std::string& prefix, const std::string& owner_id);

    // Forwards <prefix>/** to a plugin process of its own: prefix stripped, shell token swapped for
    // the plugin's, query sanitised.
    bool mount_proxy(const std::string& prefix, const std::string& owner_id,
                     std::string upstream_host, int upstream_port, std::string upstream_token);

    // POST /api/plugin/publish?topic=..&event=..  (body = data). A plugin uses its own token and may
    // only address topics inside its own namespace.
    bool mount_plugin_gateway();

    // JSON error body, also used by handlers that want the same shape.
    static void fail(httplib::Response& res, int status, std::string message);
    static void ok_json(httplib::Response& res, std::string body);

private:
    void dispatch(const httplib::Request& req, httplib::Response& res);
    void handle_events(const httplib::Request& req, httplib::Response& res, const Ctx& ctx);
    void handle_publish(const httplib::Request& req, httplib::Response& res, const Ctx& ctx);
    void handle_proxy(const httplib::Request& req, httplib::Response& res, const Ctx& ctx,
                      const std::string& host, int port, const std::string& token);
    static std::string extract_token(const httplib::Request& req);

    Config cfg_;
    std::unique_ptr<httplib::Server> server_;
    RouteTable routes_;
    SseHub hub_;
    mutable std::mutex tokens_mu_;
    std::unordered_map<std::string, std::string> tokens_;  // token -> owner
    int port_ = 0;
    bool running_ = false;
};

}  // namespace wt
