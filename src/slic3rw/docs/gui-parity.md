# GUI 功能对标清单

这份文件是 web 工作台的施工图：**列的是 wx GUI 实际有什么，不是我们想做什么**。每一项都指到源码，逐条标状态。改界面前先查这里，界面上的东西必须能在这张表里找到对应行；表里没有的，不许自己在界面上发明。

状态：`有` = 服务端 + 界面都已通；`半` = 一边有；`缺` = 都没有，但原版有。

## 1. 顶层结构（MainFrame）

| 原版 | 源码 | 状态 | 说明 |
| --- | --- | --- | --- |
| 顶部工具条 BBLTopbar（预设下拉 + 切片/打印按钮 + 撤销重做） | `MainFrame.cpp:465`、`MainFrame.cpp:2327` | 半 | 预设与切片已有；撤销重做没有 |
| 页签 Prepare | `MainFrame.cpp:1255` | 有 | 画布 + 工具列 + 画布下盘条 + 右侧参数树（D-026/D-027） |
| 页签 Preview | `MainFrame.cpp:1256` | 有 | 独立的 G-code 视图：左侧层滑块/模式/图例/缩略图，画布只画工具路径（D-027） |
| 页签 Device / Multi-device / Project / Calibration | `MainFrame.cpp:1615`、`1636`、`1641`、`1647` | 半 | Device 已有（打印机列表 + 耗材槽占满整屏）；Multi-device / Project / Calibration 未做 |
| 菜单 File / Edit / View / Help | `MainFrame.cpp:3008`–`3260` | 半 | File 已有顶栏下拉（导入/新建/打开/保存 + 三处路径 + 输出目录）；View 六向在画布视图条；编辑类（撤销重做/复制粘贴）与 Help 仍缺 |
| 底部日志窗 | `MainFrame.cpp:1172` | 有 | 收为状态行 + 可展开日志抽屉（D-026） |

## 2. Prepare 主工具条（画布左上，GLCanvas3D）

按 `_init_main_toolbar()` 的添加顺序（`GLCanvas3D.cpp:7631`–`7793`），一条不许少：

| 顺序 | 工具 | 原版图标名 | 状态 | 服务端现状 |
| --- | --- | --- | --- | --- |
| 1 | 添加模型 | `toolbar_open.svg` | 有 | `object.add_file` |
| 2 | 加盘 | `toolbar_add_plate.svg` | 有 | `plate.add` |
| 3 | 自动摆正（orient） | `toolbar_orient.svg` | 有 | `object.orient`（Plater::orient，UI job，完成后发 `orient.done`） |
| 4 | 自动排列（arrange，带菜单） | `toolbar_arrange.svg` | 半 | `object.arrange` 有，菜单（含"按对象/按盘"选项）没有 |
| 5 | 增加实例 | `instance_add.svg` | 有 | `object.add_instance`，之后自动排列 |
| 6 | 减少实例 | `instance_remove.svg` | 有 | `object.remove_instance`，至少留一个实例 |
| 7 | 拆成对象（split to objects） | `split_objects.svg` | 有 | `object.split {mode:"objects"}`（Plater::split_object） |
| 8 | 拆成部件（split to parts） | `split_parts.svg` | 有 | `object.split {mode:"parts"}`（ModelVolume::split） |
| 9 | 可变层高 | `toolbar_variable_layer_height.svg` | 有 | `object.layer_height` 读写对象的层高区间；面板按 from/to/height 应用，画布上的拖条仍未做 |

分隔线位置也照抄：1–4 与 5–9 之间有一条 separator（`GLCanvas3D.cpp:7727`）。

## 3. 对象 gizmo 与右键能力

| 原版 | 源码 | 状态 | 说明 |
| --- | --- | --- | --- |
| 画布点选对象 / 点空白取消 | `GLCanvas3D.cpp` 选择与 `on_right_click` 前置选中 | 有 | `Viewport` 里 Raycaster 拾取，mesh 名带对象 id；按下到抬起位移 > 5px 视为拖动视角、不选中 |
| 画布视角手势 | `GLCanvas3D.cpp` 相机交互 | 有 | 左键拖空白环绕、右键与中键拖平移、滚轮缩放，无惯性；控制器是自己写的 `lib/view-orbit.ts`（three 的 OrbitControls 在释放事件丢失时会卡在旋转态，之后裸鼠标移动也转相机） |
| 拖动对象与视角互不干扰 | `GLCanvas3D.cpp:5502` do_move | 有 | 按下命中已选对象则拖动该对象并关闭视角控制，松手恢复；按下落在 gizmo 手柄上的按压归手柄 |
| 选中反馈 | `GLCanvas3D.cpp` 选中轮廓 | 有 | 对象发光 + 外包围框（`selectionGroup`），区域页自动切到"对象" |
| 画布右键菜单 | `ContextMenuPopUp.cpp`、`GLCanvas3D.cpp` on_right_click | 半 | 有对象菜单（复制/居中/落地/删除 + 两个禁用项）与空白菜单（添加/排列/加盘）；原版的摆放面、切割、简化、中空、测量、绘制条目尚未进菜单 |
| 移动 gizmo（拖动 + 输入框） | `GLCanvas3D.cpp:5502` do_move | 有 | 画布上直接拖对象滑动，写实例偏移（`document.state` 的 placement 与画布一致），加输入框；手柄在移动模式下也可用 |
| 旋转 gizmo | Gizmos/GLGizmoRotate | 半 | `object.transform{rotate}` 有（度），手柄只显示 Z 轴；旋转与缩放仍改几何、不改实例摆放，未实机验收 |
| 缩放 gizmo | Gizmos/GLGizmoScale | 半 | `object.transform{scale}` 有，手柄只显示 X 轴、按单因子等比，未实机验收 |
| 摆放面（lay on face） | Gizmos/GLGizmoFaceDetector | 缺 | 需 `object.place_on_face{id, facet}` |
| 切割（cut） | Gizmos/GLGizmoCut | 缺 | 需 `object.cut` |
| 测量（measure） | Gizmos/GLGizmoMeasure | 缺 | 纯前端几何，可用 three.js 做，但要选中点/面拾取 |
| 支撑绘制（paint supports） | Gizmos/GLGizmoPainterBase | 缺 | `object.set_face_paint` 未实现 |
| 接缝绘制 | 同上 | 缺 | 同上，kind=seam |
| 多色绘制 | Gizmos/GLGizmoMmuSegmentation | 缺 | 同上，kind=color |
| 简化（simplify） | Gizmos/GLGizmoSimplify | 缺 | 需 `object.simplify` |
| 中空（hollow） | Gizmos/GLGizmoHollow | 缺 | 需 `object.hollow` |
| 文字/浮雕 | Gizmos/GLGizmoText、GLGizmoEmboss | 缺 | 原版有；本项目**不做**（属参数化建模，见 D-012 边界） |

## 4. 右侧参数面板（Plater 的 TabCtrl）

| 页 | 类 | 状态 | 说明 |
| --- | --- | --- | --- |
| Global（打印机/工艺/材料设置树） | `TabPrint`、`TabFilament`、`TabPrinter` | 缺 | 现在只有三个预设下拉；设置树要 `config.get/set` + 选项元数据接口 |
| Objects（对象列表 + 逐对象参数） | `TabPrintObject` | 半 | 列表有；逐对象参数没有 |
| Layer（层高范围、逐层参数） | `TabPrintLayer` | 缺 | 依赖可变层高 |
| 每个参数的 tooltip / 单位 / 最小最大 | `ConfigManipulation`、`PrintConfig.cpp` | 缺 | 需 `preset.schema` 接口，否则前端只能硬编码，绝不能硬编码 |

## 5. Preview 预览态

| 原版 | 源码 | 状态 | 说明 |
| --- | --- | --- | --- |
| 层滑块（单层 / 范围） | `GLCanvas3D` 预览 | 有 | `layer.preview` + 滑块 |
| 图例（各挤出角色颜色与开关） | Preview legend | 缺 | `layer.preview` 现在只给 extrusion/support/travel，没有角色分色 |
| 统计（时间、材料克数、成本） | `GCodeProcessorResult` | 缺 | 需 `estimate` / `job.stats` |
| 显示空驶/回抽/擦料塔等选项 | Preview options | 缺 | 需相应数据 |
| 接缝显示 | `seam.preview` | 有 | |
| 悬垂显示 | `overhang.preview` | 有 | |
| 支撑显示 | `supports.preview` | 有 | 但只画了强制区，实际切片生成的支撑还没画 |

## 6. 视图控件

| 原版 | 源码 | 状态 |
| --- | --- | --- |
| 六向视图 + 默认视角 | `MainFrame.cpp:3008`–`3026` | 有（画布右下角视图条 + `0`–`6` 键，文案取上游 msgid） |
| 透视/正交切换 | `GLCanvas3D` 菜单 | 缺 |
| 线框 / 实心 / X-Ray | `GLCanvas3D.cpp:11358`–`11365` | 缺 |
| 网格线、坐标轴、标签 | `GLCanvas3D.cpp:11393`–`11418` | 半（网格线有，`G` 键与视图条同一切换；坐标轴、标签缺） |

## 7. 施工顺序

先补 **Prepare 工具条的 9 个按钮**（3、5、6、7、8、9 需要服务端接口），再补 **右侧 Global 设置树**（`preset.schema` + `config.get/set`），最后补 **Preview 图例与统计**。理由：前两者决定「这个软件能不能干活」，后者决定「好不好用」。

界面上的每个按钮都必须在这张表里有行；表里 `缺` 的按钮要么禁用并注明缺哪个接口，要么先不上。

## 本轮已补齐的行（对应上表的「缺」）

| 原版能力 | 现状 | 落点 |
| --- | --- | --- |
| 多盘列表（PartPlate 条带） | 有 | `web/src/components/PlateBar.vue`，`plate.list/add/duplicate/remove/rename/select` |
| 多打印机选择 | 有 | `web/src/components/PrinterPage.vue`，`printer.list` + `preset.set` |
| 耗材槽位与颜色 | 有 | `web/src/components/FilamentPage.vue`，`filament.slots/set`；逐对象 `object.set_filament` |
| 设置树（Global / Materials / Printer） | 有 | `web/src/components/SettingsTree.vue`，`preset.schema` + `config.get/set{scope:'preset'}` |
| 预览图例分色 | 有 | `web/src/lib/roles.ts` + `PreviewBar.vue`，`toolpath.preview` 按角色分组，图例可开关 |
| Preview 按角色着色 | 有 | `web/src/composables/workbench.ts:showToolpath` + `scene.ts:toolpathPaths` |
| G-code 内嵌预览图 | 半 | `gcode.thumbnail` 能解析并显示；服务自己切出的 G-code 不带图，原因见 decisions.md D-016 |
| 层页逐层参数 | 缺 | 等 `layer.edit`；工具条的「可变层高」已可用（`object.layer_height` 写对象层高区间），层页本身仍未做 |

| 界面语言（Preferences ▸ Language） | 有 | `web/src/lib/i18n.ts` + `web/src/locales/`（21 语言，由 `web/tools/gen-locales.mjs` 从上游 `.po` 生成）+ 顶栏语言下拉（`data-control="locale"`）；设置树的选项名/说明/分类由同一份 `.po` 字典翻译，见 D-018 |
