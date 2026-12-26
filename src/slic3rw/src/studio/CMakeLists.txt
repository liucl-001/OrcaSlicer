# The studio shell.
#
# Licence: Mulan PSL v2, like the rest of src/slic3rw outside slicer/. It links neither libslic3r nor
# wx: the workbench is a web page, the slicing is another process, and the only thing that crosses
# between them is HTTP.
#
# Windows hosts the page in WebView2, which the repository already carries as a dependency. macOS and
# Linux get their own host in this directory as they are built (WKWebView, WebKitGTK); the CMake
# below simply does not create the target where there is no implementation yet.
if (WIN32)
    add_executable(slic3rw_studio WIN32
        main.cpp
        webview2_runtime.cpp
        webview2_runtime.h
    )

    target_compile_features(slic3rw_studio PRIVATE cxx_std_20)
    set_target_properties(slic3rw_studio PROPERTIES CXX_EXTENSIONS OFF)
    if (MSVC)
        # The shell's own strings are UTF-8 Chinese; without this they arrive in the local code page.
        target_compile_options(slic3rw_studio PRIVATE /utf-8)
    endif ()

    set(WEBVIEW2_ROOT "${CMAKE_SOURCE_DIR}/deps/WebView2")
    target_include_directories(slic3rw_studio PRIVATE "${WEBVIEW2_ROOT}/include")
    target_link_directories(slic3rw_studio PRIVATE "${WEBVIEW2_ROOT}/lib/win-x64")

    # The static loader keeps the shell a single file to copy around. The DLL is shipped as well, for
    # the case where a machine has an older loader baked into the image.
    target_link_libraries(slic3rw_studio PRIVATE WebView2LoaderStatic
        comctl32 shlwapi ole32 oleaut32 uuid urlmon advapi32
    )

    # Where the service usually ends up next to the studio, so a build tree can be started by running
    # the shell alone. --url=<address> attaches to an already running service instead.
    target_compile_definitions(slic3rw_studio PRIVATE
        SLIC3RW_SLICER_NAME="slic3rw_slicer.exe"
        "SLIC3RW_BUILD_SLICER=\"$<TARGET_FILE:slic3rw_slicer>\""
    )

    add_custom_command(TARGET slic3rw_studio POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${WEBVIEW2_ROOT}/lib/win-x64/WebView2Loader.dll"
            "$<TARGET_FILE_DIR:slic3rw_studio>"
        VERBATIM
    )

    # The service is not copied here: it carries its own runtime DLLs and they have to stay in one
    # directory. The studio looks for slicer\ next to itself in a packaged tree, and in the sibling
    # ..\slicer in a build tree; see ServiceCandidates() in main.cpp.
endif ()
