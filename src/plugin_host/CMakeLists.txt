# Application adapter for the out-of-process plugin host.
#
# The core (supervisor, wire protocol, capability registry, settings store, HTTP) lives in the
# open-plugins SDK under plugins_process/. This directory holds only what genuinely needs the running
# application: a HostPort over the plater, dialogs and notifications, plus the lifecycle glue that
# GUI_App calls. Anything that does not need wxWidgets belongs in the SDK, not here.
#
# The SDK is pulled at a pinned commit. Point ORCASLICER_PLUGIN_HOST_PROCESS_DIR at a local checkout
# of open-plugins/plugins_process to build against uncommitted work:
#   cmake -DORCASLICER_PLUGIN_HOST_PROCESS_DIR=F:/scratch/open-plugins/plugins_process ...
include(FetchContent)

# The app vendors a split nlohmann copy under deps_src whose target points at its own layout, and the
# SDK sources include <nlohmann/json.hpp>. Pull the real package in first so the namespaced target
# exists and the SDK picks it instead of the vendored one.
find_package(nlohmann_json CONFIG REQUIRED)

set(ORCASLICER_PLUGIN_HOST_PROCESS_DIR "" CACHE PATH
    "Local checkout of open-plugins/plugins_process; empty fetches the pinned commit")

if(ORCASLICER_PLUGIN_HOST_PROCESS_DIR)
    add_subdirectory(${ORCASLICER_PLUGIN_HOST_PROCESS_DIR}
                     ${CMAKE_CURRENT_BINARY_DIR}/plugins_process)
else()
    # d063d93 = open-plugins feature/process-host. Bump it together with the SDK, not separately.
    FetchContent_Declare(plugins_process
        GIT_REPOSITORY https://gitee.com/goccoder/open-plugins.git
        GIT_TAG        d063d937efbecb484a786af64dd9c1c17bc256e0
        GIT_SHALLOW    FALSE
        SOURCE_SUBDIR  plugins_process
        GIT_PROGRESS   TRUE
    )
    FetchContent_MakeAvailable(plugins_process)
endif()

add_library(plugin_host STATIC
    PluginHost.hpp
    PluginHost.cpp
    GuiHostPort.hpp
    GuiHostPort.cpp
)

target_link_libraries(plugin_host PRIVATE
    libslic3r
    libslic3r_gui
    plugins_process
)
