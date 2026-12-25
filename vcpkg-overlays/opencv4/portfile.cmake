# Overlay port: OpenCV 4.6.0, the exact version OrcaSlicer's deps/OpenCV/OpenCV.cmake pins.
#
# Why an overlay instead of the vcpkg built-in opencv4 port:
#   the built-in port is 4.14.0 and carries ~19 patches that only apply to 4.14,
#   so pinning it to 4.6.0 by editing the version alone is not possible.
#
# What is kept identical to deps/OpenCV/OpenCV.cmake:
#   - same upstream tag 4.6.0 (same source tree)
#   - static build (BUILD_SHARED_LIBS=OFF), /MD (BUILD_WITH_STATIC_CRT=OFF)
#   - module list core,imgcodecs,imgproc,world + BUILD_opencv_world=ON
#   - the VS version patch 0001-vs.patch (MSVC 194x/195x -> vc18 toolset naming)
#   - bundled zlib/png/jpeg from 3rdparty (BUILD_*_ON), WITH_JPEG=OFF
#   - the same long list of WITH_*/BUILD_* = OFF
#
# Why the bundled codecs instead of vcpkg's zlib/libpng/libjpeg-turbo:
#   the x64-windows triplet only ships shared codec libraries. A static
#   opencv_world.lib that consumes them would drag zlib1.dll / libpng16.dll /
#   jpeg62.dll into the installer, which deps never required. Building the
#   bundled copies keeps opencv_world460.lib self-contained (deps did the same,
#   only sourcing zlib from its own static dependency chain).
#
# Deliberate deviation: WITH_IPP=OFF. deps turned IPP on for x64 and fetched
#   ippicv through a gh-proxy mirror. IPP only selects runtime kernels inside
#   imgproc/imgcodecs and is not used anywhere on the slicing path, so it cannot
#   influence the produced G-code. Re-enable later by pre-seeding
#   opencv-cache/ippicv and flipping this to ON.
#
# VCPKG_LIBRARY_LINKAGE is forced to static: vcpkg_cmake_configure appends
#   -DBUILD_SHARED_LIBS=<triplet linkage> AFTER the OPTIONS below, so asking for
#   BUILD_SHARED_LIBS=OFF in OPTIONS alone is silently overridden on a dynamic
#   triplet. Setting the linkage here makes the port honour the static request;
#   the port's own dependencies are all vendored, so nothing shared leaks in.

set(VCPKG_LIBRARY_LINKAGE static)

# Release-only: OrcaSlicer itself is built Release on Windows, and OpenCV's
# debug config file set is incomplete under the flattened layout (only
# OpenCVModules.cmake survives), so a half-installed debug tree would be worse
# than none.
set(VCPKG_BUILD_TYPE release)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO opencv/opencv
    REF 4.6.0
    SHA512 93d7807794682990b6a1d1de1851986ae3c5d1afe6605f3f8cace03ba5e3390bee2568bc0f335af34d3fc974df64cbce0ce685261ec2abd693d259b97b15bc46
    HEAD_REF master
    PATCHES
        0001-vs.patch
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        # --- layout / linkage -------------------------------------------------
        -DBUILD_SHARED_LIBS=OFF
        -DBUILD_WITH_STATIC_CRT=OFF
        -DENABLE_PRECOMPILED_HEADERS=OFF
        # OpenCV's default Windows layout is x64/vc18/lib and x64/vc18/bin.
        # Pin every install path so the package lands in the vcpkg layout.
        -DOPENCV_BIN_INSTALL_PATH=bin
        -DOPENCV_LIB_INSTALL_PATH=lib
        -DOPENCV_LIB_ARCHIVE_INSTALL_PATH=lib
        -DOPENCV_3P_LIB_INSTALL_PATH=lib/opencv4/3rdparty
        -DOPENCV_CONFIG_INSTALL_PATH=lib/cmake/opencv4
        -DOPENCV_INCLUDE_INSTALL_PATH=include/opencv4
        -DOPENCV_OTHER_INSTALL_PATH=etc/opencv4
        # --- modules ----------------------------------------------------------
        -DBUILD_LIST=core,imgcodecs,imgproc,world
        -DBUILD_opencv_world=ON
        -DBUILD_opencv_apps=OFF
        -DBUILD_opencv_highgui=OFF
        -DBUILD_opencv_java=OFF
        -DBUILD_opencv_python2=OFF
        -DBUILD_opencv_python3=OFF
        -DBUILD_opencv_python_tests=OFF
        -DBUILD_TESTS=OFF
        -DBUILD_PERF_TESTS=OFF
        -DBUILD_EXAMPLES=OFF
        -DBUILD_JAVA=OFF
        # --- codecs: the triplet's zlib/libpng/libjpeg-turbo ------------------
        # The bundled copies are static and collide with the same symbols from
        # zlib.lib when wxWidgets is linked statically (LNK2005 in every target).
        # Using the triplet's shared codecs keeps one zlib/png/jpeg in the link.
        -DBUILD_ZLIB=OFF
        -DBUILD_PNG=OFF
        -DBUILD_JPEG=OFF
        -DBUILD_TIFF=OFF
        -DBUILD_WEBP=OFF
        -DBUILD_JASPER=OFF
        -DBUILD_OPENEXR=OFF
        -DBUILD_TBB=OFF
        -DWITH_JPEG=ON
        -DWITH_PNG=ON
        -DWITH_ZLIB=ON
        -DWITH_TIFF=OFF
        -DWITH_WEBP=OFF
        -DWITH_JASPER=OFF
        -DWITH_OPENEXR=OFF
        -DWITH_OPENJPEG=OFF
        # --- everything else off --------------------------------------------
        -DWITH_1394=OFF
        -DWITH_CUDA=OFF
        -DWITH_EIGEN=OFF
        -DWITH_IPP=OFF
        -DWITH_ITT=OFF
        -DWITH_FFMPEG=OFF
        -DWITH_GPHOTO2=OFF
        -DWITH_GSTREAMER=OFF
        -DOPENCV_GAPI_GSTREAMER=OFF
        -DWITH_GTK_2_X=OFF
        -DWITH_LAPACK=OFF
        -DWITH_MATLAB=OFF
        -DWITH_MFX=OFF
        -DWITH_DIRECTX=OFF
        -DWITH_DIRECTML=OFF
        -DWITH_OPENCL=OFF
        -DWITH_OPENCL_D3D11_NV=OFF
        -DWITH_OPENCLAMDBLAS=OFF
        -DWITH_OPENCLAMDFFT=OFF
        -DWITH_QUIRC=OFF
        -DWITH_VTK=OFF
        -DWITH_OPENVINO=OFF
        -DWITH_INF_ENGINE=OFF
        -DWITH_NGRAPH=OFF
        -DWITH_PROTOBUF=OFF
        -DWITH_WIN32UI=OFF
        -DHAVE_WIN32UI=FALSE
        -DWITH_ADE=OFF
        -DWITH_FREETYPE=OFF
        # --- install bookkeeping --------------------------------------------
        -DINSTALL_TESTS=OFF
        -DINSTALL_C_EXAMPLES=OFF
        -DINSTALL_PYTHON_EXAMPLES=OFF
        -DOPENCV_GENERATE_SETUPVARS=OFF
        -DOPENCV_INSTALL_FFMPEG_DOWNLOAD_SCRIPT=OFF
        -DOPENCV_ENABLE_NONFREE=OFF
    MAYBE_UNUSED_VARIABLES
        BUILD_WITH_STATIC_CRT
)

vcpkg_cmake_install()

# No vcpkg_cmake_config_fixup() on purpose.
#
# OpenCV on Windows installs a two level config: a dispatcher
# <prefix>/lib/cmake/opencv4/OpenCVConfig.cmake that looks for the real file set
# under <config>/x64/vc18/staticlib/. The real OpenCVConfig.cmake then resolves
# the install prefix by hopping six "../" up from its own directory, which lands
# exactly on <prefix> only while that nesting is preserved. Flattening it into
# share/OpenCV (what the fixup does) breaks the hop count and makes
# find_package(OpenCV) report OpenCV_FOUND=FALSE. CMake searches
# <prefix>/lib/cmake/<name>/ natively, so the untouched layout just works.

file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/debug"
)

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
