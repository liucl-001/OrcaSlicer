# AGENTS.md — `src/slic3rw`

This directory is my own code: the shell, the transport, the workbench and `pluginhost`. Everything
outside it is the upstream fork. The rules here are not style preferences; each one is load-bearing for
either the licence split or the product split, and breaking one silently voids the whole arrangement.

Read `docs/architecture.md` before changing anything structural, and `docs/decisions.md` before
re-opening a settled question.

---

## 1. The licence boundary (hard)

- Code here is **Mulan PSL v2**. Code outside is **AGPL-3.0**.
- Nothing here may `#include` a libslic3r header, link libslic3r, link wx, or share an address space
  with either. The only channels to the slicer are **HTTP and whole files** (3MF / STL / G-code).
- "Just link it for this one path" — computing a bounding box, loading a mesh, reading a preset — is
  the exact shortcut this split exists to prevent. Don't ask, don't do it.
- The slicer must stay buildable as the stock fork plus its HTTP surface; never make it depend on
  anything in this directory.
- `src/transport/CMakeLists.txt` carries the machine-checkable statement of this rule. Keep it.

Check before you commit:

```powershell
Select-String -Path src\slic3rw\**\*.{hpp,cpp,ts,vue} -Pattern 'libslic3r|/slic3r/|wx/' -SimpleMatch
```

## 2. Naming discipline (hard)

- No external product names in this repository — not in code, comments, docs, commit messages, test
  data or branch names. My other commercial product is referred to as **"the design tool"**.
- This includes the docs. If you find a name you think is harmless because it is "just a comment",
  it is not harmless.

## 3. Where things live (hard)

- Everything of mine goes under `src/slic3rw/`: `src/transport/`, `slicer/`, `src/studio/`, `web/`,
  `docs/`, later `src/pluginhost/`.
- Do not create a second program root, a sibling repo for the same code, or a top-level directory.
- New features get their own directory and build as their own target; the upstream tree gets the
  fewest possible call sites.
- `src/studio/` is the shell: a Win32 window hosting WebView2, nothing else. It has no HTTP server,
  no document mirror and no wx — the page comes from the slicing service it starts (D-024). Keep it
  that thin; a shell that grows a copy of the slicer's job is the thing this split exists to prevent.

## 3b. Language standard

- Code here builds as **C++20** (`cxx_std_20`, extensions off) and uses it: designated initialisers,
  `std::span`, concepts where they earn their place, `<=>`. Upstream stays C++17 — its idioms do not
  apply here, and "that is how the surrounding code does it" is not a reason to write C++17.
- Mixing standards across the static libraries is safe (same compiler, same ABI).

## 4. Contracts before code

- Behaviour lives in `docs/` first: `architecture.md` (shape), `repo-split.md` (what goes where),
  `slicer-api.md` (the slicer's methods), `transport.md` (tokens, envelope, routes),
  `pluginhost.md` (lifecycle), `roadmap.md` (order), `acceptance.md` (how it is proven).
- A change that alters behaviour changes the matching document in the same commit. A doc that no
  longer matches the code is a bug.
- Settled questions go into `decisions.md` with the reason and the rejected options — not into a
  comment nobody reads.

## 5. One implementation of every number

- Supports, overhang, seams, per-layer toolpaths, estimates and G-code all come from the **slicer**.
  The shell renders what it is given and never recomputes.
- Face-level painting travels as **face indices against the object the slicer already holds**. Never
  re-import a mesh to apply paint; re-importing renumbers faces and drops it silently.
- Do not add a geometry kernel. Boolean/CSG/STEP already exist in `src/libslic3r/CAD` (OCCT) and are
  reached through the slicer.

## 6. Do not build the design tool

Parametric standard parts, the spec library, "make this bracket 4 mm thicker" CSG and LLM modelling
belong to a separate product with its own licence and customers. Crossing a file (3MF/STL in, G-code
out) is the whole integration. See `docs/decisions.md` D-006.

## 7. Process shape

- One loopback port per process: the shell owns the only port the UI sees; the slicer and
  `pluginhost` each own one of their own. No shared memory, no native bridge, no stdio.
- Route ownership is enforced **by the server**: a plugin may only own `/p/<its id>/`, and its token
  resolves to exactly one owner or the request is refused.
- Plugins are not one process each: one `pluginhost` hosts them all, dispatches by path, hands each
  its own token, and exits when the shell stops pinging it.
- No Electron. No React. Vue 3 + Three.js on the web side.

## 7b. Port the wx GUI, do not design a new one

`docs/gui-parity.md` is the sheet this port is built from: it lists what the wx GUI actually has,
with the source file for each row and whether it is done, half done or missing. Before adding or
changing anything on screen, find its row there. A control with no row is a design decision nobody
asked for; a row marked missing is the honest answer to "why can't I do X here".

When a feature is not there yet, show it disabled with the method it waits for in the tooltip, and
leave the row marked missing. Hiding the gap makes the port look finished while it is not.

Layout comes from the same sheet: page tabs on top, tool column over the canvas, parameter pages on
the right, preview slider and legend along the bottom. Do not rearrange it into something tidier.

Since D-026 and D-027 the tabs are real screens, and there is no standing left rail:

- **Prepare** — canvas with the tool column, the plate strip under the canvas, the parameter tree on
  the right. The file verbs hide behind `File` in the top bar (`FileMenu.vue`); they are not a column.
- **Preview** — the G-code view: its own control column on the left (layer slider, modes, legend, the
  thumbnail the G-code carries), the toolpath on the canvas, no modelling toolbar, no plate strip.
- **Device** — the machine list and the filament slots and nothing else.

The bottom of the window is a single status line — the log opens over the canvas from it, it is never
a permanent band. If a set of controls needs a second orientation, give the component a `column`
property (`PlateBar`, `PreviewBar`) instead of copying it.

## 7c. Text

Every string the studio shows comes from the message tables in `web/src/lib/i18n.ts`, reached through
`useI18n().t()` (components) or the exported `t()` (the workbench's log lines). No Chinese, English or
any other literal in a component, and no string built by gluing translated words together: one key, one
complete sentence, `{placeholders}` for the values.

Both tables must carry the same keys and the same placeholders — `tests/i18n.test.ts` fails otherwise,
which is what stops a half-translated page from shipping. A key missing at runtime renders as the key
itself, never as an empty label, so a gap is visible instead of silent.

Option labels, tooltips and category names inside the settings tree are **not** in these tables: they
come from `ConfigOptionDef` in `print_config.cpp` and reach the shell as English msgids, because the
slicer service has no `translate_fn` installed. The shell turns them into the current language with the
dictionary `web/src/locales/labels.<id>.json`, looked up through `td()` — same msgids, same upstream
catalog, so the wording matches the wx tabs.

The generated catalogs under `web/src/locales/` (21 languages, both layers) come from
`localization/i18n/**/*.po` — never edit them by hand and never write translations yourself. Run
`npm run locales` after touching a table in `i18n.ts`; `predev`/`prebuild` already do. `npm run
locales:check` fails when the checked-in catalogs are stale. A message no catalog knows falls back to
English, so an English line in a translated page means the sentence is the shell's own, not upstream's.

## 7d. One write path, one voice

Every parameter that can change a slice — the machine, the process, a spool, a preset value, an
object's own override — is written through `SlicerService::Shadow` and replayed by `apply_shadow()`.
No write method touches the preset bundle or a model object directly, and every write bumps
`m_shadow.rev`, broadcasts `shadow_changed` and returns the same `rev`. A page that adds a new
setting must add it to the shadow, not to a second path: two paths is what makes one panel show a
value the slicer is not using (D-019).

On the studio side every write goes through `shadowCall()` so the page knows which revisions are its
own. Do not call `client.call` directly for anything that mutates state, or the page will treat its
own change as another window's and reload under the user's cursor.

A foreign revision reloads the whole window — presets, machine and slots, settings, document — not
just the page in front. One write can change the machine name in the top bar, the bed, the spools and
the process at once, so refreshing one page leaves the rest of the window describing a state the
service no longer has.

A message reaches the user only through `web/src/lib/notifications.ts` (`toast` / `openDialog`); a
component never renders its own banner, alert or inline error strip. The service may raise one too,
with the `notice` event carrying a `key` and `params` so the shell renders it in the current
language (D-020).

A context menu is the same kind of single outlet: its items come from `web/src/lib/menu.ts`
(`objectMenu` / `blankMenu`, pure data, easy to test) and the only component that draws it is
`ContextMenu.vue`. Picking on the canvas is a `pointerup` whose travel from the matching
`pointerdown` is under 5 px, never a bare `click` — OrbitControls eats pointer events, and a drag that
orbits the camera must not select what it ends on. A right click picks first and then opens the menu
on what it hit, so the action never lands on a different object than the one the menu describes
(D-021).

Moving an object on the canvas — dragging its body, dragging a gizmo handle, or typing numbers in
the panel — ends in exactly one `object.transform` call with an incremental delta, then
`refreshDocument()`. The mesh is never edited on the client: it is rebuilt from what the service
reports. The gizmo handles ride a proxy at the object's bounding-box centre, because the mesh sits at
the service's world coordinates and its own origin is the plate corner (D-023).

## 8. Build and test

`cmake`, `ctest` and `git` are **not on `PATH`** in this environment; call them by full path
(`D:\Program Files\CMake\bin\cmake.exe`, `C:\Program Files\Git\cmd\git.exe`).

Transport alone, without configuring the slicer:

```powershell
cmake -S src/slic3rw/src/transport -B F:\slic3rw-build `
      -G Ninja -DCMAKE_BUILD_TYPE=Release `
      -DCMAKE_MAKE_PROGRAM=F:/src/vcpkg/downloads/tools/ninja-1.13.2-windows/ninja.exe `
      -DCMAKE_TOOLCHAIN_FILE=F:/src/vcpkg/scripts/buildsystems/vcpkg.cmake `
      -DVCPKG_INSTALLED_DIR=F:/vcpkg-orca -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build F:\slic3rw-build
ctest --test-dir F:\slic3rw-build --output-on-failure
```

- Changing the source directory means deleting `F:\slic3rw-build` first — `CMakeCache.txt` pins it.
- Frontend: `npm --prefix src/slic3rw/web run build`, output `web/dist`.
- `panel_demo <port> web/dist` serves the bundle without the shell, which is how the static route is
  exercised.

Two test binaries run under `ctest`: `transport_smoke` (end-to-end, one instance of every role) and
`transport_tests` (the unit suite — route ownership, the event bus, the HTTP service, proxy, gateway).
New behaviour needs a case in `transport_tests`; a fix for a reported bug needs the case that fails
before it and passes after.

`slicer_static_tests` covers the rules that decide which file a request for the served bundle gets
(traversal refusal, SPA fallback, content types). It links only `StaticPaths.cpp` — no libslic3r, no
wx — so it builds and runs in a second; keep it that way and put any new rule there rather than inside
`RpcServer`.

Coverage is a criterion, not a vibe:

```powershell
powershell -File src/slic3rw/tools/coverage.ps1 -Jobs 8 -Threshold 80
```

It rebuilds with `SLIC3RW_COVERAGE=ON` (`/Zi /Od`, otherwise the optimiser merges lines away), runs the
suite under `Microsoft.CodeCoverage.Console`, and exits non-zero if any file under
`src/slic3rw/src/transport` is below the threshold. Per-file, not a blended average.

The web page has its own suite, because its logic is where a silent regression costs a blank screen:

```powershell
npm --prefix src/slic3rw/web test        # vitest, jsdom
npm --prefix src/slic3rw/web run coverage
```

`tests/scene.test.ts` checks the geometry builders against the numbers the service sends;
`tests/slicer.test.ts` checks the RPC envelope, error-code pass-through, token handling and event
subscription. Coverage is scoped to `src/lib` (the pure modules a test can reach without a canvas) and
must stay at or above 80% — currently ~95%. A new builder or client rule needs a case here.

`src/composables/workbench.ts` is deliberately outside that scope: it is the page's state and the
calls it makes, and testing it means driving a live service, which is what the transport suite already
does from the other side. Behaviour that can be decided without the service belongs in `src/lib` with
a test; anything it needs lands here and is exercised end to end.

Global CSS is the theme only. A layout rule in `style.css` reaches every component that happens to
reuse the class name — a leftover `.body { display: grid }` once turned the parameter panel into a
grid. Put layout in the component's own `<style scoped>`.

The shell builds out of the main tree (it needs the repository's WebView2 SDK, not libslic3r):

```powershell
cmd /c '"C:\Program Files\Microsoft Visual Studio\18\Enterprise\VC\Auxiliary\Build\vcvars64.bat" >nul && "D:\Program Files\CMake\bin\cmake.exe" --build F:\orca-build --target slic3rw_studio -- -j 8'
```

If that tree has to be configured from scratch, the prefixes matter — a stale `CMAKE_PREFIX_PATH`
shows up as "Boost not found", and letting vcpkg run the manifest fails on this fork's baseline:

```powershell
cmake -S F:\src\orcaslicer -B F:\orca-build -G Ninja -DCMAKE_BUILD_TYPE=Release `
      -DCMAKE_MAKE_PROGRAM=F:/src/vcpkg/downloads/tools/ninja-1.13.2-windows/ninja.exe `
      -DCMAKE_TOOLCHAIN_FILE=F:/src/vcpkg/scripts/buildsystems/vcpkg.cmake `
      -DVCPKG_TARGET_TRIPLET=x64-windows -DVCPKG_INSTALLED_DIR=F:/vcpkg-orca `
      -DVCPKG_MANIFEST_INSTALL=OFF `
      "-DCMAKE_PREFIX_PATH=F:/src/orcaslicer/deps/build-vcpkg/OrcaSlicer_dep/usr/local;F:/vcpkg-orca/x64-windows"
```

Running it:

```powershell
& F:\orca-build\src\slic3rw\src\studio\slic3rw_studio.exe                       # starts its own service
& F:\orca-build\src\slic3rw\src\studio\slic3rw_studio.exe --url=http://127.0.0.1:62821/?token=devtoken
& F:\orca-build\src\slic3rw\src\studio\slic3rw_studio.exe --capture=F:\orca-build\shot.png   # render, then exit
& F:\orca-build\src\slic3rw\src\studio\slic3rw_studio.exe --capture=F:\orca-build\dev.png --capture-stage=device
```

`--capture-stage=<prepare|preview|device>` clicks that tab on the page before the capture, so each
screen can be photographed on its own. It clicks the real button — the page gets no capture mode.

`--capture` is how the UI is verified without a person watching: WebView2 paints through the GPU, so
a desktop screenshot of the window comes out empty. `CapturePreview` (which is what the flag calls)
is the only way to see the real frame. The shell also writes `slic3rw_studio_service.log` next to
itself: the service's ready line, `[navigation] ok|failed`, `[capture] …`. When the window is blank,
read that file before changing any code.


## 9. Working agreements

- **Small steps, committed.** One runnable step, one commit. Do not accumulate a large dirty tree.
- Commit through a message file: `git commit -F <file>`. Multi-line Chinese in `-m` gets parsed as a
  path spec on this machine and the commit fails.
- Branch only with explicit approval for that occasion. Default: work on the current integration
  branch.
- Tests and demos may only start and stop **instances you launched yourself**. Never touch a program
  the user has open.
- Prove a stage with `docs/acceptance.md` before claiming it works; store the evidence under
  `docs/evidence/<stage>/`.
- Long builds and test runs: ring the bell when done (`[console]::beep(880,300)`), the user is often
  away from the desk.
