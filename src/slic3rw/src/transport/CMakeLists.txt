# Copyright (c) 2026 liucl
# slic3rw is licensed under Mulan PSL v2.
# You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
# See the LICENSE file in src/slic3rw for the full text.

cmake_minimum_required(VERSION 3.21)
project(xyz_slic3rw CXX)

# 许可约束（LICENSING.md）：本目录是 Mulan PSL v2，只能链进 studio / pluginhost 这类自研可执行文件。
# 绝不允许被 OrcaSlicer 的 AGPL exe 链接 —— 一旦链进去，这部分代码事实上就随 AGPL 分发，
# 三份代码的切分就白做了。需要能力时走 HTTP，不要把这里的静态库当便捷函数库用。

# 本目录独立编译，不跟着上游的 C++17 走：新标准开满，不用为老编译器留后路。
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
  add_compile_options(/utf-8 /EHsc /GR /W4)
else()
  add_compile_options(-Wall -Wextra)
endif()

find_package(Threads REQUIRED)
find_package(httplib CONFIG REQUIRED)

# The transport is a library so the shell, the CLI and the tests all speak through the same code.
add_library(slic3rw_transport STATIC
  src/RouteTable.cpp
  src/SseHub.cpp
  src/HttpServer.cpp
  src/HttpClient.cpp
)
target_include_directories(slic3rw_transport PUBLIC include)
target_link_libraries(slic3rw_transport PUBLIC httplib::httplib Threads::Threads)
target_compile_definitions(slic3rw_transport PUBLIC CPPHTTPLIB_USE_NON_BLOCKING_GETADDRINFO)

add_executable(httplib_probe probe/probe.cpp)
target_link_libraries(httplib_probe PRIVATE slic3rw_transport)

add_executable(panel_demo demo/panel_demo.cpp)
target_link_libraries(panel_demo PRIVATE slic3rw_transport)

enable_testing()
add_executable(transport_smoke smoke/transport_smoke.cpp)
target_link_libraries(transport_smoke PRIVATE slic3rw_transport)
add_test(NAME transport_smoke COMMAND transport_smoke)

# The unit suite: route ownership, the event bus and the HTTP service, asserted case by case.
add_executable(transport_tests tests/transport_tests.cpp)
target_link_libraries(transport_tests PRIVATE slic3rw_transport)
add_test(NAME transport_tests COMMAND transport_tests)

# Coverage is measured, not asserted. This target is what tools/coverage.ps1 instruments, and the
# acceptance criterion (>80% line coverage of the transport sources) is read off that report.
option(SLIC3RW_COVERAGE "build the transport with line-level debug info for coverage runs" OFF)
if(SLIC3RW_COVERAGE AND MSVC)
  target_compile_options(slic3rw_transport PRIVATE /Zi /Od)
  target_compile_options(transport_tests PRIVATE /Zi /Od)
  target_link_options(transport_tests PRIVATE /DEBUG /OPT:NOREF /OPT:NOICF)
endif()
