orcaslicer_add_cmake_project(
    OpenPlugins
    GIT_REPOSITORY "https://gitee.com/goccoder/open-plugins.git"
    GIT_TAG "develop"
    GIT_SHALLOW ON
    DEPENDS ${WXWIDGETS_PKG} ${OPENSSL_PKG} dep_Boost ${CURL_PKG}
    CMAKE_ARGS
        -DENABLE_I18N=OFF
)