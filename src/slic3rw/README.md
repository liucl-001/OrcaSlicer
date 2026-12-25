# slic3rw

The web side of the slicer, in one directory: a shell whose UI is a web workbench, and plugins that
are separate processes joining it over a single loopback HTTP service.

```
webtransport/   loopback HTTP + SSE transport, route ownership, no wx, no slicer headers
webui/          Vue 3 + Vite workbench and plugin panels
docs/           the contracts (protocol before code)
```

`webtransport` builds and tests on its own, so the transport can be iterated without configuring the
slicer:

```
cmake -S src/slic3rw/webtransport -B build -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
cmake --build build && ctest --test-dir build
./build/panel_demo [port]      # prints a URL; open it to watch SSE frames in a browser
```

`webui/app` runs against a mock host in a plain browser (`npm run dev`), so a panel can be built
without a C++ rebuild; with a real shell, `XYZSLICER_WEBUI_DEV=http://127.0.0.1:5173` points the
WebView at that dev server.

## Rules

1. One program, one transport: a single loopback HTTP service, one port. Workbench, plugin panel,
   plugin process, CLI and MCP are all clients of it.
2. Route ownership is enforced by the server, not by the browser: a plugin may only own
   `/p/<its own id>/`, and its token resolves to that id or the request is refused. The rule is
   symmetric — core does not inherit plugin routes either.
3. Capability belongs to the plugin *process*, never to the plugin *UI*. A panel cannot reach the
   host API; it asks its own plugin, and the plugin decides.
4. Nothing here includes wx or libslic3r headers, so this directory stays buildable and testable on
   its own; the shell links it in.
