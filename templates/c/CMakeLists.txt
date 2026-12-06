# @NAME@, an application on libwgf in C, built against the libwgf WGF_HOME names (an unpacked
# release of libwgf, or a libwgf checkout's dist/): its cmake/wgf_app.cmake explains how, and what can
# be set.
cmake_minimum_required(VERSION 3.21)
project(@NAME@ LANGUAGES C)
# WGF_HOME, an environment variable, names the libwgf: read at the first configure and stored in
# the cache, so a build folder stays on the libwgf it was made with
if(DEFINED ENV{WGF_HOME} AND NOT "$ENV{WGF_HOME}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{WGF_HOME}" wgf_home_set)
    set(WGF_HOME_USED "${wgf_home_set}" CACHE INTERNAL "The libwgf this build was configured with")
endif()
if(NOT WGF_HOME_USED)
    message(FATAL_ERROR "set WGF_HOME to an unpacked libwgf (or a libwgf checkout's dist/)")
endif()
include("${WGF_HOME_USED}/cmake/wgf_app.cmake")
# on Android, build-android/@NAME@.apk too, turned only to landscape as the 800 by 600 design is
wgf_app(@NAME@ SOURCES src/main.c ASSETS assets ANDROID_ORIENTATION landscape)
