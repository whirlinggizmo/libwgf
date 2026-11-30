# wgf_app(<name> SOURCES <source>... [ASSETS <dir>]): a program on libwgf in C or Zen C, outside
# libwgf, built against a staged variant of the libwgf this file belongs to. `wgf new --lang c`
# and `--lang zen-c` make a project that includes this and calls it once.
#
# - A .c source is compiled as it is. A .zc source is transpiled to C by zc first (WGF_ZC), with
#   libwgf's Zen C binding on its import path (`import "wgf.zc";`) and libwgf's headers on its
#   include path.
# - ASSETS: the program's files, copied beside it at each build (natively <build>/assets, on the
#   web <build>/<name>/assets), so wgf_asset_set_host("assets") finds them everywhere.
# - On the web (emcmake) the program is <build>/<name>/<name>.js and .wasm, beside its page:
#   the app's web/index.html, written once from libwgf's (examples/c/wgf_page.html) when it has
#   none, and the app's own from then on.
#
# It is staged with every variant too, as share/wgf/cmake/wgf_app.cmake, for a program or an
# add-on built against a variant alone, with no libwgf checkout: from there, WGF_OUT is that
# variant and the page is the variant's share/wgf/wgf_page.html.
#
# Settings:
#   WGF_OUT       a staged libwgf variant (default: the variant this file is staged in; from a
#                 checkout, its out/<platform>/<debug|release>, by the build type;
#                 tools/stage_variant.py stages one)
#   WGF_HEADLESS  WGF_OUT is a headless variant: no window or GPU (default: whether the variant
#                 this file is staged in is one)
#   WGF_ZC        the zc a .zc source is transpiled by (default: zc on PATH)
#
# wgf_link_libwgf(<target>) links a target to WGF_OUT with what libwgf needs from the system:
# wgf_app's, and every C example's (examples/c/wgf_example.cmake).

get_filename_component(wgf_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../wgf_page.html")  # staged: share/wgf/cmake/ in a variant
    get_filename_component(wgf_staged "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
    set(wgf_page "${CMAKE_CURRENT_LIST_DIR}/../wgf_page.html")
else()
    set(wgf_staged "")
    set(wgf_page "${wgf_root}/examples/c/wgf_page.html")
endif()

if(EMSCRIPTEN)
    set(wgf_platform wasm32)
elseif(WIN32 AND MSVC)
    set(wgf_platform windows-x64-msvc)
elseif(WIN32)
    set(wgf_platform windows-x64-mingw)
else()
    set(wgf_platform linux-x64)
endif()
if(wgf_staged MATCHES "-headless$")
    option(WGF_HEADLESS "WGF_OUT is a headless variant: no window or GPU" ON)
else()
    option(WGF_HEADLESS "WGF_OUT is a headless variant: no window or GPU" OFF)
endif()
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(wgf_variant release)
else()
    set(wgf_variant debug)
endif()
if(WGF_HEADLESS)
    string(APPEND wgf_variant -headless)
endif()
if(wgf_staged)
    set(WGF_OUT "${wgf_staged}" CACHE PATH "A staged libwgf variant")
else()
    set(WGF_OUT "${wgf_root}/out/${wgf_platform}/${wgf_variant}" CACHE PATH "A staged libwgf variant")
endif()
set(WGF_ZC "zc" CACHE FILEPATH "The zc a .zc source is transpiled by")

# MSVC: the static release runtime, as libwgf's own builds use in every configuration (its
# CMakeLists.txt says why)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)

function(wgf_link_libwgf target)
    if(NOT EXISTS "${WGF_OUT}/lib")
        message(FATAL_ERROR "${target}: no staged libwgf in ${WGF_OUT}; run tools/stage_variant.py first")
    endif()
    set_target_properties(${target} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
    target_include_directories(${target} PRIVATE "${WGF_OUT}/include")
    target_link_libraries(${target} PRIVATE "${WGF_OUT}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}wgf${CMAKE_STATIC_LIBRARY_SUFFIX}")
    if(EMSCRIPTEN)
        target_compile_options(${target} PRIVATE -msimd128) # wasm SIMD, as the library is built with
        target_link_options(${target} PRIVATE -msimd128 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
                                              -sALLOW_MEMORY_GROWTH=1
                                              -sSTACK_SIZE=524288) # physics3d's Jolt (libwgf/physics3d/CMakeLists.txt)
        # a release page, as wgrender's: Closure minifies the JS, and only a browser's
        # environments (a page, a worker) are kept; linked with link-time optimization, as the
        # release library is compiled for
        target_link_options(${target} PRIVATE $<$<CONFIG:Release>:--closure=1 -sENVIRONMENT=web,worker -flto>)
    elseif(WGF_HEADLESS)
        find_package(Threads REQUIRED)
        target_link_libraries(${target} PRIVATE Threads::Threads ${CMAKE_DL_LIBS} $<$<NOT:$<PLATFORM_ID:Windows>>:m>)
    elseif(WIN32)
        # audio's device: WASAPI, which MSVC links by pragma and MinGW through ole32
        target_link_libraries(${target} PRIVATE kernel32 user32 shell32 gdi32 opengl32 $<$<BOOL:${MINGW}>:ole32>)
    elseif(APPLE)
        target_link_libraries(${target} PRIVATE "-framework Cocoa" "-framework QuartzCore" "-framework OpenGL"
                                                "-framework AudioToolbox")
    else()
        find_package(X11 REQUIRED)
        find_package(OpenGL REQUIRED)
        find_package(Threads REQUIRED)
        target_link_libraries(${target} PRIVATE X11::X11 X11::Xi X11::Xcursor X11::Xrandr OpenGL::GL Threads::Threads m
                                                asound ${CMAKE_DL_LIBS}) # asound: audio's device
    endif()
endfunction()

function(wgf_app name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "ASSETS" "SOURCES")
    if(NOT arg_SOURCES)
        message(FATAL_ERROR "wgf_app(${name}): no SOURCES")
    endif()
    set(sources)
    foreach(source IN LISTS arg_SOURCES)
        get_filename_component(path "${source}" ABSOLUTE)
        if(path MATCHES "\\.zc$")
            get_filename_component(stem "${source}" NAME_WE)
            set(c "${CMAKE_CURRENT_BINARY_DIR}/zc/${stem}.c")
            add_custom_command(OUTPUT "${c}"
                               COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/zc"
                               COMMAND "${WGF_ZC}" transpile -q -I "${WGF_OUT}/include"
                                       -I "${wgf_root}/bindings/zenc" "${path}" -o "${c}"
                               DEPENDS "${path}" "${wgf_root}/bindings/zenc/wgf.zc"
                               WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                               COMMENT "zc: ${source}"
                               VERBATIM)
            list(APPEND sources "${c}")
        else()
            list(APPEND sources "${path}")
        endif()
    endforeach()
    add_executable(${name} ${sources})
    wgf_link_libwgf(${name})
    if(EMSCRIPTEN)
        set(beside "${CMAKE_CURRENT_BINARY_DIR}/${name}")
        set_target_properties(${name} PROPERTIES SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY "${beside}")
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html")
            set(WGF_EXAMPLE "${name}")
            configure_file("${wgf_page}" "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html" @ONLY)
            message(STATUS "${name}: its page written, web/index.html; it is yours from here")
        endif()
        add_custom_target(${name}_page ALL
                          COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html"
                                  "${beside}/index.html"
                          VERBATIM)
    else()
        set(beside "$<TARGET_FILE_DIR:${name}>")
    endif()
    if(arg_ASSETS)
        get_filename_component(assets "${arg_ASSETS}" ABSOLUTE)
        add_custom_target(${name}_assets ALL
                          COMMAND "${CMAKE_COMMAND}" -E copy_directory "${assets}" "${beside}/assets"
                          VERBATIM)
        add_dependencies(${name}_assets ${name})
    endif()
endfunction()
