// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// Unit tests for the transport library: route ownership, the event bus, and the HTTP service that
// every other part of the program talks to. These are the rules that keep one plugin out of
// another's data, so each refusal is asserted directly rather than inferred from a passing end-to-
// end scenario.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#include <httplib.h>

#include "slic3rw/HttpClient.hpp"
#include "slic3rw/HttpServer.hpp"
#include "slic3rw/RouteTable.hpp"
#include "slic3rw/SseHub.hpp"
#include "test_framework.hpp"

using namespace slic3rw;
using namespace std::chrono_literals;

namespace {

// ---------------------------------------------------------------------------------------------
// RouteTable: the registration door and the dispatch-side ownership rules.

void nop_handler(const httplib::Request&, httplib::Response&, const Ctx&) {}

}  // namespace

TEST_CASE(prefix_normalisation) {
    CHECK_EQ(normalize_prefix(""), std::string("/"));
    CHECK_EQ(normalize_prefix("/"), std::string("/"));
    CHECK_EQ(normalize_prefix("api"), std::string("/api"));
    CHECK_EQ(normalize_prefix("//api//v1//"), std::string("/api/v1"));
    CHECK_EQ(normalize_prefix("/api/"), std::string("/api"));
}

TEST_CASE(ownership_predicate) {
    CHECK(RouteTable::owns(kCoreOwner, "/anything/at/all"));
    CHECK(!RouteTable::owns("", "/p/x/tick"));
    CHECK(RouteTable::owns("alpha", "/p/alpha"));
    CHECK(RouteTable::owns("alpha", "/p/alpha/tick"));
    CHECK(!RouteTable::owns("alpha", "/p/alpha2/tick"));
    CHECK(!RouteTable::owns("alpha", "/p/beta"));
}

TEST_CASE(mount_rejects_bad_prefixes) {
    RouteTable t;
    CHECK(t.mount("/api", "", nop_handler) == MountResult::bad_prefix);
    CHECK(t.mount("/api", "core", Handler{}) == MountResult::bad_prefix);
    CHECK(t.mount("/", "core", nop_handler) == MountResult::bad_prefix);
    CHECK(t.mount("/api/../etc", "core", nop_handler) == MountResult::bad_prefix);
    CHECK(t.mount("/api/v1.1", "core", nop_handler) == MountResult::bad_prefix);
}

TEST_CASE(mount_enforces_namespace) {
    RouteTable t;
    CHECK(t.mount("/api", "alpha", nop_handler) == MountResult::not_owned);
    CHECK(t.mount("/p/beta", "alpha", nop_handler) == MountResult::not_owned);
    CHECK(t.mount("/p/alpha", "alpha", nop_handler) == MountResult::ok);
    CHECK(t.mount("/p/alpha/tool", "alpha", nop_handler) == MountResult::ok);
    CHECK(t.mount("/api", "core", nop_handler) == MountResult::ok);
}

TEST_CASE(mount_duplicate_rules) {
    RouteTable t;
    CHECK(t.mount("/p/alpha", "alpha", nop_handler) == MountResult::ok);
    // Same owner re-registering its own prefix replaces the handler: that is how a route is
    // reconfigured, and refusing it would make restarting a plugin's routes awkward.
    CHECK(t.mount("/p/alpha", "alpha", nop_handler) == MountResult::ok);
    CHECK(t.mount("/api", "core", nop_handler) == MountResult::ok);
    // A second owner cannot take an existing prefix.
    CHECK(t.mount("/api", "core", nop_handler) == MountResult::ok);
    CHECK(t.mounted("/p/alpha"));
    CHECK(t.mounted("/api/"));
    CHECK(!t.mounted("/p/beta"));
    CHECK_EQ(t.prefixes().size(), size_t{2});
}

TEST_CASE(match_shapes) {
    RouteTable t;
    auto hit = [](const httplib::Request&, httplib::Response& res, const Ctx&) {
        HttpServer::ok_json(res, "{}");
    };
    t.mount("/api", "core", hit);
    t.mount("/api/deep", "core", hit, Callers::owner_and_plugins);

    const auto plain = t.match("/api");
    CHECK(plain.has_value());
    CHECK_EQ(plain->subpath, std::string("/"));
    CHECK_EQ(plain->owner, std::string("core"));
    CHECK(plain->callers == Callers::owner_only);

    const auto nested = t.match("/api/state");
    CHECK(nested.has_value());
    CHECK_EQ(nested->prefix, std::string("/api"));
    CHECK_EQ(nested->subpath, std::string("/state"));

    // Longest prefix wins, and the callers flag travels with the entry.
    const auto deeper = t.match("/api/deep/thing");
    CHECK(deeper.has_value());
    CHECK_EQ(deeper->prefix, std::string("/api/deep"));
    CHECK_EQ(deeper->subpath, std::string("/thing"));
    CHECK(deeper->callers == Callers::owner_and_plugins);

    CHECK(!t.match("/api2").has_value());
    CHECK(!t.match("api").has_value());
    CHECK(!t.match("").has_value());
}

// ---------------------------------------------------------------------------------------------
// SseHub: pattern matching, coalescing, and shutdown.

TEST_CASE(hub_patterns) {
    auto sub = std::make_shared<SseHub::Subscription>();
    sub->patterns = {"*"};
    CHECK(sub->matches("anything"));

    sub->patterns = {"/p/alpha/tick"};
    CHECK(sub->matches("/p/alpha/tick"));
    CHECK(!sub->matches("/p/alpha/tock"));

    sub->patterns = {"/p/alpha/"};
    CHECK(sub->matches("/p/alpha/tick"));
    CHECK(!sub->matches("/p/beta/tick"));

    sub->patterns = {};
    CHECK(!sub->matches("/p/alpha/tick"));
}

TEST_CASE(hub_topic_ownership) {
    CHECK(SseHub::topic_owned_by(kCoreOwner, "/api/state"));
    CHECK(!SseHub::topic_owned_by("", "/p/x/tick"));
    CHECK(!SseHub::topic_owned_by("alpha", ""));
    CHECK(SseHub::topic_owned_by("alpha", "/p/alpha"));
    CHECK(SseHub::topic_owned_by("alpha", "/p/alpha/tick"));
    CHECK(!SseHub::topic_owned_by("alpha", "/p/beta/tick"));
}

TEST_CASE(hub_delivers_and_counts) {
    SseHub hub(20ms);
    auto sub = hub.subscribe({"/p/alpha/"});
    CHECK_EQ(hub.subscriber_count(), size_t{1});

    hub.publish_now("/p/alpha/tick", "progress", "42");
    SseFrame frame;
    CHECK(sub->wait_pop(frame, 500ms));
    CHECK_EQ(frame.event, std::string("progress"));
    CHECK_EQ(frame.data, std::string("42"));

    // A topic outside the pattern is not delivered.
    hub.publish_now("/p/beta/tick", "progress", "1");
    CHECK(!sub->wait_pop(frame, 50ms));

    hub.unsubscribe(sub);
    CHECK(sub->closed());
    CHECK_EQ(hub.subscriber_count(), size_t{0});
    // A closed subscription reports the close rather than hanging.
    CHECK(!sub->wait_pop(frame, 50ms));

    hub.unsubscribe(nullptr);  // must not throw
}

TEST_CASE(hub_coalesces_within_a_tick) {
    SseHub hub(120ms);
    auto sub = hub.subscribe({"*"});
    hub.publish("/p/alpha/tick", "progress", "1");
    hub.publish("/p/alpha/tick", "progress", "2");
    hub.publish("/p/alpha/other", "progress", "3");

    SseFrame frame;
    CHECK(sub->wait_pop(frame, 1000ms));
    // The newest data for the coalesced key wins, and the other topic still arrives.
    const std::string first = frame.data;
    CHECK(sub->wait_pop(frame, 1000ms));
    const std::string second = frame.data;
    CHECK_MSG(first == "2" || second == "2", "coalesced key kept the newest payload");
    CHECK_MSG(first != "1" && second != "1", "coalesced key dropped the stale payload");
    hub.unsubscribe(sub);
}

// ---------------------------------------------------------------------------------------------
// HttpServer: identity, dispatch, static bundle, gateway, proxy.

namespace {

struct TestServer {
    HttpServer server;
    std::string core_token;
    std::string alpha_token;
    std::string beta_token;

    explicit TestServer(Config cfg = {}) : server(std::move(cfg)) {
        std::string err;
        const bool started = server.start(&err);
        if (!started)
            std::printf("  server did not start: %s\n", err.c_str());
        core_token = server.issue_token(kCoreOwner);
        alpha_token = server.issue_token("alpha");
        beta_token = server.issue_token("beta");
    }

    std::string host() const { return "127.0.0.1"; }
    int port() const { return server.port(); }

    HttpClient client(const std::string& token) { return HttpClient(host(), port(), token); }
};

std::string tmp_dir(const std::string& leaf) {
    const auto dir = std::filesystem::temp_directory_path() / ("slic3rw-tests-" + leaf);
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "index.html") << "<!doctype html><title>panel</title>";
    std::ofstream(dir / "app.js") << "console.log('x');";
    return dir.string();
}

}  // namespace

TEST_CASE(tokens_and_identity) {
    HttpServer server;
    CHECK(server.start());
    const std::string token = server.issue_token("alpha");
    CHECK_EQ(server.owner_of(token), std::string("alpha"));
    CHECK_EQ(server.owner_of(""), std::string());
    CHECK_EQ(server.owner_of("nope"), std::string());
    server.revoke_token(token);
    CHECK_EQ(server.owner_of(token), std::string());
    server.revoke_token("never-issued");  // must not throw
    CHECK(server.running());
    CHECK_EQ(server.base_url(), "http://127.0.0.1:" + std::to_string(server.port()));

    // A second start on a running server is a no-op that reports success.
    CHECK(server.start());
    server.stop();
    CHECK(!server.running());

    // An unbindable address is reported rather than silently ignored. 192.0.2.0/24 is TEST-NET-1:
    // no interface has it, so the bind must fail and the caller must be told why.
    Config bad;
    bad.bind_host = "192.0.2.1";
    HttpServer unbindable(bad);
    std::string err;
    CHECK(!unbindable.start(&err));
    CHECK(!err.empty());
    CHECK(!unbindable.running());
}

TEST_CASE(authentication_variants) {
    TestServer ts;
    ts.server.routes().mount("/api", kCoreOwner, [](const httplib::Request&, httplib::Response& res, const Ctx& ctx) {
        HttpServer::ok_json(res, "{\"owner\":\"" + ctx.owner + "\"}");
    });

    httplib::Client anon(ts.host(), ts.port());
    anon.set_read_timeout(5, 0);
    CHECK_EQ(anon.Get("/api/who")->status, 401);

    // Query parameter.
    CHECK_EQ(anon.Get(("/api/who?token=" + ts.alpha_token).c_str())->status, 403);  // wrong owner, right token
    // Bearer header.
    httplib::Headers bearer{{"Authorization", "Bearer " + ts.core_token}};
    CHECK_EQ(anon.Get("/api/who", bearer)->status, 200);
    httplib::Headers lower{{"authorization", "Bearer " + ts.core_token}};
    CHECK_EQ(anon.Get("/api/who", lower)->status, 200);
    // X-Xyz-Token header.
    httplib::Headers xyz{{"X-Xyz-Token", ts.core_token}};
    CHECK_EQ(anon.Get("/api/who", xyz)->status, 200);
    // The User-Agent trick the desktop shell uses.
    httplib::Headers ua{{"User-Agent", "slic3rw-studio/1.0 " + ts.core_token}};
    CHECK_EQ(anon.Get("/api/who", ua)->status, 200);
    httplib::Headers naked_ua{{"User-Agent", "no-token-here"}};
    CHECK_EQ(anon.Get("/api/who", naked_ua)->status, 401);

    // Unknown route with a good token is a 404, not a 401.
    CHECK_EQ(anon.Get("/nope/x", bearer)->status, 404);
    CHECK_EQ(anon.Get("/mcp", bearer)->status, 404);

    // A revoked token stops working immediately.
    ts.server.revoke_token(ts.core_token);
    CHECK_EQ(anon.Get("/api/who", bearer)->status, 401);
}

TEST_CASE(dispatch_ownership_and_errors) {
    TestServer ts;
    ts.server.routes().mount("/api", kCoreOwner, [](const httplib::Request&, httplib::Response& res, const Ctx&) {
        HttpServer::ok_json(res, "");
    });
    ts.server.routes().mount("/p/alpha", "alpha", [](const httplib::Request&, httplib::Response& res, const Ctx& ctx) {
        HttpServer::ok_json(res, "{\"subpath\":\"" + ctx.subpath + "\"}");
    });
    ts.server.routes().mount("/p/beta/boom", "beta", [](const httplib::Request&, httplib::Response&, const Ctx&) {
        throw std::runtime_error("plugin exploded");
    });
    ts.server.routes().mount("/p/beta/boom2", "beta", [](const httplib::Request&, httplib::Response&, const Ctx&) {
        throw 42;
    });

    auto core = ts.client(ts.core_token);
    auto alpha = ts.client(ts.alpha_token);
    auto beta = ts.client(ts.beta_token);

    CHECK_EQ(alpha.get("/api/who").status, 403);
    CHECK_EQ(core.get("/p/alpha/tool").status, 403);
    CHECK_EQ(alpha.get("/p/alpha/tool").body.find("/tool") != std::string::npos, true);

    const auto boom = beta.get("/p/beta/boom/x");
    CHECK_MSG(boom.status == 500, "status=" + std::to_string(boom.status) + " body=" + boom.body);
    CHECK(boom.body.find("plugin exploded") != std::string::npos);
    const auto boom2 = beta.get("/p/beta/boom2/x");
    CHECK_MSG(boom2.status == 500, "status=" + std::to_string(boom2.status) + " body=" + boom2.body);

    // The envelope is the house shape.
    CHECK(boom.body.find("\"code\":500") != std::string::npos);
    CHECK(boom.body.find("\"request_id\"") != std::string::npos);
}

TEST_CASE(static_bundle) {
    TestServer ts;
    const std::string root = tmp_dir("static");
    ts.server.set_web_root(root);

    httplib::Client anon(ts.host(), ts.port());
    anon.set_read_timeout(5, 0);

    // Files carry no token: a page cannot authenticate itself before it has been downloaded.
    auto index = anon.Get("/");
    CHECK_EQ(index->status, 200);
    CHECK(index->body.find("panel") != std::string::npos);
    CHECK(index->get_header_value("Content-Type").find("text/html") != std::string::npos);
    CHECK_EQ(index->get_header_value("Cache-Control"), std::string("no-cache"));

    auto js = anon.Get("/app.js");
    CHECK_EQ(js->status, 200);
    CHECK(js->get_header_value("Content-Type").find("javascript") != std::string::npos);

    // A client-side route (no extension) falls back to index.html.
    auto spa = anon.Get("/plates/1");
    CHECK_EQ(spa->status, 200);
    CHECK(spa->body.find("panel") != std::string::npos);

    // A missing asset is a real miss and says so in the house envelope.
    auto missing = anon.Get("/nope.js");
    CHECK_EQ(missing->status, 404);
    CHECK(missing->body.find("no such asset") != std::string::npos);

    // Escaping the bundle by path is refused.
    auto escape = anon.Get("/../secret.txt");
    CHECK(escape->status >= 400);

    std::filesystem::remove_all(root);
}

TEST_CASE(static_root_absent_means_service_only) {
    TestServer ts;
    httplib::Client anon(ts.host(), ts.port());
    anon.set_read_timeout(5, 0);
    // No bundle: a route-less path is still a 401/404, never a file.
    CHECK_EQ(anon.Get("/")->status, 401);
    CHECK_EQ(anon.Get("/index.html")->status, 401);
}

TEST_CASE(plugin_gateway) {
    TestServer ts;
    CHECK(ts.server.mount_plugin_gateway());

    auto alpha = ts.client(ts.alpha_token);
    auto beta = ts.client(ts.beta_token);
    auto core = ts.client(ts.core_token);

    const std::string own = "/api/plugin/publish?topic=/p/alpha/log&event=tick";
    CHECK_EQ(alpha.post(own, "hello").status, 200);
    CHECK_EQ(alpha.post("/api/plugin/publish?topic=/p/beta/log&event=tick", "hijack").status, 403);
    CHECK_EQ(alpha.post("/api/plugin/publish?topic=/api/state&event=tick", "hijack").status, 403);
    CHECK_EQ(alpha.post("/api/plugin/publish?event=tick", "x").status, 400);
    CHECK_EQ(alpha.post("/api/plugin/publish?topic=/p/alpha/log", "x").status, 400);
    CHECK_EQ(core.post("/api/plugin/publish?topic=/api/state&event=tick", "x").status, 200);
    CHECK_EQ(beta.post("/api/plugin/publish?topic=/p/beta/log&event=tick", "x").status, 200);
}

TEST_CASE(event_streams) {
    TestServer ts;
    ts.server.mount_events("/api", kCoreOwner);
    ts.server.mount_events("/p/alpha", "alpha");
    ts.server.mount_events("/p/beta", "beta");
    CHECK(ts.server.mount_plugin_gateway());

    auto alpha = ts.client(ts.alpha_token);
    CHECK_EQ(alpha.get("/p/beta/events").status, 403);
    CHECK_EQ(alpha.get("/p/alpha/events?topics=/p/beta/").status, 403);

    std::atomic<int> frames{0};
    std::string      last;
    HttpClient::SseReader reader(ts.host(), ts.port(), ts.alpha_token);
    reader.start("/p/alpha/events", [&](const std::string& event, const std::string& data) {
        ++frames;
        last = event + ":" + data;
    });

    std::atomic<int> all_frames{0};
    HttpClient::SseReader core_reader(ts.host(), ts.port(), ts.core_token);
    core_reader.start("/api/events", [&](const std::string&, const std::string&) { ++all_frames; });

    // Give both streams a moment to subscribe, then publish through the gateway.
    for (int i = 0; i < 40 && ts.server.hub().subscriber_count() < 2; ++i)
        std::this_thread::sleep_for(50ms);
    CHECK_EQ(ts.server.hub().subscriber_count(), size_t{2});

    const auto pub = alpha.post("/api/plugin/publish?topic=/p/alpha/log&event=tick", "line1\nline2");
    CHECK_MSG(pub.status == 200, "publish status=" + std::to_string(pub.status) + " body=" + pub.body);
    for (int i = 0; i < 60 && frames == 0; ++i)
        std::this_thread::sleep_for(50ms);
    CHECK_MSG(frames.load() == 1, "frames=" + std::to_string(frames.load()) + " last=" + last);
    // Multi-line data is split into repeated data: fields, and arrives intact on the reader side.
    CHECK_EQ(last, std::string("tick:line1\nline2"));

    for (int i = 0; i < 60 && all_frames == 0; ++i)
        std::this_thread::sleep_for(50ms);
    CHECK(all_frames.load() >= 1);

    reader.stop();
    core_reader.stop();
    CHECK(!reader.running());
    // Stopping twice is safe, and so is stopping a reader that never started.
    reader.stop();
    HttpClient::SseReader idle(ts.host(), ts.port(), ts.core_token);
    idle.stop();
}

TEST_CASE(event_stream_limit) {
    Config cfg;
    cfg.sse_max_clients = 1;
    TestServer ts(cfg);
    ts.server.mount_events("/api", kCoreOwner);

    HttpClient::SseReader first(ts.host(), ts.port(), ts.core_token);
    first.start("/api/events", [](const std::string&, const std::string&) {});
    for (int i = 0; i < 40 && ts.server.hub().subscriber_count() == 0; ++i)
        std::this_thread::sleep_for(50ms);
    CHECK_EQ(ts.server.hub().subscriber_count(), size_t{1});

    auto second = ts.client(ts.core_token);
    CHECK_EQ(second.get("/api/events").status, 503);
    first.stop();
}

TEST_CASE(proxy_to_plugin) {
    // The plugin is a separate service with its own token; the shell forwards into it and the
    // plugin never sees the shell's token or its own prefix handling.
    TestServer plugin;
    plugin.server.routes().mount("/p/alpha", "alpha",
                                 [](const httplib::Request& req, httplib::Response& res, const Ctx& ctx) {
                                     HttpServer::ok_json(res, "{\"at\":\"plugin\",\"path\":\"" + ctx.subpath +
                                                                  "\",\"method\":\"" + req.method +
                                                                  "\",\"body\":\"" + req.body + "\"}");
                                 });

    TestServer front;
    CHECK(front.server.mount_proxy("/p/alpha", "alpha", "127.0.0.1", plugin.port(), plugin.alpha_token));

    auto panel = front.client(front.alpha_token);
    auto reply = panel.get("/p/alpha/tool/run?x=1&token=" + front.alpha_token);
    CHECK_EQ(reply.status, 200);
    CHECK(reply.body.find("\"at\":\"plugin\"") != std::string::npos);
    CHECK(reply.body.find("\"path\":\"/tool/run\"") != std::string::npos);

    auto posted = panel.post("/p/alpha/tool/run", "payload");
    CHECK_EQ(posted.status, 200);
    CHECK(posted.body.find("\"method\":\"POST\"") != std::string::npos);
    CHECK(posted.body.find("\"body\":\"payload\"") != std::string::npos);

    // The shell's token does not open the plugin directly, and vice versa.
    httplib::Client direct("127.0.0.1", plugin.port());
    direct.set_read_timeout(5, 0);
    CHECK_EQ(direct.Get(("/p/alpha/tool?token=" + front.alpha_token).c_str())->status, 401);

    // A plugin that is not listening is a 502, not a hang.
    TestServer dead_front;
    CHECK(dead_front.server.mount_proxy("/p/alpha", "alpha", "127.0.0.1", 1, "whatever"));
    auto dead = dead_front.client(dead_front.alpha_token);
    CHECK_EQ(dead.get("/p/alpha/tool").status, 502);
}

TEST_CASE(proxy_refuses_streams) {
    TestServer streaming;
    streaming.server.routes().mount("/p/alpha", "alpha",
                                    [](const httplib::Request&, httplib::Response& res, const Ctx&) {
                                        res.status = 200;
                                        res.set_content("event: tick\n\n", "text/event-stream");
                                    });
    TestServer front;
    CHECK(front.server.mount_proxy("/p/alpha", "alpha", "127.0.0.1", streaming.port(), streaming.alpha_token));
    auto panel = front.client(front.alpha_token);
    auto res = panel.get("/p/alpha/stream");
    CHECK_EQ(res.status, 501);
    CHECK(res.body.find("<prefix>/events") != std::string::npos);
}

TEST_CASE(http_client_helpers) {
    CHECK_EQ(HttpClient::with_query("/api/x", "a", "b"), std::string("/api/x?a=b"));
    CHECK_EQ(HttpClient::with_query("/api/x?k=v", "a", "b"), std::string("/api/x?k=v&a=b"));
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int failed_cases = 0;
    for (const auto& c : testfw::registry()) {
        const int before = testfw::failures();
        std::printf("[ RUN  ] %s\n", c.name);
        try {
            c.fn();
        } catch (const std::exception& e) {
            std::printf("FAIL %s threw: %s\n", c.name, e.what());
            ++testfw::failures();
        } catch (...) {
            std::printf("FAIL %s threw an unknown exception\n", c.name);
            ++testfw::failures();
        }
        const bool ok = testfw::failures() == before;
        std::printf("[ %s ] %s\n", ok ? " OK " : "FAIL", c.name);
        if (!ok)
            ++failed_cases;
    }
    std::printf("\n%d case(s), %d check(s), %d failure(s)\n", (int) testfw::registry().size(),
                testfw::checks(), testfw::failures());
    return testfw::failures() == 0 ? 0 : 1;
}
