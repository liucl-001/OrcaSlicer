# Overlay port: wxWidgets from the SoftFever Orca-deps-wxWidgets fork.
#
# Why an overlay: deps/wxWidgets/wxWidgets.cmake builds that fork (branch
# v3.3.2), not upstream wxWidgets, and vcpkg only ships upstream 3.3.3.
#
# Why not reuse vcpkg's own wxwidgets port: it deliberately deletes the installed
# CMake config (file(REMOVE_RECURSE lib/cmake)) and relies on a
# vcpkg-cmake-wrapper instead. OrcaSlicer calls
#   find_package(wxWidgets 3.3 CONFIG COMPONENTS core base)
# and needs the real wxWidgetsConfig.cmake, so this port keeps wx's own install
# layout untouched (no vcpkg_cmake_config_fixup).
#
# Options mirror deps/wxWidgets/wxWidgets.cmake one to one:
#   shared build, precompiled headers, debug level 0, media control, private
#   fonts, OpenGL + EGL canvas, webrequest, no webview / x-test / stc, AUI on,
#   builtin regex and webp, system png/zlib/jpeg/expat, no tiff, no nanosvg.
#
# Additions that deps did as an ExternalProject_Add_Step: the 3.3 CMake install
# does not ship wx's private headers, but OrcaSlicer's GUI uses them
# (wx/generic/private/*, wx/gtk/private/*), so they are copied in afterwards.

set(VCPKG_BUILD_TYPE release)

# OrcaSlicer links wxWidgets statically, like deps/wxWidgets does on Windows:
# the GUI reaches into wx internals (wxCurrentPopupWindow) and defines classes
# declared WXDLLIMPEXP_CORE (wxTextWrapper2), neither of which works against a
# wx DLL. The triplet stays x64-windows, so this is a static archive built with
# the dynamic CRT.
set(VCPKG_LIBRARY_LINKAGE static)

vcpkg_download_distfile(WX_ARCHIVE
    URLS "https://codeload.github.com/SoftFever/Orca-deps-wxWidgets/tar.gz/refs/heads/v3.3.2"
    FILENAME "Orca-deps-wxWidgets-v3.3.2.tar.gz"
    SHA512 b42e59b1bdcc62984b52d4e785fe7268dabec5656a70cf0b673726700e9d345ff18ae3908cf4fd1333256f2863907da3bad5f47bea4ec7ec3ab5137b97b71516
)

vcpkg_extract_source_archive(
    SOURCE_PATH
    ARCHIVE "${WX_ARCHIVE}"
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DwxBUILD_SHARED=OFF
        -DwxBUILD_PRECOMP=ON
        -DCMAKE_DEBUG_POSTFIX:STRING=
        -DwxBUILD_DEBUG_LEVEL=0
        -DwxBUILD_SAMPLES=OFF
        -DwxBUILD_TESTS=OFF
        -DwxBUILD_INSTALL_RUNTIME_DIR:PATH=bin
        -DwxUSE_MEDIACTRL=ON
        -DwxUSE_DETECT_SM=OFF
        -DwxUSE_PRIVATE_FONTS=ON
        -DwxUSE_OPENGL=ON
        -DwxUSE_GLCANVAS_EGL=ON
        -DwxUSE_WEBREQUEST=ON
        # OrcaSlicer 2.5 renders its WebView panels through wxWebView, so the
        # library must be built with it. Windows uses the Edge (WebView2) backend;
        # the legacy IE backend stays off.
        -DwxUSE_WEBVIEW=ON
        -DwxUSE_WEBVIEW_EDGE=ON
        -DwxUSE_WEBVIEW_IE=OFF
        -DwxUSE_REGEX=sys
        -DwxUSE_LIBSDL=OFF
        -DwxUSE_XTEST=OFF
        -DwxUSE_STC=OFF
        -DwxUSE_AUI=ON
        -DwxUSE_LIBPNG=sys
        -DwxUSE_ZLIB=sys
        -DwxUSE_LIBJPEG=sys
        -DwxUSE_LIBTIFF=OFF
        -DwxUSE_LIBWEBP=sys
        -DwxUSE_EXPAT=sys
        -DwxUSE_NANOSVG=OFF
        -DCMAKE_DISABLE_FIND_PACKAGE_GSPELL=ON
        -DCMAKE_DISABLE_FIND_PACKAGE_MSPACK=ON
    MAYBE_UNUSED_VARIABLES
        CMAKE_DISABLE_FIND_PACKAGE_GSPELL
        CMAKE_DISABLE_FIND_PACKAGE_MSPACK
)

vcpkg_cmake_install()

# deps copied these after install; without them the GUI sources that include
# wx/generic/private/* do not compile.
if(VCPKG_TARGET_IS_WINDOWS)
    set(_wx_inc_dest "${CURRENT_PACKAGES_DIR}/include/wx")
else()
    set(_wx_inc_dest "${CURRENT_PACKAGES_DIR}/include/wx-3.3/wx")
endif()
foreach(_wx_priv_dir "private" "generic/private" "gtk/private" "msw/private")
    if(EXISTS "${SOURCE_PATH}/include/wx/${_wx_priv_dir}")
        get_filename_component(_wx_priv_parent "${_wx_priv_dir}" DIRECTORY)
        if(_wx_priv_parent)
            file(COPY "${SOURCE_PATH}/include/wx/${_wx_priv_dir}"
                 DESTINATION "${_wx_inc_dest}/${_wx_priv_parent}")
        else()
            file(COPY "${SOURCE_PATH}/include/wx/${_wx_priv_dir}"
                 DESTINATION "${_wx_inc_dest}")
        endif()
    endif()
endforeach()

file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/debug"
    "${CURRENT_PACKAGES_DIR}/build"
    "${CURRENT_PACKAGES_DIR}/wxwidgets.props"
)

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/docs/licence.txt")
