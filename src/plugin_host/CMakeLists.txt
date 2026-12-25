# Out-of-process plugin host core.
#
# Kept deliberately independent of wxWidgets, libslic3r and the OpenPlugin SDK: the supervisor only
# knows about processes, frames and RPC, so it can be built and tested on its own while the SDK源
# migration is still open (see docs/HLSD/plugin-process-ui-bridge.md §12).
#
# Standalone:  cmake -S src/plugin_host -B build/ph -DPH_BUILD_TOOLS=ON
# In-tree:     add_subdirectory(plugin_host) with PH_BUILD_TOOLS=OFF

cmake_minimum_required(VERSION 3.13)

if(NOT DEFINED CMAKE_PROJECT_NAME OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(plugin_host LANGUAGES CXX)
endif()

option(PH_BUILD_TOOLS "Build the chaos plugin and the smoke test" ON)

find_package(Threads REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_library(plugin_host_core STATIC
    PluginSupervisor.cpp
    CapabilityRegistry.cpp
    SettingsStore.cpp
    HttpClient.cpp
    download/DownloadProtocol.cpp
    capabilities/UtilityCaps.cpp
    capabilities/HttpCaps.cpp
    capabilities/AppFaceCaps.cpp
)

target_compile_features(plugin_host_core PUBLIC cxx_std_17)
target_include_directories(plugin_host_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(plugin_host_core PUBLIC nlohmann_json::nlohmann_json Threads::Threads)
target_compile_definitions(plugin_host_core PUBLIC _CRT_SECURE_NO_WARNINGS=1)

if(MSVC)
    # Sources are UTF-8; keeps the compiler from warning about the Chinese comments in the headers.
    target_compile_options(plugin_host_core PUBLIC /utf-8)
endif()

if(WIN32)
    target_link_libraries(plugin_host_core PUBLIC ws2_32 winhttp crypt32)
endif()

if(PH_BUILD_TOOLS)
    add_executable(chaos_plugin tools/chaos_plugin/main.cpp)
    target_link_libraries(chaos_plugin PRIVATE plugin_host_core)

    add_executable(plugin_smoke tools/plugin_smoke/main.cpp)
    target_link_libraries(plugin_smoke PRIVATE plugin_host_core)

    add_executable(capability_smoke tools/capability_smoke/main.cpp)
    target_link_libraries(capability_smoke PRIVATE plugin_host_core)

    # The smoke test finds the chaos plugin next to itself.
    add_dependencies(plugin_smoke chaos_plugin)
    if(MSVC)
        set_target_properties(plugin_smoke chaos_plugin capability_smoke PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
        foreach(config ${CMAKE_CONFIGURATION_TYPES})
            string(TOUPPER ${config} config_upper)
            set_target_properties(plugin_smoke chaos_plugin capability_smoke PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY_${config_upper} ${CMAKE_CURRENT_BINARY_DIR})
        endforeach()
    endif()

    enable_testing()
    add_test(NAME plugin_smoke COMMAND plugin_smoke $<TARGET_FILE:chaos_plugin>)
    add_test(NAME capability_smoke COMMAND capability_smoke)
endif()
