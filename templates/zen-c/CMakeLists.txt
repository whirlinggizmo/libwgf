# @NAME@, a program on libwgf in Zen C, built against the libwgf `wgf new` made it from
# (WGF_ROOT): its cmake/wgf_app.cmake says how, and what can be set.
cmake_minimum_required(VERSION 3.21)
project(@NAME@ LANGUAGES C)
set(WGF_ROOT "@WGF_ROOT@" CACHE PATH "The libwgf this program builds against")
include("${WGF_ROOT}/cmake/wgf_app.cmake")
wgf_app(@NAME@ SOURCES src/main.zc ASSETS assets)
# main.zc imports app.zc: transpile it again when that changes
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/zc/main.c" APPEND
                   DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/app.zc")

# @NAME@-hotreload: src/app.zc hot reloaded by src/main-hotreload.zc, with zc_reload_host
# from the ZcReload.cmake installed with zc (feat/reload-harness; its HOT_RELOAD.md): that
# part is Zen C's alone, what's libwgf's is here. Desktop x86-64 Linux only.
option(HOT_RELOAD "Build @NAME@-hotreload, which hot reloads src/app.zc" OFF)
if(HOT_RELOAD AND NOT EMSCRIPTEN)
    find_program(wgf_zc_path "${WGF_ZC}" REQUIRED)
    get_filename_component(zc_bin "${wgf_zc_path}" DIRECTORY)
    set(ZENC_CMAKE_DIR "${zc_bin}/../share/zenc/cmake" CACHE PATH "Where zc's ZcReload.cmake is")
    if(NOT EXISTS "${ZENC_CMAKE_DIR}/ZcReload.cmake")
        message(FATAL_ERROR "HOT_RELOAD: no ZcReload.cmake in ${ZENC_CMAKE_DIR}: install zc from feat/reload-harness, or set ZENC_CMAKE_DIR")
    endif()
    include("${ZENC_CMAKE_DIR}/ZcReload.cmake")
    zc_reload_host(@NAME@-hotreload HOST src/main-hotreload.zc MODULE src/app.zc
                   ZC "${wgf_zc_path}" ZC_FLAGS -I "${WGF_OUT}/include" -I "${WGF_ROOT}/bindings/zenc")
    wgf_link_libwgf(@NAME@-hotreload)
    # all of libwgf in the host, for the module to call (it links none of it itself); a link
    # option, so before the objects: the archive wgf_link_libwgf adds after them then adds nothing.
    # Its C++ (RmlUi, Jolt) needs libstdc++ once all of it is in.
    target_link_options(@NAME@-hotreload PRIVATE "LINKER:--whole-archive,${WGF_OUT}/lib/libwgf.a,--no-whole-archive")
    target_link_libraries(@NAME@-hotreload PRIVATE stdc++)
endif()
