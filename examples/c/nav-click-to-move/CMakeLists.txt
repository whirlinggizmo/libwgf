# nav-click-to-move, built against a staged libwgf (../wgf_example.cmake). C++ too: the library's
# navmeshes are Recast and Detour, which an application creating one links with C++'s runtime.
cmake_minimum_required(VERSION 3.21)
project(nav_click_to_move LANGUAGES C CXX)
include(../wgf_example.cmake)
wgf_example(nav-click-to-move main.c)
set_target_properties(nav-click-to-move PROPERTIES LINKER_LANGUAGE CXX)
