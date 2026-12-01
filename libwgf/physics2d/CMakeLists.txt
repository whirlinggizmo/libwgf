# physics2d: bodies and sensors on Box2D (deps/box2d), an optional module. Box2D is C, so
# physics2d's own C calls it; a header outside src/ doesn't name Box2D, and an application that
# never starts 2D physics doesn't link any of it.
file(GLOB box2d_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/deps/box2d/src/*.c")

# Box2D, a target of its own, which the archive collects: C17 (its atomics), its own include
# paths, and its warnings not libwgf's
add_library(wgf_physics2d_box2d OBJECT ${box2d_sources})
target_include_directories(wgf_physics2d_box2d SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/deps/box2d/include")
wgf_target_defaults(wgf_physics2d_box2d)
set_target_properties(wgf_physics2d_box2d PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS ON
                                                       C_VISIBILITY_PRESET hidden)
# Box2D's cross-platform determinism (the same world to the bit on the desktop and the web): no
# contracted floating point, as libwgf's math
target_compile_options(wgf_physics2d_box2d PRIVATE
    "$<IF:$<C_COMPILER_ID:MSVC>,/fp:precise;/experimental:c11atomics;/w,-ffp-contract=off;-w>"
    # its SIMD on the web: SSE2 through wasm's 128-bit SIMD, as Box2D's own web build (helix-box2d's too)
    "$<$<PLATFORM_ID:Emscripten>:-msimd128;-msse2>"
    # for size in a web release, as Jolt is
    "$<$<AND:$<PLATFORM_ID:Emscripten>,$<CONFIG:Release>>:-Oz>")
# its eight-wide contact solver, which Box2D runs only on a processor with AVX2: MSVC compiles it
# only with /arch:AVX2, as Box2D's own CMake does (GCC and Clang through its pragmas)
if(MSVC)
    set_source_files_properties("${PROJECT_SOURCE_DIR}/deps/box2d/src/contact_solver_w8.c" TARGET_DIRECTORY
                                wgf_physics2d_box2d PROPERTIES COMPILE_OPTIONS /arch:AVX2)
endif()
target_link_libraries(wgf PUBLIC wgf_physics2d_box2d)

# physics2d's C: its public calls, the body component, the tick
wgf_layer(physics2d
    SOURCES
        src/wgf_physics2d.c
        src/wgf_physics2d_joint.c
        src/wgf_physics2d_query.c
    DEPS
        math core gfx ecs)
target_include_directories(wgf_physics2d SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/deps/box2d/include")
target_compile_options(wgf_physics2d PRIVATE "$<IF:$<C_COMPILER_ID:MSVC>,/fp:precise,-ffp-contract=off>")

if(WGF_TESTS AND WGF_HEADLESS)
    wgf_test(physics2d wgf_physics2d_test)
endif()
