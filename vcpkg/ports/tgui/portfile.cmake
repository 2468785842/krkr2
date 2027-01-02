# TGUI v1.13.0 (f3c3fafd9c2c8a7e17565fa052ed8cdf4c8499e1).
# The registry's sdl3 feature selects SDL_Renderer and pulls in OpenGL.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO texus/TGUI
    REF "v${VERSION}"
    SHA512 0b692bd77bcedb4a3c61334c3a7481a70dcfdcf95e86df8bb2997f466ba04f8e5723b30093b534efc83b0c13a723d90eb909f01995ea36cb99f0227c8499aeab
)

string(COMPARE EQUAL "${VCPKG_CRT_LINKAGE}" "static" STATIC_CRT)
vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    DISABLE_PARALLEL_CONFIGURE
    OPTIONS
        -DTGUI_BACKEND=SDL_GPU
        -DTGUI_USE_SDL3=ON
        -DTGUI_CXX_STANDARD=17
        -DTGUI_USE_STATIC_STD_LIBS=${STATIC_CRT}
        -DTGUI_BUILD_FRAMEWORK=OFF
        -DTGUI_BUILD_GUI_BUILDER=OFF
        -DTGUI_INSTALL_PKGCONFIG_FILES=OFF
        "-DTGUI_MISC_INSTALL_PREFIX=${CURRENT_PACKAGES_DIR}/share/${PORT}"
    MAYBE_UNUSED_VARIABLES
        TGUI_USE_STATIC_STD_LIBS
        TGUI_BUILD_FRAMEWORK
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(CONFIG_PATH lib/cmake/TGUI)
vcpkg_copy_pdbs()
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include"
                    "${CURRENT_PACKAGES_DIR}/debug/share")
# The SDK includes the bundled headers even for disabled backends. The
# DejaVuSans notice also covers the font embedded in TGUI/DefaultFont.hpp.
vcpkg_install_copyright(FILE_LIST
    "${SOURCE_PATH}/license.txt"
    "${SOURCE_PATH}/tests/resources/DejaVuSansLicense.txt"
    "${SOURCE_PATH}/include/TGUI/extlibs/Aurora/License.txt"
    "${SOURCE_PATH}/include/TGUI/extlibs/glad/LICENSE"
    "${SOURCE_PATH}/include/TGUI/extlibs/nanosvg/LICENSE.txt"
    "${SOURCE_PATH}/include/TGUI/extlibs/stb/LICENSE"
)
