#include <math.h>
#include <stdio.h>

#include "render/wgf_gfx_render_priv.h"
#include "wgf_actor.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_scene.h"
#include "wgf_stage.h"
#include "wgf_resource.h"
#include "wgf_layer2d.h"
#include "wgf_texture.h"
#include "wgf_world.h"

/* Scenes headless: pushed, popped, and replaced at once, each switched on, off, and paused as
 * the stack specifies (opaque and pausing), the top's changes reported as events; a change through a
 * fade, made at its middle, its progress, a change refused while one runs; the transition's
 * settings, the loading scene, and the refusals. */

static int failures;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

static int near(float a, float b)
{
    return fabsf(a - b) < 1e-3f;
}

/* A scene with a 2D layer on it. */
static wgf_actor_t scene_with_layer(void)
{
    const wgf_actor_t scene = wgf_scene_create(), layer = wgf_layer2d_create();
    expect(wgf_scene_add_layer(scene, layer) && !wgf_scene_add_layer(scene, layer) &&
               !wgf_scene_add_layer(scene, scene),
           "a layer added; again, or an actor that isn't a layer: refused");
    return scene;
}

/* The world's events taken: how many of `kind` for `actor` with `other`. */
static int told(int kind, wgf_actor_t actor, wgf_actor_t other)
{
    int out[4 * 64], n, i, found = 0;
    n = wgf_world_pop_events(out, 4 * 64);
    for (i = 0; i < n; i += 4) {
        if (out[i] == kind && (wgf_actor_t)out[i + 1] == actor && (wgf_actor_t)out[i + 2] == other) found++;
    }
    return found;
}

int main(void)
{
    wgf_actor_t title, play, pause, hud, loading;

    wgf_core_priv_init();
    expect(wgf_gfx_priv_start(), "gfx");
    title = scene_with_layer();
    play = scene_with_layer();
    pause = scene_with_layer();
    hud = scene_with_layer();
    loading = scene_with_layer();
    expect(title != 0 && !wgf_actor_is_enabled(title) && wgf_actor_is_paused(title) &&
           wgf_stage_get_scene_count() == 0 &&
               wgf_stage_get_top_scene() == 0,
           "made off the stack: off and paused, none on it");
    expect(wgf_scene_is_opaque(title) && wgf_scene_is_pausing(title), "opaque and pausing to start");

    /* at once */
    expect(wgf_stage_push_scene(title) && wgf_stage_get_top_scene() == title && wgf_stage_get_scene_count() == 1,
           "pushed");
    expect(wgf_actor_is_enabled(title) && !wgf_actor_is_paused(title), "on top: on, running");
    expect(told(WGF_WORLD_EVENT_SCENE_ENTER, title, 0) == 1, "its entering reported");
    expect(wgf_stage_replace_scene(play) && wgf_stage_get_top_scene() == play && wgf_stage_get_scene_count() == 1 &&
               !wgf_actor_is_enabled(title) && wgf_actor_is_paused(title),
           "replaced: the old off the stack, off and paused");
    {
        int out[4 * 8];
        const int n = wgf_world_pop_events(out, 4 * 8);
        expect(n == 8 && out[0] == WGF_WORLD_EVENT_SCENE_EXIT && (wgf_actor_t)out[1] == title &&
                   (wgf_actor_t)out[2] == play && out[4] == WGF_WORLD_EVENT_SCENE_ENTER &&
                   (wgf_actor_t)out[5] == play &&
                   (wgf_actor_t)out[6] == title,
               "the one leaving reported, then the one coming");
    }
    expect(wgf_scene_set_opaque(pause, false) && !wgf_scene_is_opaque(pause), "a pause menu, not opaque");
    expect(wgf_stage_push_scene(pause) && wgf_stage_get_scene_count() == 2 && wgf_stage_get_scene(0) == play &&
               wgf_stage_get_scene(1) == pause,
           "pushed over play");
    expect(wgf_actor_is_enabled(play) && wgf_actor_is_paused(play) &&
               wgf_actor_is_paused_in_tree(wgf_scene_get_layer(play, 0)) && wgf_scene_get_layer_count(play) == 1 &&
               !wgf_actor_is_paused(pause),
           "play under it: on, paused, its layer paused in the tree");
    told(0, 0, 0);
    expect(wgf_stage_pop_scene() && wgf_stage_get_top_scene() == play && !wgf_actor_is_paused(play) &&
               !wgf_actor_is_enabled(pause),
           "popped: play running again, the menu off");
    expect(told(WGF_WORLD_EVENT_SCENE_ENTER, play, pause) == 1,
           "play's coming back reported, with the menu it was under");
    expect(wgf_scene_set_pausing(hud, false) && wgf_stage_push_scene(hud) && !wgf_actor_is_paused(play),
           "a HUD that doesn't pause: play runs on under it");
    wgf_stage_draw(); /* outside a frame: nothing, and it doesn't go wrong */
    expect(wgf_stage_pop_scene() && wgf_stage_get_top_scene() == play, "the HUD popped");

    /* refused */
    expect(!wgf_stage_push_scene(play) && !wgf_stage_pop_scene() && !wgf_stage_push_scene(0) &&
           !wgf_stage_push_scene(12345) &&
               !wgf_stage_replace_scene(play) && !wgf_stage_get_scene(5) && !wgf_scene_set_opaque(0, true),
           "one on the stack already, the bottom one alone, not an actor: refused");

    /* through a fade: covered over half its seconds, changed at the middle, uncovered */
    expect(wgf_stage_set_transition(WGF_TRANSITION_FADE, 1.0f) && wgf_stage_get_transition() == WGF_TRANSITION_FADE &&
               near(wgf_stage_get_transition_seconds(), 1.0f),
           "a fade of a second");
    expect(wgf_stage_set_transition_ease(WGF_EASING_QUAD_IN) &&
               wgf_stage_get_transition_ease() == WGF_EASING_QUAD_IN &&
               wgf_stage_set_transition_ease(WGF_EASING_LINEAR),
           "its ease");
    wgf_stage_set_transition_color(wgf_color_make(255, 255, 255, 255));
    expect(wgf_stage_get_transition_color() == wgf_color_make(255, 255, 255, 255), "its color");
    expect(wgf_stage_push_scene(pause) && wgf_stage_is_changing() && wgf_stage_get_top_scene() == play,
           "pushed: not yet");
    wgf_core_priv_part_update(0.25f);
    expect(near(wgf_stage_get_change_progress(), 0.25f) && wgf_stage_get_top_scene() == play, "covering, halfway");
    expect(!wgf_stage_pop_scene() && !wgf_stage_push_scene(title), "another change while it runs: refused");
    wgf_core_priv_part_update(0.25f);
    expect(wgf_stage_get_top_scene() == pause && near(wgf_stage_get_change_progress(), 0.5f),
           "covered: changed at the middle");
    wgf_core_priv_part_update(0.25f);
    expect(near(wgf_stage_get_change_progress(), 0.75f), "uncovering");
    wgf_core_priv_part_update(0.3f);
    expect(!wgf_stage_is_changing() && near(wgf_stage_get_change_progress(), 0.0f), "done");

    /* the loading scene, and progress with nothing waiting */
    expect(wgf_stage_set_loading_scene(loading) && wgf_stage_get_loading_scene() == loading &&
               near(wgf_stage_get_load_progress(), 1.0f) && !wgf_actor_is_enabled(loading),
           "a loading scene, off while loads aren't waiting");
    expect(!wgf_scene_set_assets(play, 12345) && wgf_scene_set_assets(play, 0) && wgf_scene_get_assets(play) == 0,
           "assets: a task, or none");
    expect(!wgf_stage_set_transition((wgf_transition_t)99, 1) &&
               !wgf_stage_set_transition(WGF_TRANSITION_FADE, NAN) &&
               !wgf_stage_set_transition_ease((wgf_easing_t)99),
           "a kind or an ease that isn't one, seconds that aren't: refused");

    { /* a change waiting on a load: held, the loading scene shown and running, until it settles */
        const wgf_texture_t pending = wgf_texture_create("scene_test/nothing.png");
        int i;
        wgf_stage_set_transition(WGF_TRANSITION_NONE, 0);
        expect(!wgf_scene_is_wait_loads(title) && wgf_scene_set_wait_loads(title, true) &&
                   wgf_scene_is_wait_loads(title),
               "set to wait for every load pending");
        expect(wgf_stage_push_scene(title) && wgf_stage_is_changing() && wgf_stage_get_top_scene() == pause,
               "a load pending: the change waits");
        wgf_core_priv_part_update(0.0f);
        expect(wgf_actor_is_enabled(loading) && !wgf_actor_is_paused(loading) &&
                   near(wgf_stage_get_change_progress(), 0.5f),
               "the loading scene shown, running");
        for (i = 0; i < 1000 && wgf_stage_is_changing(); i++) { /* loads moved on, and the scenes' part */
            wgf_core_priv_update();
            wgf_core_priv_part_update(0.0f);
        }
        expect(!wgf_stage_is_changing() && wgf_stage_get_top_scene() == title && !wgf_actor_is_enabled(loading),
               "the load settled: changed, the loading scene put away");
        wgf_resource_release(pending);
        wgf_stage_pop_scene();
    }

    /* a scene destroyed on the stack leaves it */
    wgf_stage_set_transition(WGF_TRANSITION_NONE, 0);
    wgf_actor_destroy(pause, WGF_ACTOR_DESTROY_CHILDREN);
    expect(wgf_stage_get_scene_count() == 1 && wgf_stage_get_top_scene() == play, "destroyed: off the stack");

    wgf_world_clear();
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    if (failures == 0) printf("wgf_ecs_scene_test: all passed\n");
    return failures == 0 ? 0 : 1;
}
