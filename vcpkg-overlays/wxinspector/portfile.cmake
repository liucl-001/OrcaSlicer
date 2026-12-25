# Overlay port for wxInspector (Noisyfox/wxInspector v1.0.0), the wxWidgets
# runtime inspector OrcaSlicer 2.5 links into the GUI on every platform.
#
# Archive hash matches deps/wxInspector/wxInspector.cmake
# (SHA256 0ba163956f2d468b19a91b96c5aba66ee9610843ea41dda628ea44cdafde7db7).
# Built static like the in-tree dep: the GUI links it into slic3r rather than
# loading it at runtime.

set(VCPKG_LIBRARY_LINKAGE static)

vcpkg_download_distfile(ARCHIVE
    URLS
        "https://github.com/Noisyfox/wxInspector/archive/refs/tags/v1.0.0.zip"
    FILENAME "wxInspector-v1.0.0.zip"
    SHA512 11acc446d14a38e49b5220ab9d6654ccb5d05a0926dfe1e7c5abe21789bc336254c5b96b2b8f51f88eaa88820511f186be8a7ccea4f19b4e9dda4cdf01ba72a2
)

vcpkg_extract_source_archive(
    SOURCE_PATH
    ARCHIVE "${ARCHIVE}"
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        # OrcaSlicer builds wx without wxDEBUG_LEVEL and wants PIC for its shared
        # slic3r targets.
        "-DCMAKE_CXX_FLAGS=-DwxDEBUG_LEVEL=0"
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON
        -DwxBUILD_SAMPLES=OFF
)

vcpkg_cmake_install()

vcpkg_cmake_config_fixup(CONFIG_PATH "lib/cmake/wxInspector")

file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/debug/include"
    "${CURRENT_PACKAGES_DIR}/debug/share"
)

vcpkg_copy_pdbs()

# Upstream ships no licence file; README states the wxWindows Library Licence,
# the same terms as wxWidgets.
file(INSTALL "${SOURCE_PATH}/README.md" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}" RENAME copyright)
