# Slicer RPC — High Level Design

## Purpose and scope

The GUI build can also be driven from outside: a running main window exposes a
loopback HTTP endpoint that speaks JSON-RPC 2.0 and, on a second path, MCP
(streamable HTTP). A caller can therefore load a model, pick presets, slice and
collect the G-code out of an instance that already has the user's data
directory, vendor bundles and printer configuration loaded, without a second
process and without the interactive file dialogs.

The endpoint is an in-process server inside the GUI application, so the work it
triggers runs on the same code paths as the corresponding user actions. It is
not a headless mode: `main()` still decides between GUI and CLI before either
runs, and the CLI keeps its own behaviour.

## Transport and discovery

The server listens on loopback only. `POST /rpc` takes a JSON-RPC 2.0 request
(single or batch) and `POST /mcp` takes an MCP streamable-HTTP message
(`initialize`, `tools/list`, `tools/call`; notifications are answered with
`202`). Both require `Authorization: Bearer <token>`.

The port defaults to 13619 and can be overridden with `ORCASLICER_RPC_PORT`;
if that port is taken the server falls back to an ephemeral one.
`ORCASLICER_RPC=0` disables the endpoint entirely.

On start the server writes `<data_dir>/rpc.json` describing how to reach it:
`app`, `version`, `port`, `url`, `mcp_url`, `token`, `pid` and `transport`.
That file is how a caller discovers the token, which is freshly generated for
each run and never printed. On shutdown the file is removed again, unless it no
longer describes this process (a second instance may have taken over the same
data directory).

Only HTTP is offered. A stdio transport is deliberately absent: the endpoint
exists to serve a process that is already running with its own windows and
console, where inheriting stdin/stdout buys nothing and invites protocol
mixing with the application's own output.

## Layering

`src/slicer_rpc/` is a separate static library with three parts:

- `SlicerRpc.*` — the HTTP server, framing, authentication, JSON-RPC and MCP
  handling, and the discovery file. It knows nothing about slicing.
- `SlicerRpcHost.hpp` — the interface the protocol layer forwards non-builtin
  methods to, plus `RpcError` for turning failures into JSON-RPC errors.
- `RpcHostGui.cpp` — the GUI implementation. Every method runs on the GUI thread
  through `wxTheApp->CallAfter` and a promise, so the plater, the preset bundle
  and the model are only touched from the thread that owns them.

The GUI application creates the host and the server at the end of
`on_init_inner()`, after the plater and preset bundle exist, and tears them down
on exit. The library is linked into the executable and the stub generator; the
GUI code references it through one forward declaration and one member, so the
upstream files carry only the hook.

## Methods

Builtin methods (`ping`, `server.info`, `echo`) are answered by the protocol
layer. The rest go to the GUI host:

| Method | Effect |
| --- | --- |
| `model.load` | New project, then import the given files the way File > Open does, including the configuration inside a 3mf. |
| `model.info` | Objects, plate count, export state and project file of the current plater. |
| `preset.list` | Printer, process and filament presets from the loaded vendor bundle. |
| `preset.set` | Select presets by name and apply them; reports `applied=false` and the requested values when the GUI overrides the selection for compatibility. |
| `slice.run` | Export one plate to a given G-code path and block until the export finishes, then report the written file(s) with their size. |
| `slice.cancel` | Stop the running or scheduled slicing/export, like the GUI cancel button. |
| `slice.status` | Whether an export is scheduled, whether the worker runs, and which plate is current. |

MCP tool names are the method names with dots replaced by underscores, so
`slice_run` calls `slice.run`.

## Slicing

`slice.run` does not reimplement slicing. It calls a new
`Plater::export_gcode_to_file()`, which invokes the same
`Plater::priv::export_gcode()` that File > Export G-code reaches after its file
dialog, performs the same bookkeeping (export notification, exporting status,
last output path and directory) and then clears the flag that would otherwise
put up the post-slicing warnings dialog. It deliberately skips
`update_restart_background_process()`, because that reports an invalid
configuration through a modal dialog, which must not open behind an automated
caller's back; an invalid configuration instead surfaces as "the export finished
but no G-code was written".

The export itself is asynchronous: the plater schedules it, the background
slicing process writes the file, and the plater's completion handler resets the
export path. The method therefore polls the plater until both the export path and
the worker are released, and then looks at the directory: a file name template is
expanded through the print statistics and a post-processing script may rename the
file, so the reply lists what was actually written rather than echoing the
requested path.

Slicing works on one plate at a time, the current one, so `slice.run` accepts a
1-based `plate` and switches the plater to it first. `slice.cancel` stops the
worker and drops the export path, the same two steps the GUI takes when the user
cancels; a `slice.run` that was waiting on that job reports `-32010` rather than
a missing output file, and the worker is restartable afterwards.

Because it is the same function with the same configuration, the G-code matches
a hand-driven export; the only differences are the missing save dialog and the
suppressed warnings. Comparing two scripted exports of the same model and
presets is byte-identical apart from the `; generated by OrcaSlicer … at …`
line.

Errors are reported as JSON-RPC error objects with stable codes: `-32001` no
plater, `-32002` no preset bundle, `-32003` no model, `-32004` export already
scheduled, `-32005` the export cannot be started, `-32006` timeout, `-32007` the
export finished without writing a file, `-32008` unknown preset, `-32010`
cancelled, `-32602` malformed parameters.
