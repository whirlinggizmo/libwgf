cmake_minimum_required(VERSION 3.21)

# The wasm32 presets set WGF_WEB: Emscripten's toolchain, from $EMSDK or else the emcc
# on PATH (as emsdk_env or an installed Emscripten places it), so a preset doesn't name a path.
if(WGF_WEB AND NOT CMAKE_TOOLCHAIN_FILE)
    if(DEFINED ENV{EMSDK})
        set(emscripten "$ENV{EMSDK}/upstream/emscripten")
    else()
        find_program(WGF_EMCC NAMES emcc emcc.bat)
        if(NOT WGF_EMCC)
            message(FATAL_ERROR "libwgf: a wasm32 preset requires Emscripten: no EMSDK, and no emcc on PATH")
        endif()
        file(REAL_PATH "${WGF_EMCC}" emcc)
        get_filename_component(emscripten "${emcc}" DIRECTORY)
    endif()
    set(CMAKE_TOOLCHAIN_FILE "${emscripten}/cmake/Modules/Platform/Emscripten.cmake")
endif()

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" WGF_VERSION LIMIT_COUNT 1)
project(libwgf VERSION ${WGF_VERSION} LANGUAGES C CXX) # C++ in physics3d alone (Jolt)
# MSVC: the static release runtime (/MT) in every configuration, the one a binding's native
# applications commonly link (-MT): a debug build's C++ (Jolt's) calls the debug runtime's own
# (_CrtDbgReport), and C++ of two runtimes in one application doesn't link (LNK2038), where
# libwgf's C alone got by on either. A debug build retains its debug information and isn't
# optimized; it loses the debug heap.
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)

# The web builds use exactly the Emscripten cmake/emscripten-version.txt pins: its
# patch releases change behavior and output within a series, so a size means something
# only from the same compiler. LIBWGF_EMSCRIPTEN_VERSION=<version> allows that one
# instead, on purpose, reported at every configure.
if(EMSCRIPTEN)
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/emscripten-version.txt" WGF_EMSCRIPTEN_PINNED LIMIT_COUNT 1)
    if(DEFINED ENV{LIBWGF_EMSCRIPTEN_VERSION} AND NOT "$ENV{LIBWGF_EMSCRIPTEN_VERSION}" STREQUAL "")
        set(wanted "$ENV{LIBWGF_EMSCRIPTEN_VERSION}")
        message(STATUS "libwgf: Emscripten ${wanted} from LIBWGF_EMSCRIPTEN_VERSION (not the pinned ${WGF_EMSCRIPTEN_PINNED})")
    else()
        set(wanted "${WGF_EMSCRIPTEN_PINNED}")
    endif()
    if(NOT EMSCRIPTEN_VERSION STREQUAL wanted)
        message(FATAL_ERROR "libwgf: Emscripten is ${EMSCRIPTEN_VERSION}, not ${wanted} (cmake/emscripten-version.txt): "
                            "`emsdk install ${wanted} && emsdk activate ${wanted}`, or set LIBWGF_EMSCRIPTEN_VERSION "
                            "to use ${EMSCRIPTEN_VERSION} on purpose")
    endif()
endif()

option(WGF_TESTS "Build the tests" ${PROJECT_IS_TOP_LEVEL})
option(WGF_WERROR "Warnings are errors" ${PROJECT_IS_TOP_LEVEL})
set(WGF_SANITIZE "" CACHE STRING "thread, address, or undefined: the library and tests built with it")
option(WGF_HEADLESS "No window or GPU: gfx on sokol's dummy backend, for tests and servers anywhere" OFF)
# Trigonometry (wgf_trig.h, docs/ARCHITECTURE.md's "Trigonometry"). The simulation's is
# libwgf's own, the same bits on every target, unless WGF_STANDARD_TRIG makes all of it the C
# library's (helix's helix-math-standard-trig): faster natively, its last bit the target's.
# Drawing's, which isn't read back, is libwgf's own where WGF_EXACT_DRAW_TRIG is on: by
# default on the web, where it is as fast and a page then doesn't carry C library trigonometry
# (4 KB of gzip), and not natively, where glibc's is five times as fast.
option(WGF_STANDARD_TRIG "wgf_trig.h's calls are the C library's: faster natively, not the same bits on every target" OFF)
if(EMSCRIPTEN)
    option(WGF_EXACT_DRAW_TRIG "Drawing uses libwgf's own trigonometry, not the C library's" ON)
else()
    option(WGF_EXACT_DRAW_TRIG "Drawing uses libwgf's own trigonometry, not the C library's" OFF)
endif()

include(GNUInstallDirs)
include(cmake/wgf_library.cmake)
include(cmake/wgf_variant.cmake) # the variant's names: where staging places what it produces

if(WGF_TESTS)
    enable_testing()
endif()

# sokol's graphics backend, one for the whole library: the dummy one (no GPU) in a
# headless build, WebGL2 on the web, OpenGL ES 3 on Android, OpenGL core on the desktop.
# Every layer is compiled with it, as are the tests.
# Its trace hooks too: gfx counts the frame's draws and triangles, and the GPU's bytes, by them
# (wgf_render_get_draw_calls).
add_compile_definitions(SOKOL_TRACE_HOOKS)
# No multiply and add fused into one rounding, in any of libwgf's code or its tests: clang fuses
# them by default where the CPU has the instruction (ARM64: Android, Apple), and x86 and the web
# don't, so a simulation's bits would differ by target (CONVENTIONS.md, "Code").
if(NOT MSVC)
    add_compile_options(-ffp-contract=off)
endif()
# Natively, each function and each piece of data is compiled into a section of its own, so the
# sections an application doesn't reach are dropped at its release link (cmake/wgf_app.cmake's
# wgf_link_libwgf: --gc-sections, -dead_strip on Apple, MSVC's /OPT:REF). Without them, every
# function of each file used was kept in a native application: the C template's code was 1.72 MB,
# and is 0.77 MB with them. On the web, unreached functions are dropped by the linker without them.
if(MSVC)
    add_compile_options(/Gy /Gw)
elseif(NOT EMSCRIPTEN)
    add_compile_options(-ffunction-sections -fdata-sections)
endif()
if(WGF_STANDARD_TRIG)
    add_compile_definitions(WGF_PRIV_STANDARD_TRIG)
endif()
if(WGF_EXACT_DRAW_TRIG AND NOT WGF_STANDARD_TRIG)
    add_compile_definitions(WGF_PRIV_EXACT_DRAW_TRIG)
endif()
# A release web build is compiled for link-time optimization (docs/HISTORY.md, "Link-time
# optimization for release pages"), its cold files for size (cmake/wgf_library.cmake's
# WGF_SIZE_SOURCES): its pages 2 to 13% faster and most applications smaller, for an application's
# link taking 1 to 6 s longer. The archive then contains LLVM bitcode, which only the pinned
# Emscripten links. Native builds and debug web builds are compiled as before.
if(EMSCRIPTEN AND CMAKE_BUILD_TYPE STREQUAL "Release")
    add_compile_options(-flto)
    add_link_options(-flto)
endif()
# Every web build's C uses wasm SIMD (docs/HISTORY.md, "Wasm SIMD"): a page 8 to 9% faster,
# for a browser of 2023 or later (Safari 16.4, Chrome 91, Firefox 89). Not the C++: with it,
# Jolt selects its SSE code, which requires more than the flag.
if(EMSCRIPTEN)
    add_compile_options($<$<COMPILE_LANGUAGE:C>:-msimd128>)
    add_link_options(-msimd128)
endif()
if(WGF_HEADLESS)
    add_compile_definitions(SOKOL_DUMMY_BACKEND)
elseif(EMSCRIPTEN OR ANDROID)
    add_compile_definitions(SOKOL_GLES3)
else()
    add_compile_definitions(SOKOL_GLCORE)
endif()

# One library, built in layers (cmake/wgf_library.cmake): each adds its objects here.
# A page in a browser: the web without WGF_HEADLESS. A headless web build doesn't have a canvas,
# Web Audio, or fetch; it runs under node (the binding's tests), and selects the
# native mixer (no device) and the native asset layer (files in the wasm's own storage).
if(EMSCRIPTEN AND NOT WGF_HEADLESS)
    set(WGF_BROWSER ON)
    add_compile_definitions(WGF_PRIV_BROWSER) # a platform file's own test, never a shared file's
else()
    set(WGF_BROWSER OFF)
endif()

add_library(wgf STATIC)
add_library(wgf::wgf ALIAS wgf)
target_include_directories(wgf PUBLIC $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
                                      $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
add_subdirectory(libwgf/math)
add_subdirectory(libwgf/core)
add_subdirectory(libwgf/platform)
add_subdirectory(libwgf/net)
add_subdirectory(libwgf/asset)
add_subdirectory(libwgf/gfx)
add_subdirectory(libwgf/audio)
add_subdirectory(libwgf/ecs)
add_subdirectory(libwgf/physics2d)
add_subdirectory(libwgf/physics3d)
add_subdirectory(libwgf/ui)
add_subdirectory(libwgf/app)
wgf_compile_for_size(core platform net asset gfx audio ecs physics2d physics3d ui app)
# Staged into one tree, as a release of libwgf is laid out (BUILDING.md, "What staging makes"):
# the library by variant, lib/<platform>/<variant>/; everything else the same for every variant.
install(TARGETS wgf ARCHIVE DESTINATION "lib/${wgf_platform}/$<LOWER_CASE:$<CONFIG>>${wgf_variant_suffix}")
install(FILES include/wgf_api.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
# libwgf's license and the vendored code's (an application built with it ships
# THIRD_PARTY_NOTICES.md, which explains why), its version, and the public API as JSON
# (tools/apijson.py), for a binding's generator
install(FILES LICENSE THIRD_PARTY_NOTICES.md VERSION bindings/libwgf-api.json DESTINATION .)
# the page a web application is shown in (@WGF_EXAMPLE@ its name)
install(FILES examples/c/wgf_page.html DESTINATION web RENAME page.html)
# the CMake a C application on libwgf builds with (wgf_app, wgf_link_libwgf), and Android's toolchain
# and APK packer
install(FILES cmake/wgf_app.cmake cmake/wgf_variant.cmake cmake/wgf_apk.cmake cmake/wgf_ship.cmake cmake/emscripten-version.txt
              cmake/android.cmake cmake/android-ndk-version.txt DESTINATION cmake)
# the trim step for an application compiled to JS from another language (tools/trim_host.py), with
# the two modules it imports: what libwgf's own export does, from the staged tree alone; and the APK
# packer's front end (tools/pack_apk.py), for a binding's Android build; and the run watcher
# (tools/watch_run.py, with tools/dumps.py): values over frames from a binding's run, as `wgf watch`
install(FILES tools/trim_host.py tools/hostlink.py tools/jsbinding.py tools/pack_apk.py tools/watch_run.py tools/dumps.py
        DESTINATION tools)
# the JS binding, whole, and its typed layer, with their declarations; a web variant stages the
# full host it runs on in its lib/ (tools/stage_variant.py)
install(FILES bindings/js/wgf.js bindings/js/wgf-typed.js bindings/js/wgf.d.ts bindings/js/wgf-typed.d.ts
        DESTINATION js)

# The public API's shape (tools/check_api.py), and the checker against a header that
# breaks every rule; every tool answers --help and doesn't do anything else
# (tools/check_tools.py). check_api is skipped (77) without a clang, which Emscripten
# brings.
if(WGF_TESTS)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME check_api COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/check_api.py")
        add_test(NAME check_api_self_test
                 COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/check_api.py" --self-test)
        set_tests_properties(check_api check_api_self_test PROPERTIES SKIP_RETURN_CODE 77)
        add_test(NAME check_tools COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/check_tools.py")
        set_tests_properties(check_tools PROPERTIES TIMEOUT 600)
        add_test(NAME check_docs COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/check_docs.py")
        # no line of libwgf's C over 120 columns, and no tabs (CONVENTIONS.md, "Code")
        add_test(NAME check_lines COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/check_lines.py")
        # the examples' model is what its generator produces
        add_test(NAME check_model COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/gen_model.py" --check)
    endif()
endif()
