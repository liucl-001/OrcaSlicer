# NOTICE — slic3rw 体验版

这份包由三个部分构成，按各自的许可证分发，彼此之间只通过 HTTP 与 3MF/STL/G-code 文件交换：
没有任何一个部分链接另一个部分的代码，也不共享头文件或地址空间。

## 1. slic3rw_slicer.exe — AGPL-3.0-only

切片服务。它是 OrcaSlicer 的一个衍生作品：链接了 libslic3r 与 wxWidgets，复用完整的 GUI 初始化
路径，但不创建主窗口。随本仓库提供的源码可重建它（见 `src/slic3rw/slicer/`）。

依据 AGPL-3.0，你可以获取、修改并以同样许可证再分发其源码：
<https://github.com/liucl-001/OrcaSlicer>（分支 `feature/plugin-process-host`）。

许可证全文见 `LICENSE-AGPL-3.0.txt`。

## 2. slic3rw_studio.exe — Mulan PSL v2

壳程序：一个 Win32 窗口加 WebView2，把工作台网页装进来，并拉起同目录的切片服务。
它不链接 libslic3r，不包含 wxWidgets，也不读取任何 AGPL 代码的头文件。

许可证全文见 `LICENSE`。

## 3. web/dist — Mulan PSL v2

工作台网页（Vue 3 + three.js）。它只通过 HTTP 访问切片服务，不含切片算法。
第三方组件及其许可证（three.js、Vue、Vite 等均为 MIT）随其各自的 LICENSE 文件，打包时未修改。

## 关于 WebView2

壳使用系统上的 Microsoft Edge WebView2 Runtime。该运行时由 Microsoft 分发，不随本包提供；
本包不含、也不会下载其安装程序。

## 商标

OrcaSlicer 及其标志属于其各自所有者。本包不是 OrcaSlicer 官方发行版，也不代表其立场。
