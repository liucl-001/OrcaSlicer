# Boost, pinned to 1.90.0 -- the version the vendored deps/ tree used.
#
# OrcaSlicer's sources are written against the Boost 1.90 APIs: they use
# boost::asio::io_service / deadline_timer, boost::process v1, they get
# directory_iterator from <boost/filesystem/operations.hpp>, and they rely on the
# regex locale traits pulling in their own windows declarations. Building the
# sources unmodified therefore requires the same Boost version, not merely a
# compatible one.
#
# The official archives.boost.io release tarball already contains every library
# (unlike the boostorg/boost git archive, whose submodules are empty), and Boost
# ships a CMake build that installs a real BoostConfig.cmake with per-component
# imported targets -- the same surface find_package(Boost COMPONENTS ...) expects.

set(BOOST_VERSION_DOTTED 1.90.0)
set(BOOST_VERSION_UNDERSCORE 1_90_0)

vcpkg_download_distfile(ARCHIVE
    URLS "https://github.com/boostorg/boost/releases/download/boost-${BOOST_VERSION_DOTTED}/boost-${BOOST_VERSION_DOTTED}-cmake.tar.gz"
    FILENAME "boost-${BOOST_VERSION_DOTTED}-cmake.tar.gz"
    SHA512 0cc17dac7232214177a7d79f7540a080bc8915f199716d3d340b7b11f737975c67e9434960e67ed7161bfe3f29fd4fe3c3f2b81a6ae581bebc628ef23208aba4
)

vcpkg_extract_source_archive(
    SOURCE_PATH
    ARCHIVE "${ARCHIVE}"
)

# Mirror the library set deps/Boost built
# (BOOST_EXCLUDE_LIBRARIES=contract|fiber|numpy|wave|test) plus the header-only
# libraries the application includes (process, assign).
set(BOOST_LIBS
    system
    filesystem
    thread
    log
    log_setup
    locale
    regex
    chrono
    atomic
    date_time
    iostreams
    program_options
    nowide
    process
    assign
)
# BOOST_INCLUDE_LIBRARIES is a CMake list (semicolon separated); a single
# comma-joined token makes BoostRoot.cmake look for one library of that name.
vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        "-DBOOST_INCLUDE_LIBRARIES=${BOOST_LIBS}"
        "-DBOOST_LOCALE_ENABLE_ICU=OFF"
        "-DBOOST_IOSTREAMS_ENABLE_BZIP2=OFF"
        "-DBOOST_IOSTREAMS_ENABLE_ZSTD=OFF"
        "-DBOOST_INSTALL_LAYOUT=system"
        "-DBUILD_TESTING=OFF"
)

vcpkg_cmake_install()

# Drop the per-library docs the Boost CMake install brings along.
file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/share/boost/libs"
    "${CURRENT_PACKAGES_DIR}/debug/share/boost/libs"
)

file(INSTALL "${SOURCE_PATH}/LICENSE_1_0.txt" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}" RENAME copyright)
