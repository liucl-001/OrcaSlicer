# Local JSON-RPC / MCP endpoint that lets an external client drive the running
# GUI instance through the same plater / preset / slicing path the user clicks.
#
# Everything for the feature lives in this directory and builds as one static
# library, so it can be adjusted or dropped as a unit. The only contact points
# with upstream code are the attach/detach calls in GUI_App and the link of
# this library into the targets that already link libslic3r_gui (see
# src/CMakeLists.txt and src/slic3r/CMakeLists.txt).
add_library(slicer_rpc STATIC
    SlicerRpc.hpp
    SlicerRpc.cpp
    SlicerRpcHost.hpp
    RpcHostGui.cpp
)

# libslic3r_gui references SlicerRpcServer but does not depend on this library;
# the reverse dependency is declared here and both directions are resolved by
# the final link of the targets listed above.
target_link_libraries(slicer_rpc PRIVATE
    libslic3r
    libslic3r_gui
)
