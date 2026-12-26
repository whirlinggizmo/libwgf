# ecs: actors' components, behaviors, systems, and scene files, their plain data in sparse sets
# (wgf_ecs_store.c, behind wgf_ecs_store_priv.h), which replaced flecs by measurement
# (docs/HISTORY.md, "flecs or sparse sets, measured").
wgf_layer(ecs
    SOURCES
        src/wgf_ecs.c
        src/wgf_ecs_behavior.c
        src/wgf_ecs_arcade2d.c
        src/wgf_ecs_arcade3d.c
        src/wgf_ecs_components.c
        src/wgf_ecs_dump.c
        src/wgf_ecs_query.c
        src/wgf_ecs_actor.c
        src/wgf_ecs_store.c
        src/wgf_ecs_trimesh.c
        src/wgf_ecs_scene_file.c
        src/wgf_ecs_scene_file_objects.c
        src/wgf_ecs_scene_file_reload.c
        src/wgf_ecs_scene.c
        src/wgf_ecs_scene_from_file.c
        src/wgf_ecs_tilemap.c
        src/wgf_ecs_tween.c
    DEPS
        math core platform asset gfx audio)

target_include_directories(wgf_ecs SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/deps/sokol")
if(NOT WIN32 AND NOT EMSCRIPTEN)
    find_package(Threads REQUIRED)
    target_link_libraries(wgf_ecs PRIVATE m Threads::Threads)
endif()

if(WGF_TESTS AND WGF_HEADLESS)
    wgf_test(ecs wgf_ecs_actor_test)
    wgf_test(ecs wgf_ecs_tween_test)
    wgf_test(ecs wgf_ecs_systems_test)
    wgf_test(ecs wgf_ecs_capsule_test)
    wgf_test(ecs wgf_ecs_scene_file_test)
    wgf_test(ecs wgf_ecs_scene_test)
    wgf_test(ecs wgf_ecs_scene_from_file_test)
    wgf_test(ecs wgf_ecs_scene_owner_test)
    wgf_test(ecs wgf_ecs_tilemap_test)
    if(EMSCRIPTEN)
        # an application of actors and components that doesn't call the arcade bodies, box
        # colliders, or the colliders' query doesn't link any of them: its link map read by
        # tools/check_link_map.py (wasm-ld drops what isn't reached in any build)
        wgf_test(ecs wgf_ecs_unlinked_test)
        target_link_options(wgf_ecs_unlinked_test PRIVATE
                            "-Wl,--Map=$<TARGET_FILE_DIR:wgf_ecs_unlinked_test>/wgf_ecs_unlinked_test.map")
        find_package(Python3 COMPONENTS Interpreter)
        if(Python3_FOUND)
            add_test(NAME wgf_ecs_unlinked_check
                     COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/check_link_map.py"
                             "$<TARGET_FILE_DIR:wgf_ecs_unlinked_test>/wgf_ecs_unlinked_test.map" --absent
                             wgf_ecs_arcade2d.c wgf_ecs_arcade3d.c wgf_collide2d_move_rects wgf_collide3d_move_boxes
                             wgf_collide3d_move_cells meet_boxes wgf_collide3d_box_box wgf_collide3d_sphere_box
                             wgf_ecs_query.c wgf_collider_overlap_sphere wgf_collider_cast_ray)
        endif()
        # and one that doesn't create a scene file doesn't link the scene file's reader, which the
        # ecs's stop reaches through the hook the first scene file sets; nor, with a 3D layer and
        # every optional part's query asked (wgf_app_is_emitters_enabled and the rest), any of
        # the parts, which their enables alone link (wgf_app.h)
        wgf_test(ecs wgf_ecs_unlinked_scene_file_test)
        target_link_options(wgf_ecs_unlinked_scene_file_test PRIVATE
                            "-Wl,--Map=$<TARGET_FILE_DIR:wgf_ecs_unlinked_scene_file_test>/wgf_ecs_unlinked_scene_file_test.map")
        if(Python3_FOUND)
            add_test(NAME wgf_ecs_unlinked_scene_file_check
                     COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/check_link_map.py"
                             "$<TARGET_FILE_DIR:wgf_ecs_unlinked_scene_file_test>/wgf_ecs_unlinked_scene_file_test.map"
                             --absent wgf_ecs_scene_file.c wgf_ecs_scene_file_objects.c
                             wgf_ecs_scene_file_reload.c wgf_ecs_scene_from_file.c list_scene_files
                             wgf_ecs_priv_scene_file_parse
                             wgf_gfx_priv_shadow_install wgf_light_set_shadow_casting
                             wgf_gfx_clip2d.c wgf_gfx_emitter.c wgf_gfx_emitter_scene_file.c wgf_gfx_trail.c
                             wgf_gfx_decal3d.c wgf_gfx_decal3d_simple.c
                             wgf_gfx_mesh_gltf.c
                             wgf_gfx_model_file.c wgf_gfx_environment.c wgf_gfx_font_bitmap_read.c
                             wgf_ecs_arcade2d.c wgf_ecs_arcade3d.c wgf_physics2d.c wgf_physics3d.c
                             wgf_physics3d_character.c wgf_physics3d_vehicle.c)
        endif()
    endif()
endif()

# The store measured on its own, its worst cases among the rows: built by the native Linux
# presets, run by tools/bench/measure_actors.py on linux-x64-release-headless (Linux alone,
# as the actor benchmark is).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT EMSCRIPTEN)
    add_executable(wgf_ecs_store_bench bench/wgf_ecs_store_bench.c src/wgf_ecs_store.c)
    target_include_directories(wgf_ecs_store_bench PRIVATE src)
endif()
