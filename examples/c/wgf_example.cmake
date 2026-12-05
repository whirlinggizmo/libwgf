# wgf_example(<name> [ASSETS] <source>...): a C example as an application outside libwgf
# builds one, against the libwgf $WGF_HOME names, a checkout's dist/ (tools/examples.py sets
# it; WGF_HEADLESS for a headless variant). Each example's CMakeLists.txt is a project of
# its own that includes this.
#
# ASSETS: it loads files from examples/assets/, which sits one level above every
# application: natively build/applications/<platform>/<variant>/assets, a link to it beside bin/ (created by
# tools/examples.py); on the web /assets/ at the site's root (tools/server.py mounts it;
# tools/build_site.py copies it). Each application names it, wgf_asset_set_host("../assets"),
# and its files plainly ("fonts/..."), so a copied example works after editing that line.
#
# On the web an example is a folder of the site, <site>/<name>/: its page, index.html,
# and its application, <name>.js and <name>.wasm. The page is the example's own,
# examples/c/<name>/index.html: written once from examples/c/wgf_page.html when the
# example doesn't have one, never overwritten, and copied beside the application at each build.
# tools/finish_site.py then stamps the versions in and writes the site's launcher.
# tools/run_smoke.py, check_desktop.py, and check_web.py stage a variant and build
# every example against it.
# For tools/check_web.py alone: exports four of libwgf's private functions from the web
# build, by name at the link, so the check can query how many loads are pending and which
# are stuck, and how many failed and which. The library doesn't export anything it doesn't
# declare; an application of one's own leaves this off.
option(WGF_CHECK_EXPORTS "Export the loader's pending count and log, for tools/check_web.py" OFF)
set(wgf_example_dir "${CMAKE_CURRENT_LIST_DIR}") # this file's: inside the function, the list dir is the caller's
# wgf_link_libwgf: the library and what it requires from the system, as an application of one's own
# links it (wgf_app); WGF_HEADLESS is its
# WGF_HOME, an environment variable, names the libwgf: read at the first configure and stored in
# the cache, so a build folder stays on the libwgf it was built with
if(DEFINED ENV{WGF_HOME} AND NOT "$ENV{WGF_HOME}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{WGF_HOME}" wgf_home_set)
    set(WGF_HOME_USED "${wgf_home_set}" CACHE INTERNAL "The libwgf this build was configured with")
endif()
if(NOT WGF_HOME_USED)
    message(FATAL_ERROR "set WGF_HOME to an unpacked libwgf (or a libwgf checkout's dist/)")
endif()
include("${WGF_HOME_USED}/cmake/wgf_app.cmake")

function(wgf_example name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "ASSETS" "" "")
    wgf_add_application(${name} ${arg_UNPARSED_ARGUMENTS})
    wgf_link_libwgf(${name})
    if(EMSCRIPTEN)
        # the application as <name>.js and <name>.wasm in the example's folder of the site, and
        # the example's page beside them
        set_target_properties(${name} PROPERTIES SUFFIX ".js"
                              RUNTIME_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${name}")
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/index.html")
            set(WGF_EXAMPLE "${name}")
            configure_file("${wgf_example_dir}/wgf_page.html" "${CMAKE_CURRENT_SOURCE_DIR}/index.html" @ONLY)
            message(STATUS "${name}: its page written, ${CMAKE_CURRENT_SOURCE_DIR}/index.html; it is yours from here")
        endif()
        # the page copied beside the application at every build, as it is in the source (a
        # step after the link would run only when the application relinks, and a copy kept
        # by its date would retain one tools/finish_site.py has stamped, which is newer,
        # over an edited source); the stamping comes after the build, by the tools
        if(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
            set(wgf_page_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${name}")
        else()
            set(wgf_page_dir "${CMAKE_CURRENT_BINARY_DIR}/${name}")
        endif()
        add_custom_target(${name}_page ALL
                          COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/index.html"
                                  "${wgf_page_dir}/index.html"
                          VERBATIM)
        if(WGF_CHECK_EXPORTS)
            # one list: a second EXPORTED_FUNCTIONS would replace the first
            set(exports _main _wgf_core_priv_load_get_pending_count _wgf_core_priv_load_log_pending
                _wgf_core_priv_load_get_failed_count _wgf_core_priv_load_log_failed)
            list(JOIN exports "\n" exports)
            file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${name}_exports.txt" "${exports}\n")
            target_link_options(${name} PRIVATE "-sEXPORTED_FUNCTIONS=@${CMAKE_CURRENT_BINARY_DIR}/${name}_exports.txt")
        endif()
    endif()
endfunction()
