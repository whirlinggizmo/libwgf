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
    # a network listener (wgf_net.h): the server's side, its wss:// on mbedTLS; on Android too, where a
    # game may serve the others on its network
    if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux" OR ANDROID)
        list(APPEND net_platform_sources src/wgf_net_listener_websocket.c src/wgf_net_listener_webtransport.c)
        set(net_mbedtls ON)
    else()
        list(APPEND net_platform_sources src/wgf_net_listener_none.c)
    endif()
    if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux" OR ANDROID)
        list(APPEND net_platform_sources src/wgf_net_quic.c src/wgf_net_webtransport_native.c)
        set(net_libwtf ON)
    else()
        list(APPEND net_platform_sources src/wgf_net_webtransport_none.c)
    endif()
elseif(WGF_BROWSER)
    set(net_platform_sources src/wgf_net_http_job_web.c src/wgf_net_websocket_web.c src/wgf_net_webtransport_web.c
                             src/wgf_net_listener_none.c)
else()
    set(net_platform_sources src/wgf_net_http_job_web.c src/wgf_net_http_native.c src/wgf_net_http_none.c
                             src/wgf_net_websocket_web.c src/wgf_net_webtransport_none.c src/wgf_net_listener_none.c)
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

# TLS for a WebSocket listener's wss:// (deps/mbedtls, 4.1 LTS): a target of its own which the archive
# collects, compiled with its own default configuration and its warnings, not libwgf's
set(net_mbedtls_dir "${PROJECT_SOURCE_DIR}/deps/mbedtls")
set(net_mbedtls_includes "${net_mbedtls_dir}/include" "${net_mbedtls_dir}/tf-psa-crypto/include"
    "${net_mbedtls_dir}/tf-psa-crypto/drivers/builtin/include" "${CMAKE_CURRENT_SOURCE_DIR}/src/tls"
    "${PROJECT_SOURCE_DIR}/libwgf/core/src")
# libwgf's configuration on mbedTLS's defaults (src/tls/wgf_net_tls_config.h: thread safety), the same in
# every target that includes its headers, as its structures depend on it
set(net_mbedtls_definitions "TF_PSA_CRYPTO_USER_CONFIG_FILE=\"wgf_net_tls_config.h\"")
if(net_mbedtls)
    file(GLOB mbedtls_sources CONFIGURE_DEPENDS "${net_mbedtls_dir}/library/*.c"
         "${net_mbedtls_dir}/tf-psa-crypto/core/*.c" "${net_mbedtls_dir}/tf-psa-crypto/drivers/builtin/src/*.c"
         "${net_mbedtls_dir}/tf-psa-crypto/platform/*.c" "${net_mbedtls_dir}/tf-psa-crypto/utilities/*.c"
         "${net_mbedtls_dir}/tf-psa-crypto/extras/*.c")
    add_library(wgf_net_mbedtls OBJECT ${mbedtls_sources})
    target_include_directories(wgf_net_mbedtls SYSTEM PRIVATE ${net_mbedtls_includes} "${net_mbedtls_dir}/library"
        "${net_mbedtls_dir}/tf-psa-crypto/core" "${net_mbedtls_dir}/tf-psa-crypto/dispatch"
        "${net_mbedtls_dir}/tf-psa-crypto/extras" "${net_mbedtls_dir}/tf-psa-crypto/platform"
        "${net_mbedtls_dir}/tf-psa-crypto/utilities" "${net_mbedtls_dir}/tf-psa-crypto/drivers/builtin/src")
    wgf_target_defaults(wgf_net_mbedtls)
    set_target_properties(wgf_net_mbedtls PROPERTIES C_STANDARD 99 C_VISIBILITY_PRESET hidden)
    target_compile_options(wgf_net_mbedtls PRIVATE "$<IF:$<C_COMPILER_ID:MSVC>,/w,-w>")
    target_compile_definitions(wgf_net_mbedtls PRIVATE ${net_mbedtls_definitions})
    target_link_libraries(wgf PUBLIC wgf_net_mbedtls)
endif()

wgf_layer(net
    SOURCES
        src/wgf_net.c
        src/wgf_net_http.c
        src/wgf_net_websocket.c
        src/wgf_net_webtransport.c
        ${net_platform_sources}
    DEPS
        math core)
if(net_mbedtls)
    target_include_directories(wgf_net SYSTEM PRIVATE ${net_mbedtls_includes})
    target_compile_definitions(wgf_net PRIVATE ${net_mbedtls_definitions})
endif()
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
        wgf_test(net ${test} ACTIVITY)
        set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77)
        if(WIN32)
            target_link_libraries(${test} PRIVATE ws2_32)
        endif()
    endforeach()
    if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux" OR ANDROID)
        # a network listener and libwgf's own clients, in one process
        wgf_test(net wgf_net_listener_test ACTIVITY)
        set_tests_properties(wgf_net_listener_test PROPERTIES SKIP_RETURN_CODE 77)
        target_compile_definitions(wgf_net_listener_test PRIVATE
                                   WGF_NET_TEST_DIR="${WGF_TEST_SOURCE_DIR}/libwgf/net/tests")
        target_include_directories(wgf_net_listener_test SYSTEM PRIVATE ${net_mbedtls_includes}) # its TLS client
        target_compile_definitions(wgf_net_listener_test PRIVATE ${net_mbedtls_definitions})
    endif()
    if(net_libwtf)
        # a client against the echo server in its process, its certificate beside the test; skipped (77)
        # without MsQuic
        wgf_test(net wgf_net_webtransport_test)
        target_sources(wgf_net_webtransport_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/echo/wgf_net_echo.c")
        target_include_directories(wgf_net_webtransport_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/echo")
        set_tests_properties(wgf_net_webtransport_test PROPERTIES SKIP_RETURN_CODE 77)
        target_compile_definitions(wgf_net_webtransport_test PRIVATE WGF_NET_TEST_DIR="${WGF_TEST_SOURCE_DIR}/libwgf/net/tests"
                                   WGF_NET_ECHO_LIBRARY WGF_NET_ECHO_WEBTRANSPORT WTF_STATIC=1
                                   QUIC_API_ENABLE_PREVIEW_FEATURES=1)
        target_include_directories(wgf_net_webtransport_test SYSTEM PRIVATE ${net_libwtf_includes}
                                   "${PROJECT_SOURCE_DIR}/deps/libwtf/src")
    endif()
endif()

# wgf-echo (echo/wgf_net_echo.c), the test server, made on the network layer's shared library, as a
# server in another language is: a native variant's, staged in bin/<os>-<cpu>/ as wgf-pack-shader is, for
# libwgf's checks (tools/check_features.py) and a binding's or a game's own; with the library beside it
# (found there: $ORIGIN), the test certificate, and MsQuic, which tools/stage_variant.py places there. It
# prints the certificate's hash with libwtf's cert.c, compiled into it. Built into the WebTransport test too.
if(wgf_tools_platform)
    add_executable(wgf_net_echo echo/wgf_net_echo.c)
    set_target_properties(wgf_net_echo PROPERTIES OUTPUT_NAME wgf-echo INSTALL_RPATH "$ORIGIN")
    target_link_libraries(wgf_net_echo PRIVATE wgf_net_shared)
    target_compile_definitions(wgf_net_echo PRIVATE WGF_ECHO_VERSION="${PROJECT_VERSION}")
    wgf_target_defaults(wgf_net_echo)
    if(MINGW)
        target_link_options(wgf_net_echo PRIVATE -static) # no MinGW runtime DLLs to carry beside it
    endif()
    if(net_libwtf)
        target_sources(wgf_net_echo PRIVATE "${PROJECT_SOURCE_DIR}/deps/libwtf/src/cert.c")
        target_compile_definitions(wgf_net_echo PRIVATE WGF_NET_ECHO_WEBTRANSPORT WTF_STATIC=1
                                   QUIC_API_ENABLE_PREVIEW_FEATURES=1)
        target_include_directories(wgf_net_echo SYSTEM PRIVATE ${net_libwtf_includes}
                                   "${PROJECT_SOURCE_DIR}/deps/libwtf/src") # cert.h: the certificate's hash
        set_source_files_properties("${PROJECT_SOURCE_DIR}/deps/libwtf/src/cert.c" TARGET_DIRECTORY wgf_net_echo
                                    PROPERTIES COMPILE_OPTIONS "$<IF:$<C_COMPILER_ID:MSVC>,/w,-w>")
    endif()
    install(TARGETS wgf_net_echo RUNTIME DESTINATION bin/${wgf_tools_platform})
    install(FILES tests/wgf_net_webtransport_test_cert.pem DESTINATION bin/${wgf_tools_platform} RENAME wgf-echo-cert.pem)
    install(FILES tests/wgf_net_webtransport_test_key.pem DESTINATION bin/${wgf_tools_platform} RENAME wgf-echo-key.pem)
endif()

# The network layer as a library of its own, shared and static, for a program that doesn't run libwgf's
# frame, a server's or a client's (wgf_net_update advances the clients): libwgf-net.so and .a
# (wgf-net.dll, its import library, and libwgf-net.a with MinGW; wgf-net-static.lib with MSVC, as
# wgf-net.lib is the DLL's import library). Another language reaches the shared one through its FFI; a C
# program links either. math's, core's, and net's sources are compiled again for each (position-independent for the
# shared one, which exports the public calls alone: WGF_API is Windows's dllexport with WGF_API_EXPORT);
# mbedTLS and libwtf are linked in. Staged beside libwgf.a, and the shared one beside wgf-echo, which
# uses it.
if(wgf_tools_platform)
    set(net_sources)
    foreach(layer math core net)
        get_target_property(layer_sources wgf_${layer} SOURCES)
        get_target_property(layer_dir wgf_${layer} SOURCE_DIR)
        foreach(source IN LISTS layer_sources)
            if(IS_ABSOLUTE "${source}")
                list(APPEND net_sources "${source}")
            else()
                list(APPEND net_sources "${layer_dir}/${source}")
            endif()
        endforeach()
    endforeach()
    foreach(objects wgf_net_mbedtls wgf_net_libwtf)
        if(TARGET ${objects})
            set_target_properties(${objects} PROPERTIES POSITION_INDEPENDENT_CODE ON)
        endif()
    endforeach()
    find_package(Threads REQUIRED)
    set(net_lib_dir "lib/${wgf_platform}/$<LOWER_CASE:$<CONFIG>>${wgf_variant_suffix}")
    foreach(kind SHARED STATIC)
        string(TOLOWER ${kind} lower)
        set(target wgf_net_${lower})
        add_library(${target} ${kind} ${net_sources})
        set_target_properties(${target} PROPERTIES OUTPUT_NAME wgf-net)
        if(kind STREQUAL "SHARED" AND WIN32)
            set_target_properties(${target} PROPERTIES PREFIX "")
        elseif(kind STREQUAL "STATIC" AND MSVC)
            set_target_properties(${target} PROPERTIES OUTPUT_NAME wgf-net-static)
        endif()
        foreach(layer math core net)
            target_include_directories(${target} PRIVATE $<TARGET_PROPERTY:wgf_${layer},INCLUDE_DIRECTORIES>)
            target_compile_definitions(${target} PRIVATE $<TARGET_PROPERTY:wgf_${layer},COMPILE_DEFINITIONS>)
        endforeach()
        if(kind STREQUAL "SHARED")
            target_compile_definitions(${target} PRIVATE WGF_API_EXPORT)
        endif()
        # third-party headers as the layers have them, system's: their warnings not libwgf's (an -I of one
        # is ignored)
        target_include_directories(${target} SYSTEM PRIVATE ${net_mbedtls_includes} ${net_libwtf_includes}
                                   "${PROJECT_SOURCE_DIR}/deps/sokol" "${PROJECT_SOURCE_DIR}/deps/cjson")
        target_include_directories(${target} INTERFACE "${PROJECT_SOURCE_DIR}/include"
                                   "${PROJECT_SOURCE_DIR}/libwgf/core/include" "${PROJECT_SOURCE_DIR}/libwgf/net/include")
        wgf_target_defaults(${target})
        foreach(objects wgf_net_mbedtls wgf_net_libwtf)
            if(TARGET ${objects})
                target_link_libraries(${target} PRIVATE ${objects})
            endif()
        endforeach()
        if(WIN32)
            target_link_libraries(${target} PUBLIC winhttp ws2_32 secur32 crypt32 bcrypt iphlpapi Threads::Threads)
        else()
            target_link_libraries(${target} PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)
        endif()
        install(TARGETS ${target} LIBRARY DESTINATION "${net_lib_dir}" RUNTIME DESTINATION "${net_lib_dir}"
                ARCHIVE DESTINATION "${net_lib_dir}")
    endforeach()
    if(MINGW)
        target_link_options(wgf_net_shared PRIVATE -static) # no MinGW runtime DLLs to carry beside it
    endif()
    # beside wgf-echo, which loads it from its own folder
    install(FILES $<TARGET_FILE:wgf_net_shared> DESTINATION bin/${wgf_tools_platform})
endif()
