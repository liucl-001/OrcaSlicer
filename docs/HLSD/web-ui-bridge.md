# Web UI：页面与宿主之间的契约

界面层从 wx 控件迁到 WebView 里的 Vue 应用。这份文档定的是**页面和宿主怎么说话**——它比选哪个框架重要得多，因为协议一改，所有页面都得返工。

## 1. 分工

- **宿主（C++/wx）**：拥有真实状态（Model、Plater、切片、设置），拥有系统能力（文件、网络、注册表/钥匙串），拥有 3D 之外的窗口外壳。
- **页面（Vue）**：拥有视图状态（选中项、展开收起、输入焦点）、布局、样式、动画、图表与 three.js 场景。
- 二者之间只有下面三条通道，没有共享内存、没有指针、没有 wx 对象。

页面不允许直接读文件、不允许自己发网络请求（除自定义 scheme 下的资源与 blob），一切经宿主，原因是权限提示、代理、证书、离线策略都只在宿主侧有一份。

## 2. 三条通道

| 通道 | 方向 | 传输 | 用途 |
| --- | --- | --- | --- |
| `req` / `res` | 页面 → 宿主 → 页面 | `postMessage` 字符串（JSON） | 方法调用，一问一答 |
| `event` | 双向 | 同上 | 宿主推状态变化；页面推用户意图给插件/宿主 |
| `blob` | 页面 ← 宿主 | 自定义 scheme 的 HTTP GET（`app://blob/<token>`） | 大块二进制：网格顶点、G-code 路径段、缩略图 |

**为什么大块数据不走 postMessage**：WebView2 的 `postMessageWithAdditionalObjects` 只有它自己有，WKWebView 与 WebKitGTK 没有等价物；统一成"宿主登记一块缓冲 → 给页面一个不可猜的 token → 页面用 fetch 拿 ArrayBuffer"，三平台一条路径，还能顺带拿到 range 请求与缓存语义。

## 3. 帧格式

```jsonc
// 页面 -> 宿主
{"v":1,"kind":"req","id":17,"method":"command.ui.notify","params":{"level":"info","message":"hi"}}
{"v":1,"kind":"event","topic":"ui.control","payload":{"tab":3,"id":"run","event":"click","value":""}}

// 宿主 -> 页面
{"v":1,"kind":"res","id":17,"ok":true,"data":null}
{"v":1,"kind":"res","id":17,"ok":false,"code":-32011,"message":"not implemented"}
{"v":1,"kind":"event","topic":"app.plate.changed","source":"","payload":{"index":1,"previous":0}}
{"v":1,"kind":"event","topic":"service.notice","source":"chaos_service","payload":{"n":1}}
```

规则：

1. `v` 必须带。宿主见到比它新的 `v` 直接拒绝并提示升级，不做兼容猜测。
2. `id` 由页面生成，单调递增，跨通道唯一；宿主只保证"同一个 id 回一次"。
3. 失败沿用已有的 `RpcResult` 错误码（`-32000` 未就绪、`-32001` 不可用、`-32002` 协议错、`-32006` 超时、`-32011` 未实现、`-32012` 忙、`-32601` 无此方法、`-32602` 参数错），**不新造一套错误语义**。
4. `event.source` 是插件 id；宿主自己发的事件为空串。页面据此决定"这是主程序说的还是某个插件说的"。
5. 方法名沿用 `command.*` / `data.*` 两个面，和插件用的是同一张能力清单——**同一件事只有一种说法**，插件能调的东西页面也能调，反之亦然。

## 4. 生命周期

1. 页面加载完成 → 发 `{"kind":"req","method":"ui.ready"}`。宿主回 `{ok:true,data:{v:1,theme:"dark",locale:"zh_CN",capabilities:[...]}}`。
2. 宿主在 `ui.ready` 之前不推任何 `event`（页面还没有监听者，推了就是噪音）。
3. 页面切走（标签页不可见）时发 `ui.hidden`，宿主据此降频推送；`ui.visible` 恢复并补一次全量状态快照。
4. 宿主关闭：先推 `{"topic":"ui.shutdown"}`，页面有 200ms 保存本地视图状态，然后 WebView 直接销毁。

## 5. 资源与开发态

- 生产：前端产物打成一个资源包放 exe 旁，经自定义 scheme `app://` 提供（WebView2 注册虚拟主机映射、WKWebView 注册 `WKURLSchemeHandler`、WebKitGTK 注册 `register_uri_scheme`）。**不用 `file://`**：ES module、fetch、Worker 在 `file://` 下都有额外限制。
- 开发态：环境变量 `ORCASLICER_WEBUI_DEV=http://127.0.0.1:5173` 时 WebView 直接指向 Vite dev server，热更新即改即见；此时 `app://` 只提供 blob。
- 构建：前端产物作为 CMake 的 custom target 生成，缺失时用仓库内已构建产物（`-DORCASLICER_WEBUI_PREBUILT=ON`），保证没网也能编 C++。

## 6. 前端技术栈

Vue 3 + TypeScript + Vite + three.js（`three-mesh-bvh` 用于拾取）。不用 UI 组件库：一整库的视觉风格和体积都不可接受，样式自己写，靠 CSS 变量接主题。

three.js 的对象**不进 Vue 响应式系统**：用 `shallowRef` / `markRaw` 持有 renderer、scene、camera、geometry。深层代理会出现在渲染循环的每一帧上，既慢又会破坏 three 内部的矩阵更新逻辑。组件只负责"给一个容器、管好生命周期"，渲染逻辑放在 composable 里。

## 7. 尚未定的事

- blob 是否要支持 range（预览大文件按需读一半）——等真实 G-code 预览压测后再定。
- 页面内是否需要多标签页路由（`vue-router`）——现在是宿主管标签页，页面只渲染当前页；如果以后要页面自己管子页，再引。
