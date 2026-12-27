// Copyright (c) 2026 liucl
// SPDX-License-Identifier: AGPL-3.0-only

#include "RpcServer.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <thread>
#include <vector>

#include <boost/asio.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/log/trivial.hpp>

#include "SlicerService.hpp"
#include "StaticPaths.hpp"

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http  = beast::http;
namespace fs    = std::filesystem;
using tcp       = asio::ip::tcp;
using json      = nlohmann::json;

namespace slic3rw {

// ---------------------------------------------------------------- SseChannel

void SseChannel::push(std::string frame)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_closed)
            return;
        m_frames.push_back(std::move(frame));
    }
    m_cv.notify_one();
}

bool SseChannel::pop(std::string &out, int timeout_ms)
{
    std::unique_lock<std::mutex> lock(m_mutex);
    if (!m_cv.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                       [this] { return m_closed || !m_frames.empty(); }))
        return false; // timed out, nothing to write; the caller sends a comment
    if (m_frames.empty())
        return false; // closed
    out = std::move(m_frames.front());
    m_frames.pop_front();
    return true;
}

void SseChannel::close()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_closed = true;
    }
    m_cv.notify_all();
}

bool SseChannel::closed() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_closed;
}

// ------------------------------------------------------------------- server

struct RpcServer::Impl
{
    SlicerService                  &service;
    std::string                     token;
    asio::io_context                ioc;   // outlives the acceptor and the sockets
    std::unique_ptr<tcp::acceptor>  acceptor;
    std::thread                     accept_thread;
    std::atomic<bool>               stopping{false};
    unsigned short                  port{0};

    std::mutex                                                channels_mutex;
    std::map<unsigned long long, std::shared_ptr<SseChannel>> channels;
    unsigned long long                                        next_channel{1};
    std::string                                               web_root;

    Impl(SlicerService &s, std::string t) : service(s), token(std::move(t)) {}

    /** Answers a GET/HEAD with a file from the workbench bundle, or false when there is nothing to
     *  serve — in which case the caller keeps its 404 (or another route gets a chance). */
    bool serve_static(const std::string &target, const http::request<http::string_body> &req,
                      http::response<http::string_body> &res) const
    {
        if (web_root.empty())
            return false;
        if (req.method() != http::verb::get && req.method() != http::verb::head)
            return false;

        const std::optional<StaticFile> found = resolve_static_file(web_root, target);
        if (!found)
            return false;

        std::ifstream in(found->path, std::ios::binary);
        if (!in)
            return false;
        std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

        res = http::response<http::string_body>{http::status::ok, req.version()};
        res.set(http::field::content_type, mime_for_extension(found->extension));
        // Hashed asset names change with the build; index.html must never be reused, or the page keeps
        // loading the previous bundle against a newer service. no-store rather than no-cache: the shell
        // has no validator to revalidate against, so a cached copy would be served as-is.
        res.set(http::field::cache_control,
                is_entry_document(fs::path(found->path).filename().string()) ? "no-store"
                                                                            : "public, max-age=86400");
        res.body() = std::move(body);
        res.keep_alive(req.keep_alive());
        res.prepare_payload();
        return true;
    }

    // A failure inside the slicer often quotes a Windows error string or a path in the local code
    // page. Serialising that throws ("invalid UTF-8 byte"), which would replace the real reason with
    // a serialisation error, so bad bytes are replaced instead of rejected.
    static std::string dump_json(const json &value)
    {
        return value.dump(-1, ' ', false, json::error_handler_t::replace);
    }

    void emit(const std::string &event, const json &data)
    {
        const std::string frame = "event: " + event + "\ndata: " + dump_json(data) + "\n\n";
        std::lock_guard<std::mutex> lock(channels_mutex);
        for (auto &entry : channels)
            entry.second->push(frame);
    }

    static http::response<http::string_body> make_json(http::status status, unsigned version, const json &body)
    {
        http::response<http::string_body> res{status, version};
        res.set(http::field::content_type, "application/json; charset=utf-8");
        res.body() = dump_json(body);
        res.keep_alive(true);
        res.prepare_payload();
        return res;
    }

    // The token travels either as a bearer header (scripts) or as ?token=
    // (a browser that cannot set headers on an EventSource).
    bool authorized(const http::request<http::string_body> &req) const
    {
        if (token.empty())
            return true;

        const auto auth = req[http::field::authorization];
        if (!auth.empty()) {
            const std::string value(auth.data(), auth.size());
            const std::string prefix = "Bearer ";
            if (value.compare(0, prefix.size(), prefix) == 0 && value.substr(prefix.size()) == token)
                return true;
        }
        const std::string target(req.target());
        const auto        pos = target.find("token=");
        if (pos != std::string::npos) {
            std::string value = target.substr(pos + 6);
            const auto  amp   = value.find('&');
            if (amp != std::string::npos)
                value.resize(amp);
            return value == token;
        }
        return false;
    }

    json dispatch_rpc(const json &request)
    {
        json response{{"jsonrpc", "2.0"}, {"id", request.value("id", json())}};
        if (!request.contains("method") || !request.at("method").is_string()) {
            response["error"] = json{{"code", -32600}, {"message", "no method"}};
            return response;
        }
        const std::string method = request.at("method").get<std::string>();
        try {
            const json params = request.contains("params") ? request.at("params") : json::object();
            response["result"] = service.call(method, params);
        } catch (const RpcError &e) {
            std::fprintf(stderr, "rpc %s refused: %s\n", method.c_str(), e.what());
            std::fflush(stderr);
            response["error"] = json{{"code", e.code()}, {"message", e.what()}};
        } catch (const std::exception &e) {
            // stderr rather than the log: the reason a call failed must survive even when the
            // failure is a broken string that cannot be serialised back to the page.
            std::fprintf(stderr, "rpc %s failed: %s\n", method.c_str(), e.what());
            std::fflush(stderr);
            response["error"] = json{{"code", -32603}, {"message", e.what()}};
        }
        return response;
    }

    void send(http::request<http::string_body> &req, http::response<http::string_body> &res, tcp::socket &socket)
    {
        res.keep_alive(req.keep_alive());
        beast::error_code ec;
        http::write(socket, res, ec);
        if (ec)
            BOOST_LOG_TRIVIAL(warning) << "slic3rw_slicer: write failed: " << ec.message();
    }

    void serve(tcp::socket socket)
    {
        beast::error_code  ec;
        beast::flat_buffer buffer;

        for (;;) {
            http::request<http::string_body> req;
            http::read(socket, buffer, req, ec);
            if (ec == http::error::end_of_stream || ec == asio::error::eof)
                break;
            if (ec) {
                BOOST_LOG_TRIVIAL(warning) << "slic3rw_slicer: read failed: " << ec.message();
                break;
            }

            const std::string target(req.target());
            const bool        is_events = target.rfind("/events", 0) == 0;
            const bool        is_rpc    = target.rfind("/rpc", 0) == 0;
            const bool        is_health = target.rfind("/health", 0) == 0;

            // The bundle before the token check: opening the page is the one request a browser
            // makes without a header, and the page needs to load before it can hold the token.
            if (!is_rpc && !is_events && !is_health) {
                http::response<http::string_body> file_res;
                if (serve_static(target, req, file_res)) {
                    send(req, file_res, socket);
                    if (!req.keep_alive())
                        break;
                    continue;
                }
                // A plain GET that matches nothing in the bundle is a missing file, not a missing
                // token. Answering 401 there sends the reader looking for a credential problem that
                // does not exist (a browser asking for /favicon.ico did exactly that).
                if (req.method() == http::verb::get || req.method() == http::verb::head) {
                    auto res = make_json(http::status::not_found, req.version(),
                                         json{{"code", 404}, {"msg", "no such file: " + target}, {"data", json::object()}});
                    send(req, res, socket);
                    if (!req.keep_alive())
                        break;
                    continue;
                }
            }

            if (!authorized(req) && !is_health) {
                auto res = make_json(http::status::unauthorized, req.version(),
                                     json{{"code", 401}, {"msg", "missing or wrong token"}, {"data", json::object()}});
                send(req, res, socket);
                if (!req.keep_alive())
                    break;
                continue;
            }

            if (is_health) {
                auto res = make_json(http::status::ok, req.version(),
                                     json{{"ok", true}, {"service", "slic3rw_slicer"}, {"port", port}});
                send(req, res, socket);
                if (!req.keep_alive())
                    break;
                continue;
            }

            if (is_events) {
                // SSE: write the header by hand and then stream frames until the
                // client goes away or the server stops.
                auto channel = std::make_shared<SseChannel>();
                unsigned long long id = 0;
                {
                    std::lock_guard<std::mutex> lock(channels_mutex);
                    id                 = next_channel++;
                    channels[id]       = channel;
                }
                const std::string header =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: text/event-stream; charset=utf-8\r\n"
                    "Cache-Control: no-cache\r\n"
                    "Connection: keep-alive\r\n"
                    "X-Accel-Buffering: no\r\n\r\n";
                asio::write(socket, asio::buffer(header), ec);
                if (!ec) {
                    const std::string hello = "event: hello\ndata: {\"service\":\"slic3rw_slicer\"}\n\n";
                    asio::write(socket, asio::buffer(hello), ec);
                }
                std::string frame;
                while (!ec && !stopping) {
                    if (channel->pop(frame, 1000)) {
                        asio::write(socket, asio::buffer(frame), ec);
                    } else {
                        // Keep-alive comment so a dead peer is noticed.
                        static const std::string ping = ": ping\n\n";
                        asio::write(socket, asio::buffer(ping), ec);
                    }
                }
                channel->close();
                {
                    std::lock_guard<std::mutex> lock(channels_mutex);
                    channels.erase(id);
                }
                break;
            }

            if (is_rpc && req.method() == http::verb::post) {
                json request;
                try {
                    request = json::parse(req.body());
                } catch (const std::exception &e) {
                    auto res = make_json(http::status::ok, req.version(),
                                         json{{"jsonrpc", "2.0"}, {"id", nullptr},
                                              {"error", {{"code", -32700}, {"message", e.what()}}}});
                    send(req, res, socket);
                    if (!req.keep_alive())
                        break;
                    continue;
                }
                const json response = dispatch_rpc(request);
                auto       res      = make_json(http::status::ok, req.version(), response);
                send(req, res, socket);
                if (!req.keep_alive())
                    break;
                continue;
            }

            auto res = make_json(http::status::not_found, req.version(),
                                 json{{"code", 404}, {"msg", "no such route: " + target}, {"data", json::object()}});
            send(req, res, socket);
            if (!req.keep_alive())
                break;
        }

        beast::error_code ignored;
        socket.shutdown(tcp::socket::shutdown_both, ignored);
    }

    void accept_loop()
    {
        while (!stopping) {
            tcp::socket socket(acceptor->get_executor());
            beast::error_code ec;
            acceptor->accept(socket, ec);
            if (ec) {
                if (stopping)
                    break;
                BOOST_LOG_TRIVIAL(warning) << "slic3rw_slicer: accept failed: " << ec.message();
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }
            // One thread per connection: a slice can hold a long SSE stream while
            // another client posts commands.
            std::thread([this, s = std::move(socket)]() mutable { serve(std::move(s)); }).detach();
        }
    }
};

RpcServer::RpcServer(SlicerService &service, std::string token)
    : m_impl(new Impl(service, std::move(token)))
{
}

RpcServer::~RpcServer()
{
    stop();
}

bool RpcServer::start(unsigned short port)
{
    beast::error_code ec;
    tcp::endpoint     endpoint(asio::ip::make_address("127.0.0.1", ec), port);
    if (ec)
        return false;

    m_impl->acceptor = std::make_unique<tcp::acceptor>(m_impl->ioc);
    m_impl->acceptor->open(endpoint.protocol(), ec);
    if (ec)
        return false;
    m_impl->acceptor->set_option(asio::socket_base::reuse_address(true), ec);
    m_impl->acceptor->bind(endpoint, ec);
    if (ec)
        return false;
    m_impl->acceptor->listen(asio::socket_base::max_listen_connections, ec);
    if (ec)
        return false;

    beast::error_code port_ec;
    m_impl->port = m_impl->acceptor->local_endpoint(port_ec).port();

    m_impl->accept_thread = std::thread([this]() { m_impl->accept_loop(); });
    return true;
}

void RpcServer::stop()
{
    if (!m_impl || m_impl->stopping.exchange(true))
        return;

    if (m_impl->acceptor) {
        beast::error_code ec;
        m_impl->acceptor->close(ec);
    }
    if (m_impl->accept_thread.joinable())
        m_impl->accept_thread.join();

    {
        std::lock_guard<std::mutex> lock(m_impl->channels_mutex);
        for (auto &entry : m_impl->channels)
            entry.second->close();
        m_impl->channels.clear();
    }
}

unsigned short RpcServer::port() const
{
    return m_impl ? m_impl->port : 0;
}

void RpcServer::set_web_root(std::string directory)
{
    if (m_impl)
        m_impl->web_root = std::move(directory);
}

void RpcServer::emit(const std::string &event, const json &data)
{
    if (m_impl)
        m_impl->emit(event, data);
}

} // namespace slic3rw
