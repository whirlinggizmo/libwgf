# wgf_daslang_app(<name> SCRIPTS <dir>): a daslang app on libwgf. Its scripts are <dir>,
# with <dir>/main.das the program (the entry points the host calls: configure, init, tick,
# frame, shutdown, before_reload; frame required). An app's CMakeLists.txt includes this file
# and calls it once. Natively it builds:
#   <name>          the dev host: compiles the scripts at start, hot-reloads them as they
#                   change, the AOT C++ of each compiled in (WGF_DASLANG_AOT)
#   <name>_release  the scripts as a standalone daslang context: no compiler, no .das files
#                   beside it, no hot reload (WGF_DASLANG_STANDALONE)
# and for the web (emcmake), into the build's web/ and web-release/ folders:
#   <name>          the dev page: the compiler in the wasm, its scripts fetched from
#                   tools/serve_daslang.py at start, and pushed changes reloaded (WGF_DASLANG_WEB_HOT)
#   <name>_release  the standalone context, linked with daslang's runtime alone
# <name>_aotgen is the host with nothing generated in it, which writes that C++ at build
# time; for the web it is built for node, since the C++ must come from a daslang with
# wasm32's layouts.
#
# Settings:
#   DASLANG_DIR    a built daslang tree (required): natively its lib/ (the DLL build), for the
#                  web its web/output/lib (daslang's web/ build)
#   WGF_OUT        a staged libwgf variant (default: this checkout's out/<platform>/release)
#   WGF_HEADLESS   WGF_OUT is a headless variant: no window or GPU (the binding's test)
# A program that links module_wgf.cpp, which names every libwgf call, links all of libwgf; a
# release links only wgf_aot.h's inline wrappers, and so only the calls its scripts make.

set(wgf_daslang_host "${CMAKE_CURRENT_LIST_DIR}")  # this folder: inside the function, the list dir is the caller's
get_filename_component(wgf_daslang_root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

set(DASLANG_DIR "" CACHE PATH "a built daslang tree")
if(EMSCRIPTEN)
    set(wgf_daslang_platform wasm32)
else()
    set(wgf_daslang_platform linux-x64)
endif()
set(WGF_OUT "${wgf_daslang_root}/out/${wgf_daslang_platform}/release" CACHE PATH "a staged libwgf variant")
option(WGF_HEADLESS "WGF_OUT is a headless variant: no window or GPU" OFF)
option(WGF_DASLANG_AOT "native: compile the scripts' AOT C++ into the dev host" ON)
option(WGF_DASLANG_STANDALONE "build <name>_release, the scripts as a standalone context" ON)
option(WGF_DASLANG_WEB_HOT "web: the dev page takes its scripts from tools/serve_daslang.py" ON)
# builtin.das is required by every program; a daslang module a script requires joins the list
set(WGF_DASLANG_WEB_DASLIB builtin.das CACHE STRING "daslib files packed into the web dev page")

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# the settings every target shares, which must match how the daslang tree was built
function(wgf_daslang_settings target)
    set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
    target_compile_definitions(${target} PRIVATE DAS_ENABLE_DYN_INCLUDES=1 DAS_FUSION=2 DAS_NO_ASSERTIONS
        WGF_DASLANG_DIR="${DASLANG_DIR}")
    target_compile_options(${target} PRIVATE -fno-rtti -fno-strict-aliasing -fwrapv
        -Wno-invalid-offsetof -Wno-ignored-attributes)
    if(EMSCRIPTEN)
        set(gen_include "${DASLANG_DIR}/web/cmake_temp/daslang_src/include")
        target_compile_definitions(${target} PRIVATE DAS_ENABLE_EXCEPTIONS SIZE_OF_VOID_P=4)
        target_compile_options(${target} PRIVATE -msimd128 -mnontrapping-fptoint -fwasm-exceptions
            -sWASM_LEGACY_EXCEPTIONS=0 -flto)  # bitcode, as daslang's and libwgf's archives are
        target_link_options(${target} PRIVATE -msimd128 -mnontrapping-fptoint -fwasm-exceptions
            -sWASM_LEGACY_EXCEPTIONS=0 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
            -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=4MB)
    else()
        set(gen_include "${DASLANG_DIR}/build/include")
    endif()
    target_include_directories(${target} PRIVATE "${wgf_daslang_host}" "${wgf_daslang_host}/.."
        "${DASLANG_DIR}/include" "${gen_include}" "${DASLANG_DIR}/3rdparty/fmt/include" "${WGF_OUT}/include")
endfunction()

# what libwgf needs from the system natively
function(wgf_daslang_system target)
    if(WGF_HEADLESS)
        find_package(Threads REQUIRED)
        target_link_libraries(${target} PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
    else()
        find_package(X11 REQUIRED)
        find_package(OpenGL REQUIRED)
        find_package(Threads REQUIRED)
        target_link_libraries(${target} PRIVATE X11::X11 X11::Xi X11::Xcursor X11::Xrandr OpenGL::GL
            Threads::Threads m asound ${CMAKE_DL_LIBS})
    endif()
endfunction()

# a host with the compiler in it (the dev host, or the generator): libwgf, the wgf and
# wgf_runtime modules, and daslang whole
function(wgf_daslang_compiler_host target)
    add_executable(${target} "${wgf_daslang_host}/main.cpp" "${wgf_daslang_host}/../module_wgf.cpp"
        "${wgf_daslang_host}/module_runtime.cpp")
    wgf_daslang_settings(${target})
    if(EMSCRIPTEN)
        set(lib "${DASLANG_DIR}/web/output/lib")
        target_link_libraries(${target} PRIVATE "${WGF_OUT}/lib/libwgf.a" "${lib}/liblibDaScript.a"
            "${lib}/liblibDaScript_runtime.a" "${lib}/liblibUriParser.a")
    else()
        target_compile_definitions(${target} PRIVATE DAS_ENABLE_DLL=1 DAS_MOD_EXPORTS SIZE_OF_VOID_P=8)
        target_link_libraries(${target} PRIVATE "${WGF_OUT}/lib/libwgf.a" "${DASLANG_DIR}/lib/liblibDaScriptDyn.so"
            "${DASLANG_DIR}/lib/liblibDaScriptDyn_runtime.so")
        set_target_properties(${target} PROPERTIES BUILD_RPATH "${DASLANG_DIR}/lib")
        wgf_daslang_system(${target})
    endif()
endfunction()

function(wgf_daslang_app name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "SCRIPTS" "")
    if(NOT DASLANG_DIR)
        message(FATAL_ERROR "${name}: set DASLANG_DIR to a built daslang tree")
    endif()
    if(EMSCRIPTEN AND NOT EXISTS "${DASLANG_DIR}/web/output/lib/liblibDaScript.a")
        message(FATAL_ERROR "${name}: no daslang web build in ${DASLANG_DIR}/web/output/lib")
    elseif(NOT EMSCRIPTEN AND NOT EXISTS "${DASLANG_DIR}/lib/liblibDaScriptDyn.so")
        message(FATAL_ERROR "${name}: no daslang build in ${DASLANG_DIR}/lib")
    endif()
    if(NOT EXISTS "${WGF_OUT}/lib/libwgf.a")
        message(FATAL_ERROR "${name}: no staged libwgf in ${WGF_OUT}; run tools/stage_variant.py first")
    endif()
    get_filename_component(scripts "${arg_SCRIPTS}" ABSOLUTE)
    if(NOT EXISTS "${scripts}/main.das")
        message(FATAL_ERROR "${name}: no ${scripts}/main.das")
    endif()
    file(GLOB_RECURSE script_files CONFIGURE_DEPENDS "${scripts}/*.das")
    set(quiet "-Wno-unused-parameter;-Wno-unused-variable;-Wno-unused-but-set-variable;-Wno-unused-function")
    set(page "${wgf_daslang_root}/examples/c/wgf_page.html")

    # ---- the dev host ----
    wgf_daslang_compiler_host(${name})
    if(EMSCRIPTEN)
        target_compile_definitions(${name} PRIVATE WGF_DASLANG_SCRIPT="/scripts/main.das")
        target_link_options(${name} PRIVATE -sEXPORTED_RUNTIME_METHODS=stackSave,stackRestore,FS)
        foreach(f IN LISTS WGF_DASLANG_WEB_DASLIB)
            target_link_options(${name} PRIVATE "SHELL:--embed-file ${DASLANG_DIR}/daslib/${f}@/daslib/${f}")
            set_property(TARGET ${name} APPEND PROPERTY LINK_DEPENDS "${DASLANG_DIR}/daslib/${f}")
        endforeach()
        if(WGF_DASLANG_WEB_HOT)
            # the page packs no scripts: it fetches them before main runs, so a script edit
            # never relinks it
            target_compile_definitions(${name} PRIVATE WGF_DASLANG_WEB_HOT=1)
            target_link_options(${name} PRIVATE "SHELL:--pre-js ${wgf_daslang_host}/web_hot.js")
            set_property(TARGET ${name} APPEND PROPERTY LINK_DEPENDS "${wgf_daslang_host}/web_hot.js")
        else()
            target_link_options(${name} PRIVATE "SHELL:--embed-file ${scripts}@/scripts")
            set_property(TARGET ${name} APPEND PROPERTY LINK_DEPENDS ${script_files})
        endif()
        set(web "${CMAKE_CURRENT_BINARY_DIR}/web")
        set_target_properties(${name} PROPERTIES SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY "${web}")
        set(WGF_EXAMPLE ${name})
        configure_file("${page}" "${web}/index.html" @ONLY)
    else()
        target_compile_definitions(${name} PRIVATE WGF_DASLANG_SCRIPT="${scripts}/main.das")
        if(WGF_DASLANG_AOT)
            # each script's C++, matched to its functions by hash: an edited function runs
            # interpreted until the next build
            wgf_daslang_compiler_host(${name}_aotgen)
            target_compile_definitions(${name}_aotgen PRIVATE WGF_DASLANG_SCRIPT="${scripts}/main.das")
            set(aot_outputs)
            foreach(script IN LISTS script_files)
                file(RELATIVE_PATH rel "${scripts}" "${script}")
                set(out "${CMAKE_CURRENT_BINARY_DIR}/aot/${rel}.cpp")
                set(mode)
                if(NOT rel STREQUAL "main.das")
                    set(mode --lib)  # a module main.das requires
                endif()
                add_custom_command(OUTPUT "${out}"
                    COMMAND ${name}_aotgen --aot ${mode} "${script}" "${out}"
                    DEPENDS ${name}_aotgen ${script_files} "${DASLANG_DIR}/daslib/aot_cpp.das"
                    COMMENT "${name}: AOT of ${rel}" VERBATIM)
                list(APPEND aot_outputs "${out}")
            endforeach()
            target_sources(${name} PRIVATE ${aot_outputs})
            target_compile_definitions(${name} PRIVATE WGF_DASLANG_AOT=1)
            set_source_files_properties(${aot_outputs} PROPERTIES COMPILE_OPTIONS "${quiet}")
        endif()
    endif()

    # ---- the release: a standalone context ----
    if(NOT WGF_DASLANG_STANDALONE)
        return()
    endif()
    if(NOT TARGET ${name}_aotgen)
        wgf_daslang_compiler_host(${name}_aotgen)
        target_compile_definitions(${name}_aotgen PRIVATE WGF_DASLANG_SCRIPT="${scripts}/main.das")
    endif()
    if(EMSCRIPTEN)
        # the generator for wasm32, run under node (the toolchain's emulator) on the real files
        target_compile_definitions(${name}_aotgen PRIVATE WGF_DASLANG_NODE_TOOLS=1)
        target_link_options(${name}_aotgen PRIVATE -sENVIRONMENT=node -sNODERAWFS=1 -sEXIT_RUNTIME=1
            -sEXPORTED_RUNTIME_METHODS=stackSave,stackRestore)
        set_target_properties(${name}_aotgen PROPERTIES SUFFIX ".cjs")
    endif()
    set(ctx "${CMAKE_CURRENT_BINARY_DIR}/standalone")
    add_custom_command(OUTPUT "${ctx}/main.das.h" "${ctx}/main.das.cpp"
        COMMAND ${name}_aotgen --tool "${DASLANG_DIR}/utils/aot/main.das" -ctx "${scripts}/main.das" "${ctx}/"
        DEPENDS ${name}_aotgen ${script_files} "${DASLANG_DIR}/utils/aot/main.das"
            "${DASLANG_DIR}/daslib/aot_cpp.das" "${DASLANG_DIR}/daslib/aot_standalone.das"
        COMMENT "${name}: the scripts as a standalone context" VERBATIM)
    # no module_wgf.cpp: neither module is registered (both are registryFreeAtRuntime), and the
    # context calls libwgf directly or through wgf_aot.h's inline wrappers
    add_executable(${name}_release "${wgf_daslang_host}/release_main.cpp" "${wgf_daslang_host}/module_runtime.cpp"
        "${ctx}/main.das.cpp")
    wgf_daslang_settings(${name}_release)
    target_include_directories(${name}_release PRIVATE "${ctx}")
    set_source_files_properties("${ctx}/main.das.cpp" PROPERTIES COMPILE_OPTIONS "${quiet}")
    if(EMSCRIPTEN)
        target_link_libraries(${name}_release PRIVATE "${WGF_OUT}/lib/libwgf.a"
            "${DASLANG_DIR}/web/output/lib/liblibDaScript_runtime.a")
        target_link_options(${name}_release PRIVATE -sEXPORTED_RUNTIME_METHODS=stackSave,stackRestore
            -Oz --closure=1)  # shipping: the final link for size, the JS loader minified
        set(release "${CMAKE_CURRENT_BINARY_DIR}/web-release")
        set_target_properties(${name}_release PROPERTIES SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY "${release}")
        set(WGF_EXAMPLE ${name}_release)
        configure_file("${page}" "${release}/index.html" @ONLY)
    else()
        target_compile_definitions(${name}_release PRIVATE SIZE_OF_VOID_P=8)  # daslang's static runtime
        target_link_libraries(${name}_release PRIVATE "${WGF_OUT}/lib/libwgf.a"
            "${DASLANG_DIR}/lib/liblibDaScript_runtime.a")
        wgf_daslang_system(${name}_release)
        add_custom_command(TARGET ${name}_release POST_BUILD COMMAND ${CMAKE_STRIP} "$<TARGET_FILE:${name}_release>"
            COMMENT "${name}: strip the release" VERBATIM)
    endif()
endfunction()
