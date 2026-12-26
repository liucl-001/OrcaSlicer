// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// Ownership is the whole security model, so it gets asserted rather than eyeballed: every refusal
// below is a case where one part of the program would otherwise be able to reach another's routes.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "slic3rw/HttpClient.hpp"
#include "slic3rw/HttpServer.hpp"

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

std::string json_field(const std::string& body, const std::string& key) {
    const std::string needle = "\"" + key + "\":\"";
    const size_t at = body.find(needle);
    if (at == std::string::npos)
        return {};
    const size_t begin = at + needle.size();
    const size_t end = body.find('"', begin);
    return end == std::string::npos ? std::string() : body.substr(begin, end - begin);
}

}  // namespace

int main() {
    using namespace slic3rw;
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // progress must survive a hang

    HttpServer shell;
    std::string err;
    if (!shell.start(&err)) {
        std::printf("shell did not start: %s\n", err.c_str());
        return 2;
    }
    const std::string core_token = shell.issue_token(kCoreOwner);
    const std::string alpha_token = shell.issue_token("alpha");

    std::printf("mount rules\n");
    check(shell.routes().mount("/api", "beta", [](const auto&, auto&, const auto&) {}) ==
              MountResult::not_owned,
          "a plugin cannot mount /api");
    check(shell.routes().mount("/p/beta", "alpha", [](const auto&, auto&, const auto&) {}) ==
              MountResult::not_owned,
          "a plugin cannot mount another plugin's namespace");
    check(shell.routes().mount("/p/alpha", "alpha", [](const auto&, auto&, const auto&) {}) ==
              MountResult::ok,
          "a plugin may mount its own namespace");

    shell.routes().mount("/api", kCoreOwner, [](const httplib::Request& req, httplib::Response& res,
                                                const Ctx& ctx) {
        if (!req.body.empty()) {
            // Echo something only core can see, used by the proxy test below.
            HttpServer::ok_json(res, "{\"who\":\"" + ctx.owner + "\",\"body\":\"" + req.body + "\"}");
            return;
        }
        HttpServer::ok_json(res, "{\"who\":\"" + ctx.owner + "\"}");
    });
    shell.routes().mount("/p/alpha", "alpha", [](const httplib::Request& req, httplib::Response& res,
                                                 const Ctx& ctx) {
        HttpServer::ok_json(res, "{\"owner\":\"" + ctx.owner + "\",\"subpath\":\"" + ctx.subpath +
                                     "\",\"method\":\"" + req.method + "\"}");
    });
    check(shell.mount_events("/p/alpha", "alpha"), "events route mounted for alpha");
    check(shell.mount_events("/api", kCoreOwner), "events route mounted for core");
    check(shell.mount_plugin_gateway(), "publish gateway mounted");

    const auto base = shell.base_url();
    const std::string host = "127.0.0.1";

    std::printf("identity\n");
    {
        httplib::Client anon(host, shell.port());
        anon.set_read_timeout(5, 0);
        auto res = anon.Get("/api/who");
        check(res && res->status == 401, "no token is 401");
    }
    {
        HttpClient stranger(host, shell.port(), "not-a-token");
        check(stranger.get("/api/who").status == 401, "unknown token is 401");
    }
    {
        HttpClient alpha(host, shell.port(), alpha_token);
        check(alpha.get("/api/who").status == 403, "alpha cannot reach core's /api");
        auto own = alpha.get("/p/alpha/tool/run");
        check(own.ok() && json_field(own.body, "subpath") == "/tool/run",
              "alpha reaches its own route with the prefix stripped");
        check(alpha.get("/p/nope/thing").status == 404, "an unmounted path is 404");
    }
    {
        HttpClient core(host, shell.port(), core_token);
        check(core.get("/p/alpha/tool/run").status == 403,
              "core does not inherit plugin routes (isolation is symmetric)");
        check(core.get("/api/who").ok(), "core reaches its own route");
    }

    std::printf("event bus\n");
    {
        std::atomic<int>  alpha_frames{0};
        std::atomic<int>  foreign_frames{0};
        std::string       last_event;
        HttpClient::SseReader reader(host, shell.port(), alpha_token);
        reader.start("/p/alpha/events", [&](const std::string& event, const std::string& data) {
            ++alpha_frames;
            last_event = event + ":" + data;
        });
        HttpClient::SseReader watcher(host, shell.port(), core_token);
        watcher.start("/api/events?topics=/p/alpha/", [&](const std::string&, const std::string&) {
            ++foreign_frames;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(200));

        HttpClient alpha(host, shell.port(), alpha_token);
        check(alpha.post(HttpClient::with_query("/api/plugin/publish", "topic", "/p/alpha/log") +
                             "&" + "event=tick",
                         "progress 42")
                  .ok(),
              "alpha publishes into its own namespace through the gateway");
        check(!alpha.post(HttpClient::with_query("/api/plugin/publish", "topic", "/p/beta/log") +
                              "&event=tick",
                          "hijack")
                   .ok(),
              "alpha cannot publish into beta's namespace");
        check(!alpha.post(HttpClient::with_query("/api/plugin/publish", "topic", "/api/state") +
                              "&event=tick",
                          "hijack")
                   .ok(),
              "alpha cannot publish into core's namespace");

        for (int i = 0; i < 60 && alpha_frames == 0; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        check(alpha_frames > 0 && last_event == "tick:progress 42",
              "alpha's panel receives the frame it published (" + last_event + ")");
        check(foreign_frames > 0, "a core reader subscribed to /p/alpha/ sees the same frame");
        reader.stop();
        watcher.stop();
    }
    {
        HttpClient alpha(host, shell.port(), alpha_token);
        check(alpha.get("/p/alpha/events?topics=/p/beta/").status == 403,
              "alpha cannot subscribe to beta's topics");
    }

    std::printf("proxy to pluginhost\n");
    {
        // Same topology as the real thing: the plugin is its own service on its own port, with its
        // own token, and holds the same route rules.
        HttpServer plugin;
        std::string perr;
        if (!plugin.start(&perr)) {
            std::printf("plugin service did not start: %s\n", perr.c_str());
            return 2;
        }
        const std::string plugin_token = plugin.issue_token("alpha");
        plugin.routes().mount("/p/alpha", "alpha",
                              [](const httplib::Request& req, httplib::Response& res, const Ctx& ctx) {
                                  HttpServer::ok_json(res, "{\"at\":\"plugin\",\"subpath\":\"" +
                                                               ctx.subpath + "\",\"body\":\"" +
                                                               req.body + "\"}");
                              });
        plugin.mount_events("/p/alpha", "alpha");

        HttpServer front;
        std::string ferr;
        if (!front.start(&ferr)) {
            std::printf("front service did not start: %s\n", ferr.c_str());
            return 2;
        }
        const std::string front_token = front.issue_token("alpha");
        check(front.mount_proxy("/p/alpha", "alpha", "127.0.0.1", plugin.port(), plugin_token),
              "proxy mounted on the plugin's namespace");

        HttpClient panel("127.0.0.1", front.port(), front_token);
        auto reply = panel.get("/p/alpha/tool/run?x=1&token=" + front_token);
        check(reply.ok(), "the panel reaches the plugin through the shell");
        check(json_field(reply.body, "at") == "plugin", "the plugin answered, not the shell");
        check(json_field(reply.body, "subpath") == "/tool/run",
              "the plugin sees its own path, not the shell's prefix");

        // The plugin's token must not be visible to the panel, and the shell's must not leak out.
        HttpClient probe(host, plugin.port(), front_token);
        check(probe.get("/p/alpha/tool/run").status == 401,
              "the shell's token does not work against the plugin directly");

        front.stop();
        plugin.stop();
    }

    shell.stop();
    std::printf("\ntransport_smoke: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
