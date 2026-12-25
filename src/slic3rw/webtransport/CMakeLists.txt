cmake_minimum_required(VERSION 3.21)
project(xyz_webtransport CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
  add_compile_options(/utf-8 /EHsc /GR /W4)
else()
  add_compile_options(-Wall -Wextra)
endif()

find_package(Threads REQUIRED)
find_package(httplib CONFIG REQUIRED)

# The transport is a library so the shell, the CLI and the tests all speak through the same code.
add_library(webtransport STATIC
  src/RouteTable.cpp
  src/SseHub.cpp
  src/HttpServer.cpp
  src/HttpClient.cpp
)
target_include_directories(webtransport PUBLIC include)
target_link_libraries(webtransport PUBLIC httplib::httplib Threads::Threads)
target_compile_definitions(webtransport PUBLIC CPPHTTPLIB_USE_NON_BLOCKING_GETADDRINFO)

add_executable(httplib_probe probe/probe.cpp)
target_link_libraries(httplib_probe PRIVATE webtransport)

add_executable(panel_demo demo/panel_demo.cpp)
target_link_libraries(panel_demo PRIVATE webtransport)

enable_testing()
add_executable(transport_smoke smoke/transport_smoke.cpp)
target_link_libraries(transport_smoke PRIVATE webtransport)
add_test(NAME transport_smoke COMMAND transport_smoke)
