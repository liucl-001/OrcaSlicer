// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

#pragma once

// The one HTTP service. Every part of the program — workbench, plugin panel, pluginhost, CLI —
// is a client of this. Nothing else opens a port, which is why the ownership checks below are the
// whole security story rather than one layer of it.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

#include "slic3rw/RouteTable.hpp"
#include "slic3rw/SseHub.hpp"

namespace httplib {
class Server;
}

namespace slic3rw {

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

    // Forwards <prefix>/** to pluginhost, which serves every plugin: prefix kept, shell token swapped for
    // the plugin's, query sanitised.
    bool mount_proxy(const std::string& prefix, const std::string& owner_id,
                     std::string upstream_host, int upstream_port, std::string upstream_token);

    // POST /api/plugin/publish?topic=..&event=..  (body = data). A plugin uses its own token and may
    // only address topics inside its own namespace.
    bool mount_plugin_gateway();

    // Serves the workbench bundle from a directory when no route claims the path. Files are
    // token-free (the service only listens on loopback); everything under /api and /p is not.
    void set_web_root(std::string dir);

    // JSON error body, also used by handlers that want the same shape.
    // The envelope is the house shape used across my programs, so a page written for one reads the
    // other unchanged: success {"code":0,"msg":"ok","data":...,"request_id":""}, failure {"code":<status>,...}.
    static void fail(httplib::Response& res, int status, std::string message);
    static void ok_json(httplib::Response& res, std::string data_json);

private:
    void dispatch(const httplib::Request& req, httplib::Response& res);
    void handle_events(const httplib::Request& req, httplib::Response& res, const Ctx& ctx);
    void handle_publish(const httplib::Request& req, httplib::Response& res, const Ctx& ctx);
    void handle_proxy(const httplib::Request& req, httplib::Response& res, const Ctx& ctx,
                      const std::string& host, int port, const std::string& token);
    static std::string extract_token(const httplib::Request& req);
    bool serve_static(const httplib::Request& req, httplib::Response& res);

    Config cfg_;
    std::unique_ptr<httplib::Server> server_;
    // The listen loop runs here and is joined before the server object goes away. Leaving it
    // detached meant a thread could still be inside listen_after_bind() when the unique_ptr was
    // reset, which is a use-after-free that shows up as a crash on the next allocation.
    std::thread listen_;
    RouteTable routes_;
    SseHub hub_;
    mutable std::mutex tokens_mu_;
    std::unordered_map<std::string, std::string> tokens_;  // token -> owner
    std::mutex web_mu_;
    std::string web_root_;  // empty = serve no workbench bundle
    int port_ = 0;
    std::atomic<bool> running_{false};
};

}  // namespace slic3rw
