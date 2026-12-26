// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

#include "slic3rw/HttpClient.hpp"

#include <chrono>
#include <cstdio>

#include <httplib.h>

namespace slic3rw {
namespace {

// httplib percent-encodes values itself, so this only has to be safe for the key side.
std::string encode_min(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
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

}  // namespace

HttpClient::HttpClient(std::string host, int port, std::string token)
    : cli_(std::make_unique<httplib::Client>(host, port)) {
    cli_->set_read_timeout(30, 0);
    cli_->set_write_timeout(30, 0);
    cli_->set_connection_timeout(5, 0);
    cli_->set_default_headers({{"Authorization", "Bearer " + token}});
}

HttpClient::~HttpClient() = default;

std::string HttpClient::with_query(const std::string& path, const std::string& key,
                                   const std::string& value) {
    return path + (path.find('?') == std::string::npos ? "?" : "&") + encode_min(key) + "=" +
           encode_min(value);
}

HttpClient::Reply HttpClient::get(const std::string& path) {
    Reply reply;
    if (auto res = cli_->Get(path)) {
        reply.status = res->status;
        reply.body = res->body;
    } else {
        reply.status = -1;
        reply.body = std::string("transport error: ") + httplib::to_string(res.error());
    }
    return reply;
}

HttpClient::Reply HttpClient::post(const std::string& path, std::string body,
                                   const std::string& content_type) {
    Reply reply;
    auto res = cli_->Post(path, body, content_type);
    if (res)
        return {res->status, res->body};
    reply.status = -1;
    reply.body = std::string("transport error: ") + httplib::to_string(res.error());
    return reply;
}

HttpClient::SseReader::SseReader(std::string host, int port, std::string token)
    : host_(std::move(host)), port_(port), token_(std::move(token)) {}

HttpClient::SseReader::~SseReader() { stop(); }

void HttpClient::SseReader::start(std::string path, EventFn on_event) {
    if (running_)
        return;
    stop_ = false;
    running_ = true;
    thread_ = std::thread([this, path = std::move(path), on_event = std::move(on_event)] {
        run(std::move(path), std::move(on_event));
        running_ = false;
    });
}

void HttpClient::SseReader::stop() {
    stop_ = true;
    if (thread_.joinable())
        thread_.join();
}

void HttpClient::SseReader::run(std::string path, EventFn on_event) {
    httplib::Client cli(host_, port_);
    // The server pings every second when idle, so a blocked read always comes back and the stop flag
    // is seen within about a second.
    cli.set_read_timeout(2, 0);
    cli.set_default_headers({{"Authorization", "Bearer " + token_}, {"Accept", "text/event-stream"}});

    std::string buffer;
    std::string event = "message";
    std::string data;
    bool          data_seen = false;

    cli.Get(path, [&](const char* chunk, size_t len) {
        buffer.append(chunk, len);
        size_t pos = 0;
        while (true) {
            const size_t nl = buffer.find('\n', pos);
            if (nl == std::string::npos)
                break;
            std::string line = buffer.substr(pos, nl - pos);
            pos = nl + 1;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.empty()) {  // frame boundary
                if (data_seen && on_event)
                    on_event(event, data);
                event = "message";
                data.clear();
                data_seen = false;
                continue;
            }
            if (line[0] == ':')
                continue;  // comment / heartbeat
            const size_t colon = line.find(':');
            std::string field = colon == std::string::npos ? line : line.substr(0, colon);
            std::string value = colon == std::string::npos ? std::string() : line.substr(colon + 1);
            if (!value.empty() && value.front() == ' ')
                value.erase(0, 1);
            if (field == "event") {
                event = value;
            } else if (field == "data") {
                if (!data.empty())
                    data += '\n';
                data += value;
                data_seen = true;
            }
        }
        if (pos > 0)
            buffer.erase(0, pos);
        return !stop_.load();
    });
}

}  // namespace slic3rw
