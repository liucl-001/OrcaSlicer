# 插件进程隔离与界面挂载 — High Level Design

## 1. 目标与非目标

### 目标

自研业务插件以**独立进程**运行（闭源、可崩溃、可单独升级），同时：

1. 插件的能力仍能被主程序调用（切片参数校验、G-code 后处理、设备会话等业务面）
2. 插件提供的**界面元素**能挂进主进程的窗口布局（按钮、输入框、列表、WebView 页面）
3. 主程序与插件之间**双向交互**：用户操作上报给插件，插件状态回流到界面
4. 主程序侧的宿主状态（当前预设、切片进度、设备状态）能被插件按需订阅

### 非目标

- **逐层 / 逐对象的切片主干钩子**：`SlicingPipelineContext` 借的是 `Print`/`PrintObject` 活指针，跨进程等于搬几何，且会破坏"与 GUI 手工切片完全一致"的既有硬指标。这类钩子留给进程内路径，不进本设计
- **在子进程里创建 wxWidgets 控件再嵌回宿主**：不做
- 子进程使用 OrcaSlicer 的任何头文件、类型或库（见 §11）

## 2. 既有基础与它的问题

### 可复用的现成物

| 来源 | 内容 | 本设计如何用 |
| --- | --- | --- |
| OpenPlugin SDK（`plugins_base`，Mulan PSL v2） | `PluginsManager`、`PluginRouter::ExecuteFunction(plugin, fname, IStream*, OStream*)`、`PluginHost`、`PMConfig`、`EventType` 五个生命周期事件、`CreatePanel(position, xrcName, xrc)`、`AddWidget(position, wxWindow*)`、`WatchWindow` | 业务调用的**函数形状**与界面位置的**注册语义**沿用；载荷与生命周期改走新协议 |
| `src/slicer_rpc/`（本项目已实现） | loopback HTTP、Bearer token、`rpc.json` 发现文件、pid 活性检查 | 传输层的骨架、握手与发现机制 |
| `PluginPages.cpp` 的 `PLUGIN_PAGE_BRIDGE_JS` | `window.wx.postMessage` + 重试等待 handler 注册 | WebView 页面的 JS 桥 |
| `plugins/xrc/detail/handlers/xh_*.cpp` | 自定义 XRC handler，负责造宿主风格控件（`Button`、`ACSpinInput` 等） | 原样保留，只是造出来的控件改由宿主统一绑定事件 |

### 现状里必须改掉的三处硬耦合

1. `plugins_base/pack.hxx` 把**裸指针**按 `sizeof(pointer)` memcpy 进流（`is_pointer_v` 分支），并把 `char*` 返回值靠 `pack_free` 在对方进程 `free()` —— 跨进程全不成立
2. `AnycubicContext::StartDownload(url, callback, ctx)` 把**函数指针 + 上下文指针**当参数传进插件做回调 —— 最典型的进程内耦合
3. 现有静态插件（`plugins_list.cpp` 那批）直接 `#include <slic3r/GUI/Plater.hpp>` 并调 `wxGetApp().plater()` —— 它们**不是**要被替换的过渡物，而是业务插件赖以干活的能力层（见 §3.1）。需要改的是它们的**对外形态**（从进程内 `ExecuteFunction` 变成宿主 API），不是它们的归属

## 2.1 框架保留与替换清单（框架不废弃）

进程化不是把 OpenPlugin 框架扔掉，而是把它从"一个实现"升级为"一套接口、两个实现"。证据是现成的：`AnycubicContext.cpp` 里已经有 `EmptyPM` 作为 `PluginsManager` 的第二个实现（空实现），说明接口抽象本来就成立，再加一个进程实现是同一件事。

| 层 | 内容 | 处置 |
| --- | --- | --- |
| **接口定义** | `plugins.hxx`：`Plugin`/`PluginBase`/`PluginHost`/`PluginRouter`/`RequestHandler`；`plugins_manager.hxx`：`PluginsManager`/`PMConfig`/`EventType`/`CreateWebView_t`/`SetupPM`/`GetPluginsPackageInfo` | **一字不改**。这是能力契约，进程内外共用 |
| **调用形状** | `funcation.hxx` 的 `make_call`/`dispatch_call`（按名字 + 序列化流调用）、`plugins_stream.hxx` 的 `IStream`/`OStream`（内存字节缓冲） | **保留**。WS 帧本来就是字节缓冲，`IStream/OStream` 可直接做线上载体 |
| **序列化** | `pack.hxx` 里 iguana 的 JSON 分支（可反射结构体、容器） | **保留**。删掉的只有 pointer / 裸 POD / `char*` 所有权三个分支 |
| **模板机制** | `function_traits.hxx`、`tuple_foreach.hxx`、`plugins_base_export.hxx` | **保留** |
| **打包与校验** | `plugins_manager/detail/package.cpp/.hxx`（解包、`PluginsPackageInfo{version, build_time, name, md5}`、visitor 白名单） | **保留**，进程外插件仍用同一份包格式 |
| **宿主侧机制** | `PluginsManagerImpl` 的 `widgets_` 位置表、`watchers_`、`CreatePanel(position, xrcName, xrc)`、`fs_handler_`（内存 XRC 虚拟文件系统）、`translations_loader_`、`GetValue/SetValue/GetEncryptValue` | **保留并提成宿主侧共用基类**，两个实现都继承 |
| **路由** | `detail/router.cpp` 的 `EventRouter` | **保留**：进程内实现直接用；进程外实现由子进程内的同一份 `EventRouter` 承载 |
| **插件侧 SDK** | `plugins_sdk/event/*`（`plugin_event`、`cloud_event`、`mach_mqtt_event`、`plugin_custom_event`）、`plugins_sdk/webview/*`（router、rc_handler、api_handler、`script_format`）、`plugins_sdk/communication/widget_types.hxx`（568 行控件类型描述） | **保留**。`widget_types` 正好是 §6 声明式 op 的类型底子 |
| **基础设施** | `utility/`、`easy_log/`、`instrument/`、`3rdparty/`、`WebView/`、i18n 加载 | **保留** |
| **装载层** | `LibraryBase` + dlopen + `plugins_list.cpp` 的静态列表 + `create_library_t` | **保留给进程内插件**（能力层），进程外新增 `ProcessLibrary`（子进程句柄）。`PLUGINS_LIST` 宏在子进程里照用——静态插件集编进 `plugin_host` 即可 |
| **`ExecuteFunction` 内部** | 直接调 `EventRouter` | **替换为传输**：进程内直调；进程外把字节写进 WS |
| **`pack.hxx` 危险分支** | pointer / POD / `char*` | **删除**（跨进程不成立） |

### 两种模式并存

插件清单里声明 `mode: inproc | process`：

- `inproc`：走现有 `PluginsManagerImpl`，用于**能力层**（`app`/`utility`/`info_manage`/… 共 11 个静态插件）与需要原生 wx 控件的复杂插件
- `process`：走新的 `PluginProcessManagerImpl`，用于**闭源业务插件**

`SetupPM` 签名不变（或在 `PMConfig` 里指定模式），按清单分发到对应实现。`AddStaticPlugins` 只对 `inproc` 有意义；`process` 一侧由包清单驱动。

### 插件代码需要改的只有一层

框架保留的前提下，插件里必须改的是**对 wx 对象的直连**：`panel->Bind(...)`、`wxWindow::GetValue()`、`GetFocus()`、直接 `wxGetApp().plater()`。替代品框架里都有：

| 现在 | 进程外改为 |
| --- | --- |
| `host->CreatePanel(position, xrcName, xrc)` 后 `panel->Bind(wxEVT_BUTTON, …)` | `host->CreatePanel(...)` 照旧造面板，事件由宿主按 §5 映射表自动上报，插件收 `{panel, ctrl, evt, value}` |
| `ctrl->GetValue()` / `SetValue()` | 插件侧持模型（§3 权责），值由自己维护；需要回填用 `set_value` op |
| `wxGetApp().plater()->xxx()` | `host.command.invoke` / `host.data.get/set`（§3.1） |
| `PluginHost::WatchWindow(position, ctx, callback)` | 保留：回调改为收到窗口创建/销毁通知后发 `panel.create` |

也就是说：**框架、包格式、生命周期、路由、XRC 控件工厂、i18n、WebView 桥全部复用，插件只把"伸手摸控件"改成"声明 + 收事件"。**

## 3. 总体架构与权责划分

```
┌──────────────────────────── 主进程 ────────────────────────────┐
│  GUI 线程        PluginUiHost                                  │
│                  ├─ 位置注册表（position → sizer / slot）      │
│                  ├─ XRC 实例化 + 控件表（name → wxWindow*）     │
│                  ├─ 通用事件绑定器（按控件类绑事件 → 意图队列） │
│                  └─ op 应用器（set_value / list / image / …）   │
│  单一 GUI 队列：IntentEvent 与 ApplyOps 按到达顺序混合入队      │
│  切片 worker     业务调用（ExecuteFunction 代理）               │
│  IO 线程         每插件一条 WebSocket（收发、seq、背压）        │
│  Blob 服务       loopback HTTP，按 content-hash 提供二进制      │
└────────────────────────────────────────────────────────────────┘
                          ▲ WebSocket（唯一必需通道）
                          ▼
┌──────────────────────── 插件进程 ──────────────────────────────┐
│  plugin_host 可执行                                            │
│   ├─ 协议层：握手、seq、generation、resync                     │
│   ├─ 业务：REGISTER_FUNCTION 注册的处理函数（纯 JSON 入出）     │
│   ├─ 模型：插件自己的数据权威（面板状态机）                     │
│   └─ Blob 服务：自己的资源 / 图片，按需给宿主 URL              │
└────────────────────────────────────────────────────────────────┘
```

### 核心权责决定

**插件进程是数据权威，宿主是只读镜像 + 用户意图采集器。**

- 宿主只做两件事：把插件下发的状态渲染出来；把用户操作变成意图上报
- 宿主**永远不自己改模型**（不"顺手"调 `plater()->...` 改插件负责的界面状态）
- 形态等价于 `view = f(state)`：插件发状态补丁，宿主渲染；用户操作 → 意图 → 插件算新补丁 → 回来

该决定的直接后果：**"两边谁的数据对"这个问题在设计层面消失**，剩下的只有传输、并发与背压。

## 3.1 能力层（进程内）与应用层（进程外）

### 隔离边界不是"插件 vs 宿主"，而是"应用层 vs 能力层"

现有静态插件（`app`、`utility`、`info_manage`、`tabbook`、`preferences`、`notify`、`downloader`、`manager`、`httpclient`、`home_dialog`、`xrc`）提供的不是业务，而是**主程序的能力出口**：加载模型、取当前 G-code、读写预设、导出 3mf、下载、弹对话框、加标签页、拿系统语言/区域/深色模式、取凭据、检查更新、发 HTTP。业务插件之所以薄，是因为脏活都在这层。

因此：

| 层 | 归属 | 位置 | 许可证影响 |
| --- | --- | --- | --- |
| 能力层（静态插件） | 主程序功能的一部分 | **进程内**，允许直接调 `Plater`/`MainFrame` | 属 AGPL 覆盖范围，本就随主程序开源，无风险 |
| 应用层（闭源业务插件） | 第三方/自研闭源 | **独立进程**，只消费宿主 API | 与主程序零代码共享 |

去掉能力层，进程外的业务插件什么也做不了；所以**能力层必须保留在进程内，并重新表述成一套对外的宿主 API**。这是本设计的前置工作量，比插件协议本身更大。

### 能力范围扩张：四个泛化面 + 一个不可扩展的内核

逐条 API 化的路走不通——业务需求无穷，宿主接口会跟着膨胀，而宿主是 AGPL 开源的，等于每个闭源插件的需求都要写进开源代码里。正确的做法是**用少量泛化面覆盖增长**，只有对象类型增加时才新增接口。

| 面 | 接口 | 覆盖的增长 | 现成底子 |
| --- | --- | --- | --- |
| **命令面** | `host.command.invoke(key, param)` / `host.command.list()` | 所有"让主程序做一件事"的需求 | `NativeCommands::catalog()` 已是表驱动：`{key, title, group, input, icon, runner(const std::string&)}`，`run(key, param)` 分发，UI 线程 only |
| **动作面** | `host.action.list()` / `host.action.invoke(id, param)` | 插件往 speed dial / 命令面板挂可执行项 | `ActionRegistry` 已有统一抽象 `AppAction{id, title, source_key, kind=Plugin\|Command, input, icon, required_mode, tooltip}` + `AppActionRunResult{Success\|Info\|Error\|Busy, message}` + `ActionChange{Added,Removed}` 通知；`input` 描述符（`"percent"`/`"tab"`）已支持二段输入 |
| **数据面** | `host.data.get(path)` / `host.data.set(path, value)` / `host.data.watch(path)` | 所有"读/改宿主状态"的需求，含未来新增的字段 | 路径式寻址：`print.layer_height`、`plates[2].objects[3].transform`、`presets.filament[0].nozzle_temperature`；schema 由 `PrintConfig.cpp` 的选项定义与 `ConfigOptionDef` 反射生成，**加字段不需要加接口** |
| **事件面** | `host.events.subscribe(kind, filter, interval_ms)` | 所有"宿主状态变化通知插件"的需求 | 已有的变化点：模型载入、预设切换/编辑、切片进度、plate 变更、设备状态、语言/主题切换 |
| **UI 面** | `ui.panel.*`、`ui.dialog.*`、`ui.tab.*`、`ui.notify` | 界面挂载与交互 | 必须专用：wx 对象不能泛化（§5、§6） |

**内核边界（不可被插件扩展，属主程序）**

- 切片引擎、数据模型（`Print`/`PrintObject`/配置求值）、几何算法
- UI 容器与渲染（窗口布局、控件实现、主题）
- 文件格式（3MF/STL/G-code 读写）
- 这些是 AGPL 覆盖的主程序本体；插件只能在**外围**扩展

**外围（插件可无限扩展，全走上面四个面）**

- 参数派生、校验、单位/材料/工艺规则
- G-code 后处理与产物校验
- 设备会话、云端交互、账号与订单
- 业务编排（多步流程、向导）
- 面板内容、动作项、命令面板条目

判据：**新需求进来，先问"能否用 command / action / data / event 表达"。能就不加接口。** 只有当出现**新的对象类型**（如"设备会话""云项目"这类新资源）或**新的跨进程语义**（大对象流、长任务）时才新增接口面——增长是 O(对象类型)，不是 O(业务需求)。

### 泛化面的三条红线

1. **`data.set` 必须走受控写入**：不能直接写 `ConfigOption`，要走 `Tab::apply_preset_config_values` 之类既有路径，保留事务、校验、撤销点；否则界面状态与模型失配
2. **`command.invoke` 必须白名单**：不暴露破坏性/内部命令；`NativeCommands` 的 `key` 天然是白名单，新增命令要显式登记
3. **每个路径/命令带能力声明**：`{thread: any|ui, kind: query|job, perm: none|fs|net|credential}`，注册表统一鉴权；插件拿不到实现，只拿到 schema

### 现有能力清单（来源：`plugins/*/detail/*.cpp` 的 `REGISTER_FUNCATION`，共 45 处 + httpclient 的 3 个直调方法）

| 能力域 | 方法 | 类别 |
| --- | --- | --- |
| `app` | `import(paths)`、`current_gcode_file()`、`recent_projects()`、`handler_web_request(cmd)` | B / A / A / B |
| `utility` | `pcid`、`is_test_env`、`is_china_env`、`dark_mode`、`region`、`language`、`get_temp_path`、`get_download_path`/`set_download_path`、`get_slic3r_version`、`get_app_version`、`get_app_version_code` | A（`pcid` 属 D） |
| `utility`（凭据） | `get_access_token`/`set_access_token`、`get_user_info`/`set_user_info`、`clear_login_info`、`is_auto_login`/`set_auto_login` | **D** |
| `info_manage` | `get_default_gcode_file_name`、`get_curr_plate_printer_model_name`、`get_curr_plate_Index`、`get_preset_filament`、`check_is_all_plates_selected` | A |
| `info_manage` | `autoExport_gcode3mf`、`send_upload_file_cloud_event` | **C** |
| `home_dialog` | `show_dialog`、`show_message_dialog`、`show_rich_message_dialog`、`show_error_dialog` | **B** |
| `tabbook` | `CreateTab`、`RemoveTab`、`GetTabTitle`、`GetTabCount` | B / B / A / A |
| `preferences` | `register_tab`、`open` | **B** |
| `notify` | `popup_notification` | B |
| `downloader` | `start_download(url, …)`（带进度回调） | **C** |
| `manager` | `has_package`、`check_update`、`start_download_plugin` | A / **C** / **C** |
| `httpclient` | `Download`、`Get`、`Post` | **C**（同步 HTTP，必须挪出 RPC 线程） |

### 四类能力的契约差异

| 类别 | 含义 | API 契约 |
| --- | --- | --- |
| **A 查询/小数据** | 返回标量或小 JSON，无副作用 | 普通 RPC，任意线程，可缓存，可批量 |
| **B 主线程 / UI** | 触碰 wx 或必须主线程 | 必须投递到 GUI 线程；返回 `job_id` + 完成通知，不阻塞调用方 |
| **C 长任务** | 导出、下载、检查更新、HTTP | 一律 job 化：`{job_id}` → 进度 `data` 推送 → 完成事件；支持取消 |
| **D 敏感** | 凭据、身份、设备码 | 需权限声明；不回显明文；不落日志；仅本机回环可用 |

### 对协议的影响

- 能力层 API 与插件自身的 `rpc` 复用同一条 WS，但方法名空间分开：宿主侧方法统一前缀 `host.*`（如 `host.app.import`、`host.utility.language`），插件侧方法不带前缀
- 每个方法在注册表里声明 `{thread: any|ui, kind: query|job, perm: none|fs|net|credential}`，宿主侧据此路由与鉴权，插件侧只有公开 schema，看不到实现
- C 类方法一律返回 `job_id`，绝不在调用上同步等（HTTP 下载几十 MB 会把 RPC 链路堵死）

### 现有函数怎么折叠（避免逐个 API 化）

| 现有函数 | 折叠去向 |
| --- | --- |
| `utility`: `language`/`region`/`dark_mode`/`is_test_env`/`is_china_env`/`get_temp_path`/`get_download_path`/`set_download_path`/三个版本号 | `host.data.get("env.*")` / `host.data.set("env.download_path", …)` |
| `info_manage`: 5 个查询 | `host.data.get("plates[].*")`、`host.data.get("preset.filament")` |
| `tabbook`: `GetTabTitle`/`GetTabCount`、`app.current_gcode_file`、`app.recent_projects` | `host.data.get(...)` |
| `tabbook`: `CreateTab`/`RemoveTab`、`preferences.register_tab`/`open` | `ui.tab.*` |
| `home_dialog` 四个 `show_*_dialog`、`notify.popup_notification` | `ui.dialog.*` / `ui.notify` |
| `utility` 凭据类（token / user_info / auto_login / pcid） | 专用接口（D 类，单独鉴权，不进 `data` 面） |
| `downloader.start_download`、`manager.check_update`/`start_download_plugin`、`info_manage.autoExport_gcode3mf`/`send_upload_file_cloud_event`、`httpclient.*` | 专用 job 接口（C 类） |
| `app.import`、`app.handler_web_request` | 专用（涉及文件选择与 WebView 桥） |

结论：45 个里约 25 个折叠成 `data` 面、6 个进 `ui` 面、8 个进 job 类、6 个保留专用——**专用接口只剩个位数**，且都是"新语义"而非"新业务"。后续新业务几乎都落在四个面上，不需要再动宿主。

## 3.2 静态插件能力的落地映射

11 个静态插件（`AnycubicSlicerNext/src/slic3r/Anycubic/plugins/`，48 个注册函数）按能力层重实现，不复制实现体。落地位置：`open-plugins/plugins_process/capabilities/`。

| 原插件 | 原函数 | 现在的名字 | 落点 | 处理 |
| --- | --- | --- | --- | --- |
| utility | `language`/`region`/`is_china_env`/`is_test_env`/三个版本号 | `data.env.*`、`data.app.versions` | 宿主内 | `is_china_env` 由 `region != Global` 派生，只在一处判定 |
| utility | `get_temp_path` | `data.paths.temp` | 宿主内 | 按需建目录 |
| utility | `get_download_path`/`set_download_path` | `data.paths.download`/`command.paths.set_download_path` | 宿主内 | **改为持久化**：原实现只存在插件成员里，其他插件看不到 |
| utility | `set|get_access_token`、`is|set_auto_login`、`get|set_user_info`、`clear_login_info` | `command.user.*`、`data.user.*` | 宿主内 | DPAPI 保护；`clear_login` 无条件清两种凭据（原实现按区域只清一种，会残留一半） |
| utility | `pcid` | `data.machine.pcid` | 转发 | 依赖平台序列号 |
| httpclient | `Get`/`Post`/`Download` | `command.http.get`/`.post`/`.download` | 宿主内 | 一个传输三种用法；下载流式落盘，不再整包进内存；`max_bytes` 三个入口都生效 |
| notify | `popup_notification` | `command.ui.notify` | 转发 | 修正原实现 `success` 与 `error/warning` 的反向映射 |
| info_manage | 5 个查询 | `data.document.*` | 转发 | 读 plater，UI 线程 |
| info_manage | `autoExport_gcode3mf` | `command.document.export_gcode3mf` | 转发 | |
| info_manage | `send_upload_file_cloud_event` | `command.ui.show_cloud_upload` | 转发 | 原实现伪造 `wxEVT_BOOKCTRL_PAGE_CHANGED` 事件硬切页 |
| app | `import`/`current_gcode_file`/`recent_projects` | `command.document.import`、`data.document.*` | 转发 | |
| app | `handler_web_request` | `command.ui.web_request` | 转发 | 宿主执行并把结果回投给对应 WebView |
| tabbook | `CreateTab`/`RemoveTab`/`GetTabTitle`/`GetTabCount` | `command.ui.tab.*`、`data.ui.tab.*` | 转发 | 原实现跨进程传 `wxWindow*`，现改为传 `xrc` 由宿主实例化并返回句柄 |
| preferences | `register_tab`/`open` | `command.ui.preferences.*` | 转发 | |
| home_dialog | `show_message_dialog`/`show_rich_message_dialog`/`show_error_dialog` | `command.ui.message`（`kind` 区分） | 转发 | 三个函数只差控件类，合成一个 |
| home_dialog | `show_dialog` | `command.ui.panel.show` | 转发 | 返回对话框结果而非 `true`；不再从调用线程 `new` 参数对象 + 投事件 + 主线程 `delete`，也不再 `while (HasModalDialog()) wxYield()` 空转 |
| downloader | `start_download(url, callback, ctx)` | `command.download.start` + 事件 `download.progress/complete/error/canceled` | 转发 | 函数指针 + 上下文指针过不了进程边界，改成事件通道；协议解析按 `DownloadProtocol` 接口分派 |
| manager | `has_package`/`check_update`/`start_download_plugin` | `data.plugin.packages`、`command.plugin.update_check`/`.download` | 转发 | 上游这三个方法**本身就是 `return false` 的空壳**，此处按真实语义重定义，不照搬空实现 |
| xrc | 261 KB 资源 | —— | 插件包内 | 作为插件自带 XRC 载荷，由宿主内存文件系统供给（见 §12），不做成插件 |

落地状态：`utility`、`httpclient` 两组已在宿主内实现并通过 `capability_smoke`（含 DPAPI 密钥往返、下载流式落盘、超限拒绝）；其余为**已声明 + 待端口实现**，未接应用时返回 `kErrNotImplemented` 而不是假装成功。`command.events.subscribe/unsubscribe` 是事件面的唯一入口。

## 4. 传输层

### 通道选择

- **WebSocket over `127.0.0.1` 是唯一必须支持的通道**。理由：三平台 webview（WebView2 / WKWebView / WebKitGTK）都能连；named pipe 与 UDS 在 JS 里不可达；WS 自带帧定界、心跳、重连
- HTTP 只承担两件事：WebView 静态资源、blob 下载
- 命名管道 / UDS 只作为后续可选优化，不得成为唯一路径

### 连接与握手

1. 宿主按插件清单（`plugin.json`）拉起 `plugin_host`，等待其监听端口
2. `hello`：`{api_version, plugin_id, plugin_version, generation}`；宿主校验 `api_version` 主版本，不匹配直接拒绝并记录
3. `ready`：插件回 `{capabilities:[...], panels:[...]}`，宿主据此决定挂载位置
4. 鉴权沿用 `slicer_rpc` 的做法：一次性 token 放在 WS `Sec-WebSocket-Protocol` 或首个帧；只监听 `127.0.0.1`
5. 发现文件（可选）：`<plugin_dir>/endpoint.json`，含 port/token/pid，供宿主与调试工具定位；进程退出时删除，仅当文件内 pid 等于自己才删

### 帧格式

单条 WS 文本帧 = 一个 JSON 对象，按 `kind` 分四类：

```
宿主 → 插件
{ "kind":"intent", "gen":7, "seq":1234, "panel":"p3", "ctrl":"btn_apply",
  "evt":"click", "value":null, "rev":41, "ts":1700000000 }

{ "kind":"rpc", "gen":7, "id":9, "method":"slice.precheck", "args":{...} }

{ "kind":"data", "gen":7, "series":"device_status", "delta":{...}, "ts":... }

{ "kind":"ctrl", "gen":7, "evt":"init|gui_ready|finished|exit_gui|exit" }

插件 → 宿主
{ "kind":"op", "gen":7, "panel":"p3", "rev":42, "base_rev":41,
  "ops":[ {"o":"set_value","ctrl":"txt_name","value":"PETG"} ] }

{ "kind":"rpc.result", "gen":7, "id":9, "ok":true, "data":{...} }

{ "kind":"resync", "gen":7, "panel":"p3", "reason":"seq_gap|rev_conflict|hash_mismatch" }

{ "kind":"snapshot", "gen":7, "panel":"p3", "xml":"<xrc…>",
  "controls":{"txt_name":{"value":"PETG","rev":42}}, "hash":"…" }
```

约定：

- `seq`：宿主侧按插件单调递增，覆盖所有宿主→插件消息（intent/rpc/data/ctrl）
- `gen`：插件重启后递增的世代号，旧 `gen` 的消息**全部丢弃**
- 所有 op 幂等；重放不会造成副作用

## 5. 意图通道：界面事件怎么到插件

### 绑定方式：宿主代绑，插件看不到 wx 对象

`Plugin::BindEvt(wxPanel*, …)` 这条路径**废弃**。改为：

1. 宿主 `wxXmlResource::LoadPanel(parent, xrcName, xrc)` 造出面板
2. 递归遍历子控件，以 XRC 的 `name` 属性为**稳定 id**（如 `p3.btn_apply`），建 `name → wxWindow*` 表
3. 按控件运行时类型绑一组固定事件，每个 lambda 只做一件事：把 `{panel, ctrl, evt, value, rev}` 入队

插件侧收到的永远只有名字与值，没有句柄、没有 wx 类型。

### 事件映射表

| 控件 | 绑定 wx 事件 | 线上 `evt` | 投递 | 载荷 |
| --- | --- | --- | --- | --- |
| `wxButton` / 宿主 `Button` | `wxEVT_BUTTON` | `click` | discrete | `{}` |
| `wxCheckBox` | `wxEVT_CHECKBOX` | `value` | discrete | `bool` |
| `wxRadioButton` | `wxEVT_RADIOBUTTON` | `select` | discrete | `bool` |
| `wxTextCtrl` | `wxEVT_TEXT` | `value` | **coalesced** | `string` |
| | `wxEVT_TEXT_ENTER` / `wxEVT_KILL_FOCUS` | `commit` | discrete | `string` |
| `wxChoice` / `wxComboBox` | `wxEVT_CHOICE` / `wxEVT_COMBOBOX` | `select` | discrete | `index` |
| `wxSpinCtrl(Double)` | `wxEVT_SPINCTRL` | `value` | **coalesced** | `number` |
| `wxSlider` | `wxEVT_SLIDER` | `value` | **coalesced** | `number` |
| `wxListBox` / `wxListCtrl` | `wxEVT_LISTBOX` / `ITEM_SELECTED` / `ITEM_ACTIVATED` | `select` / `activate` | discrete | `index` |
| `wxNotebook` | `wxEVT_NOTEBOOK_PAGE_CHANGED` | `page` | discrete | `index` |
| `wxTreeCtrl` | 选择变化 / 激活 | `select` / `activate` | discrete | `path` |
| 任意控件 | `wxEVT_CONTEXT_MENU` | `menu` | discrete | 宿主弹菜单后回 `menu_selected{id}` |
| 容器 | `wxEVT_SIZE`、滚动、hover | **不发** | — | 宿主本地处理 |

### 三条投递语义

| 语义 | 适用 | 合并策略 |
| --- | --- | --- |
| `discrete` | 点击、复选、下拉、Enter、提交 | 不丢、保序、立即发；队列有界，溢出则标 panel `stale` |
| `coalesced` | 文本、滑块、SpinCtrl | 以 `panel/ctrl` 为键覆盖，16ms 合并刷新，只保最后一个值 |
| `sampled` | 鼠标移动、滚动、拖动预览 | 可丢，最多每 50ms 一个 |

### 四条必须实现的规则

1. **回声抑制**：应用 `set_value` 时 `SetValue()` 在 GTK/macOS 上会触发 `wxEVT_TEXT`，形成 ping-pong。每个控件持 `applying` 标志，且应用前先比较值（相同不设），文本控件保住插入点
2. **焦点控件不应用远端文本更新**：用户在输入框打字时插件下发 `set_value`，会打断 IME 组合（中文断字）。规则：焦点在身且脏的文本控件，远端值记为"待应用"，失焦后落地
3. **模态对话框可重入**：`wxDialog::ShowModal()` 自己跑事件循环，期间消息继续到达。队列"冻结但继续收"：属于该对话框的消息单独路由，其余排队到模态返回后按序排空
4. **应用 op 与上报事件共用同一个 GUI 队列**：WS 线程把 `ApplyOps` 和 `IntentEvent` 投进同一个 `CallAfter` 队列，保证到达顺序 = 应用顺序。否则典型竞态：插件下发 `set_value("abc")` 的同时用户敲键，op 后应用 → 模型与界面不一致

### 为什么不做同步往返

"事件发给插件、插件校验后再决定接受"是死锁制造机：wx 事件在 GUI 线程上，等待 IPC 回复就阻塞了整个界面，而插件进程可能正在回调宿主（`GetValue` / `CreatePanel`）。规则：**意图永不阻塞 GUI 线程**。需要校验的场景用"乐观本地 + 异步更正"——宿主先按本地默认渲染，插件回来用 op 更正（禁用控件、标红、回填）。必须在提交前强校验的，放进业务 RPC（`slice.precheck` 之类），那条链路本来就是异步的。

## 6. 状态通道：数据怎么到界面

### op 集合（插件 → 宿主）

| `o` | 参数 | 说明 |
| --- | --- | --- |
| `panel.create` | `panel, position, xml` | 由 XRC 造面板并挂到位置 |
| `panel.rebuild` | `panel, xml, keep_values` | 重建子树，按稳定 id 保留值 |
| `panel.remove` | `panel` | 卸载 |
| `set_value` | `ctrl, value` | 标量值 |
| `set_label` / `set_enable` / `set_visible` | `ctrl, …` | 属性 |
| `set_items` | `ctrl, items[]` | 下拉/列表全量（仅小集合） |
| `list.set` | `ctrl, offset, rows[]` | 虚拟列表分页填充 |
| `list.splice` | `ctrl, remove{}, insert{}` | 增量增删 |
| `list.meta` | `ctrl, total, row_height` | 虚拟滚动参数 |
| `image` | `ctrl, url, hash` | 位图槽位，URL 走 blob |
| `show_dialog` | `kind, title, body, options[]` | 宿主在 GUI 线程弹原生对话框 |
| `focus` | `ctrl` | 请求焦点（宿主可拒绝） |
| `theme` | `colors{}, font{}, scale` | 主题/DPI 下发 |

### 冲突处理：乐观并发，不许静默覆盖

- 每个值带 `rev`；op 带 `base_rev`
- `base_rev == 当前 rev` → 应用，`rev++`
- 不相等 → **不应用**，回 `value.conflict{ctrl, local_value, rev}`，插件决定：按本地 rev 重试覆盖、放弃、或重新读取
- 控件处于"用户正在编辑"（有焦点且脏）→ 远端 `set_value` 只记"待应用"，失焦后落地

意义：当插件说"这行状态应该是 A"、用户说"我刚改成 B"时，不会有一方被悄悄吃掉，而有一个明确的回调点。

### 一致性对账

顺序（seq + 单队列）只保证"不丢不乱"，不保证"两边模型一样"。再加两层：

1. **`state_hash`**：插件下发完一批 op 后附上它认为的哈希，宿主算自己的算一遍，不一致 → `resync`
2. **`generation`**：插件重启后 `generation++`，旧 gen 的消息全部丢弃，防止在途消息把新面板写成旧状态

### resync 流程

```
插件检测到 seq 跳号 / 收到 value.conflict / hash 不一致
   → resync{panel}
宿主 → snapshot{panel, xml, controls{name:{value,rev}}, hash}
插件用 snapshot 重建状态机，此后恢复增量
```

## 7. 数据通道：宿主状态与二进制

### 宿主状态：订阅制

插件需要显示宿主侧的数据（设备状态、切片进度、当前预设值、工程信息）。这些不能靠推全量：

- 插件 `watch{series, interval_ms}` 订阅
- 宿主按节流推 delta（`kind:"data"`），`sampled` 类可丢
- 大对象（preset bundle、配置全量）**按 key 增量拉**：`config.get{keys:[...]}`，不允许一次推几 MB
- 变化点：切换预设、改参数、载入模型、开始/结束切片、设备状态变化，各有对应 series

### 二进制：URL 化，不进 WS

- 宿主侧 blob：宿主 loopback HTTP `GET /blob/<hash>`，op 里只放 `{url, hash}`
- 插件侧 blob：插件自己起 HTTP 供宿主取资源（缩略图、WebView 静态文件）
- 缓存按 content hash，相同内容不重复传
- G-code、mesh、预览图一律走 blob，绝不塞进 WS 帧

## 8. 背压与限流

WS 发送队列不能无限增长。阈值到达时按语义分级：

| 语义 | 处理 |
| --- | --- |
| `sampled` | 直接丢 |
| `coalesced` | 只留最后一个值 |
| `discrete` | 队列有界；溢出把该 panel 标 `stale`，由插件 resync |
| `op` | 合并同类（多次 `set_value` 只留最后），超过阈值整批降级为 `snapshot` |

两条死线：**永不阻塞 GUI 线程**；**永不无限堆积**。

## 8.1 稳定性：故障分类、进程托管与自愈

### 原则

**不假设插件行为正确。任何插件行为对宿主的影响必须是有界的：有界延迟（超时）、有界内存（限额）、有界次数（退避与熔断）。** 稳定性来自三条：故障可检测、状态可重建、问题可观测。

### 故障分类与处置

| 故障 | 检测手段 | 处置 | 恢复 |
| --- | --- | --- | --- |
| 子进程崩溃（段错误/abort） | WS 断开 + 进程句柄 `wait()` 取退出码 | 标记 `failed`，界面换占位面板，记录退出码与最近帧日志 | 指数退避重启（2s/8s/30s），1 小时内超 3 次自动禁用，需用户手动启用 |
| 子进程挂死（死锁/CPU 100%） | 看门狗心跳：宿主每 2s `ping`，连续 3 次无 `pong` 判定无响应 | 界面标"插件无响应"，提供"重启插件"按钮；用户确认后强杀 | 同崩溃路径 |
| 启动失败（端口占不满、握手超时、`api_version` 不匹配、缺依赖 DLL） | 握手超时（5s）+ 版本校验 | 该插件加载失败，**不影响其他插件**，错误码与原因落日志并在插件管理页显示 | 用户手动重试 |
| 协议错误（坏帧、未知 `kind`、超大帧、schema 不符） | 帧校验 + schema 校验 | 丢弃该帧并回错误码，不崩溃；同一插件连续 10 次协议错误视为实现缺陷，卸载 | 重载 |
| 慢响应（RPC/job 长时间不回） | 每调用带超时（RPC 默认 10s、job 由插件声明） | **只终止该调用/job**，不杀进程；回 `-32006 timeout` | 调用方决定重试 |
| 退出卡住 | `ctrl.exit` → 5s grace → `terminate` → 3s → `kill` | 分级退出，任何一级超时即升级 | — |
| 孤儿进程 / 句柄泄漏 | 宿主进程退出后子进程自退 | 见"进程托管" | — |
| 状态失配 | `state_hash` 不一致、`seq` 跳号、`value.conflict` | 触发 `resync` 全量快照 | 自动，无需用户感知 |
| 唤醒后断连（睡眠/挂起恢复、网络栈重置） | WS 心跳超时 | 重连 + `resync` + 重建面板 | 自动 |

### 进程托管（跨平台）

| 平台 | 手段 | 作用 |
| --- | --- | --- |
| 公共 | 子进程 `stdin` 管道作为"父进程存活信号"，读到 EOF 立即自杀 | 最可靠、跨三平台一致；父进程被强杀也能收尸 |
| Windows | Job Object，`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE` + `ProcessMemoryLimit` | 父死子必死；内存超限即自杀 |
| Linux | `prctl(PR_SET_PDEATHSIG, SIGKILL)` + `setrlimit`（或 cgroup） | 同上 |
| macOS | 依赖 stdin EOF + `setrlimit`（内存只能粗限） | 同上 |

附加规则：插件进程一律**独立进程组**（Windows 用 Job，POSIX 用 `setpgrp`），退出时整组终止，避免插件自己拉起的子进程变成孤儿。

### 协议健壮性

1. **单一文本协议，禁二进制魔数**：JSON 帧，UTF-8，禁 NaN/Inf，数字范围校验
2. **帧上限 8 MiB**：超限直接拒收并记录；大对象必须走 blob（§7）
3. **每条 method 有 schema**：入参/出参校验失败立即回 `-32602`，不进业务代码
4. **幂等 + seq + resync**（§4、§6）：协议层必须能在丢消息后自愈，这是稳定性的基础而非可选
5. **单向通知与请求分离**：通知不等待 `ack`，请求必有超时
6. **禁止在协议线程做长活**：插件侧收到请求必须投递到自己的 worker，协议线程只做编解码

### 限流与熔断

- 每插件：`inflight rpc ≤ 8`、发送队列 ≤ 2 MiB、事件速率 ≤ 500/s、op 速率 ≤ 200/s
- 超限行为：`sampled` 丢弃、`coalesced` 合并、`discrete` 排队并标记 `stale`（§8）
- 熔断：连续崩溃 3 次 / 1 小时 → 自动禁用并提示；用户手动启用后计数清零

### 可观测性（决定能否长期稳定）

| 项 | 内容 |
| --- | --- |
| 每插件独立日志 | 轮转（5 × 2 MB），字段化：`plugin, gen, seq, method, duration_ms, error_code` |
| 健康指标 | 插件状态、重启次数、崩溃次数、协议错误数、`resync` 次数、RPC p50/p99、事件丢弃数、job 超时数 |
| 环形帧日志 | 最近 1000 条协议帧元数据（不含 payload），崩溃时自动附到崩溃报告 |
| 崩溃转储 | 插件进程独立 minidump（Windows WER LocalDumps / breakpad），宿主只记录路径，不解析 |
| 诊断导出 | 一键打包"日志 + 指标 + 帧日志 + 插件清单与版本"供用户回传 |

没有这五项，"稳定"无法量化，也无法定位线上问题。

### 降级行为

- 插件不可用只影响它自己的面板与功能，**核心切片流程绝不依赖插件**（用户显式启用且接受失败风险除外）
- 插件参与切片时，产物带插件 id + 版本 + 哈希标记（§11）
- 插件界面区域显示明确状态：`加载中 / 运行中 / 无响应 / 已崩溃（可重启）/ 已禁用`

### 环境差异（桌面软件的真实坑）

| 环境 | 风险 | 对策 |
| --- | --- | --- |
| 企业网络/安全软件 | 拦截 loopback TCP 或子进程执行 | 明确的错误码与提示文案；记录被拦的路径；不静默重试到死 |
| 端口占用 | WS 绑定失败 | 随机端口 + 3 次重试 + 明确错误 |
| 中文/空格路径 | 编码边界 | 一律宽字符，仅在协议边界转 UTF-8 |
| 多实例运行 | 端口与发现文件冲突 | 每实例独立子进程与端口；发现文件带 pid，仅自身 pid 匹配才删除 |
| 休眠唤醒 | 连接失效 | 心跳超时 → 重连 → resync |
| 杀软删除插件文件 | 加载失败 | 提示文件缺失与路径 |

### 测试手段（必须有，否则等于没有稳定性设计）

1. **混沌插件（常驻测试件）**：故意崩溃、挂死、慢响应 30s、发送坏帧、发送 20 MiB 帧、乱序、`seq` 跳号、重启风暴、启动即退 —— 每次 CI 跑
2. **压力**：10 万事件灌入、100 个 panel 同时更新、1 万行虚拟列表滚动
3. **长稳**：8 小时循环"切片 → 取消 → 插件重启 → resync"，检查内存与句柄曲线
4. **平台矩阵**：Windows + Linux 自动化，macOS 手工走查（IME、主题、DPI 三处重点）

## 9. 线程模型

| 线程 | 职责 | 禁止 |
| --- | --- | --- |
| GUI 主线程 | 造控件、绑事件、应用 op、弹对话框 | 同步等待 IPC |
| 每插件 IO 线程 | WS 收发、seq 维护、合并与背压 | 触碰 wx 对象 |
| 切片 worker | 业务 RPC（`slice.run` 等） | 回调 UI |

- 插件调用只在切片 worker 上同步等待（与 `BackgroundSlicingProcess` 兼容），带超时
- 插件崩溃：宿主把该位置替换为"插件已停止 / 重启"占位面板，重启后 `generation++` 并重放 `panel.create`
- 卸载顺序：`ctrl.exit_gui` → 等待 IO 队列排空 → 关闭 WS → 等进程退出 → kill 兜底

## 10. 多平台差异

| 事项 | Windows | macOS | Linux (GTK) |
| --- | --- | --- | --- |
| WebView 后端 | WebView2 | WKWebView | WebKitGTK |
| JS 桥 | `window.wx.postMessage`，复用 `PLUGIN_PAGE_BRIDGE_JS` 的"重试等 handler" | 同左 | 同左 |
| 主线程约束 | wx 操作须在主线程 | **严格**：所有 wx 调用必须主线程 | 同 Windows |
| 程序化 `SetValue` | 可能触发 `wxEVT_TEXT` | 会触发 | 会触发（回声抑制必须） |
| 主题 | dark mode | 跟随系统外观 | GTK 主题 |
| DPI | `wxEVT_DPI_CHANGED` | Retina scale | scale factor |

原则：原生控件路径全走 wx 抽象，事件模型三平台一致；差异集中在 IME、主题、DPI 三处，均由宿主统一推送 `theme` op 抹平。WebView 路径的差异由 `PLUGIN_PAGE_BRIDGE_JS` 吸收。

## 11. 安全与合规边界

1. **插件零上游代码**：不 include 任何 `libslic3r/`、`slic3r/` 头，不链接主程序 dll/lib，不复制算法片段
2. **不共享内存结构体**：只传 JSON 与 well-known 格式（3MF、G-code），大对象走文件/blob
3. **不共享 wx 对象**：插件侧没有任何 wx 类型
4. **独立分发**：插件独立安装包、独立版本号，不随主程序打包宿主二进制或源码
5. **证据可查**：`dumpbin /imports` 看不到对方符号；插件仓库 grep 不到上游类型
6. **一致性可追溯**：插件参与切片时，G-code 头部写入插件 id + 版本 + 内容哈希，产物可区分
7. **最小暴露**：WS 只监听 `127.0.0.1`，token 一次性；插件默认无文件系统与网络权限，权限按需申请（沿用宿主的权限提示模型）

## 12. 目录与构建

**核心代码不在本仓库**：进程外宿主核心位于 OpenPlugin SDK 的 `plugins_process/`（`gitee.com/goccoder/open-plugins`，分支 `feature/process-host`）。本仓库只在接适配层时通过 `deps/OpenPlugin` 依赖它，不保留副本——两份拷贝必然漂移，这正是要切分的原因。

```
open-plugins/plugins_process/     # 独立 static 库，不含 wx / plugins_base / plugins_manager
  PluginWire.hpp                  # 帧定义（4 字节长度前缀 + JSON）、跨平台 socket 辅助
  PluginSupervisor.hpp/.cpp       # 拉起、握手、RPC deadline、看门狗、退避重启、熔断
  CapabilityRegistry.hpp/.cpp     # 四个面 + 线程亲和 + 参数形状检查
  HostPort.hpp                    # 应用侧唯一端口；未接入返回 kErrNotImplemented
  SettingsStore.hpp/.cpp          # 持久化设置，DPAPI 保护密钥
  HttpClient.hpp/.cpp             # WinHTTP，流式下载，强制 max_bytes
  capabilities/                   # utility、http 在库内实现；app/document/ui/tab/download/package 只声明
  download/                       # acnext:// 与 http(s):// 解析
  tools/                          # chaos_plugin、plugin_smoke、capability_smoke（ENABLE_PROCESS_TOOLS=ON）
```

- 本仓库侧 `src/plugin_host/`：**应用侧适配层**，已落地第一片
  - `PluginHost.hpp/.cpp`：生命周期与配置。拉起 `SettingsStore`、`HttpClient`、`CapabilityRegistry`，装 `GuiHostPort`，按 `ORCASLICER_PLUGIN_EXE` 拉起一个受监管插件进程；`GUI_App` 初始化末尾 `start()`、关闭时 `stop()`
  - `GuiHostPort.hpp/.cpp`：`HostPort` 的 GUI 实现。已接 `data.document.current_plate_index` / `plate_printer_model` / `default_gcode_file_name`、`command.document.import`、`command.ui.message` / `command.ui.notify`、**标签页与控件通道**（`command.ui.tab.create` / `tab.remove`、`data.ui.tab.count` / `tab.title`、`command.ui.control.set_value` / `set_enabled`）；其余已声明能力显式返回 `kErrNotImplemented` 并说明缺什么
  - 界面是**描述生成**而不是传控件：插件给标题 + 控件清单（`label`/`button`/`text`/`checkbox`），宿主用自己的原生控件搭出来插进主 Notebook；控件事件按 §5 回到插件，主题固定为 `ui.control`，载荷 `{tab,id,event:click|change,value}`。走 XRC 需要 wx xrc 组件（当前 wx 组件集里没有），先不做，等确有复杂面板需求再补
  - `PluginsHost.hpp/.cpp`（SDK 内）：多插件清单、起停与按 id 路由。宿主读数据目录下 `plugin_host/plugins.json`（`{"plugins":[{"id","exe","args","autostart"}]}`，相对 exe 按清单所在目录解析）；一个插件起不来只记 `start_error`，不拖垮其他；`call(id,…)` 空 id 表示"唯一就绪的那个"，`send_event(id,…)` 空 id 表示广播
  - 调用方身份：每次转给应用的能力都带 `caller`（插件 id），`GuiHostPort` 按 caller 记标签页归属，非宿主（空 caller）只能改自己建的页；跨插件的写返回 `kErrInvalidParams`。这样多插件时标签页、事件、后续配置不会串
  - 事件出口独立成线程：wx 事件处理器只入队，写帧由 `PluginHost` 的写线程做，UI 线程永不阻塞在 socket 上；`ui.control` 只发给标签页所有者
  - 状态推送：`PluginHost` 的看门狗线程每 300ms 经注册表（会自动投递到 UI 线程）读一次当前盘索引，变化就广播 `app.plate.changed {index,previous}`。第一次读到的值只作基线不广播；插件不为这类状态自己轮询宿主
  - 配置：以清单为主；`ORCASLICER_PLUGIN_HOST=1` 开关、`ORCASLICER_PLUGIN_EXE=<exe>` / `ORCASLICER_PLUGIN_ARGS=<a;b;c>` 作为无清单时的单插件快捷方式（测试与首次试用）、`ORCASLICER_PLUGIN_HOST_SELFTEST=1` 启动后跑一轮能力调用并写日志
  - 构建：SDK 按 pin 的 commit 拉取（`ORCASLICER_PLUGIN_HOST_PROCESS_DIR` 可指向本地 checkout 覆盖）。注意本仓库 `deps_src/nlohmann` 是 `json.hpp` 在包根的拆分布局，所以适配层先 `find_package(nlohmann_json CONFIG)` 拿到真正的包目标，SDK 侧优先用命名空间目标
  - 实测（2026-12-25，Release）：GUI 起来后 `chaos_plugin` 握手 `state=ready`、注册 48 个能力；自检线程（非 UI 线程）调 `data.document.current_plate_index` 由亲和机制投递到 UI 线程并返回；`plugin echo` 往返成功；**插件在 `--mode=ui` 下要求建标签页 → 宿主在主导航里建出「Demo plugin」页（label + Run 按钮）→ 自检按真实处理器点一次 → 事件到插件 → 插件回调 `control.set_value` → 宿主把 label 改成 `clicked N`**（截图已核对）；关窗后子进程 `state=stopped`、崩溃计数 0
  - 实测（两插件清单，2026-12-25）：同一份 `chaos_plugin` 以 `chaos_a` / `chaos_b` 两个实例起，两个标签页（标题分别是 `Demo chaos_a`、`Demo chaos_b`）都建出来；点 `chaos_a` 的按钮只到 `chaos_a`，它的 label 变 `clicked 1`、`chaos_b` 的仍是 `waiting`；以 `chaos_a` 身份写 `chaos_b` 的页被拒（`tab 6 belongs to another plugin`）；盘索引基线 `plate baseline 0` 已打点，切换盘的广播契约由 `plugin_smoke` 的 state-sync 场景固定（宿主推 `app.plate.changed {index:3}` → 插件把 label 改成 `plate 3`）
- 进程化管理的"管理器"角色由 SDK 的 `PluginsHost` 承担（清单、起停、按 id 路由），不再另写 `ProcessPluginsManager`；`deps/OpenPlugin` 仍是进程内静态插件那一层的依赖，与 `plugins_process` 各管一层，不合并
- `plugins_process` 的 pin 跟随 SDK 提交推进（当前 `d063d93`），本地开发用 `ORCASLICER_PLUGIN_HOST_PROCESS_DIR` 覆盖
- 上游挂钩点只有两处：`GUI_App`（启动/关闭）、`MainFrame`/`Plater`（注册窗口位置）
- 适配层与既有 `slicer_rpc` 共用 HTTP/token/发现文件的实现（抽一个小公共库，避免两份重复）
- SDK 完整配置需要一个 `unofficial-tree-sitter` 包（`3rdparty/tree-sitter` 需要），与本模块无关；`plugins_process` 自身可单独配置构建

## 13. 分阶段落地

| 阶段 | 内容 | 验收 |
| --- | --- | --- |
| **P-1** | **泛化面先行**：落地 `host.command` / `host.action` / `host.data` / `host.events` 四个面 + `ui.*` 最小集；现有 45 个函数中能折叠进这四个面的直接折叠（下表），只剩真正需要专用的少数（`import`、`autoExport_gcode3mf`、`start_download`、`show_*_dialog`、`register_tab`）单独实现 | 插件能通过四个面完成"读预设→按规则派生参数→触发导出"这条业务链，全程不新增宿主接口 |
| P0 | 纯业务：`ExecuteFunction` 走 JSON，禁指针/禁 `char*` 所有权；子进程拉起与握手；**混沌插件 + 超时/看门狗/崩溃重启**（§8.1 的地基部分同期落地）。*地基已落地*：`plugins_process` 的 Supervisor + chaos_plugin + plugin_smoke（33 项）+ capability_smoke（62 项）全绿；能力层映射见 §3.2 | 一个 `gcode.postprocess` 插件跑通；混沌插件能稳定触发崩溃/挂死并被正确收尸 |
| P1 | 原生控件最小闭环：`panel.create(xrc)` + `discrete` 事件 + `set_value` + 回声抑制 | 一个面板带按钮和输入框，点按钮后插件回改文本。*已按「描述生成」落地*：`tab.create` + `ui.control` 事件 + `control.set_value`，Demo 插件点按钮后回调改 label，实测截图核对。*多插件已落地*：清单起停、按 id 路由、标签页归属校验，两实例同跑验证 |
| P2 | 状态与数据：`rev`/`conflict`/`state_hash`、虚拟列表分页、订阅通道 | 万行列表滚动不卡 UI；冲突有明确回调。*第一片已落地*：宿主主动推送 `app.plate.changed`，插件收到后回改自己的控件；`rev`/冲突/订阅选择仍待做 |
| P3 | WebView 页面 + JS 桥 + blob | 一个 WebView 插件面板正常收发 |
| P4 | 主题/DPI/多语言、resync 全流程、崩溃占位与重启 | 三平台一致；杀进程后界面可恢复 |

## 13. 共享模式：一份插件进程服务多个窗口

派生品要同时开多个窗口，而插件进程（模型加载、缓存、业务状态）不该按窗口复制。所以拓扑反过来：**插件是服务端，宿主是客户端**。

| 环节 | 做法 |
| --- | --- |
| 端点发现 | 服务写 `<插件目录>/<id>.endpoint.json`（`host`/`port`/`token`/`pid`/`started_ms`），先写 `.tmp` 再 rename，避免宿主读到半截文件。目录取数据目录下的 `plugin_host`，所有窗口看同一处，因此也允许"上一个窗口留下的服务被下一个窗口继续用" |
| 传输 | 回环 TCP。命名管道/UDS 更"硬"，但多平台一致性与实现成本上不如 TCP 直接；端口只绑 `127.0.0.1` |
| 第二个服务 | 读到端点后先 `probe`（连上发 `hello{role:"probe"}` 等 `hello.ack`）：有人应答就说明已有服务，直接返回退出码 3，宿主转为 attach。**判据只看"有没有人应答"，不看 token** —— token 每进程一份，拿它比对必然不等，会把活端点误判成陈旧端点 |
| 端口独占 | Windows 上必须 `SO_EXCLUSIVEADDRUSE`；`SO_REUSEADDR` 会让两个活着的服务绑同一端口 |
| 生命周期 | 从未有人连且超 `startup_attach_window_ms` → 退出；曾有人连、现在为空且超 `detach_grace_ms` → 退出；有连接但全空闲超 `idle_exit_s` → 退出。`ctrl{evt:"shutdown"}` 只在自己是最后一个客户端时生效 |
| 心跳 | 服务端 ping、宿主 pong。宿主丢 pong 的后果不是"慢"，而是空闲窗口被判死、无限重连，所以这条必须有测试钉住 |
| 交握竞态 | 交握在独立线程里做，在它落进客户端表之前，服务看到的"空"是假象；交握进行中不做过期判定 |
| 退出清理 | 只删"pid 与 token 都还是自己"的端点文件，否则会删掉接管者的文件，把准备连上的宿主晾在外面 |
| 崩溃半径 | 服务进程死掉，所有窗口同时失去插件；宿主各自重连，先连上的那个重新拉起服务。这是共享换来的代价 |

适配层只需两件事：把端点目录指到数据目录下的 `plugin_host`，把插件集合级事件（`set_event_handler`，带来源 plugin id）接到宿主侧。清单里给条目加 `"mode":"shared"` 即走这条路，缺省仍是每窗口一份的 local 模式。

实测（两窗口 + 一个 `chaos_service`）：窗口 A 拉起服务、attach；窗口 B attach 到同一个 pid（服务记 `2 attached`）；关 A 得到 `host detached`、服务继续为 B 服务；关 B 后 2s 服务自行退出并删除端点文件。

## 14. 已知代价

1. **大表格滚动会有一帧空行**：虚拟列表 + 异步分页的必然结果，靠预取掩盖，不能消除
2. **输入延迟不再为零**：本地先渲染、异步更正，插件卡住时用户会看到"输完又跳回去"；需配"插件无响应"角标
3. **插件必须实现状态机**：不能像进程内插件那样随手改界面，得算补丁。复杂度从宿主推到插件，换来隔离
4. **自绘控件受限**：`FarmPrinterImage` 这类自绘面板只能用位图槽位（宿主给 `wxStaticBitmap`，插件下发 PNG），复杂交互只能走 WebView

## 15. 待定事项

- 共享模式下 `SettingsStore` 仍是"每个宿主各写一份"：服务单写，或文件锁 + 原子写，二者取其一（未做）
- 插件自定义 topic 的宿主侧消费者还没有：当前只把事件带来源记进日志和小环形缓冲；等有真实业务事件再定投递面
- 端点选址（回环 TCP + `<id>.endpoint.json`）是实现时定的，若改用命名管道/UDS 需先定多平台方案
- Windows 上 `SO_EXCLUSIVEADDRUSE` 使端口在 TIME_WAIT 内不能重绑：服务重启会换端口，端点文件随之更新，宿主读文件所以不受影响——这是有意的取舍
- OpenPlugin SDK 源托管：`gitee.com/goccoder/open-plugins` 仍可用（本仓库按 commit pin），迁到 GitHub 尚未做完
- 能力缺口：`command.ui.panel.show`（模态/非模态面板）、`command.ui.preferences.*`、WebView 页、`command.download.*`、`command.plugin.*`、`events.subscribe/unsubscribe` 仍是显式 `kErrNotImplemented`，各自缺什么写在返回值里；`rev`/冲突/`state_hash` 未做，当前状态推送是一次性的"变了就广播"
- 是否保留进程内插件路径（带 wx 控件的复杂插件）作为过渡，以及它是否属于"结合作品"需要法务口径确认
- `SetParent` 嵌入原生窗口（Windows 专用）与"开源薄代理 GUI 库"两条备选路径暂不实现，仅在 P4 之后按需评估
