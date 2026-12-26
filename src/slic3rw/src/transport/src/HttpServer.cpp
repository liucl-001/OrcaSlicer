// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

#include "slic3rw/HttpServer.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <thread>

#include <httplib.h>

namespace slic3rw {
namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string random_token() {
    static thread_local std::mt19937_64 rng{std::random_device{}()};
    char buf[33];
    std::snprintf(buf, sizeof(buf), "%016llx%016llx",
                  static_cast<unsigned long long>(rng()), static_cast<unsigned long long>(rng()));
    return std::string(buf, 32);
}

std::vector<std::string> split_csv(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t comma = s.find(',', start);
        std::string item = s.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (!item.empty())
            out.push_back(item);
        if (comma == std::string::npos)
            break;
        start = comma + 1;
    }
    return out;
}

std::string encode_query_component(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
            c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0xF];
        }
    }
    return out;
}

std::string json_escape(const std::string& s) {    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

}  // namespace

HttpServer::HttpServer(Config cfg) : cfg_(std::move(cfg)), hub_(cfg_.sse_throttle) {}

HttpServer::~HttpServer() { stop(); }

RouteTable& HttpServer::routes() { return routes_; }
SseHub& HttpServer::hub() { return hub_; }
bool HttpServer::running() const { return running_; }
int HttpServer::port() const { return port_; }

std::string HttpServer::base_url() const {
    return "http://" + (cfg_.bind_host.empty() ? std::string("127.0.0.1") : cfg_.bind_host) + ":" +
           std::to_string(port_);
}

void HttpServer::fail(httplib::Response& res, int status, std::string message) {
    res.status = status;
    res.set_content("{\"code\":" + std::to_string(status) + ",\"msg\":\"" + json_escape(message) +
                        "\",\"data\":{},\"request_id\":\"\"}",
                    "application/json; charset=utf-8");
}

void HttpServer::ok_json(httplib::Response& res, std::string data_json) {
    res.status = 200;
    if (data_json.empty())
        data_json = "{}";
    res.set_content("{\"code\":0,\"msg\":\"ok\",\"data\":" + data_json + ",\"request_id\":\"\"}",
                    "application/json; charset=utf-8");
}

void HttpServer::set_web_root(std::string dir) {
    std::lock_guard lock(web_mu_);
    web_root_ = std::move(dir);
}

namespace {

const char* mime_of(const std::string& ext) {
    if (ext == ".html")
        return "text/html; charset=utf-8";
    if (ext == ".js" || ext == ".mjs")
        return "application/javascript; charset=utf-8";
    if (ext == ".css")
        return "text/css; charset=utf-8";
    if (ext == ".json")
        return "application/json; charset=utf-8";
    if (ext == ".svg")
        return "image/svg+xml";
    if (ext == ".png")
        return "image/png";
    if (ext == ".jpg" || ext == ".jpeg")
        return "image/jpeg";
    if (ext == ".webp")
        return "image/webp";
    if (ext == ".ico")
        return "image/x-icon";
    if (ext == ".woff2")
        return "font/woff2";
    if (ext == ".wasm")
        return "application/wasm";
    return "application/octet-stream";
}

// Everything the service itself answers lives under these roots; the rest of the URL space belongs
// to the workbench bundle.
bool is_service_path(const std::string& path) {
    return path == "/api" || path.rfind("/api/", 0) == 0 || path == "/p" || path.rfind("/p/", 0) == 0 ||
           path == "/mcp";
}

}  // namespace

bool HttpServer::serve_static(const httplib::Request& req, httplib::Response& res) {
    std::string root;
    {
        std::lock_guard lock(web_mu_);
        root = web_root_;
    }
    if (root.empty() || (req.method != "GET" && req.method != "HEAD"))
        return false;

    std::string rel = req.path == "/" ? std::string("index.html") : req.path.substr(1);
    if (rel.find("..") != std::string::npos || rel.empty())
        return false;
    const std::filesystem::path base(root);
    std::filesystem::path file = base / rel;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
        // A route-less path with an extension is a genuine miss; one without is the SPA's own
        // client-side route and gets index.html.
        if (rel.rfind('.') != std::string::npos) {
            fail(res, 404, "no such asset: " + rel);
            return true;
        }
        file = base / "index.html";
        if (!std::filesystem::is_regular_file(file, ec))
            return false;
    }
    // A symlink or a crafted path must not escape the bundle.
    const std::filesystem::path canon = std::filesystem::weakly_canonical(file, ec);
    const std::filesystem::path base_canon = std::filesystem::weakly_canonical(base, ec);
    if (ec || canon.string().rfind(base_canon.string(), 0) != 0)
        return false;

    std::ifstream in(file, std::ios::binary);
    if (!in)
        return false;
    std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    res.status = 200;
    res.set_header("Cache-Control", "no-cache");
    res.set_content(std::move(body), mime_of(file.extension().string()));
    return true;
}

std::string HttpServer::issue_token(const std::string& owner_id) {
    const std::string token = random_token();
    std::lock_guard lock(tokens_mu_);
    tokens_[token] = owner_id;
    return token;
}

void HttpServer::revoke_token(const std::string& token) {
    std::lock_guard lock(tokens_mu_);
    tokens_.erase(token);
}

std::string HttpServer::owner_of(const std::string& token) const {
    if (token.empty())
        return {};
    std::lock_guard lock(tokens_mu_);
    auto it = tokens_.find(token);
    return it == tokens_.end() ? std::string{} : it->second;
}

std::string HttpServer::extract_token(const httplib::Request& req) {
    std::string token = req.get_param_value("token");
    if (!token.empty())
        return token;
    const std::string auth = req.get_header_value("Authorization");
    if (auth.rfind("Bearer ", 0) == 0)
        return auth.substr(7);
    token = req.get_header_value("X-Xyz-Token");
    if (!token.empty())
        return token;
    // The desktop shell puts the session token in the last space-separated segment of the webview's
    // User-Agent, so a page that never learns about tokens still authenticates every request.
    const std::string ua = req.get_header_value("User-Agent");
    const size_t sp = ua.find_last_of(' ');
    return sp == std::string::npos ? std::string{} : ua.substr(sp + 1);
}

bool HttpServer::start(std::string* error) {
    if (running_)
        return true;
    server_ = std::make_unique<httplib::Server>();
    server_->set_payload_max_length(cfg_.payload_max);
    server_->set_read_timeout(30, 0);
    server_->set_write_timeout(30, 0);

    // Refuse unknown callers and unknown paths before a body is read. The workbench bundle is the
    // one exception: its files carry no token because a page cannot set one on itself, which is
    // fine while the service only listens on loopback. Every /api, /p and /mcp call still needs a
    // token that owns the route.
    server_->set_pre_routing_handler([this](const httplib::Request& req, httplib::Response& res) {
        if (!is_service_path(req.path) && serve_static(req, res))
            return httplib::Server::HandlerResponse::Handled;
        if (owner_of(extract_token(req)).empty()) {
            fail(res, 401, "missing or unknown token");
            return httplib::Server::HandlerResponse::Handled;
        }
        if (!routes_.match(req.path)) {
            fail(res, 404, "no such route: " + req.path);
            return httplib::Server::HandlerResponse::Handled;
        }
        return httplib::Server::HandlerResponse::Unhandled;
    });

    const auto dispatch_fn = [this](const httplib::Request& req, httplib::Response& res) {
        dispatch(req, res);
    };
    server_->Get(R"(/.*)", dispatch_fn);
    server_->Post(R"(/.*)", dispatch_fn);
    server_->Put(R"(/.*)", dispatch_fn);
    server_->Patch(R"(/.*)", dispatch_fn);
    server_->Delete(R"(/.*)", dispatch_fn);

    port_ = cfg_.port > 0 ? (server_->bind_to_port(cfg_.bind_host, cfg_.port) ? cfg_.port : -1)
                          : server_->bind_to_any_port(cfg_.bind_host);
    if (port_ <= 0) {
        if (error)
            *error = "cannot bind " + cfg_.bind_host + ":" + std::to_string(cfg_.port);
        server_.reset();
        return false;
    }
    running_ = true;
    listen_ = std::thread([this] {
        const bool served = server_->listen_after_bind();
        (void) served;
        running_ = false;
    });
    return true;
}

void HttpServer::stop() {
    if (!server_)
        return;
    // stop() makes listen_after_bind() return; joining before the reset is what keeps the listen
    // thread from writing to a destroyed server.
    server_->stop();
    if (listen_.joinable())
        listen_.join();
    server_.reset();
    running_ = false;
}

void HttpServer::dispatch(const httplib::Request& req, httplib::Response& res) {
    const std::string owner = owner_of(extract_token(req));
    if (owner.empty()) {
        fail(res, 401, "missing or unknown token");
        return;
    }
    const auto m = routes_.match(req.path);
    if (!m) {
        fail(res, 404, "no such route: " + req.path);
        return;
    }
    // The choke point: a token may only walk its own namespace, unless the route explicitly
    // welcomes plugin callers (there is exactly one such route: the publish gateway).
    if (m->owner != owner &&
        !(m->callers == Callers::owner_and_plugins && owner != kCoreOwner)) {
        fail(res, 403, "route '" + m->prefix + "' belongs to '" + m->owner + "', caller is '" + owner + "'");
        return;
    }
    const Ctx ctx{owner, m->prefix, m->subpath};
    try {
        (*m->handler)(req, res, ctx);
    } catch (const std::exception& e) {
        fail(res, 500, std::string("handler threw: ") + e.what());
    } catch (...) {
        fail(res, 500, "handler threw an unknown exception");
    }
}

bool HttpServer::mount_events(const std::string& prefix, const std::string& owner_id) {
    auto handler = [this](const httplib::Request& req, httplib::Response& res, const Ctx& ctx) {
        handle_events(req, res, ctx);
    };
    // The stream lives beside the owner's routes rather than replacing them.
    const std::string stream_prefix = normalize_prefix(prefix) + "/events";
    return routes_.mount(stream_prefix, owner_id, std::move(handler)) == MountResult::ok;
}

void HttpServer::handle_events(const httplib::Request& req, httplib::Response& res, const Ctx& ctx) {
    if (hub_.subscriber_count() >= static_cast<size_t>(cfg_.sse_max_clients)) {
        fail(res, 503, "too many event streams; close a panel first");
        return;
    }
    // Readable topics: the caller's own namespace, unless it is core.
    std::vector<std::string> patterns;
    const std::string asked = req.get_param_value("topics");
    if (asked.empty()) {
        patterns.push_back(ctx.owner == kCoreOwner ? "*" : "/p/" + ctx.owner + "/");
    } else {
        for (const std::string& p : split_csv(asked)) {
            if (!SseHub::topic_owned_by(ctx.owner, p)) {
                fail(res, 403, "topic '" + p + "' is outside your namespace");
                return;
            }
            patterns.push_back(p);
        }
    }

    auto sub = hub_.subscribe(std::move(patterns));
    const int ping_ms = cfg_.sse_ping_ms;
    res.set_header("Cache-Control", "no-cache, no-store");
    res.set_header("X-Accel-Buffering", "no");
    res.set_chunked_content_provider(
        "text/event-stream",
        [sub, ping_ms](size_t, httplib::DataSink& sink) {
            SseFrame frame;
            if (sub->wait_pop(frame, std::chrono::milliseconds(ping_ms))) {
                // SSE wants multi-line data as repeated data: fields, one per line.
                std::string out = "event: " + frame.event + "\ndata: ";
                for (char c : frame.data)
                    if (c == '\n')
                        out += "\ndata: ";
                    else
                        out += c;
                out += "\n\n";
                sink.write(out.data(), out.size());
            } else {
                if (sub->closed())
                    return false;
                static const std::string ping = ": ping\n\n";
                sink.write(ping.data(), ping.size());
            }
            if (!sink.is_writable()) {
                sub->close();
                return false;
            }
            return true;
        });
}

bool HttpServer::mount_plugin_gateway() {
    auto handler = [this](const httplib::Request& req, httplib::Response& res, const Ctx& ctx) {
        handle_publish(req, res, ctx);
    };
    return routes_.mount("/api/plugin/publish", kCoreOwner, std::move(handler),
                         Callers::owner_and_plugins) == MountResult::ok;
}

void HttpServer::handle_publish(const httplib::Request& req, httplib::Response& res, const Ctx& ctx) {
    // The caller's owner comes from its token and nothing else, so a plugin can only ever write to
    // its own topics even though the route itself lives in core's namespace.
    const std::string topic = req.get_param_value("topic");
    const std::string event = req.get_param_value("event");
    if (topic.empty() || event.empty()) {
        fail(res, 400, "topic and event are required query parameters");
        return;
    }
    if (!SseHub::topic_owned_by(ctx.owner, topic)) {
        fail(res, 403, "topic '" + topic + "' is outside '" + ctx.owner + "'");
        return;
    }
    hub_.publish(topic, event, req.body);
    ok_json(res, "{\"published\":true}");
}

bool HttpServer::mount_proxy(const std::string& prefix, const std::string& owner_id,
                             std::string upstream_host, int upstream_port, std::string upstream_token) {
    auto handler = [this, upstream_host, upstream_port, upstream_token](
                       const httplib::Request& req, httplib::Response& res, const Ctx& ctx) {
        handle_proxy(req, res, ctx, upstream_host, upstream_port, upstream_token);
    };
    return routes_.mount(prefix, owner_id, std::move(handler)) == MountResult::ok;
}

void HttpServer::handle_proxy(const httplib::Request& req, httplib::Response& res, const Ctx& ctx,
                              const std::string& host, int port, const std::string& token) {
    httplib::Client cli(host, port);
    cli.set_read_timeout(30, 0);
    cli.set_write_timeout(30, 0);
    cli.set_connection_timeout(5, 0);

    // The plugin serves its own namespace on its own port, so it keeps the same path layout it
    // would have had here; the shell's mount prefix is not part of the request it sees.
    const std::string base = RouteTable::plugin_prefix(ctx.owner);
    std::string path = base + (ctx.subpath == "/" ? std::string() : ctx.subpath);
    {
        char sep = path.find('?') == std::string::npos ? '?' : '&';
        for (const auto& [key, value] : req.params) {
            if (key == "token")
                continue;  // the shell's token is none of the plugin's business
            path += sep;
            path += encode_query_component(key);
            path += '=';
            path += encode_query_component(value);
            sep = '&';
        }
    }

    httplib::Headers headers;
    for (const auto& [key, value] : req.headers) {
        const std::string lower = to_lower(key);
        if (lower == "authorization" || lower == "x-xyz-token" || lower == "host" ||
            lower == "content-length" || lower == "connection")
            continue;
        headers.emplace(key, value);
    }
    headers.emplace("Authorization", "Bearer " + token);

    httplib::Result upstream;
    const std::string method = req.method;
    const std::string req_ctype = req.get_header_value("Content-Type", "application/json");
    if (method == "GET")
        upstream = cli.Get(path, headers);
    else if (method == "HEAD")
        upstream = cli.Head(path, headers);
    else if (method == "POST")
        upstream = cli.Post(path, headers, req.body, req_ctype);
    else if (method == "PUT")
        upstream = cli.Put(path, headers, req.body, req_ctype);
    else if (method == "PATCH")
        upstream = cli.Patch(path, headers, req.body, req_ctype);
    else if (method == "DELETE")
        upstream = cli.Delete(path, headers);

    if (!upstream) {
        fail(res, 502, "plugin at " + host + ":" + std::to_string(port) + " did not answer");
        return;
    }
    const std::string ctype = upstream->get_header_value("Content-Type");
    if (ctype.find("text/event-stream") != std::string::npos) {
        // Streaming through the proxy would need a worker per stream; panels subscribe to the
        // shell's own /events instead and plugins publish through /api/plugin/publish.
        fail(res, 501, "streaming replies are not proxied; use <prefix>/events");
        return;
    }
    res.status = upstream->status;
    if (!ctype.empty())
        res.set_header("Content-Type", ctype);
    res.set_content(upstream->body, ctype.empty() ? "application/json" : ctype);
}

}  // namespace slic3rw
