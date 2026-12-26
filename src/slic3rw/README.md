# slic3rw

The web side of the slicer, in one directory: a shell whose UI is a web workbench, and plugins that
are separate processes joining it over a single loopback HTTP service.

```
src/transport/  loopback HTTP + SSE transport, route ownership, no wx, no slicer headers
web/            Vue 3 + Vite workbench and plugin panels (builds to web/dist)
docs/           the contracts (protocol before code): architecture.md, repo-split.md, slicer-api.md,
                transport.md, pluginhost.md, web-ui-bridge.md, roadmap.md, decisions.md, acceptance.md
AGENTS.md       the rules for working in this directory (licence boundary, names, build, delivery)
```

`src/transport` builds and tests on its own, so the transport can be iterated without configuring the
slicer:

```
cmake -S src/slic3rw/src/transport -B build -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
cmake --build build && ctest --test-dir build
./build/panel_demo [port] [web_root]   # prints a URL; open it to watch SSE frames in a browser
```

`panel_demo <port> web/dist` also serves the workbench bundle, which is how the shell's static
route is exercised without building the shell.

`web/` builds to `web/dist`, and **the slicing service serves that bundle itself** at `/` — open
`http://127.0.0.1:<port>/?token=<token>` and the workbench is there, no vite, no shell. The path is
`SLIC3RW_WEB_ROOT`, else the source-tree location baked in at configure time, else `web/dist` beside the
exe. For front-end work `npm run dev` gives hot reload and proxies `/rpc` and `/events` to the same
service.

## Rules

1. One transport per process, and HTTP between processes: the shell owns the only port the UI sees; the
   slicing service and `pluginhost` each own one loopback port of their own. No shared memory, no
   native bridge, no second way in.
2. Route ownership is enforced by the server, not by the browser: a plugin may only own
   `/p/<its own id>/`, and its token resolves to that id or the request is refused. The rule is
   symmetric — core does not inherit plugin routes either.
3. Capability belongs to the plugin *process*, never to the plugin *UI*. A panel cannot reach the
   host API; it asks its own plugin, and the plugin decides.
4. Nothing here includes wx or libslic3r headers, so this directory stays buildable and testable on
   its own; the shell links it in. libslic3r stays behind the slicer process, which is also where the
   AGPL boundary is.

The shape of the finished program, and why each piece sits where it does, is in
`docs/architecture.md`.
