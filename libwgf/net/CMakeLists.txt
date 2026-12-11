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
elseif(WGF_BROWSER)
    set(net_platform_sources src/wgf_net_http_job_web.c src/wgf_net_websocket_web.c)
else()
    set(net_platform_sources src/wgf_net_http_job_web.c src/wgf_net_http_native.c src/wgf_net_http_none.c
                             src/wgf_net_websocket_web.c)
endif()

wgf_layer(net
    SOURCES
        src/wgf_net_http.c
        src/wgf_net_websocket.c
        ${net_platform_sources}
    DEPS
        math core)
if(WIN32)
    target_link_libraries(wgf_net PUBLIC winhttp ws2_32 secur32 crypt32 bcrypt)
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
endif()
