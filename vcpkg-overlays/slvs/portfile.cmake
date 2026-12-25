# Overlay port for libslvs, the SolveSpace constraint solver OrcaSlicer 2.5 links
# into libslic3r (Design tab sketch constraints).
#
# Upstream (JacobStoren/SolveSpaceLib) ships a demo build and no install rules, so
# the port reuses OrcaSlicer's own replacement CMakeLists (deps/SLVS/CMakeLists.txt.in,
# copied here verbatim) which builds libslvs/ straight into a library and installs a
# SLVSConfig.cmake exporting SLVS::slvs.
#
# Archive hash matches deps/SLVS/SLVS.cmake (SHA256 1c4bdde9c3c6ef20ea4b50b73601de56769f2eb131b36927d7c6489f102e6c30).

# SolveSpace has no shared build (it defines no exported symbols), so the port is
# static-only in every triplet: the dynamic default would produce a slvs.dll with
# no import library that nothing can link against.
set(VCPKG_LIBRARY_LINKAGE static)

vcpkg_download_distfile(ARCHIVE
    URLS
        "https://github.com/JacobStoren/SolveSpaceLib/archive/4d8704523e4bf212fadf5189f92484244f670fea.zip"
    FILENAME "SolveSpaceLib-4d8704523e4bf212fadf5189f92484244f670fea.zip"
    SHA512 b93383aa16032c8156b7fa0fef2b8004a3f1cd41c5a937ee736a5ff3a1269cd0e30be25a662878361e86a248ed84562e2fedd6327a58e34b4dfd7439d575305d
)

vcpkg_extract_source_archive(
    SOURCE_PATH
    ARCHIVE "${ARCHIVE}"
)

file(COPY "${CMAKE_CURRENT_LIST_DIR}/CMakeLists.txt" DESTINATION "${SOURCE_PATH}")

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        # SolveSpace ships no shared build; keep it a static library in every triplet.
        -DBUILD_SHARED_LIBS=OFF
)

vcpkg_cmake_install()

vcpkg_cmake_config_fixup(CONFIG_PATH "lib/cmake/SLVS")

file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/debug/include"
    "${CURRENT_PACKAGES_DIR}/debug/share"
)

vcpkg_copy_pdbs()

# The extraction carries SolveSpace's GPLv3 text at the repository root.
file(INSTALL "${SOURCE_PATH}/LICENSE" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}" RENAME copyright)
