// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// A panel served by the shell itself, so the whole transport can be watched in a browser before any
// slicer code exists: SSE frames arriving, a request going through the route table, and a refusal
// when the panel reaches outside its namespace.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "slic3rw/HttpServer.hpp"

namespace {

const char* kPage = R"HTML(<!doctype html>
<meta charset="utf-8">
<title>xyzslicer transport demo</title>
<style>
  :root { color-scheme: dark; }
  body { font: 13px/1.5 ui-monospace, Consolas, monospace; background: #16181d; color: #d8dbe2;
         margin: 0; padding: 18px 20px; }
  h1 { font-size: 14px; font-weight: 600; letter-spacing: .04em; color: #8fa4c8; margin: 0 0 14px; }
  .row { display: flex; gap: 10px; align-items: baseline; margin: 6px 0; }
  .k { color: #6d7686; min-width: 92px; }
  button { font: inherit; background: #242a35; color: #d8dbe2; border: 1px solid #39424f;
           border-radius: 5px; padding: 4px 12px; cursor: pointer; }
  button:hover { background: #2d3542; }
  #log { margin-top: 14px; border-top: 1px solid #262b34; padding-top: 10px; }
  .ok { color: #6ecf8e; } .bad { color: #e0776c; } .dim { color: #6d7686; }
</style>
<h1>xyzSlicer · transport demo</h1>
<div class="row"><span class="k">token owner</span><span id="owner">…</span></div>
<div class="row"><span class="k">ping</span><span id="ping">…</span></div>
<div class="row"><span class="k">tick</span><span id="tick">waiting for SSE</span></div>
<div class="row"><span class="k">out of bounds</span><span id="bound">…</span></div>
<div class="row"><span class="k"></span><button id="pingBtn">POST /p/demo/api/ping</button></div>
<div id="log" class="dim">events</div>
<script>
  const token = new URLSearchParams(location.search).get('token') || '';
  const api = (path, init) => fetch(path + (path.includes('?') ? '&' : '?') + 'token=' + token, init);
  const log = (text, cls) => {
    const line = document.createElement('div');
    line.textContent = text;
    if (cls) line.className = cls;
    document.getElementById('log').appendChild(line);
  };

  api('/p/demo/api/ping').then(r => r.json().then(b => {
    document.getElementById('owner').textContent = b.data.owner;
    document.getElementById('ping').innerHTML = '<span class="ok">200</span> ' + b.data.subpath;
    log('GET /p/demo/api/ping → 200 ' + b.data.subpath);
  }));

  // Same token, someone else's namespace: the route table must refuse this.
  api('/api/whoami').then(r => r.json().then(b => {
    document.getElementById('bound').innerHTML = '<span class="bad">' + r.status + '</span> ' + b.msg;
    log('GET /api/whoami → ' + r.status + ' ' + b.msg, 'bad');
  }));

  document.getElementById('pingBtn').onclick = () =>
    api('/p/demo/api/ping', {method: 'POST', body: 'hello from the panel'})
      .then(r => r.json().then(b => log('POST /p/demo/api/ping → ' + r.status + ' ' + b.data.echo)));

  const events = new EventSource('/p/demo/events?token=' + token);
  events.addEventListener('tick', e => {
    document.getElementById('tick').textContent = e.data;
  });
  events.onopen = () => log('SSE open on /p/demo/events');
  events.onerror = () => log('SSE error (the shell will resend)', 'bad');
</script>
)HTML";

}  // namespace

int main(int argc, char** argv) {
    using namespace slic3rw;

    HttpServer shell;
    if (argc > 1)  // fixed port when a bookmark or an open tab must survive a restart
        shell.config_port(std::atoi(argv[1]));
    // Optional workbench bundle root: the shell serves it at /, the way the real app serves web/dist.
    if (argc > 2)
        shell.set_web_root(argv[2]);
    std::string err;
    if (!shell.start(&err)) {
        std::printf("cannot start: %s\n", err.c_str());
        return 1;
    }

    const std::string panel_token = shell.issue_token("demo");
    shell.issue_token(kCoreOwner);

    shell.routes().mount("/p/demo", "demo", [](const httplib::Request& req, httplib::Response& res,
                                               const Ctx& ctx) {
        if (ctx.subpath == "/api/ping") {
            if (req.method == "POST") {
                HttpServer::ok_json(res, "{\"owner\":\"" + ctx.owner + "\",\"subpath\":\"" + ctx.subpath +
                                             "\",\"echo\":\"" + req.body + "\"}");
            } else {
                HttpServer::ok_json(res, "{\"owner\":\"" + ctx.owner + "\",\"subpath\":\"" + ctx.subpath + "\"}");
            }
            return;
        }
        if (ctx.subpath == "/" || ctx.subpath == "/index.html") {
            res.status = 200;
            res.set_content(kPage, "text/html; charset=utf-8");
            return;
        }
        HttpServer::fail(res, 404, "no such panel path: " + ctx.subpath);
    });
    shell.routes().mount("/api", kCoreOwner, [](const httplib::Request&, httplib::Response& res,
                                                const Ctx& ctx) {
        HttpServer::ok_json(res, "{\"owner\":\"" + ctx.owner + "\"}");
    });
    shell.mount_events("/p/demo", "demo");

    std::atomic<bool> stop{false};
    std::thread ticker([&] {
        int n = 0;
        while (!stop) {
            shell.hub().publish("/p/demo/tick", "tick", "tick " + std::to_string(++n));
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    });

    std::printf("open: %s/p/demo/?token=%s\n", shell.base_url().c_str(), panel_token.c_str());
    std::printf("ctrl-c or Enter to stop\n");
    std::fflush(stdout);
    if (std::getchar() == EOF) {
        // Started without a console (background / redirected stdin): serve until killed.
        for (;;)
            std::this_thread::sleep_for(std::chrono::seconds(1));
    }

    stop = true;
    ticker.join();
    shell.stop();
    return 0;
}
