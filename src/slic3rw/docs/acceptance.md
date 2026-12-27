# 验收方法

规矩先立：**没有证据的阶段不算完成。** 证据是「别人拿一条命令能重跑出同样结果」的东西，不是
「我这里看着是对的」。

## 通用规矩

1. **只动自己起的实例**。测试、探针、demo 都自己启动自己关闭，绝不关用户正在用的程序，也不
   改用户的配置目录。需要隔离时用临时目录 + `--data-dir` 这类参数。
2. **固定输入**。每次验收记录：提交号、模型文件（路径 + sha256）、预设（名字 + 来源）、
   机器配置、切片器版本。同一个形参换一次，上一次的证据就作废。
3. **可复现**。每条判据后面写清命令。手工点击得到的结论不算证据，除非同时留下截图与操作步骤。
4. **拿结果本身比对**，不拿「大致一样」比对。数值比对写容差，字节比对给哈希。
5. **不许为了让测试过而改默认值**。要让判据成立，改实现，不改判据；确实要改判据，先改这份文档
   并写明理由。
6. 证据放 `docs/evidence/<stage>/<日期>-<内容>.{log,txt,sha256}`，并在提交信息里提一句。

## 阶段 0 — 传输层（已绿）

判据：

- `ctest --test-dir F:\slic3rw-build` 全绿，两套件都过：`transport_smoke`（端到端冒烟，25 条断言）
  与 `transport_tests`（单元套件，21 个用例 / 144 条断言）。断言数只许涨，不许为了过而删。
- 起 `panel_demo <port> web/dist`，人工只需确认三件事：`/` 返回 200；`/assets/*.js` 200；
  无 token 打 `/api` 得 401、插件 token 打别人的前缀得 403、插件 token 打
  `/api/plugin/publish` 得 200。
- **行覆盖率**：`tools/coverage.ps1` 跑完，`src/slic3rw/src/transport` 下每个文件的行覆盖率都
  ≥ 80%，并且脚本退出码为 0。判据是「每个文件」，不是一个混合平均分 —— 90% 的整体分数不能
  让一个 40% 的文件合格。

```powershell
cmake --build F:\slic3rw-build
ctest --test-dir F:\slic3rw-build --output-on-failure
powershell -File src/slic3rw/tools/coverage.ps1 -Jobs 8 -Threshold 80
```

覆盖率怎么量：`SLIC3RW_COVERAGE=ON` 给传输库加 `/Zi /Od`（否则优化器会把行合并掉，量出来不
是真相），再用 VS 自带的 `Microsoft.CodeCoverage.Console collect -f xml` 跑单元套件，按 profiler
给出的行范围逐文件统计。脚本自己判断阈值，不靠人看表。首次记录（2026-12-26）：
`HttpServer.cpp 83.3%`、`HttpClient.cpp 88.9%`、`RouteTable.cpp 98.3%`、`SseHub.cpp 100%`，合计
92.7% / 689 行。

覆盖率先交付就抓到一个真 bug：`HttpServer::stop()` 之前把监听线程 detach 掉就 `reset()` 服务器，
监听线程可能在对象已析构后写 `running_`，表现为下一个测试随机崩在 `0xC0000409`。现在监听线程
是成员，`stop()` 先 `join()` 再 `reset()`。

## 阶段 1 — 切片服务（G-code 逐字节）

这是整个方案的地基，判据只有一条硬的：**同一版本、同一模型、同一预设，服务切出来的 G-code 与
GUI 手工切片的结果逐字节相同。**

做法：

1. 定一份基准素材：一个多对象、带支撑、带修改器的 3MF，存 `tests/slic3rw/plate-a.3mf`
   （只放这一份，别放一堆）。
2. GUI 侧：用同一构建的 GUI 打开它、不改任何设置、切片、导出 G-code → `gui.gcode`。
3. 服务侧：`slicer` 起进程 → `document.open` 同一 3MF → `preset.set` 与 GUI 当前一致的三件预设
   → `slice.start {export:{dir,name}}` → 取 `job.result` 的文件 → `svc.gcode`。
4. 比对：

```powershell
(Get-FileHash gui.gcode -Algorithm SHA256).Hash -eq (Get-FileHash svc.gcode -Algorithm SHA256).Hash
```

不相等时的排查顺序（写下来是为了别乱猜）：先 diff 头尾各 50 行（时间戳、版本号、估算注释都在
那儿），再看是否对象顺序不同（导入顺序 vs 3MF 里的顺序），最后才怀疑切片参数。找到原因要能
解释成「哪一行状态不一样」，不能停在「有差异」。

辅助判据（不是替代）：

- `document.state` 报出的对象数、每对象包围盒，与 GUI 对象列表一致（容差 1e-4 mm）。
- 同一文档连切两次，两次输出哈希相同（服务是确定性的）。
- 取消：`job.cancel` 后 2 s 内 `job.status` 变 `cancelled`，不留下半个文件。

**无窗口运行不许有对话框。** 服务复用的是完整 GUI 初始化路径，那条路径会在启动时问人话：
装没装 WebView2 运行时、上次的工程要不要恢复。窗口模式有人答，无窗口模式没人答——进程就站在
一个看不见的模态框后面，所有 RPC 一起挂起，界面上只表现为"卡住"。规矩：

- 服务侧起进程后，`(Get-Process slic3rw_slicer).MainWindowTitle` 必须是空的（窗口模式正常时是
  `Orca Slicer - …`）。非空就是有框在等人。
- `/health` 在启动后 1 s 内应答；任何 RPC 都不该以"几秒后超时"的方式失败。
- 新增的"要不要…"式判断，无窗口分支一律取**不打扰**的那一侧（不下载、不弹窗、不恢复别人的会话），
  并且写进 `docs/decisions.md`，别只写在代码注释里。

## 阶段 2 — 派生几何（预览即结果）

判据：

- `layer.preview {from:N, to:N}` 返回的某层路径，与从阶段 1 的 `svc.gcode` 里抽出的该层
  `G1` 坐标集合**逐点一致**（顺序可不同，坐标容差 1e-4 mm，点数必须相等）。抽 G-code 的小脚本
  放 `tools/accept/layer_extract.py`… 无 python 时用 PowerShell 版 `layer_extract.ps1`。
- `supports.preview` 返回的支撑网格，其包围盒与 `svc.gcode` 里支撑路径的包围盒一致（同上容差）。
- `estimate` 的时间/耗材，与 `svc.gcode` 尾部统计块给出的值误差 < 1%。
- 面级涂抹：对同一对象先后下发两次不同的涂抹面集合，`supports.preview` 必须随之改变；且
  涂抹后仍能切片成功（证明面索引没有被打乱）。

## 阶段 3 — 壳

壳就是用户的程序：一个 Win32 窗口加 WebView2（D-024），页面由切片服务的 HTTP 提供。判据：

- **起得来**：`slic3rw_studio` 有窗口（标题 `slic3rw Studio`）、有 WebView2，并自己把服务拉起。
  壳同目录的 `slic3rw_studio_service.log` 前两行是服务的 `{"ready":true,"port":N,"token":"…"}` 与
  `[navigation] ok`。
- **画面对**：`--capture=<png>` 落一张 PNG 并自行退出（D-025）。图里必须是完整工作台——顶栏“文件”+ 三页签
  （准备/预览/设备）、画布工具列、视图条、床网格、画布下盘条、右侧“全局/对象/层/材料/打印机”与参数树、
  底部**一条**状态行（连接点 + 最后一条消息 + 日志按钮）。**这是唯一可靠的判据**：WebView2 的内容在进程外截屏（桌面截图、无障碍树）里是
  空的，硬件合成不走 GDI，别拿外部截图当证据，也别因为外部截图空白就以为界面没渲染。
- **分屏取证**：`--capture-stage=<prepare|preview|device>` 先点对应页签再截图（D-027）。准备页必须画布铺满、
  盘条在画布下；预览页必须左侧是 G-code 控制列（层滑块/模式/图例/缩略图）、画布上没有建模工具列；设备页
  整屏只有机器列表与耗材槽。
- **布局分区**（D-026/D-027）：截图上画布直接铺到状态行（或盘条）上沿，窗口底部没有任何常驻空带；点状态行的
  日志按钮日志才展开成抽屉，再点收起；没有常年占位的左侧栏。
- **通数据**：页面能调 `document.state`（有对象列表返回），全程不出现 mock 数据。
- **不越权**：页面地址里的 token 由服务自己生成（`?token=`），壳不去猜端口也不写死 token。
- **不留孤儿**：关壳后它拉起的 `slic3rw_slicer` 在 10 s 内退出（`Get-Process` 核对）。用
  `--url=<address>` 接上别人已经跑着的服务时，关壳**不许**杀掉那个服务。
- **缺运行时不白屏**：在一台没装 WebView2 运行时的机器上验一次，给出的是中英双语提示加一次安装
  引导，不是白窗口或崩溃。
- **端到端**：在壳里导入阶段 1 的 3MF、切片、看到进度事件、拿到 G-code 路径，且切片结果满足阶段 1
  的逐字节判据。这一步是壳存在的理由，缺它前面几条都只是"窗口能开"。

### 用 DevTools 协议验收，不要用外部浏览器

外部浏览器是另一套 Chromium、另一套 bug 清单：页面在它里面过，不证明在自家 WebView2 里过；
页面在它里面挂，也说不清是页面的问题还是引擎版本的问题。壳因此提供 `--remote-debugging-port=<n>`，
把 DevTools 协议开在**自己的 WebView2** 里：

```powershell
# 壳带着端口起来（页面就是它真正要跑的那个引擎，Edg/<版本>）
& ...\slic3rw_studio.exe '--url=http://127.0.0.1:62851/?token=t1' --remote-debugging-port=9222
(Invoke-WebRequest -UseBasicParsing http://127.0.0.1:9222/json/version).Content   # 看 Browser 字段

# 读页面状态、点页面上的东西、截图，全走 CDP（F:\orca-build\cdp.mjs 是客户端）
node cdp.mjs 9222 eval "(() => ({ connected: document.body.innerText.includes('服务已连接'), items: document.body.innerText.match(/[0-9]+ 项/)?.[0] }))()"
node cdp.mjs 9222 shot F:\orca-build\ui_prepare.png 1440 920
node cdp.mjs 9222 console 4          # 页面在自家引擎里的 console / 异常 / 渲染告警
node cdp.mjs 9222 reload             # 冷启动首连的计时也在这里做

# 画布手势：拖动、平移、点选，不要在页面里合成事件冒充
node drag.mjs 9222 700 550 560 420 left     # 左键从空白拖到别处 = 环绕
node drag.mjs 9222 620 500 520 420 right    # 右键拖 = 平移
node state.mjs 9222 view                    # 相机、目标点、选中对象、对象在屏幕上的像素位置
node state.mjs 9222 place                   # 服务端记录的摆放位置，用来对拖动是否落库
```

画布把每帧状态写在 `[data-viewer]` 元素的 `dataset.viewer` 上（相机、目标点、每个对象在
1000×1000 窗口坐标里的位置），`state.mjs` 就是读它并把坐标换算成像素：

- 对象位置是**千分比**坐标，点之前要乘 `innerWidth`/`innerHeight`，否则点到空白。
- 判断"视角自己动了"要读 `camera`：没有按键时的鼠标移动不应改变它。

规矩：

- 判据里的"页面能做什么"，一律以**壳里的 CDP**（`--remote-debugging-port`）为准，不以外部浏览器为准。
- `--capture`/`--capture-stage` 出图仍然有效，但它等的是页面**自己报告已连接**（1.2 s 后抓帧），
  不是固定睡眠：冷服务首连要几秒，热服务几百毫秒，固定等待要么拍到加载中的空参数树，要么白等。
- 端口只在带参数时打开。出厂窗口不开调试口。

```powershell
# 构建（Windows，需 vcvars64 环境；studio 不依赖 libslic3r，几秒就编完）
cmake --build F:\orca-build --target slic3rw_studio -- -j 8
# 自截图验收
& F:\orca-build\src\slic3rw\src\studio\slic3rw_studio.exe --capture=F:\orca-build\studio_shot.png
Get-Content F:\orca-build\src\slic3rw\src\studio\slic3rw_studio_service.log
# 接已有服务（不启新进程，也不在关窗时杀它）
& ...\slic3rw_studio.exe --url=http://127.0.0.1:62821/?token=devtoken
```

## 阶段 4 — pluginhost

判据：

- 宿主启动后 stdout 打一行 `{"ready":true,"port":N}`，壳能读到并挂上代理。
- 越权：带插件 A 的 token 打 `/p/B/...` 得 403；不带 token 得 401。
- 心跳退出：掐掉壳（`Stop-Process` 自己起的壳）后，宿主在 5 个间隔内自行退出。
- 崩溃传播：让示例插件抛异常，宿主退出，壳重启宿主并重挂，界面不白屏。
- 端到端：一个示例私有插件能挂自己的面板、能收到壳的事件、能回调壳的接口。

## 阶段 5 — MCP

判据：`/mcp` 的工具列表与 `slicer-api.md` 的方法表**逐项对齐**（脚本比对，多一个少一个都算不
过）；用其中一个工具（`slice.start`）真跑一次切片成功。无 stdio 入口。

## 阶段 6 — 工作台

判据：3D 视口里的对象、支撑、层预览全部来自服务端返回的数据（关掉 mock 模块后仍正确）；
断开切片器时界面明确报错而不是静默显示旧数据。

## 阶段 7 — 设计工具交接

判据：设计工具导出的 3MF 放进 studio，摆盘、切片成功，且对象的面数/包围盒与服务读到的一致；
studio 里没有出现任何规格库或建模入口。

## 阶段 8 — 打包

判据：每个目标平台的包能装上、能启动、能切一个盘；Linux 每个发行版都跑一次安装冒烟；卸载后
不留配置残留（或者明确保留，并在文档里写清）。

---

## 反例清单（出现即判不过）

- 「我这台机器上是好的」但没有命令和文件。
- 用 mock 数据当证据。
- 为了过测试改了默认参数、关掉了支撑、缩小了模型。
- 只比了文件大小或行数就宣布 G-code 一致。
- 拿上游 stock 的 headless CLI 输出当同源基准（那不是 GUI 路径）。
