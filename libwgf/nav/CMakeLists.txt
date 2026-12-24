# nav: navmeshes built from a level's triangles, paths found on them, and agents steered along them,
# on Recast, Detour, and DetourCrowd (deps/recast), an optional module. Its three C++ files are its
# way into them (Recast's build, reached only by the first actor added to a navmesh, Detour's queries,
# and the crowd, reached only by the first agent added); a header outside them doesn't name any, and a program that never creates a navmesh doesn't link any of it.
file(GLOB recast_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/deps/recast/Recast/Source/*.cpp")
file(GLOB detour_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/deps/recast/Detour/Source/*.cpp")
file(GLOB crowd_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/deps/recast/DetourCrowd/Source/*.cpp")

# Recast, Detour, DetourCrowd, and the three C++ files, a target of their own, which the archive collects: C++ sees
# only them and nav's src, never the other layers' include paths (physics3d's reason: a
# deps/ directory's VERSION file, which C++'s <version> would find where case is ignored).
add_library(wgf_nav_recast OBJECT src/wgf_nav_recast.cpp src/wgf_nav_detour.cpp src/wgf_nav_crowd.cpp
                                  ${recast_sources} ${detour_sources} ${crowd_sources})
target_include_directories(wgf_nav_recast PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(wgf_nav_recast SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/deps/recast/Recast/Include"
                                                         "${PROJECT_SOURCE_DIR}/deps/recast/Detour/Include"
                                                         "${PROJECT_SOURCE_DIR}/deps/recast/DetourCrowd/Include")
wgf_target_defaults(wgf_nav_recast)
set_target_properties(wgf_nav_recast PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
                                                CXX_VISIBILITY_PRESET hidden)
target_compile_definitions(wgf_nav_recast PRIVATE $<$<CXX_COMPILER_ID:MSVC>:_HAS_EXCEPTIONS=0>)
target_compile_options(wgf_nav_recast PRIVATE
    "$<IF:$<CXX_COMPILER_ID:MSVC>,/GR-;/EHs-c-,-fno-exceptions;-fno-rtti>"
    # for size in a web release, as Jolt is
    "$<$<AND:$<PLATFORM_ID:Emscripten>,$<CONFIG:Release>>:-Oz>")
# Their own sources: their code, compiled as it comes, its warnings not libwgf's. DetourCrowd's grid
# hashes a place by a signed product that overflows 30 units from the origin, which C++ leaves
# undefined and it takes to wrap: so it is made to
set_source_files_properties(${recast_sources} ${detour_sources} ${crowd_sources} PROPERTIES
    COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w;-fwrapv>")
target_link_libraries(wgf PUBLIC wgf_nav_recast)

# nav's C: its public calls, the navmeshes' part, the actors added, and the agents and their part
wgf_layer(nav
    SOURCES
        src/wgf_nav.c
        src/wgf_nav_actor.c
        src/wgf_nav_agent.c
    DEPS
        math core gfx ecs)

if(WGF_TESTS)
    if(WGF_HEADLESS)
        wgf_test(nav wgf_navmesh_test)
        wgf_test(nav wgf_nav_agent_test)
    endif()
endif()
