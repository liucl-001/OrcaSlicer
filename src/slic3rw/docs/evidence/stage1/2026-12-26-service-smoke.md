slic3rw_slicer — 首次启动与切片冒烟
日期: 2026-12-26
提交: 4587e7dadb (feature/plugin-process-host)
构建: F:\orca-build, Ninja + MSVC 19.52 Release (C++20, /Zi)
产物: F:\orca-build\src\slic3rw\slicer\slic3rw_slicer.exe

输入
  模型: cube20.stl (20 mm 立方体, 12 面, 手写二进制 STL)
        sha256 见同目录 cube20.stl.sha256
  预设: 打印机 Creality Ender-3 V3 SE 0.2 nozzle
        工艺   0.20mm Standard @Creality Ender3V3SE 0.2
        耗材   Generic PLA @Creality Ender-3V3 SE 0.2
  启动: SLIC3RW_PORT=62821 SLIC3RW_TOKEN=devtoken SLIC3RW_TRACE=...\slicer_trace.log

启动
  stdout: {"ready":true,"port":62821,"token":"devtoken"}
  trace : boot before wxEntry / resources F:\orca-build\src\resources /
          oninit enter / GUI_App::OnInit true / binding port / serving
  GET /health -> {"ok":true,"port":62821,"service":"slic3rw_slicer"}

方法实测（POST /rpc，Bearer devtoken）
  document.state      ok  plates=1 current_plate=1 objects=[] presets 三项齐
  object.add_file     ok  objects=[0] plates_loaded=1
  object.info         ok  bbox min(100,100,0) max(120,120,20) facets=12 volumes=1
  config.get plate    ok  全键返回（bed_* 等）
  config.set          ok  {applied:1, scope:plate}  layer_height=0.25
  object.transform    ok  bbox 平移 +5 mm 后 min(105,100,0) max(125,120,20)
  document.save       ok  cube.3mf 24044 字节
  slice.start         ok  job-1
  job.status          ok  done, percent=100
  job.result          ok  cube20.gcode 753011 字节
  preset.list         ok  process 列表（user: Default Setting + system 若干）

  plate.add           -32601 unknown method（未实现）
  object.arrange      -32601 unknown method（未实现）
  object.duplicate    -32003 not implemented yet（未实现）
  supports.preview    -32601（未实现）
  overhang.preview    -32601（未实现）
  seam.preview        -32601（未实现）
  layer.preview       -32601（未实现）

确定性
  同一文档连切两次，输出逐字节相同:
  1E817D4685D6C92BF2E2F803D099D2E7FB511DAA1A61D8CCE98E80C88C9490FF  out\cube20.gcode
  1E817D4685D6C92BF2E2F803D099D2E7FB511DAA1A61D8CCE98E80C88C9490FF  out2\cube20.gcode

阶段 1 判据状态
  [x] 服务起得来、能切、结果确定
  [x] document.state 与 object.info 的包围盒自洽
  [ ] GUI 手工切片逐字节对拍 —— 未做（需要 GUI 侧同一构建切同一 3MF 的出片）
  [ ] job.cancel —— 未测

过程中修掉的四个启动障碍（细节见提交信息）
  1. 进入 OnInit 前就退出 —— wxIMPLEMENT_APP_NO_MAIN + 自写 wWinMain
  2. resources_dir 为空 —— 自行按 exe 向上四级查找并 set_*_dir
  3. init_params 空指针 —— 静态 GUI_InitParams 并赋给 app
  4. 主线程不被认作主线程 —— save_main_thread_id() 未调用；同时 run_on_main 改用自己的线程 id

另记一个构建坑（下次别再踩）
  该构建树的 rules.ninja 里 msvc_deps_prefix 是中文「注意: 包含文件:」，
  而 cl 实际输出英文 "Note: including file:"，前缀对不上，ninja 一条头文件依赖都没记住。
  改 GUI_App.hpp 后 866 个 obj 全是旧的，造成 PresetUpdater 里读 app_config 时
  拿到 0xbaadf00d 已分配未初始化内存、假崩在 GUI 初始化中段。
  处理: 删掉 F:\orca-build\src\slic3r 下的 obj 重编；长期办法是 configure 时带 VSLANG=1033。
