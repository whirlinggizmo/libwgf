# nav-crowd, built against a staged libwgf (../wgf_example.cmake). C++ too: the library's
# navmeshes and agents are Recast and Detour, which an application creating one links with C++'s runtime.
cmake_minimum_required(VERSION 3.21)
project(nav_crowd LANGUAGES C CXX)
include(../wgf_example.cmake)
wgf_example(nav-crowd main.c)
set_target_properties(nav-crowd PROPERTIES LINKER_LANGUAGE CXX)
