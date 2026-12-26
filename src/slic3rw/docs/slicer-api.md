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
| `plate.add` | `{type:"bed"\|"custom", profile?}` | `{plate, index}` (`index` is 1-based) |
| `plate.remove` | `{plate}` | `{}` |
| `plate.select` | `{plate}` | `{}` |
| `object.add_file` | `{plate, path, format?}` | `{objects:[…]}` |
| `object.add_mesh` | `{plate, upload, name}` | `{objects:[…]}` |
| `object.remove` | `{id}` | `{removed, objects}` |
| `object.duplicate` | `{id, count?}` | `{ids:[…], objects}` |
| `object.transform` | `{id, translate?, rotate?, scale?}` | `{id, bbox}` |
| `object.arrange` | `{plate}` | `{started:true}`, then the `arrange.done` event |
| `object.info` | `{plate, id}` | `{bbox, volume, facets, warnings:[…]}` |
| `object.mesh` | `{id}` | `{id, name, vertices:[…], indices:[…], parts:[…], bbox}` |
| `object.set_face_paint` | `{plate, id, kind:"support"\|"seam", faces}` | `{}` |
| `object.boolean` | `{plate, id, tool, op:"union"\|"difference"\|"intersection"}` | `{object}` |

`object.duplicate` is a deep copy through `Model::add_object(const ModelObject&)` — volumes, instances and
per-object config come along — and each copy is shifted `(bbox width + 5 mm) × n` along X so nothing lands
on top of anything. `object.arrange` cannot answer synchronously: arrangement is a UI job that finalises in
the main loop, and the caller is blocking that loop. It answers `{started:true}`, and the end of the
arrangement arrives as `arrange.done`.

`object.transform` takes `translate` in millimetres, `rotate` in **degrees** about Z and `scale` as a
factor. Degrees, because that is the unit a person reads off a dialog; the conversion to the radians
libslic3r wants happens at the boundary, once, instead of in every client.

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
| `preset.list` | `{kind:"all"\|"printer"\|"filament"\|"process"}` | `{printer:[{name, source, selected}], process:[…], filament:[…]}`, only the requested keys |
| `preset.get` | `{kind, id}` | `{config:{…}}` |
| `preset.set` | `{printer?, process?, filament?}` | `{ok:true}` |
| `preset.save` | `{kind, id, config, name?}` | `{id}` |
| `config.get` | `{plate, scope:"plate"\|"object", id?}` | `{config:{…}}` |
| `config.set` | `{plate, scope, id?, config}` | `{config:{…}}` |

Presets include the user's own directory, so a plate configured in the GUI opens here unchanged. Both
`preset.list` and the `presets` block of `document.state` list each preset name **once**: the bundle can
carry the same name under several vendors, and selection is by name, so a repeat only lengthens the
picker.

### Derived geometry (preview)

| Method | Params | Result |
| --- | --- | --- |
| `supports.preview` | `{plate}` | `{volumes:[{object, role:"enforcer"\|"blocker", vertices:[…], triangles:[…]}], result:{sliced, segments, bbox}}` |
| `overhang.preview` | `{plate, angle?}` | `{angle, faces:[{object, volume, faces:[…]}]}` |
| `seam.preview` | `{plate}` | `{points:[{x, y, z, layer_id, source:"processor"\|"wall_start"}], count}` |
| `layer.preview` | `{plate, from, to, mode:"extrusion"\|"travel"\|"both"}` | `{layers:[{index, layer_id, z, extrusion?, support?, travel?}], layer_count, from, to}` |
| `estimate` | `{plate}` | `{time_s, filament_mm, filament_g, cost?}` |
| `plate.bed` | `{plate?}` | `{plate, shape:[[x,y],…], printable_height, origin:[x,y,z]}` |

`layer.preview` sends **segments as flat numbers**, four per segment (`x1,y1,x2,y2`), one array per
category. A move in the processor's data carries only where it ends, so the service pairs it with the
previous point of the same layer and sends the pair; a viewer that had to remember the previous point
per category would be re-deriving the geometry every time the slider moves. Coordinates are rounded to
0.001 mm, which is finer than the machine and cuts the payload by about a quarter. The arrays go
straight into a `Float32BufferAttribute` with the layer's `z`, so the client does no per-point work.

These return meshes and paths in the same coordinate space the slicer slices in, so the studio's Three.js
scene draws them without transforming anything. Large results may be compressed; the rule is only that
the numbers are the slicer's, never recomputed on the client.

The three G-code derived previews read the **last successful slice** of the open document, not the model.
That is deliberate: what the studio draws as seam, support and layer paths has to be the paths that would
be printed, and only the slicer can say what those are. Asking for them before the first slice is an
error (`-32007`) except for `supports.preview`, which answers with the model-side volumes and
`result:{sliced:false}`.

`layer.preview` groups moves by the processor's own `layer_id`, never by z. Layers are not a z grid —
travel between layers ramps z, and a support sub-layer sits at a height the model does not use — so a
z-keyed bucket reports hundreds of layers that do not exist. The count it returns matches the file's
`;LAYER_CHANGE` count.

`overhang.preview` compares each face normal, rotated into world space, against `-cos(angle)` with a
default of 45°, so it is the same rule the slicer's support generation uses, applied to the model as it
sits on the plate.

### Jobs

| Method | Params | Result |
| --- | --- | --- |
| `slice.start` | `{plates:[…], export?:{dir, name}}` | `{job}` |
| `job.status` | `{job}` | `{state:"queued"\|"running"\|"done"\|"failed"\|"cancelled", phase, percent, layer?}` |
| `job.cancel` | `{job}` | `{}` |
| `job.result` | `{job}` | `{job, result:{files:[{path, plate, size}]}}` |

`slice.start` returns immediately. Progress arrives as `slice_progress` events (`{job, phase, percent,
layer}`) — the same phases the GUI shows, so the studio can render the same progress bar and the same
per-layer replay.

### Events

`GET /events` is SSE, one stream per client, resumed with `Last-Event-ID`:

| Event | Payload |
| --- | --- |
| `slice_progress` | `{job, phase, percent, layer}` |
| `job_done` | `{job, ok, error?}` |
| `arrange.done` | `{ok}` |
| `object_changed` | `{plate, ids}` |
| `plate_changed` | `{plate}` |
| `log` | `{level, message}` |

## Status

Everything the studio needs to drive a plate end to end is implemented and exercised against a live
service: `document.*`, `plate.list/select/add`, `object.add_file/remove/duplicate/transform/arrange/info`,
`preset.list/set`, `config.get/set`, the four previews, and `slice.start` / `job.status` / `job.cancel` /
`job.result`.

Still contract-only, and returning `-32601` until implemented: `plate.remove`, `object.add_mesh`,
`object.set_face_paint`, `object.boolean`, `preset.get`, `preset.save`, `estimate`.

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

## 多盘、多打印机、耗材、设置树与工具路径（本轮新增）

| 方法 | 参数 | 结果 |
| --- | --- | --- |
| `plate.duplicate` | `{plate}` | `{plate, plates, objects}` — 新盘号从 1 起，objects 是总对象数 |
| `plate.remove` | `{plate}` | `{plates, current_plate}`；最后一张盘回 `-32004` |
| `plate.rename` | `{plate,name}` | `{plate,name}` |
| `printer.list` | — | `{printers:[{name,model,source,selected,bed:[w,h],printable_height,nozzles[]}],selected}`，床尺寸取 `printable_area` 的包围盒 |
| `filament.slots` | — | `{slots:[{index,name,type,colour,nozzle_temp,bed_temp,density,cost,spool_weight,source}],extruders,nozzles}`；颜色来自盘的 `filament_colour`，不是耗材预设（预设里是空的） |
| `filament.set` | `{slot,name}` | `{slots,extruders}` |
| `object.set_filament` | `{id,filament}` | `{id,filament}`，走 `extruder` 选项，同 GUI 用替换上下文 |
| `preset.schema` | `{kind:process\|filament\|printer}` | `{kind,count,options:[{key,label,full_label?,tooltip,category,sidetext,type,mode,readonly,min,max,default?,enum_values?,enum_labels?,ratio_over?}]}` |
| `config.get` | `{scope:'preset',kind,slot?}` | `{kind,name,config}` |
| `config.set` | `{scope:'preset',kind,slot?,config:{}}` | `{scope,kind,applied}`；打印机选项（床、thumbnails）只有写进打印机预设才生效 |
| `toolpath.preview` | `{plate?,from?,to?}` | `{layers:[{index,layer_id,z,roles:{<roleId>:[x1,y1,x2,y2…]}}],layer_count,roles:[{id,name}]}` |
| `gcode.thumbnail` | `{path?}` | `{found,width,height,declared_bytes,mime,base64}`，或 `{found:false,reason}` |

`preset.schema` 的 `type` 是 ConfigOptionType 的直译（float / int / percent / bool / enum / string /
points / floats / strings / bools / …），工作室按这个决定用哪种编辑器，不猜。

## 影子（shadow）：所有影响切片的状态只有一个入口

切片结果由三样东西决定——选中的机器/工艺/耗材、预设里的参数值、以及每个对象自己的覆盖参数。这三样都只经过 `SlicerService::Shadow`，任何写方法都不直接改 bundle 或模型对象：

| 方法 | 参数 | 结果 |
| --- | --- | --- |
| `shadow.state` | — | `{rev, dirty, keys, printer, process, filaments[], overlays:[{preset,keys}], objects:[{object,keys}]}` |
| `shadow.commit` | — | `{saved:[{kind,name}]}`：把影子写进预设文件（同 GUI 的保存预设） |
| `shadow.discard` | — | `{rev, …}`：丢掉未保存的覆盖并重选各预设 |

规则：

- **一次变更一个 rev**。`preset.set`、`filament.set`、`config.set`（三种 scope）、`shadow.commit`、`shadow.discard`、`document.new/open`、`plate.select/add/remove/duplicate/rename`、`object.add_file/remove/duplicate/transform/set_filament` 都会把 `m_shadow.rev` 加一并广播 `shadow_changed`，并在自己的返回值里带上同一个 `rev`。客户端据此判断"这条事件是不是我自己刚干的"。
- **覆盖按预设名分键**（`"<kind>:<preset name>"` → key → value），对象的覆盖按对象 id 分键。换机器不会把旧机器的床尺寸带过去，换文档会清空整个影子（对象 id 已经换了含义）。
- **重放顺序**：先重放选择（机器 → `update_compatible(Always)` → 工艺 → 各槽耗材），再按当前选中的预设与对象写回覆盖，最后 `load_current_presets()` + `plater->update()`。选择的预设若从未在配置向导里安装过（`is_visible == false`），先按 GUI 的做法把它置为可见，否则 `select_preset_by_name` 会静默回落到第一个可见预设，看起来"切换成功但没换"。
- **未知键直接拒绝**：`config.set` 会先校验键是否属于该预设的 config（对象 scope 校验 `print_config_def`，因为对象只携带被覆盖过的那几项），未知键回 `-32602`，不进影子——否则键会永远躺在影子里，界面以为生效了。
- **收到别人的 rev 就整窗重读**：工作室只要看到 `shadow_changed` 的 `rev` 不是自己正在飞的那些，就重读预设列表、机器/槽位/参数、以及文档视图——不是只重读眼前这一页。换机器会同时改顶栏名字、床、槽位和工艺，只刷当前页会让窗口其它部分继续描述服务端已经没有的状态。
- **切片带 rev**：`slice.start` 先重放影子，再比对请求里带的 `rev`；不一致回 `-32009`，客户端重新拉一次状态再切。`job.status` / `job.result` 会回带切片时用的 `rev`。

## 通知事件

`notice` 事件让服务端（尤其是后台任务）也能往界面的通知中心送一条消息，而不用每个调用方自己拼横幅：

```json
{"event":"notice","data":{"level":"info|success|warning|error","key":"notice.arranged","message":"Arrangement finished","params":{},"dialog":false}}
```

`key` 是壳自己的消息键，`params` 填占位符——这样消息跟随界面语言；`message` 是给不认识这个键的客户端的英文兜底。`dialog:true` 表示要停下来等一次点击，否则是几秒后自动消失的 toast。目前 `object.arrange` 完成时发这条事件。
