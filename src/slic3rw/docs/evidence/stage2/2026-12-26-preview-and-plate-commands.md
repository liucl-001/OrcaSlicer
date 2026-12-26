# Stage 2 evidence — derived geometry, plate and object commands

Date: 2026-12-26
Service: `F:\orca-build\src\slic3rw\slicer\slic3rw_slicer.exe`, port 62821, token `devtoken`.
Preset: the service default (Ender-3 V3 SE, 0.20 mm, Generic PLA); no preset was set by hand in this run.

## How it was exercised

Every call below is a `POST /rpc` JSON-RPC 2.0 request against the live service, driven from PowerShell.
Test parts are hand-authored binary STL, so nothing here depends on a downloaded model:

- `cube20.stl` — 20 mm cube, 12 facets, 684 bytes, sha256 `c25cb983…dcca`
- `overhang.stl` — L-shaped part: a 10 mm wall 40 mm tall with a 30 mm arm at z = 30..40, 20 facets
  (its arm underside is a 30 mm unsupported overhang, which is what the support checks need)

## Commands

```
document.new                     → {"plates":1}
object.add_file {plate:1, cube20.stl}   → {"objects":[0],"plates_loaded":1}
object.duplicate {plate:1,id:0,count:2} → {"ids":[1,2],"objects":3}
object.info {plate:1,id:1}              → bbox min(125,100,0) max(145,120,20), facets 12
plate.add {}                            → {"index":2,"plate":2}
plate.list {}                           → [{plate:1,objects:3},{plate:2,objects:0,current:true}]
object.arrange {plate:1}                → {"started":true}   (arrange.done follows)
object.info {plate:1,id:0} after arrange→ bbox min(116,116,0) max(136,136,20)
```

`object.duplicate` copies through `Model::add_object(const ModelObject&)`, so the copy carries volumes,
instances and object config; each copy is shifted `bbox width + 5 mm` along X, which is why object 1 sits
at x 125..145 instead of on top of object 0 at 100..120.

`object.arrange` answers `{started:true}` because arrangement is a UI job that finalises in the main loop,
and a synchronous answer would block that loop. The re-query afterwards shows the move (116..136 on both
axes, i.e. the three cubes laid out and centred), so the job really ran.

## Derived geometry

Slice of `overhang.stl` with `enable_support=1`:

```
slice.start  → {"job":"job-1"}
job.status   → {"state":"done","percent":100}
job.result   → out7\overhang.gcode  1 190 543 bytes
```

The export name is now accepted with or without the extension: `name:"overhang.gcode"` produces
`overhang.gcode`, not `overhang.gcode.gcode`.

```
layer.preview {from:0,to:3,mode:"both"} → layer_count 386
  index 0  layer_id 0  z 0.200  moves 1135
  index 1  layer_id 1  z 0.359  moves   81   (support sub-layer)
  index 2  layer_id 2  z 0.400  moves  368
  index 3  layer_id 3  z 0.519  moves   80   (support sub-layer)
;LAYER_CHANGE in the same file: 386
seam.preview   → count 200, first point (99.86, 105.13, 0.20) from the processor
supports.preview → result {sliced:true, segments:6793, bbox min(97.33,102.69,0.20) max(133.38,117.31,29.85)}
overhang.preview → {angle:45, faces:[{object:0, volume:"overhang.stl", faces:[0,1,4,5]}]}
```

Readings that matter:

- `layer_count` equals the file's own `;LAYER_CHANGE` count, which is the check that the bucketing is
  right. It is **not** `40 mm / 0.2 mm = 200`: Orca splits support into sub-layers at 0.159 mm steps
  (z 0.359, 0.519, …), so the file genuinely carries 386 layers. An earlier implementation keyed buckets
  on `round(z*1000)` and reported 10740 layers, because travel moves ramp z between layers and every
  intermediate height became a layer of its own. Buckets are keyed on the processor's `layer_id` now, and
  the layer's z is its `print_z`.
- `supports.preview` bbox tops out at z 29.85 for an arm whose underside is at z 30, and spans x 97.3..133.4
  for an arm at x 100..130: support is under the arm and slightly wider, which is what support does.
- `overhang.preview` on a 45° threshold returns the arm's underside quads (4, 5) plus the model's own
  bottom face (0, 1). The bottom face sits on the bed, but it is still a downward-facing surface, so the
  rule that produced it is honest rather than tuned to hide it.
- `seam.preview` returns one point per layer: 200 layers carry outer walls, and the points come from the
  processor's own seam records where it emitted them, falling back to the first external-perimeter point
  of the layer otherwise.

## Fixes this evidence covers

1. `layer.preview` / `seam.preview` bucket by `MoveVertex::layer_id`, and report `print_z`. Keying on z
   split single layers into many and is the reason the first attempt reported 10740 layers.
2. `seam.preview` takes the point count before moving the array out; `std::move` followed by `size()`
   returned 0.
3. `slice.start` strips a `.gcode` the caller already put on `export.name`.

## Not covered here

The GUI byte-for-byte comparison (stage 1's remaining hard criterion) is still outstanding: the service's
own determinism is proven, the comparison against a hand-driven GUI slice is not.
