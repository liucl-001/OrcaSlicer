# The slicing service.
#
# Licence: this directory is AGPL-3.0, not Mulan PSL v2 like the rest of
# src/slic3rw — it links libslic3r and wx on purpose, because slicing through the
# GUI's own path is what makes the G-code identical. Keep it that way: everything
# PSL lives in src/transport, src/studio and src/pluginhost instead.
add_library(slic3rw_slicer_service STATIC
    SlicerService.hpp
    SlicerService.cpp
    GcodeThumbnail.hpp
    GcodeThumbnail.cpp
    RpcServer.hpp
    RpcServer.cpp
    StaticPaths.hpp
    StaticPaths.cpp
)

target_include_directories(slic3rw_slicer_service PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/src
)

# This directory is built on its own, so it takes the newest language standard
# the toolchain offers instead of following upstream's C++17. Mixing standards is
# safe here: same compiler, same ABI, static libraries.
target_compile_features(slic3rw_slicer_service PUBLIC cxx_std_20)
set_target_properties(slic3rw_slicer_service PROPERTIES CXX_EXTENSIONS OFF)

# libslic3r_gui already propagates wx and its other dependencies.
target_link_libraries(slic3rw_slicer_service PUBLIC libslic3r libslic3r_gui)

add_executable(slic3rw_slicer WIN32 main.cpp)
target_link_libraries(slic3rw_slicer PRIVATE slic3rw_slicer_service)

# Where the workbench bundle usually is. The build tree and the source tree are separate, so the
# service cannot find web/dist by walking up from its own exe; the configured source directory is
# baked in instead, and SLIC3RW_WEB_ROOT overrides it at run time.
target_compile_definitions(slic3rw_slicer PRIVATE
    SLIC3RW_WEB_DIST_DEFAULT="${CMAKE_SOURCE_DIR}/src/slic3rw/web/dist"
)

# Debug info in Release too: a crash inside the GUI init path is otherwise
# impossible to place. Costs disk, buys the only stack trace we can get.
if (MSVC)
    target_compile_options(slic3rw_slicer PRIVATE /Zi)
    target_link_options(slic3rw_slicer PRIVATE /DEBUG /OPT:REF)
endif ()

if (MSVC)
    set_target_properties(slic3rw_slicer PROPERTIES
        VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/Release"
    )
endif ()

# The service is meant to be launched straight out of the build tree, so it has
# to carry everything it loads: the vcpkg DLLs, and python312.dll which the GUI
# links but which CMake does not know as one of this target's dependencies.
add_custom_command(TARGET slic3rw_slicer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_RUNTIME_DLLS:slic3rw_slicer>"
        "$<TARGET_FILE_DIR:slic3rw_slicer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_BINARY_DIR}/src/python312.dll"
        "${CMAKE_BINARY_DIR}/src/python/python3.dll"
        "$<TARGET_FILE_DIR:slic3rw_slicer>"
    COMMAND_EXPAND_LISTS
    VERBATIM
)

# The static-file rules, tested without libslic3r or wx: this target deliberately does not link the
# service library, so the suite stays a sub-second binary that a change to hosting can always run.
add_executable(slicer_static_tests tests/static_paths_test.cpp StaticPaths.cpp)
target_include_directories(slicer_static_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(slicer_static_tests PRIVATE cxx_std_20)
enable_testing()
add_test(NAME slicer_static_tests COMMAND slicer_static_tests)
