# Web UI：页面怎么跟程序说话

界面层是 WebView 里的 Vue 应用。这份文档定的是**页面和程序之间唯一的契约**：一条回环 HTTP 服务上的 JSON-RPC 加 SSE。协议改一次所有页面都要返工，所以写清楚。

## 1. 只有一条通道

- **切片服务 `slic3rw_slicer`**：拥有真实状态（Model、Plater、预设、切片）。它监听 `127.0.0.1:<port>`，只做三件事：`POST /rpc`、`GET /events`、`GET /health`。
- **页面（Vue3 + three.js）**：拥有视图状态（选中项、相机、滑块位置）、布局与样式。
- **两者之间只有 HTTP**：没有 `postMessage`、没有自定义 scheme、没有共享内存、没有 wx 对象。页面用 `fetch` 调方法，用 `EventSource` 收事件。

这么定的原因只有一条：切片服务本来就要被本机其他进程用（studio 壳、pluginhost、命令行），协议必须先对"陌生进程"成立；页面只是又一个客户端，不为它单开一条只有 WebView 才有的通道。

## 2. 帧格式

```jsonc
// 页面 -> 服务
{"jsonrpc":"2.0","id":"17","method":"object.add_file","params":{"plate":1,"path":"D:\\m\\a.stl"}}

// 服务 -> 页面：成功
{"jsonrpc":"2.0","id":"17","result":{"objects":[0],"plates_loaded":1}}

// 服务 -> 页面：失败
{"jsonrpc":"2.0","id":"17","error":{"code":-32002,"message":"object 7 does not exist"}}
```

规则：

1. `id` 由页面生成，单调递增；服务对同一个 id 只回一次。
2. 参数错误用 `-32602`，对象/盘不存在用 `-32002`，还没切片用 `-32004`，未实现用 `-32601`。页面按码分支，不解析 message。
3. 方法名与参数以 [slicer-api.md](slicer-api.md) 为准，那份文档是唯一出处。

## 3. 事件流

`GET /events` 是 SSE。服务按事件名发帧，页面按名字订阅：

| 事件 | 载荷 | 何时 |
| --- | --- | --- |
| `slice_progress` | `{job, phase, percent, layer?}` | 切片进行中，约每秒一条 |
| `job_done` | `{job, ok, error?}` | 任务结束，成功失败都发 |
| `arrange.done` | `{plate, objects}` | 排列结束 |
| `log` | `{level, message}` | 服务端要告诉人的话 |

页面重连由浏览器负责；重连后要重新拉一次 `document.state`，因为断线期间的变化不会补发。

## 4. 身份

- 服务启动时生成一个 token，只写进自己的 stdout（`{"ready":true,"port":...,"token":...}`）。
- 生产下 studio 壳把 token 放进 WebView 的 User-Agent，页面从 `navigator.userAgent` 取，地址栏里看不到它。
- 开发下（vite dev server 直连）走 `?token=`，页面取到后立刻 `history.replaceState` 抹掉地址栏，并存进 `sessionStorage`。
- 每个请求都要带 `Authorization: Bearer <token>`；没有就 401，不区分"没带"和"带错"。

## 5. 大块数据

网格顶点、层路径段、接缝点都走同一个 `/rpc` 的 JSON，但**只发扁平数组**：

- 顶点：`[x,y,z, x,y,z, …]`，索引：`[a,b,c, …]`
- 层线：每层 `extrusion/support/travel` 三个数组，每段四个数 `x1,y1,x2,y2`，`z` 只在层上出现一次
- 坐标圆整到 0.001 mm

原因不是省流量，而是前端能直接丢给 `Float32BufferAttribute`。曾经发过 `[[x,y,z],…]` 和 `{x,y,type}`，前端拿到嵌套数组后算包围盒得到 NaN，整屏不出图——扁平是硬要求，不是优化。

一次 `layer.preview` 取整盘 200 层约 3.75 MB / 95 ms，本地回环够用。再大的模型改为分批取层（`from`/`to`），不引新协议。

## 6. 插件路由

pluginhost 与每个插件共用同一套 HTTP，但路径分段：

- `/p/<plugin-id>/...` 归那个插件，服务端强制校验 token 与 id 配对，插件不能建自己 id 之外的路由（越界 403）。
- studio 壳与切片服务本身只占 `/rpc`、`/events`、`/health`。

细节见 [pluginhost.md](pluginhost.md)。
