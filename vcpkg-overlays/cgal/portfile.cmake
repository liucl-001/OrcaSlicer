# Overlay port: CGAL pinned to 5.6.3.
#
# OrcaSlicer's geometry code (VoronoiUtilsCgal, CutSurface, Triangulation) is written against
# the CGAL 5.6 API and deps/CGAL/CGAL.cmake builds exactly CGAL-5.6.3. Taking vcpkg's current
# CGAL (6.x) would mix a dependency major-version bump into a build-system migration, so the
# version is pinned here instead.
#
# Derived from the upstream vcpkg cgal port, with two changes: the version/ref is pinned and
# the 6.x-only `progbits.patch` is dropped.

set(VCPKG_BUILD_TYPE release) # header-only

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO CGAL/cgal
    REF "v${VERSION}"
    SHA512 d7a56ab00752cfd009d5fb5e6065eda0b612b75da54eda59dfe75c173f111ef33d25939fe8c39e8b029b217aa2603b75f1ac67c3859848d9cedb3dd04d79ace8
    HEAD_REF main
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DCGAL_HEADER_ONLY=ON
        -DCGAL_INSTALL_CMAKE_DIR=share/cgal
        -DBUILD_TESTING=OFF
        -DBUILD_DOC=OFF
        -DCGAL_BUILD_THREE_DOC=OFF
    MAYBE_UNUSED_VARIABLES
        CGAL_BUILD_THREE_DOC
        CGAL_HEADER_ONLY
)

vcpkg_cmake_install()

# CGAL 5.6 may install its package config either into share/cgal (when
# CGAL_INSTALL_CMAKE_DIR is honoured) or into lib/cmake/CGAL.
if(EXISTS "${CURRENT_PACKAGES_DIR}/lib/cmake/CGAL/CGALConfig.cmake")
    vcpkg_cmake_config_fixup(CONFIG_PATH lib/cmake/CGAL PACKAGE_NAME CGAL)
endif()

vcpkg_copy_pdbs()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug")
file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/share/doc"
    "${CURRENT_PACKAGES_DIR}/share/man"
)

vcpkg_install_copyright(
    FILE_LIST
        "${SOURCE_PATH}/Installation/LICENSE"
        "${SOURCE_PATH}/Installation/LICENSE.BSL"
        "${SOURCE_PATH}/Installation/LICENSE.RFL"
        "${SOURCE_PATH}/Installation/LICENSE.GPL"
        "${SOURCE_PATH}/Installation/LICENSE.LGPL"
)
