# slic3rw — the program

A slicer whose UI is a web page, served by the shell, with the slicing core of this fork kept in its
own process and everything of mine on the other side of that boundary. One shell exe, one loopback
port, one HTTP contract. Plugins stay out of process.

This file is the design as it stands. It is not a plan of record for things not built yet — those are
marked (planned) and explained where the decision is not obvious from the code.

## Shape

Three processes, and the boundary between them is both a crash boundary and a licence boundary.

```
slic3rw_studio.exe                      the shell: a window and a webview, my licence
├─ Win32 window + WebView2              one window, one page; no wx, no libslic3r (D-024)
├─ service supervisor                   starts slic3rw_slicer, reads its ready line, stops it on close
└─ --capture=<png>                      headless proof of what the shell renders (D-025)
   --capture-stage=<tab>                click a page tab first, then capture (D-027)

slic3rw_slicer.exe                      slicing service: AGPL-3.0, this fork's libslic3r
├─ GUI init path, main window suppressed
├─ GET  /                                the workbench bundle from web/dist
├─ POST /rpc                             JSON-RPC: document, preset, filament, slice, preview
├─ GET  /events                          SSE: shadow_changed, progress, notices
└─ GET  /mcp                             MCP over HTTP (planned)

pluginhost.exe                          one process for all plugins, its own port (planned, not built)
├─ /p/<id>/**                           the plugin's routes, mounted only inside its own id
├─ /api/plugin/publish                  forwards into the shell's event bus
└─ heartbeat from the shell             no live shell → the process exits
```

The three speak HTTP and exchange files (3MF, STL, G-code). None of them links the others.

The webview is the whole UI, and the page comes from the slicing service, not from the shell: the
shell has no HTTP server of its own, no document mirror and no route table. The page talks to the
service over the same HTTP a browser would use. The token the service mints on start-up reaches the
page in its address (`?token=…`, taken from the service's ready line); the page parks it in
`sessionStorage` and strips it from the URL, so later navigations do not carry it.

## Licence boundary

The slicing core is AGPL-3.0 and stays that way. The shell, the web UI, `pluginhost` and the plugins are
my own code under my own licence, and closed-source plugins are allowed.

That only holds if the boundary is real: **nothing outside `slic3rw_slicer` includes a libslic3r
header, links libslic3r, or shares an address space with it.** The shell and `pluginhost` talk to the
slicer over a generic HTTP contract and hand over whole files; they never see its types, its symbols or
its memory. The same rule applies in the other direction — the slicer does not include `src/core`,
`src/transport` or anything of mine.

Two consequences worth stating because they are easy to break by accident:

- A shell feature that needs a slicer answer must round-trip through HTTP, even when it feels like a
  function call. "Just link libslic3r for this one path" reopens the whole question.
- The slicer may be built and shipped as the stock AGPL fork with only this HTTP surface added, which
  is also what keeps it updatable against upstream.

I am not the one to give a legal opinion; the arrangement is the standard process-boundary one, and the
engineering rule above is what makes it true rather than aspirational.

## Layers and direction

`app → transport → core → util`, never backwards.

| Layer | Holds | Must not |
| --- | --- | --- |
| `src/util` | math, JSON glue, the geometry task queue | know about routes or UI |
| `src/core` | the slicer's document mirrored as data, presets, mesh IO, cached previews, exporters | run a slicer algorithm, open sockets, or touch wx |
| `src/transport` | HTTP server, route table, SSE hub, HTTP client, MCP | contain geometry |
| `src/app` | service layer (routes → core), project file, autosave, the wx shell | be reached from below |

`slice3rw_transport` builds standalone today (`src/transport/CMakeLists.txt`, its own `vcpkg.json`)
and is verified by `transport_smoke` without any of the rest, which is what keeps this boundary real
rather than aspirational.

## Threads

Three rules, and they are the whole concurrency story:

1. **Geometry runs on one dedicated worker thread in the shell; slicing runs on one thread inside the
   slicer process.** Neither Manifold nor a libslic3r `Print` object is thread-safe. The two run in
   different processes now, so "modify this part, then slice it" is a job handoff rather than a call.
   Handlers enqueue and await; they never compute.
2. **The HTTP layer never blocks on geometry.** A request that needs a slice gets a task id and a
   progress stream; the answer arrives as an event and via the task's result endpoint.
3. **A panel's SSE stream is written by one coroutine.** The hub only buffers; ordering is the
   route's job. Concurrent writes are what produced the half-written frames in the other program.

## Contract

- Identity: a token maps to exactly one owner (`core` or a plugin id). Read from `?token=`,
  `Authorization: Bearer`, `X-Xyz-Token`, or the last segment of `User-Agent`.
- Envelope: `{"code":0,"msg":"ok","data":{…},"request_id":""}`, `code` mirrors the HTTP status on
  failure. Details and the refusal table are in `transport.md`.
- Progress and change notification: SSE at `<prefix>/events`, coalesced per (topic, event) per tick,
  so a hot topic cannot flood a panel.
- MCP: `POST /mcp` on the same port and the same token. Not stdio — a slicer with a window has no
  stdio worth speaking on, and stdio is what makes an ABC problem.

## Plugins stay out of process

This is fixed, not a stage: closed-source business plugins never run inside the shell. They run in
**`pluginhost`**, one service process that hosts all of them, listens on its own port, and reaches the
shell only through HTTP. The shell proxies `/p/<id>/**` to it, swapping the caller's token for the
plugin's own and stripping the shell's query token, so nothing but a plugin's own token ever crosses
that boundary.

Why one host and not one process per plugin: N plugins must share one geometry cache, one licence
check, and one connection to the shell, and a fresh process per plugin would load all of that N times
and N times over. The price is that a plugin crash takes its siblings with it, which is why the shell
re-spawns `pluginhost` and reconnects instead of treating it as fatal.

- `pluginhost` dispatches by path: it receives `/p/<id>/**` and mounts only that plugin's routes
  under `/p/<id>`, so a plugin cannot answer for another id even inside the shared process.
- The panel is an iframe of `/p/<id>/`; its UI events and its data are HTTP, so a plugin can hold
  state, stream progress, and draw into its own canvas without the shell knowing how.
- A plugin publishes into the shell's event bus through `POST /api/plugin/publish`, and the topic must
  be inside its own namespace — the owner comes from the token, never from the request.
- The shell's own features are built on the same two doors (routes + events) as if they were a plugin,
  which is what keeps the plugin interface from drifting into a special case.
- `pluginhost` exits on its own when the shell stops talking to it: the shell sends a heartbeat, and a
  host that sees no heartbeat for a few intervals shuts its plugins down and returns. A crashed shell
  therefore leaves no orphan behind, and a wedged plugin cannot keep the process alive.
- Contract in full: `pluginhost.md`.

## Slicing

Slicing is a service, and it is **command-oriented**: the slicer owns a document (the plate) and the
studio drives it with commands, the way the GUI drives it with clicks. It is not a stateless
"model in, G-code out" function — that shape cannot answer "where will the supports be" or "show me
layer 42", which are the features that make a slicer a slicer.

```
POST /rpc   {"jsonrpc":"2.0","id":7,"method":"plate.add_model","params":{…}}
GET  /events                                job progress, object changes, SSE
```

The full method surface, the session rule and the error handling are in `slicer-api.md`. What matters
for the design:

- **One implementation of everything.** Supports, brim, raft, painting, overhang, layer toolpaths and
  the final G-code all come from the same libslic3r instance, so the preview is not an approximation of
  the result — it *is* the result, one step early. Studio renders meshes and paths the slicer returns;
  it never computes a support or a layer itself.
- The slice keeps the GUI's full initialization path with the main window suppressed, so the G-code is
  byte-identical to slicing the same plate by hand. That path needs wx initialized, which is why the
  slicer process links wx too; wx is permissively licensed and irrelevant to the AGPL boundary, which
  is about libslic3r.
- The document lives in the slicer because the slicer is what derives from it. Studio holds a mirror
  of that document — plates, objects, presets, cached previews — and never a second copy of the truth;
  every edit is a command, and the answer replaces the mirror.

## The studio does not link libslic3r

This is the load-bearing rule of the whole split, so it is worth saying why the tempting shortcut is
wrong: `studio` is Mulan PSL v2, `libslic3r` is AGPL-3.0. Linking it — even "just for mesh loading" or
"just to compute a bounding box" — makes the combined work a derivative of AGPL code, and the studio
inherits AGPL. The split would then buy nothing at all.

So the studio brings its own geometry stack, all permissive:

| Need | Uses |
| --- | --- |
| Mesh import/export for the shell's own files | 3MF (BSD-2), STL/OBJ (own parser or tinyobjloader) |
| 3D viewport | Three.js |
| Slicing, supports, layers, G-code | **the slicer, over HTTP** |
| Boolean / CSG, when a plate needs it | **the slicer** — `src/libslic3r/CAD` already does it on OCCT |

No new geometry dependency is added anywhere. Boolean operations, STEP and CSG parts already exist in
this fork's `src/libslic3r/CAD` (OCCT `BRepAlgoAPI_Fuse/Cut/Common`, plus the `CSGMesh` path), which
is inside the AGPL process — so the shell does not need its own CSG kernel at all, and the heavy
library that a separate design tool would need is not on the table here. `Manifold` is not added: the
function is already covered, and the repo does not need another kernel.

The overlap is deliberate and small: the studio can *show* a mesh, and the slicer decides what happens
when it is sliced. Anything the studio needs to know about the slice — support geometry, overhang,
per-layer paths, estimated time and filament — is a slicer answer, cached client-side, never recomputed.

## The studio is not an authoring tool

Deliberate, and it is a product decision as much as a scope one: parametric standard parts, the spec
library, "modify this bracket" CSG and the LLM modelling belong to a separate product of mine, with
its own licence and its own customers. Building them into this shell would leave that product with
nothing to sell, so they stay out.

What crosses the line is a file. The design tool exports 3MF (or STL); studio imports it, puts it on
the plate, and slices. That is the whole integration, and it keeps the two programs independent — each
can ship without the other.

Also not coming across: the store licence gate (MS Store specific), the MSIX packaging script, and the
admesh ASCII-STL parser (this fork has its own importers).

## Frontend

Vue 3 `<script setup>` + Vite + Three.js, hash router, native `fetch` behind one wrapper, stores split
by source of truth (`models` / `commands` / `scene` / `aiConfig`), 3D logic in plain modules rather
than components. English is the source language for UI strings, zh-CN must stay complete, and the
shell hands the system language in through `?lang=`.

Startup order is fixed: subscribe to `/events` **before** the first full fetch, or a change that lands
during the fetch is lost.

## Stages

| Stage | Done when |
| --- | --- |
| 0. Transport | route table, tokens, SSE, proxy, envelope — **built and green** (`transport_smoke`) |
| 1. Slicing service | `slic3rw_slicer` speaks `slicer-api.md`: open a document, add a model, set presets, `slice.start`, G-code equal to the GUI's byte for byte |
| 2. Derived geometry | `supports.preview` / `layer.preview` / `estimate` answer from the same instance that slices — the preview matches the print |
| 3. Studio shell | `slic3rw_studio` opens a window, starts the service, shows the workbench page from it, drives it over `/rpc`, and proves the render with `--capture` — **built and running** (D-024, D-025) |
| 4. pluginhost | one host process, id dispatch, heartbeat exit, shell proxy mounted; a private sample plugin works end to end |
| 5. MCP | `/mcp` maps the slicer methods onto tools; no stdio |
| 6. Workbench | the 3D viewport is Three.js drawing what the slicer returns; the wx GUI is no longer the UI |
| 7. Design-tool handoff | a model exported from the design tool lands on the plate in studio and slices; no standard-part or CSG UI in studio |
| 8. Packaging | per-distro Linux packages, Windows green zip + installer, bundle as a zip |
