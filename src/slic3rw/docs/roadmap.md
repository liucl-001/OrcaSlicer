# 推进计划

目标是把这套东西从「传输层能跑」推到「三份代码都在、能切、能装」。顺序不是可选的：每一步的
产物都是下一步的输入，跳步的结果是回头重做。

判据写在 `acceptance.md`，形态写在 `architecture.md`，为什么这么定写在 `decisions.md`。
这份文件只回答一个问题：**下一步做什么，做完算什么。**

## 现状

| 东西 | 状态 |
| --- | --- |
| 传输层（路由、token、SSE、静态托管、信封、代理骨架） | 已实现，`transport_smoke` 全绿 |
| 工作台前端骨架（Vue 3 + Vite，桥接封装，mock host） | 已实现，`web/dist` 可构建 |
| 切片服务 `slic3rw_slicer` | **未开始**，只有契约 `slicer-api.md` |
| 壳 `slic3rw_studio` | **未开始**，只有形态 |
| `pluginhost` | **未开始**，只有生命周期文档 |
| 许可与目录规矩 | 已落地（`LICENSING.md`、`src/slic3rw/LICENSE`、文件头） |

## 阶段与产物

| 阶段 | 产物 | 前置 | 完成判据 |
| --- | --- | --- | --- |
| 0 | 传输层 | — | 见 `acceptance.md` 阶段 0（已过） |
| 1 | `src/slic3rw/slicer`：进程骨架 + `POST /rpc` + `GET /events`，方法覆盖 document/plate/object/preset/config/slice/job | 0 | G-code 与 GUI 逐字节相同 |
| 2 | 派生几何方法：`supports.preview`、`overhang.preview`、`seam.preview`、`layer.preview`、`estimate`、`object.set_face_paint` | 1 | 预览与同一份 G-code 对得上 |
| 3 | `src/slic3rw/studio`：wx 壳 + webview + 静态托管 + 反向代理到切片器 | 1 | 界面上完成一次切片并拿到文件 |
| 4 | `src/slic3rw/pluginhost` + 示例私有插件 + 壳侧代理与心跳 | 0、3 | 越权 403、心跳退出、崩溃重挂 |
| 5 | `/mcp`：把 1、2 的方法映射成工具 | 1、2 | 工具表与方法表 1:1 |
| 6 | 工作台：Three.js 视口吃服务端数据 | 2、3 | 关掉 mock 仍正确 |
| 7 | 与设计工具的交接：导入它导出的 3MF 并切片 | 3 | 上盘切片成功 |
| 8 | 打包：Windows 绿包 + 安装包；Linux 按发行版出包 | 3 | 每个包都能装上、启动、切一个盘 |

## 每条线的第一个可提交单位

不是为了切碎，是为了「随时停在能跑的地方」：

- **切片服务**：先只有 `document.new` / `object.add_file` / `preset.set` / `slice.start` /
  `job.status` / `job.result`，跑通一次与 GUI 一致的切片，再补面级涂抹与派生几何。
  第一个提交的标准是：`slicer --port N` 起来、一个 PowerShell 脚本发一条 `slice.start`、
  得到一个和 GUI 一样的 G-code。
- **壳**：先只有窗口 + webview + 静态托管 + `/api/health`，能显示工作台；再接切片器。
- **pluginhost**：先只有 `ready` 行 + 一个静态面板路由 + 越权 403，再做心跳与崩溃传播。

## 顺序理由

- 切片器先于壳：壳的每一屏都要显示切片器算出来的东西，反过来先做壳只会做出一堆假数据。
- `pluginhost` 依赖壳的心跳，但可以和壳并行起骨架，因为它只需要一个「谁在 ping 我」的接口。
- MCP 放在 1、2 之后：它是同一套方法的第二张脸，方法没定就没有可映射的东西。
- 打包放最后，但每加一个系统依赖就要提前在 Linux 上试装一次，别攒到最后。

## 分支与提交

- 默认在当前集成分支上做，改动小步提交（一个能跑的单位一个提交），提交信息用
  `git commit -F <文件>`。
- 要新开分支或 worktree，先说明理由并拿到当次同意。旧线（较早的插件进程、JSON-RPC 两条实验
  线）在开新集成线时打 `archive/<日期>-<名字>` tag 留档，不压不删。
- 每个阶段做完：证据进 `docs/evidence/<stage>/`，提交信息里写清判据怎么过的。

## 风险与已知坑

| 风险 | 现在的判断 |
| --- | --- |
| `libslic3r` 的 `Print` 与 OCCT 都不是线程安全的 | 服务里靠单工作线程串行，宁可慢也不并发 |
| GUI 初始化路径需要 wx，窗口要压掉 | 复用完整初始化，只是不显示主窗口；这是 G-code 一致的前提 |
| 面级涂抹靠面索引 | 任何「重新导入网格」的路径都会打乱面号，接口层就不给这条路 |
| G-code 对拍受预设漂移影响 | 基准素材与预设固定成文件，进仓库；改预设要重做阶段 1 证据 |
| wxWebView 在 Linux | 按发行版装 WebKitGTK，不折腾 AppImage |
| GitHub 推送不稳 | 先本地做好并提交，通道问题单独处理，不阻塞功能 |
| 构建目录被钉死 | 换源码路径先删 `F:\slic3rw-build` |
