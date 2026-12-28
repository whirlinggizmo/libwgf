# The runtime: wgf_app_run, its loop, and what it drives, as wgrender's wgr.c.
if(WGF_BROWSER)
    set(app_autopilot_source src/wgf_app_autopilot_web.c)
else()
    set(app_autopilot_source src/wgf_app_autopilot_native.c src/wgf_app_record_native.c)
endif()

wgf_layer(app
    SOURCES
        src/wgf_app.c
        src/wgf_app_autopilot.c
        src/wgf_app_debug.c
        src/wgf_app_enable.c
        src/wgf_app_enable_arcade2d.c
        src/wgf_app_enable_arcade3d.c
        src/wgf_app_enable_bitmap_fonts.c
        src/wgf_app_enable_characters.c
        src/wgf_app_enable_clips.c
        src/wgf_app_enable_emitters.c
        src/wgf_app_enable_environments.c
        src/wgf_app_enable_gltf.c
        src/wgf_app_enable_physics2d.c
        src/wgf_app_enable_physics3d.c
        src/wgf_app_enable_shadows.c
        src/wgf_app_enable_trails.c
        src/wgf_app_enable_decals.c
        src/wgf_app_enable_vehicles.c
        src/wgf_app_frame_stats.c
        src/wgf_app_options.c
        src/wgf_app_record.c
        src/wgf_app_replay.c
        src/wgf_app_tick_clock.c
        ${app_autopilot_source}
    DEPS
        math core platform gfx ecs physics2d physics3d) # the last three for their enables alone

if(WGF_TESTS)
    wgf_test(app wgf_app_tick_clock_test)
    wgf_test(app wgf_app_options_test)
    if(WGF_HEADLESS)
        wgf_test(app wgf_app_loop_test)
        wgf_test(app wgf_app_step_test)
        wgf_test(app wgf_app_frame_stats_test)
        wgf_test(app wgf_app_frame_parts_test)
        wgf_test(app wgf_app_enable_test)
        wgf_test(app wgf_app_autopilot_test)
        wgf_test(app wgf_app_no_autopilot_test)
        if(NOT EMSCRIPTEN AND NOT ANDROID)
            # natively a failed autopilot ends the process with status 1: the run is expected to fail
            add_test(NAME wgf_app_no_autopilot_exit_test COMMAND wgf_app_no_autopilot_test --exit)
            set_tests_properties(wgf_app_no_autopilot_exit_test PROPERTIES WILL_FAIL TRUE)
        endif()
        wgf_test(app wgf_app_turn_test)
        wgf_test(app wgf_app_pads_test)
        wgf_test(app wgf_app_replay_test)
        # Recording writes a run's keystrokes to a file: Windows Defender quarantines a MinGW build
        # of that test as a keylogger (Trojan:Win64/XWorm.GHM!MTB, a false positive; MSVC's isn't
        # flagged), so it runs everywhere but a MinGW build on a Windows host. Under Wine it runs.
        if(NOT (MINGW AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows"))
            wgf_test(app wgf_app_record_test)
        endif()
    endif()
    wgf_web_test(app wgf_app_web_test 1) # reads pixels back from WebGL2
    wgf_web_test(app wgf_app_behind_web_test 1) # a GPU that is behind
endif()
