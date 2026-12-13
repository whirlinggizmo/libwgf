# wgf_app(<name> SOURCES <source>... [ASSETS <dir>] [ANDROID_ID <id>] [ANDROID_LABEL <text>]
#         [ANDROID_ORIENTATION any|landscape|portrait] [ANDROID_HTTP allow|refuse] [ANDROID_VERSION_CODE <n>]
#         [ANDROID_VERSION_NAME <text>] [ANDROID_KEYSTORE <path> ANDROID_KEY_ALIAS <alias>]):
#         an application on libwgf in C, outside libwgf,
# built against the libwgf this file is staged in, $WGF_HOME/cmake/: an unpacked release of
# libwgf, or a checkout's dist/ (tools/stage_variant.py stages it). A project includes it once
# and calls wgf_app; `wgf new --lang c` creates one (templates/c/CMakeLists.txt, which reads
# WGF_HOME). A binding for another language, in its own repository, can pass it the C it generates.
#
# - ASSETS: the application's files, copied beside it at each build (natively <build>/assets, on the
#   web <build>/<name>/assets), so wgf_asset_set_host("assets") finds them everywhere.
# - The vendored code's notices (THIRD_PARTY_NOTICES.md), which an application ships, are copied
#   beside it at each build as libwgf-THIRD_PARTY_NOTICES.md.
# - On the desktop an application that makes a WebTransport session has MsQuic copied beside it at
#   each build (wgf_msquic.cmake), and on Android packed into its APK (wgf_apk.cmake).
# - On the web (emcmake) the application is <build>/<name>/<name>.js and .wasm, beside its page:
#   the app's web/index.html, written once from libwgf's (web/page.html) when it doesn't have one, and
#   the app's own from then on.
# - On Android (this folder's android.cmake as the toolchain) the application is lib<name>.so, a
#   shared library, packed with its ASSETS as <build>/<name>.apk at each build; the target
#   <name>_start installs and starts it on the device adb sees (wgf_apk.cmake). ANDROID_ID is its
#   id there (default org.libwgf.<name>: set your own before it ships), ANDROID_LABEL its name on
#   the launcher (default <name>), and ANDROID_ORIENTATION the screen's turns it allows (default any).
#   ANDROID_HTTP is whether it downloads from an http URL there (default allow; refuse: https alone).
#   ANDROID_VERSION_CODE and _NAME are its version (default 1 and 1.0). With ANDROID_KEYSTORE and
#   ANDROID_KEY_ALIAS it is signed with that release key, its passwords read from the environment
#   (WGF_APK_STORE_PASSWORD, and WGF_APK_KEY_PASSWORD where the key's differs), and not debuggable;
#   without them, with a debug key (wgf_apk.cmake). Where they aren't given, the cache variables
#   WGF_ANDROID_KEYSTORE and WGF_ANDROID_KEY_ALIAS are read, so a release key is named at configure
#   (cmake -DWGF_ANDROID_KEYSTORE=... -DWGF_ANDROID_KEY_ALIAS=...) and kept out of the application's
#   files.
#
# The variant is the build's own, in lib/<platform>/<variant>/: the compiler picks the platform
# (native, or the web under emcmake), CMAKE_BUILD_TYPE the configuration (release for Release,
# else debug), and WGF_HEADLESS (no window or GPU) adds -headless.
#
# wgf_link_libwgf(<target>) links a target to that variant with what libwgf requires from the
# system: wgf_app's, and every C example's (examples/c/wgf_example.cmake).
#
# Set for whoever includes this, and kept as they are named:
#   wgf_home   the libwgf this file is staged in ($WGF_HOME)
#   wgf_lib    the variant's folder, $WGF_HOME/lib/<platform>/<variant>/ (its archive, and on the
#              web its full host)
#   wgf_page   the page a web application is shown in, $WGF_HOME/web/page.html

get_filename_component(wgf_home "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(wgf_page "${wgf_home}/web/page.html")
include("${CMAKE_CURRENT_LIST_DIR}/wgf_variant.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/wgf_apk.cmake")
option(WGF_HEADLESS "Link the headless variant: no window or GPU" OFF)
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(wgf_variant release)
else()
    set(wgf_variant debug)
endif()
if(WGF_HEADLESS)
    string(APPEND wgf_variant -headless)
endif()
set(wgf_lib "${wgf_home}/lib/${wgf_platform}/${wgf_variant}")

# MSVC: the static release runtime, as libwgf's own builds use in every configuration (its
# CMakeLists.txt explains why)
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)

# net's on Windows, as libwgf/net/CMakeLists.txt links them: winhttp (asset's downloads, requests),
# Winsock and Schannel (a WebSocket's stream; WebTransport's sockets), bcrypt (libwtf's random numbers)
set(wgf_windows_net winhttp ws2_32 secur32 crypt32 bcrypt iphlpapi)

function(wgf_link_libwgf target)
    set(archive "${wgf_lib}/${CMAKE_STATIC_LIBRARY_PREFIX}wgf${CMAKE_STATIC_LIBRARY_SUFFIX}")
    if(NOT EXISTS "${archive}")
        message(FATAL_ERROR "${target}: no libwgf ${wgf_platform}-${wgf_variant} in ${wgf_home} (no ${archive}); "
                            "from a checkout, tools/stage_variant.py ${wgf_platform}-${wgf_variant} stages it")
    endif()
    set_target_properties(${target} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
    target_include_directories(${target} PRIVATE "${wgf_home}/include")
    target_link_libraries(${target} PRIVATE "${archive}")
    # no multiply and add fused into one rounding, as the library is built: a simulation the
    # same to the bit on ARM64 (Android, Apple) as on x86 and the web
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -ffp-contract=off)
    endif()
    # the library's sections that the application doesn't reach are dropped at a release link (libwgf
    # is compiled natively with a section a function: its CMakeLists.txt); they are dropped by MSVC's
    # release link itself (/OPT:REF), and always by the web's linker
    if(APPLE)
        target_link_options(${target} PRIVATE $<$<CONFIG:Release>:-Wl,-dead_strip>)
    elseif(NOT MSVC AND NOT EMSCRIPTEN)
        target_link_options(${target} PRIVATE $<$<CONFIG:Release>:-Wl,--gc-sections>)
    endif()
    if(EMSCRIPTEN)
        target_compile_options(${target} PRIVATE -msimd128) # wasm SIMD, as the library is built with
        target_link_options(${target} PRIVATE -msimd128 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
                                              -sALLOW_MEMORY_GROWTH=1
                                              -sSTACK_SIZE=524288) # physics3d's Jolt (libwgf/physics3d/CMakeLists.txt)
        # a release page, as wgrender's: Closure minifies the JS, and only a browser's
        # environments (a page, a worker) are retained; linked with link-time optimization, as the
        # release library is compiled for
        target_link_options(${target} PRIVATE $<$<CONFIG:Release>:--closure=1 -sENVIRONMENT=web,worker -flto>)
    elseif(ANDROID AND WGF_HEADLESS)
        target_link_libraries(${target} PRIVATE android log m)
    elseif(ANDROID)
        # sokol_app's activity, EGL, OpenGL ES 3, and audio's device (AAudio); the activity's start
        # (ANativeActivity_onCreate) kept, as nothing in the application references it
        target_link_libraries(${target} PRIVATE android EGL GLESv3 aaudio log m) # android: its APK's files too
        target_link_options(${target} PRIVATE -u ANativeActivity_onCreate)
    elseif(WGF_HEADLESS)
        find_package(Threads REQUIRED)
        target_link_libraries(${target} PRIVATE Threads::Threads ${CMAKE_DL_LIBS} $<$<NOT:$<PLATFORM_ID:Windows>>:m>
                                                $<$<PLATFORM_ID:Windows>:${wgf_windows_net}>)
    elseif(WIN32)
        # audio's device: WASAPI, which MSVC links by pragma and MinGW through ole32
        target_link_libraries(${target} PRIVATE kernel32 user32 shell32 gdi32 opengl32 ${wgf_windows_net}
                                                $<$<BOOL:${MINGW}>:ole32>)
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

# wgf_add_application(<name> <source>...): the application's target: an executable, or on Android
# (with a window) lib<name>.so, which an APK's activity loads (wgf_apk.cmake packs it)
function(wgf_add_application name)
    if(ANDROID AND NOT WGF_HEADLESS)
        add_library(${name} SHARED ${ARGN})
    else()
        add_executable(${name} ${ARGN})
    endif()
endfunction()

function(wgf_app name)
    set(one ASSETS ANDROID_ID ANDROID_LABEL ANDROID_ORIENTATION ANDROID_HTTP ANDROID_VERSION_CODE ANDROID_VERSION_NAME
            ANDROID_KEYSTORE ANDROID_KEY_ALIAS)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "${one}" "SOURCES")
    if(NOT arg_SOURCES)
        message(FATAL_ERROR "wgf_app(${name}): no SOURCES")
    endif()
    set(sources)
    foreach(source IN LISTS arg_SOURCES)
        get_filename_component(path "${source}" ABSOLUTE)
        list(APPEND sources "${path}")
    endforeach()
    wgf_add_application(${name} ${sources})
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
    # the vendored code's notices, which an application ships (THIRD_PARTY_NOTICES.md explains why),
    # copied beside it at each build, as wgf export copies them into a JS game's
    add_custom_target(${name}_notices ALL
                      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${wgf_home}/THIRD_PARTY_NOTICES.md"
                              "${beside}/libwgf-THIRD_PARTY_NOTICES.md"
                      VERBATIM)
    add_dependencies(${name}_notices ${name})
    if(NOT EMSCRIPTEN AND NOT ANDROID)
        if(WIN32)
            set(msquic "${wgf_lib}/msquic.dll")
        else()
            set(msquic "${wgf_lib}/libmsquic.so")
        endif()
        add_custom_command(TARGET ${name} POST_BUILD
                           COMMAND "${CMAKE_COMMAND}" "-DWGF_MSQUIC_APP=$<TARGET_FILE:${name}>"
                                   "-DWGF_MSQUIC_LIBRARY=${msquic}"
                                   -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/wgf_msquic.cmake"
                           VERBATIM)
    endif()
    if(arg_ASSETS)
        get_filename_component(assets "${arg_ASSETS}" ABSOLUTE)
        add_custom_target(${name}_assets ALL
                          COMMAND "${CMAKE_COMMAND}" -E copy_directory "${assets}" "${beside}/assets"
                          VERBATIM)
        add_dependencies(${name}_assets ${name})
    endif()
    if(ANDROID AND NOT WGF_HEADLESS)
        if(NOT arg_ANDROID_KEYSTORE AND WGF_ANDROID_KEYSTORE)
            set(arg_ANDROID_KEYSTORE "${WGF_ANDROID_KEYSTORE}")
            set(arg_ANDROID_KEY_ALIAS "${WGF_ANDROID_KEY_ALIAS}")
        endif()
        wgf_apk(${name} ID "${arg_ANDROID_ID}" LABEL "${arg_ANDROID_LABEL}" ASSETS "${arg_ASSETS}"
                ORIENTATION "${arg_ANDROID_ORIENTATION}" HTTP "${arg_ANDROID_HTTP}"
                VERSION_CODE "${arg_ANDROID_VERSION_CODE}"
                VERSION_NAME "${arg_ANDROID_VERSION_NAME}" KEYSTORE "${arg_ANDROID_KEYSTORE}"
                KEY_ALIAS "${arg_ANDROID_KEY_ALIAS}")
    endif()
endfunction()
