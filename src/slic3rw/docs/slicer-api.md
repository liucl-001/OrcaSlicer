# slicer API

The slicing service speaks **JSON-RPC 2.0 over one HTTP endpoint** plus one SSE stream. It is command
oriented: the service holds the plate, the studio sends commands, answers come back through the same
request or as events. Every method is also what an MCP tool will map onto, so the shape here decides how
the MCP surface looks later.

```
POST /rpc?token=…      {"jsonrpc":"2.0","id":7,"method":"plate.add_model","params":{…}}
                       → {"jsonrpc":"2.0","id":7,"result":{…}} | {"error":{"code":…,"message":…,"data":…}}
GET  /events?token=…   SSE: slice_progress, object_changed, plate_changed, job_done, log
```

## Session

One service process hosts **one document**. `document.new` / `document.open` replace it; there is no
multi-document mode — several documents means several processes, which is also what keeps a crash from
taking the studio's other tabs with it.

Commands are serialized: one at a time, in arrival order, on the single worker thread that owns the
document. That is not a limitation to work around — libslic3r's model state is not thread-safe, and a
`slic3rw` that pretends otherwise would produce the kind of bugs that only appear under load.

## Reading versus deriving

There are two kinds of methods, and mixing them is how a client ends up implementing a second slicer:

- **Read** (`plate.list`, `object.info`, `preset.list`, `estimate`) — cheap, always safe to call.
- **Derive** (`supports.preview`, `layer.preview`, `slice.start`) — run libslic3r and can take seconds.
  The answer is the slicer's actual geometry, not an approximation, which is the whole point: the
  preview a user drags around is the geometry that will be printed.

## Methods

### Document

| Method | Params | Result |
| --- | --- | --- |
| `document.new` | `{}` | `{document, plates:[…]}` |
| `document.open` | `{path}` | same as above |
| `document.save` | `{path?}` | `{path}` |
| `document.state` | `{}` | the full plate/object/preset snapshot |

### Plates and objects

| Method | Params | Result |
| --- | --- | --- |
| `plate.add` | `{type:"bed"\|"custom", profile?}` | `{plate}` |
| `plate.remove` | `{plate}` | `{}` |
| `plate.select` | `{plate}` | `{}` |
| `object.add_file` | `{plate, path, format?}` | `{objects:[…]}` |
| `object.add_mesh` | `{plate, upload, name}` | `{objects:[…]}` |
| `object.remove` | `{plate, ids:[…]}` | `{}` |
| `object.duplicate` | `{plate, id, count}` | `{ids:[…]}` |
| `object.transform` | `{plate, id, translate?, rotate?, scale?}` | `{object}` |
| `object.arrange` | `{plate}` | `{objects:[…]}` |
| `object.info` | `{plate, id}` | `{bbox, volume, facets, warnings:[…]}` |
| `object.set_face_paint` | `{plate, id, kind:"support"\|"seam", faces}` | `{}` |
| `object.boolean` | `{plate, id, tool, op:"union"\|"difference"\|"intersection"}` | `{object}` |

`object.add_mesh` takes an **upload handle**, not a JSON array of vertices: mesh payloads are binary and
large, and pushing them through JSON is how a 2-million-vertex import turns into a 30 s request. The
upload endpoint takes the bytes and returns a handle.

Face paint is the one place where "everything must stay consistent" bites: painted supports and seams
*are* face-indexed data, so they travel as face indices against the object the slicer already holds, not
as a re-imported mesh. Re-importing would renumber faces and silently drop the paint.

`object.boolean` exists because the shell has no geometry kernel of its own and must not grow one: the
boolean runs in the slicer on the OCCT code `src/libslic3r/CAD` already has. This is plate-level part
arithmetic (negative volumes, a cut from a downloaded model) — **parametric standard parts and the spec
library are a different product and are not part of this contract.**

### Presets and config

| Method | Params | Result |
| --- | --- | --- |
| `preset.list` | `{kind:"printer"\|"filament"\|"process"}` | `{items:[{name, source:"system"\|"user", id}]}` |
| `preset.get` | `{kind, id}` | `{config:{…}}` |
| `preset.set` | `{plate, kind, id}` | `{ok:true}` |
| `preset.save` | `{kind, id, config, name?}` | `{id}` |
| `config.get` | `{plate, scope:"plate"\|"object", id?}` | `{config:{…}}` |
| `config.set` | `{plate, scope, id?, config}` | `{config:{…}}` |

Presets include the user's own directory, so a plate configured in the GUI opens here unchanged.

### Derived geometry (preview)

| Method | Params | Result |
| --- | --- | --- |
| `supports.preview` | `{plate}` | `{meshes:[{object, role:"support"\|"blocker"\|"painted", vertices, triangles}], warnings}` |
| `overhang.preview` | `{plate}` | `{faces:[{object, faces}]}` |
| `seam.preview` | `{plate}` | `{points:[{object, positions}]}` |
| `layer.preview` | `{plate, from, to, mode:"extrusion"\|"travel"\|"both"}` | `{layers:[{z, moves:[…]}]}` |
| `estimate` | `{plate}` | `{time_s, filament_mm, filament_g, cost?}` |

These return meshes and paths in the same coordinate space the slicer slices in, so the studio's Three.js
scene draws them without transforming anything. Large results may be compressed; the rule is only that
the numbers are the slicer's, never recomputed on the client.

### Jobs

| Method | Params | Result |
| --- | --- | --- |
| `slice.start` | `{plates:[…], export?:{dir, name}}` | `{job}` |
| `job.status` | `{job}` | `{state:"queued"\|"running"\|"done"\|"failed"\|"cancelled", phase, percent, layer?}` |
| `job.cancel` | `{job}` | `{}` |
| `job.result` | `{job}` | `{gcode_path, statistics, warnings}` |

`slice.start` returns immediately. Progress arrives as `slice_progress` events (`{job, phase, percent,
layer}`) — the same phases the GUI shows, so the studio can render the same progress bar and the same
per-layer replay.

### Events

`GET /events` is SSE, one stream per client, resumed with `Last-Event-ID`:

| Event | Payload |
| --- | --- |
| `slice_progress` | `{job, phase, percent, layer}` |
| `job_done` | `{job, ok, error?}` |
| `object_changed` | `{plate, ids}` |
| `plate_changed` | `{plate}` |
| `log` | `{level, message}` |

## Errors

| Code | Meaning |
| --- | --- |
| `-32700` / `-32600` | malformed JSON / not a valid request |
| `-32601` | unknown method |
| `-32602` | bad params (the message names the field) |
| `-32001` | no document open |
| `-32002` | unknown plate / object / job |
| `-32003` | command refused by the slicer (the `data.reason` is libslic3r's own text) |
| `-32004` | busy: a derive command is already running, retry after the current job |

`data` carries structured detail so the studio never parses an error message.

## Why this shape

- A slicer's features are commands with derived results, not CRUD over resources; REST verbs would end
  up as `POST /plates/{id}/objects/{oid}/transform`, which is a command wearing a URL.
- JSON-RPC maps 1:1 onto MCP tools later, so the MCP surface is a naming table, not a second API.
- One endpoint plus one event stream keeps the studio's client code small, and keeps the transport
  (route ownership, tokens, SSE) the single thing that has to be right.
