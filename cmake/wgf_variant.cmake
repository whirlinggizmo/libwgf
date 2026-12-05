# Which variant a build is, named as staging names it (tools/variants.py, BUILDING.md's "What
# staging makes"). libwgf's CMakeLists.txt includes it to install into those folders, and
# wgf_app.cmake to link from them; it is staged beside wgf_app.cmake.
#
#   wgf_platform        wasm32, android-arm64, windows-x64-msvc, windows-x64-mingw, macos-arm64, linux-x64:
#                       lib/<platform>/ (a library is its compiler's, so MSVC's and MinGW's apart)
#   wgf_tools_platform  the system a native build's tools run on, bin/<os>-<cpu>/: a system,
#                       never its compiler; empty on the web and Android, which don't build any
#   wgf_variant_suffix  what follows the configuration in a variant's name: -headless, or a
#                       sanitizer's -tsan, -asan, -ubsan (WGF_HEADLESS, WGF_SANITIZE), or nothing

if(EMSCRIPTEN)
    set(wgf_platform wasm32)
    set(wgf_tools_platform "")
elseif(ANDROID)
    set(wgf_platform android-arm64)
    set(wgf_tools_platform "")
elseif(WIN32 AND MSVC)
    set(wgf_platform windows-x64-msvc)
    set(wgf_tools_platform windows-x64)
elseif(WIN32)
    set(wgf_platform windows-x64-mingw)
    set(wgf_tools_platform windows-x64)
elseif(APPLE)
    set(wgf_platform macos-arm64)
    set(wgf_tools_platform macos-arm64)
else()
    set(wgf_platform linux-x64)
    set(wgf_tools_platform linux-x64)
endif()

if(WGF_SANITIZE STREQUAL "thread")
    set(wgf_variant_suffix -tsan)
elseif(WGF_SANITIZE STREQUAL "address")
    set(wgf_variant_suffix -asan)
elseif(WGF_SANITIZE STREQUAL "undefined")
    set(wgf_variant_suffix -ubsan)
elseif(WGF_HEADLESS)
    set(wgf_variant_suffix -headless)
else()
    set(wgf_variant_suffix "")
endif()
