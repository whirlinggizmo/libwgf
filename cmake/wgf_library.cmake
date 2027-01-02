# wgf_layer(<layer> SOURCES <src>... [DEPS <layer>...])
#
# Defines one layer of the library: the object target wgf_<layer> from
# <layer>/include and <layer>/src, whose objects the one archive, wgf (libwgf.a),
# collects. A layer sees only the headers of the layers in DEPS, so an include of
# any other layer's header fails to build: that is what maintains the layers' order.
# It also defines wgf_<layer>_priv, never installed, which places <layer>/src on the
# include path: the layers above it and its own tests link that to use its private
# headers. Each public header is compiled on its own, with only the public include
# dirs of this layer and its DEPS on the path.
# Where a test finds the source tree's files (examples/assets, a layer's tests/): the tree itself,
# or on Android where tools/run_adb.py pushes them on the device.
if(ANDROID)
    set(WGF_TEST_SOURCE_DIR /data/local/tmp/libwgf/source)
else()
    set(WGF_TEST_SOURCE_DIR "${PROJECT_SOURCE_DIR}")
endif()

# A release web build's sources compiled for size (-Os), the rest at -O3 (docs/HISTORY.md,
# "Link-time optimization for release pages"): code that runs while loading, once, or seldom,
# where link-time optimization's inlining only adds bytes. Measured: a hot path here (the
# robots' posing) made a page much slower, so only what is cold, by its file's name.
set(WGF_SIZE_SOURCES
    wgf_platform_sokol_impl.c   # sokol: setup and validation, the per-frame calls thin
    wgf_gfx_cgltf_impl.c wgf_gfx_mesh_gltf.c   # glTF read
    wgf_gfx_decode_stb.c wgf_gfx_png.c wgf_gfx_ktx.c wgf_audio_decoders_impl.c   # files decoded
    wgf_gfx_fontstash_impl.c   # a font's glyphs made
    wgf_gfx_animation_events.c   # a clip's events: few, and most frames none
    wgf_gfx_light_cells.c   # lights read by the pixel: its table is made as fast so (M4, 2027-01-02)
    wgf_gfx_layer3d_look.c wgf_gfx_layer3d_scale.c   # a few passes a frame, drawn by the GPU
    wgf_gfx_shadow.c wgf_gfx_shadow_mesh.c   # shadow maps: as fast so, most of it calls to the GPU
    wgf_gfx_model_file.c   # a file's tree built
    wgf_ecs_scene_file.c   # read, and its actors made
    wgf_gfx_emitter.c wgf_gfx_emitter2d.c wgf_gfx_emitter3d.c   # particles move on the GPU, and are born as fast so
    wgf_gfx_emitter_scene_file.c   # an emitter's line, read once
    wgf_gfx_tilemap.c wgf_ecs_scene.c wgf_ecs_dump.c wgf_asset_manifest_reader.c wgf_core_load.c
    wgf_asset_task.c   # a load's steps
    wgf_app_autopilot.c wgf_app_autopilot_web.c wgf_app_record.c)   # an autopilot run, a recording

# Applies -Os to each of the layers' WGF_SIZE_SOURCES, in a release web build. Called once every
# layer is added: a layer's own per-file options (its vendored code's warnings off) are set
# after it is made, and replace what was there, so -Os is appended last.
function(wgf_compile_for_size)
    if(NOT (EMSCRIPTEN AND CMAKE_BUILD_TYPE STREQUAL "Release"))
        return()
    endif()
    foreach(layer IN LISTS ARGN)
        get_target_property(type wgf_${layer} TYPE)
        if(NOT type STREQUAL "OBJECT_LIBRARY")
            continue()
        endif()
        get_target_property(sources wgf_${layer} SOURCES)
        get_target_property(dir wgf_${layer} SOURCE_DIR)
        foreach(source IN LISTS sources)
            get_filename_component(name "${source}" NAME)
            if(name IN_LIST WGF_SIZE_SOURCES)
                get_filename_component(path "${source}" ABSOLUTE BASE_DIR "${dir}") # not this directory's
                set_property(SOURCE "${path}" TARGET_DIRECTORY wgf_${layer} APPEND PROPERTY COMPILE_OPTIONS -Os)
            endif()
        endforeach()
    endforeach()
endfunction()

function(wgf_layer layer)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;DEPS")
    set(target wgf_${layer})
    set(dir "${CMAKE_CURRENT_SOURCE_DIR}")

    if(arg_SOURCES)
        add_library(${target} OBJECT ${arg_SOURCES})
        target_include_directories(${target}
            PUBLIC
                $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
                $<BUILD_INTERFACE:${dir}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
            PRIVATE
                ${dir}/src)
        # the library's own sources: wgf_log.h's formatting through core's formatter
        # (libwgf/core/src/wgf_core_format_priv.h), not the C library's printf
        target_compile_definitions(${target} PRIVATE WGF_LIBRARY)
        foreach(dep IN LISTS arg_DEPS)
            target_link_libraries(${target} PUBLIC wgf_${dep} PRIVATE wgf_${dep}_priv)
        endforeach()
        wgf_target_defaults(${target})
    else()
        # a layer of headers alone (math): its public include path, and nothing compiled
        add_library(${target} INTERFACE)
        target_include_directories(${target}
            INTERFACE
                $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
                $<BUILD_INTERFACE:${dir}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
        foreach(dep IN LISTS arg_DEPS)
            target_link_libraries(${target} INTERFACE wgf_${dep})
        endforeach()
    endif()
    target_link_libraries(wgf PUBLIC ${target})

    # (the archive itself isn't linked here: the layer links its deps' _priv, and the
    # archive links every layer, which would be a cycle; a test links wgf beside this)
    add_library(${target}_priv INTERFACE)
    if(arg_SOURCES)
        target_include_directories(${target}_priv INTERFACE ${dir}/src)
    endif()
    target_link_libraries(${target}_priv INTERFACE ${target})
    # a layer's private headers include the private headers of the layers under it
    foreach(dep IN LISTS arg_DEPS)
        target_link_libraries(${target}_priv INTERFACE wgf_${dep}_priv)
    endforeach()

    # Every public header compiles on its own.
    file(GLOB headers CONFIGURE_DEPENDS "${dir}/include/*.h")
    set(checks "")
    foreach(header IN LISTS headers)
        get_filename_component(name "${header}" NAME_WE)
        set(check "${CMAKE_CURRENT_BINARY_DIR}/header_check/${name}.c")
        # the typedef prevents a header of macros alone from being an empty file
        file(CONFIGURE OUTPUT "${check}" CONTENT "#include \"${name}.h\"\ntypedef int wgf_header_check_t;\n")
        list(APPEND checks "${check}")
    endforeach()
    if(NOT checks)
        return() # a layer with no public header yet (one being built): nothing to check or install
    endif()
    add_library(${target}_header_check OBJECT ${checks})
    target_include_directories(${target}_header_check PRIVATE "${PROJECT_SOURCE_DIR}/include" ${dir}/include)
    foreach(dep IN LISTS arg_DEPS)
        target_link_libraries(${target}_header_check PRIVATE wgf_${dep})
    endforeach()
    wgf_target_defaults(${target}_header_check)

    install(FILES ${headers} DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
endfunction()

# Language level, hidden symbols, and warnings shared by every libwgf target.
function(wgf_target_defaults target)
    set_target_properties(${target} PROPERTIES
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
        C_VISIBILITY_PRESET hidden)
    if(MSVC)
        # /wd4324: a struct padded for an alignment it requested, as a shader's uniform
        # blocks (sokol-shdc's, aligned to 16) are; it isn't wrong
        target_compile_options(${target} PRIVATE /W4 /wd4324)
        # fopen, strncpy, and the like are standard C; MSVC's _s replacements aren't portable
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        # a function defined without its declaration in sight is built hidden, WGF_API or not
        target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wmissing-prototypes>)
    endif()
    if(WGF_WERROR)
        target_compile_options(${target} PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/WX,-Werror>)
    endif()
    if(WGF_SANITIZE)
        target_compile_options(${target} PRIVATE -fsanitize=${WGF_SANITIZE} -fno-omit-frame-pointer -O1 -g)
        target_link_options(${target} PRIVATE -fsanitize=${WGF_SANITIZE})
    endif()
endfunction()

# wgf_web_test(<layer> <name> <visits>) builds <layer>/tests/<name>.c for the web
# and runs it in a real browser through tools/run_in_browser.py, loading it <visits>
# times in one browser context. Skipped (exit 77) when a browser isn't found.
function(wgf_web_test layer name visits)
    find_package(Python3 COMPONENTS Interpreter)
    if(NOT WGF_BROWSER OR NOT Python3_FOUND)
        return()
    endif()
    add_executable(${name} "${CMAKE_CURRENT_SOURCE_DIR}/tests/${name}.c")
    set_target_properties(${name} PROPERTIES WGF_TEST ON) # not a page: no release page flags (platform)
    target_link_libraries(${name} PRIVATE wgf wgf_${layer}_priv)
    # wgf_web_canvas.h, which sizes the page's canvas for a test
    target_include_directories(${name} PRIVATE "${PROJECT_SOURCE_DIR}/libwgf/platform/tests")
    wgf_target_defaults(${name})
    target_link_options(${name} PRIVATE -sEXIT_RUNTIME=1)
    add_test(NAME ${name}
             COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/run_in_browser.py" $<TARGET_FILE:${name}>
                     --visits ${visits})
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
endfunction()

# wgf_test_data_home(<name>) assigns a native test a data directory of its own, under the
# build tree: what it writes ("user:" files, and a plain path's, wgf_fs.h) stays out of
# the user's, and two presets' runs of the same test don't share one. Natively the data
# directory is XDG_DATA_HOME's (Linux), APPDATA's (Windows), or under HOME (macOS). In an
# address-sanitized build it is also given cmake/lsan_suppressions.txt.
function(wgf_test_data_home name)
    set(home "${CMAKE_BINARY_DIR}/test-data/${name}")
    set(environment "XDG_DATA_HOME=${home}" "APPDATA=${home}")
    if(APPLE)
        list(APPEND environment "HOME=${home}")
    endif()
    if(WGF_SANITIZE STREQUAL "address")
        # the leaks that aren't libwgf's (a desktop's sound server), each with its reason
        list(APPEND environment "LSAN_OPTIONS=suppressions=${PROJECT_SOURCE_DIR}/cmake/lsan_suppressions.txt")
    endif()
    set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT ${environment})
endfunction()

# wgf_window_test(<layer> <name>) builds <layer>/tests/<name>.c natively, with a
# window, and runs it in one on a private virtual display through
# tools/run_in_xvfb.py, where it can read its window's pixels back with OpenGL.
# Linux only, for Xvfb; skipped (exit 77) where there isn't one.
function(wgf_window_test layer name)
    find_package(Python3 COMPONENTS Interpreter)
    if(EMSCRIPTEN OR WGF_HEADLESS OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT Python3_FOUND)
        return()
    endif()
    find_package(OpenGL REQUIRED)
    add_executable(${name} "${CMAKE_CURRENT_SOURCE_DIR}/tests/${name}.c")
    set_target_properties(${name} PROPERTIES WGF_TEST ON) # not a page: no release page flags (platform)
    target_link_libraries(${name} PRIVATE wgf wgf_${layer}_priv OpenGL::GL)
    # the examples' files, for a test that draws them
    target_compile_definitions(${name} PRIVATE WGF_TEST_ASSETS="${PROJECT_SOURCE_DIR}/examples/assets")
    wgf_target_defaults(${name})
    add_test(NAME ${name}
             COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/run_in_xvfb.py" $<TARGET_FILE:${name}>)
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    wgf_test_data_home(${name})
endfunction()

if(ANDROID AND NOT WGF_HEADLESS)
    include("${PROJECT_SOURCE_DIR}/cmake/wgf_apk.cmake")
endif()

# wgf_test(<layer> <name> [ACTIVITY]) builds <layer>/tests/<name>.c against the library, with
# the layer's private headers reachable, and registers it. On the web it runs under
# node (the toolchain's emulator), and exits with main's return code. ACTIVITY: on Android with a
# window it is an APK's library, run by the activity as a game's main is, so it has the Java VM a
# program over adb doesn't (the system's HTTP client and sockets), its main on a thread of its own
# (libwgf/platform/tests/wgf_test_activity.c); tools/run_adb.py --apk installs
# and starts it and reads main's return code from the log, and the test is labelled "activity"
# (android-arm64-debug's test preset runs those alone). Headless, on Android, it is built but disabled.
function(wgf_test layer name)
    if(ANDROID AND NOT WGF_HEADLESS AND "ACTIVITY" IN_LIST ARGN)
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        # its main on a thread of its own (the activity's refuses the network): renamed, and called there
        add_library(${name} SHARED "${CMAKE_CURRENT_SOURCE_DIR}/tests/${name}.c"
                    "${PROJECT_SOURCE_DIR}/libwgf/platform/tests/wgf_test_activity.c")
        set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/tests/${name}.c" PROPERTIES
                                    COMPILE_DEFINITIONS main=wgf_test_main
                                    COMPILE_OPTIONS -Wno-missing-prototypes) # main's, renamed
        set_target_properties(${name} PROPERTIES WGF_TEST ON)
        target_link_libraries(${name} PRIVATE wgf wgf_${layer}_priv)
        target_link_options(${name} PRIVATE -u ANativeActivity_onCreate)
        wgf_target_defaults(${name})
        string(MAKE_C_IDENTIFIER "${name}" id)
        # the pinned MsQuic where the per-user cache has it (tools/msquic.py; the build doesn't fetch)
        execute_process(COMMAND ${Python3_EXECUTABLE} -c "import msquic; print(msquic.cached('android-arm64') or '')"
                        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/tools" OUTPUT_VARIABLE msquic
                        OUTPUT_STRIP_TRAILING_WHITESPACE)
        wgf_apk(${name} ID "org.libwgf.test.${id}" MSQUIC "${msquic}")
        add_test(NAME ${name} COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/run_adb.py"
                 --apk "${CMAKE_CURRENT_BINARY_DIR}/${name}.apk" --id "org.libwgf.test.${id}")
        set_tests_properties(${name} PROPERTIES LABELS activity TIMEOUT 180)
        return()
    endif()
    if(ANDROID AND "ACTIVITY" IN_LIST ARGN)
        set(covered ON) # headless, without an activity: run in the build with a window, as an APK
    endif()
    add_executable(${name} "${CMAKE_CURRENT_SOURCE_DIR}/tests/${name}.c")
    set_target_properties(${name} PROPERTIES WGF_TEST ON) # not a page: no release page flags (platform)
    target_link_libraries(${name} PRIVATE wgf wgf_${layer}_priv)
    wgf_target_defaults(${name})
    if(EMSCRIPTEN)
        target_link_options(${name} PRIVATE -sEXIT_RUNTIME=1 -sALLOW_MEMORY_GROWTH=1)
    endif()
    # ThreadSanitizer aborts at start ("unexpected memory mapping") on Linux kernels
    # that randomize addresses with more entropy than its runtime expects. setarch -R
    # turns randomization off for the test's process alone, not the system.
    find_program(WGF_SETARCH setarch)
    if(WGF_SANITIZE STREQUAL "thread" AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND WGF_SETARCH)
        add_test(NAME ${name} COMMAND ${WGF_SETARCH} ${CMAKE_HOST_SYSTEM_PROCESSOR} -R $<TARGET_FILE:${name}>)
        # the reports that aren't failures, each with its reason, in one file
        set_tests_properties(${name} PROPERTIES ENVIRONMENT
            "TSAN_OPTIONS=suppressions=${PROJECT_SOURCE_DIR}/cmake/tsan_suppressions.txt")
    else()
        add_test(NAME ${name} COMMAND ${name})
    endif()
    if(NOT EMSCRIPTEN)
        wgf_test_data_home(${name})
    endif()
    if(covered)
        set_tests_properties(${name} PROPERTIES DISABLED ON)
    endif()
endfunction()
