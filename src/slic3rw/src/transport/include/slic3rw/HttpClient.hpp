// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

#pragma once

// A client for the one service: used by the shell to reach pluginhost, by the CLI and by the
// MCP layer. Also an SSE reader, so a consumer that is not a browser gets the same event stream.

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>

namespace httplib {
class Client;
}

namespace slic3rw {

class HttpClient {
public:
    HttpClient(std::string host, int port, std::string token);
    ~HttpClient();

    struct Reply {
        int status = 0;
        std::string body;
        bool ok() const { return status >= 200 && status < 300; }
    };

    Reply get(const std::string& path);
    Reply post(const std::string& path, std::string body, const std::string& content_type = "application/json");
    // Query-string helpers, so callers never hand-build URLs.
    static std::string with_query(const std::string& path, const std::string& key, const std::string& value);

    // Blocking SSE consumption on a worker thread. `on_event` runs on that thread.
    class SseReader {
    public:
        using EventFn = std::function<void(const std::string& event, const std::string& data)>;
        SseReader(std::string host, int port, std::string token);
        ~SseReader();
        void start(std::string path, EventFn on_event);
        void stop();
        bool running() const { return running_.load(); }

    private:
        void run(std::string path, EventFn on_event);
        std::string host_;
        int port_;
        std::string token_;
        std::atomic<bool> stop_{false};
        std::atomic<bool> running_{false};
        std::thread thread_;
    };

private:
    std::unique_ptr<httplib::Client> cli_;
};

}  // namespace slic3rw
