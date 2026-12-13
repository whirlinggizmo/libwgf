# net: the network (docs/ARCHITECTURE.md). The system's HTTP client, one file a system, which
# asset's downloads and wgf_http.h's requests are made through: WinHTTP, Android's through JNI,
# Linux's libcurl loaded at run time, or none yet. WebSockets are the protocol itself over a
# stream: Winsock's with Schannel's encryption, libcurl's, or Java's on Android. On the web the browser's of each; a web build
# that runs under node has asset's native downloader, without a client.
if(NOT EMSCRIPTEN)
    set(net_platform_sources src/wgf_net_http_job_native.c src/wgf_net_http_native.c src/wgf_net_websocket_key.c
                             src/wgf_net_websocket_native.c)
    if(WIN32)
        list(APPEND net_platform_sources src/wgf_net_http_winhttp.c src/wgf_net_stream_schannel.c
             src/wgf_net_websocket_stream.c)
    elseif(ANDROID)
        list(APPEND net_platform_sources src/wgf_net_http_android.c src/wgf_net_stream_android.c
             src/wgf_net_stream_random.c src/wgf_net_websocket_stream.c)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND net_platform_sources src/wgf_net_http_curl.c src/wgf_net_stream_curl.c src/wgf_net_stream_random.c
             src/wgf_net_websocket_stream.c)
    else()
        list(APPEND net_platform_sources src/wgf_net_http_none.c src/wgf_net_websocket_none.c)
    endif()
    # not yet with mingw (MsQuic's headers require MSVC's annotations) or on Android (libwtf calls
    # getrandom, past libwgf's API level)
    if(MSVC OR (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID))
        list(APPEND net_platform_sources src/wgf_net_quic.c src/wgf_net_webtransport_native.c)
        set(net_libwtf ON)
    else()
        list(APPEND net_platform_sources src/wgf_net_webtransport_none.c)
    endif()
elseif(WGF_BROWSER)
    set(net_platform_sources src/wgf_net_http_job_web.c src/wgf_net_websocket_web.c src/wgf_net_webtransport_web.c)
else()
    set(net_platform_sources src/wgf_net_http_job_web.c src/wgf_net_http_native.c src/wgf_net_http_none.c
                             src/wgf_net_websocket_web.c src/wgf_net_webtransport_none.c)
endif()

# WebTransport natively: libwtf (deps/libwtf), a target of its own which the archive collects, with
# its warnings not libwgf's; MsQuic's headers alone (deps/msquic), MsQuic itself loaded at run time
# (wgf_net_quic.c)
set(net_libwtf_includes "${PROJECT_SOURCE_DIR}/deps/libwtf/include" "${PROJECT_SOURCE_DIR}/deps/msquic")
if(net_libwtf)
    file(GLOB libwtf_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/deps/libwtf/src/*.c")
    add_library(wgf_net_libwtf OBJECT ${libwtf_sources}
                "${PROJECT_SOURCE_DIR}/deps/libwtf/deps/ls-qpack/lsqpack.c"
                "${PROJECT_SOURCE_DIR}/deps/libwtf/deps/tinycthreads/tinycthread.c"
                "${PROJECT_SOURCE_DIR}/deps/libwtf/deps/xxhash/xxhash.c")
    target_include_directories(wgf_net_libwtf SYSTEM PRIVATE ${net_libwtf_includes}
        "${PROJECT_SOURCE_DIR}/deps/libwtf/src" "${PROJECT_SOURCE_DIR}/deps/libwtf/deps/ls-qpack"
        "${PROJECT_SOURCE_DIR}/deps/libwtf/deps/tinycthreads" "${PROJECT_SOURCE_DIR}/deps/libwtf/deps/verstable"
        "${PROJECT_SOURCE_DIR}/deps/libwtf/deps/xxhash")
    if(WIN32) # sys/queue.h for ls-qpack
        target_include_directories(wgf_net_libwtf SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/deps/libwtf/wincompat")
    endif()
    wgf_target_defaults(wgf_net_libwtf)
    set_target_properties(wgf_net_libwtf PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS ON
                                                   C_VISIBILITY_PRESET hidden)
    target_compile_definitions(wgf_net_libwtf PRIVATE QUIC_API_ENABLE_PREVIEW_FEATURES=1 WTF_STATIC=1
                               $<$<BOOL:${WIN32}>:WIN32_LEAN_AND_MEAN>)
    target_compile_options(wgf_net_libwtf PRIVATE "$<IF:$<C_COMPILER_ID:MSVC>,/experimental:c11atomics;/w,-w>")
    target_link_libraries(wgf PUBLIC wgf_net_libwtf)
endif()

wgf_layer(net
    SOURCES
        src/wgf_net_http.c
        src/wgf_net_websocket.c
        src/wgf_net_webtransport.c
        ${net_platform_sources}
    DEPS
        math core)
if(net_libwtf)
    target_include_directories(wgf_net SYSTEM PRIVATE ${net_libwtf_includes})
    target_compile_definitions(wgf_net PRIVATE QUIC_API_ENABLE_PREVIEW_FEATURES=1 WTF_STATIC=1)
endif()
if(WIN32)
    target_link_libraries(wgf_net PUBLIC winhttp ws2_32 secur32 crypt32 bcrypt iphlpapi)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(wgf_net PUBLIC ${CMAKE_DL_LIBS})
endif()

if(WGF_TESTS AND NOT EMSCRIPTEN)
    # against a server of the test's own on this machine; skipped (77) where the system doesn't
    # have a client
    foreach(test wgf_net_http_test wgf_net_websocket_test)
        wgf_test(net ${test})
        set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77)
        if(WIN32)
            target_link_libraries(${test} PRIVATE ws2_32)
        endif()
    endforeach()
    # the echo server (tests/wgf_net_echo.c): WebSocket, and WebTransport where libwtf is built; its own
    # program for the browser's checks (tools/check_features.py), and in the WebTransport test's process
    add_executable(wgf_net_echo "${CMAKE_CURRENT_SOURCE_DIR}/tests/wgf_net_echo.c")
    set_target_properties(wgf_net_echo PROPERTIES WGF_TEST ON)
    target_link_libraries(wgf_net_echo PRIVATE wgf wgf_net_priv)
    wgf_target_defaults(wgf_net_echo)
    if(WIN32)
        target_link_libraries(wgf_net_echo PRIVATE ws2_32)
    endif()
    if(net_libwtf)
        target_compile_definitions(wgf_net_echo PRIVATE WGF_NET_ECHO_WEBTRANSPORT WTF_STATIC=1
                                   QUIC_API_ENABLE_PREVIEW_FEATURES=1)
        target_include_directories(wgf_net_echo SYSTEM PRIVATE ${net_libwtf_includes})
        # a client against the echo server in its process, its certificate beside the test; skipped (77)
        # without MsQuic
        wgf_test(net wgf_net_webtransport_test)
        target_sources(wgf_net_webtransport_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests/wgf_net_echo.c")
        set_tests_properties(wgf_net_webtransport_test PROPERTIES SKIP_RETURN_CODE 77)
        target_compile_definitions(wgf_net_webtransport_test PRIVATE WGF_NET_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests"
                                   WGF_NET_ECHO_LIBRARY WGF_NET_ECHO_WEBTRANSPORT WTF_STATIC=1
                                   QUIC_API_ENABLE_PREVIEW_FEATURES=1)
        target_include_directories(wgf_net_webtransport_test SYSTEM PRIVATE ${net_libwtf_includes})
    endif()
endif()
