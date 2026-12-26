// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// Scratch probe: confirm the three cpp-httplib behaviours the transport depends on, in this exact
// toolchain, before anything is built on top of them.
//   1. a catch-all route can be registered and reached (we route ourselves, the library only listens)
//   2. a pre-routing handler can reject a request before it reaches any handler
//   3. an SSE-ish reply can be streamed chunk by chunk without a Content-Length
#include <cstdio>
#include <string>
#include <thread>

#include "httplib.h"

int main()
{
    httplib::Server server;

    // 2. Reject before routing: this is where route ownership will be enforced.
    server.set_pre_routing_handler([](const httplib::Request& req, httplib::Response& res) {
        if (req.path.rfind("/p/denied", 0) == 0) {
            res.status = 403;
            res.set_content("blocked by pre-routing\n", "text/plain");
            return httplib::Server::HandlerResponse::Handled;
        }
        return httplib::Server::HandlerResponse::Unhandled;
    });

    // 1. Catch-all for GET and POST; anything the pre-routing handler did not eat lands here.
    const auto catch_all = [](const httplib::Request& req, httplib::Response& res) {
        if (req.path == "/events") {
            // 3. Streamed reply: no length, the connection delimits the body.
            res.set_chunked_content_provider(
                "text/event-stream",
                [frames = 0](size_t, httplib::DataSink& sink) mutable {
                    if (!sink.is_writable())
                        return false;
                    if (frames >= 2) {
                        sink.done(); // the terminating chunk: returning false alone aborts instead
                        return true;
                    }
                    const std::string frame =
                        "event: tick\ndata: " + std::to_string(frames) + "\n\n";
                    ++frames;
                    sink.write(frame.data(), frame.size());
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    return true;
                });
            return;
        }
        res.set_content(std::string("path=") + req.path + " method=" + req.method + " body=" + req.body +
                            "\n",
                        "text/plain");
    };
    server.Get(R"(/.*)", catch_all);
    server.Post(R"(/.*)", catch_all);

    const int port = server.bind_to_any_port("127.0.0.1");
    if (port <= 0) {
        std::printf("probe: bind failed\n");
        return 1;
    }
    std::thread worker([&server] { server.listen_after_bind(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    int failures = 0;
    const auto check = [&failures](bool ok, const std::string& what) {
        std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
        if (!ok)
            ++failures;
    };

    httplib::Client client("127.0.0.1", port);
    client.set_read_timeout(5, 0);

    {
        const auto res = client.Get("/app/index.html");
        check(res && res->status == 200 && res->body.find("path=/app/index.html") != std::string::npos,
              "catch-all GET reaches the handler");
    }
    {
        const auto res = client.Post("/api/rpc", "{\"a\":1}", "application/json");
        check(res && res->status == 200 && res->body.find("body={\"a\":1}") != std::string::npos,
              "catch-all POST carries the body");
    }
    {
        const auto res = client.Get("/p/denied/index.html");
        check(res && res->status == 403, "pre-routing handler rejects before routing");
    }
    {
        std::string seen;
        const auto  res = client.Get("/events", [&seen](const char* data, size_t len) {
            seen.append(data, len);
            return true;
        });
        std::string escaped;
        for (char c : seen)
            escaped += (c == '\n' ? std::string("\\n") : std::string(1, c));
        std::printf("  [stream] status=%d err=%s bytes=%zu body=%s\n", res ? res->status : -1,
                    res ? httplib::to_string(res.error()).c_str() : "n/a", seen.size(), escaped.c_str());
        check(res && res->status == 200 && seen.find("event: tick") != std::string::npos &&
                  seen.find("data: 1") != std::string::npos,
              "chunked provider streams SSE frames: " + std::to_string(seen.size()) + " bytes");
    }

    server.stop();
    worker.join();
    std::printf("probe: %d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
