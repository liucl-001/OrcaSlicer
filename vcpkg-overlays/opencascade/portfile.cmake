# Overlay port: Open CASCADE Technology 7.6.0, the version deps/OCCT/OCCT.cmake pins.
#
# The vcpkg built-in opencascade port is 8.0.1, a major-version jump away from
# what OrcaSlicer ships, so it cannot be used for the "same G-code as the GUI
# build" goal.
#
# Kept identical to deps/OCCT:
#   - same upstream tag V7_6_0 (SHA256 matches deps' URL_HASH)
#   - shared libraries on Windows, static on Unix (mirrors BUILD_LIBRARY_TYPE)
#   - -DCMAKE_CXX_STANDARD=17
#   - USE_TK/USE_TBB/USE_FFMPEG/USE_VTK off, BUILD_DOC_Overview off,
#     BUILD_MODULE_ApplicationFramework/Draw/Visualization off
#     (the FoundationClasses/ModelingData/ModelingAlgorithms switches deps passes
#     do not exist in 7.6 and are ignored, kept here for a 1:1 diff)
#   - freetype enabled (deps depended on its own freetype for the same reason)
#
# Dropped from deps/OCCT/0001-OCCT-fix.patch:
#   - the whole CMakeLists.txt hunk: it rewrote the install layout into
#     bin/occt, lib/occt, include/occt, lib/cmake/occt, which is a deps-specific
#     layout. This port installs into the standard vcpkg layout instead and the
#     main project's hard coded bin/occt paths are updated separately.
#   - the Font_FTFont.cxx hunk: it only wraps FT load-flag calls in
#     #ifdef HAVE_FREETYPE, which is a no-op because this port builds with
#     freetype enabled (HAVE_FREETYPE defined).
# Kept: 0001-freetype-outline-tags.patch, required because freetype 2.11+ made
#   FT_Outline::tags unsigned char* instead of char*.
#
# No vcpkg_cmake_config_fixup(): OCCT's OpenCASCADEConfig.cmake resolves the
# install prefix with relative "../" hops from its own location. Relocating it
# from lib/cmake/opencascade into share/ would break that math. CMake searches
# <prefix>/lib/cmake/<name>/ natively, so the untouched location works.

set(VCPKG_BUILD_TYPE release)

if(VCPKG_LIBRARY_LINKAGE STREQUAL "static")
    set(OCCT_LIBRARY_TYPE "Static")
else()
    set(OCCT_LIBRARY_TYPE "Shared")
endif()

vcpkg_download_distfile(OCCT_ARCHIVE
    URLS "https://github.com/Open-Cascade-SAS/OCCT/archive/refs/tags/V7_6_0.zip"
    FILENAME "OCCT-V7_6_0.zip"
    SHA512 551e502047044f972dcb93df8038c72445fed5881a56b2f2610738d7d1359db1fd9197203e8c2cdbe613ee33e357e9c9fcf63ff1dbac6101e7a2e9646bf5458c
)

vcpkg_extract_source_archive(
    SOURCE_PATH
    ARCHIVE "${OCCT_ARCHIVE}"
    PATCHES
        0001-freetype-outline-tags.patch
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DCMAKE_CXX_STANDARD=17
        -DBUILD_LIBRARY_TYPE=${OCCT_LIBRARY_TYPE}
        # standard vcpkg install layout instead of OCCT's win64/vc14/... one
        -DINSTALL_DIR_BIN=bin
        -DINSTALL_DIR_LIB=lib
        -DINSTALL_DIR_INCLUDE=include/opencascade
        -DINSTALL_DIR_CMAKE=lib/cmake/opencascade
        -DINSTALL_DIR_SCRIPT=share/opencascade/script
        -DINSTALL_DIR_RESOURCE=share/opencascade/resources
        -DINSTALL_DIR_DOC=share/opencascade/doc
        # same switches as deps/OCCT/OCCT.cmake
        -DUSE_TK=OFF
        -DUSE_TBB=OFF
        -DUSE_FFMPEG=OFF
        -DUSE_VTK=OFF
        -DUSE_FREETYPE=ON
        -DBUILD_DOC_Overview=OFF
        -DBUILD_MODULE_ApplicationFramework=OFF
        -DBUILD_MODULE_Draw=OFF
        -DBUILD_MODULE_Visualization=OFF
        -DBUILD_MODULE_DataExchange=ON
        -DBUILD_MODULE_FoundationClasses=OFF
        -DBUILD_MODULE_ModelingAlgorithms=OFF
        -DBUILD_MODULE_ModelingData=OFF
    MAYBE_UNUSED_VARIABLES
        BUILD_MODULE_FoundationClasses
        BUILD_MODULE_ModelingAlgorithms
        BUILD_MODULE_ModelingData
)

vcpkg_cmake_install()

file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/debug"
)

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE_LGPL_21.txt")
