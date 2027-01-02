#ifndef WGF_CORE_PART_PRIV_H
#define WGF_CORE_PART_PRIV_H

#include <stdbool.h>

/* libwgf's optional parts (CONVENTIONS.md, "An optional part is reached through its
 * hook"; ARCHITECTURE.md, "Optional parts"), every layer's on one list. The
 * frame, the runtime, and the stops never call a part by name: a part installs itself
 * the first time the application creates one of it, and they run it through this list, so
 * an application that never creates one doesn't link it. wgrender's registered modules
 * (wgri_module_t, its src/wgr_module.c) without the constructors: code doesn't run before
 * main but a static table's filling (WGF_CORE_PRIV_ON_LINK). A layer's other hooks
 * (gfx's draw and pick hooks, its actor kinds) stay its own. */

/* The layer a part belongs to: its stop runs when that layer stops (gfx's while the GPU
 * is there), every other's at core's shutdown. */
typedef enum wgf_core_priv_part_layer_t {
    WGF_CORE_PRIV_PART_LAYER_GFX,
    WGF_CORE_PRIV_PART_LAYER_AUDIO,
    WGF_CORE_PRIV_PART_LAYER_ASSET, /* and net; stopped after gfx and audio, whose loads it locates */
} wgf_core_priv_part_layer_t;

/* Where a part runs among the others: update, flush, end_frame, restore, and stop run in
 * this order. Naming a part here doesn't link anything. */
typedef enum wgf_core_priv_part_order_t {
    WGF_CORE_PRIV_PART_NAV_AGENTS, /* agents on navmeshes (nav/): they set the velocities the ecs's bodies move by */
    WGF_CORE_PRIV_PART_ECS,       /* actors' components and their systems (ecs/), whose actors the rest draw */
    WGF_CORE_PRIV_PART_PHYSICS2D, /* 2D bodies (physics2d/): ticked after the ecs's systems */
    WGF_CORE_PRIV_PART_PHYSICS3D, /* bodies and vehicles (physics3d/): ticked after the ecs's systems */
    WGF_CORE_PRIV_PART_TWEENS,    /* tweens (libwgf/ecs/src/wgf_ecs_tween.c): ticked after the ecs's systems and
                                     physics */
    WGF_CORE_PRIV_PART_NAVMESHES, /* navmeshes (nav/), built again as their levels' models load or change */
    WGF_CORE_PRIV_PART_SCENES,   /* the scene stack's changes (libwgf/ecs/src/wgf_ecs_scene.c), on real time */
    WGF_CORE_PRIV_PART_ANIMATION, /* models' animations (libwgf/gfx/src/layer/wgf_gfx_animation.c): before follow */
    WGF_CORE_PRIV_PART_BLEND_SPACES, /* blend spaces (libwgf/gfx/src/layer/wgf_gfx_blend_space.c), after the players */
    WGF_CORE_PRIV_PART_FOLLOW,    /* cameras that follow (libwgf/gfx/src/actor/wgf_gfx_follow.c): after what moves
                                     their targets */
    WGF_CORE_PRIV_PART_FLY,       /* cameras flown by input (libwgf/gfx/src/actor/wgf_gfx_fly.c) */
    WGF_CORE_PRIV_PART_POINTER,   /* the pointer over actors (libwgf/gfx/src/actor/wgf_gfx_pointer.c) */
    WGF_CORE_PRIV_PART_PICKS,     /* sprites' texels for picking (libwgf/gfx/src/actor/wgf_gfx_pick2d.c): before the
                                     images */
    WGF_CORE_PRIV_PART_TEXT,      /* fonts and fontstash (libwgf/gfx/src/text/wgf_gfx_font.c) */
    WGF_CORE_PRIV_PART_LAYER3D,   /* 3D layers' frames and their GPU objects (libwgf/gfx/src/layer/) */
    WGF_CORE_PRIV_PART_SHADOWS,   /* shadow maps (libwgf/gfx/src/layer/wgf_gfx_shadow.c): drawn as the frame flushes */
    WGF_CORE_PRIV_PART_LIGHT_CELLS, /* lights read by the pixel (libwgf/gfx/src/layer/wgf_gfx_light_cells.c): flushed
                                       after the shadows, whose fits its tables have */
    WGF_CORE_PRIV_PART_ENVIRONMENT, /* environments (libwgf/gfx/src/layer/wgf_gfx_environment.c) */
    WGF_CORE_PRIV_PART_TEXTURE_READS, /* textures read back (libwgf/gfx/src/texture/wgf_gfx_texture_read.c) */
    WGF_CORE_PRIV_PART_IMAGES,    /* images on the CPU (libwgf/gfx/src/texture/wgf_gfx_image.c) */
    WGF_CORE_PRIV_PART_SCALE3D,   /* the 3D scale's targets (libwgf/gfx/src/layer/wgf_gfx_layer3d_scale.c) */
    WGF_CORE_PRIV_PART_EFFECTS,   /* screen effects (libwgf/gfx/src/render/wgf_gfx_render_effect.c), before the
                                     materials they reference */
    WGF_CORE_PRIV_PART_MESH_MERGES, /* meshes merged (libwgf/gfx/src/mesh/wgf_gfx_mesh_merge.c), before the meshes
                                       they wait for */
    WGF_CORE_PRIV_PART_MESHES,    /* meshes (libwgf/gfx/src/mesh/), stopped before the materials they reference */
    WGF_CORE_PRIV_PART_MATERIALS, /* materials (libwgf/gfx/src/material/) */
    WGF_CORE_PRIV_PART_SHADERS,   /* custom shaders (libwgf/gfx/src/material/wgf_gfx_shader.c), after the materials
                                     referencing them */
    WGF_CORE_PRIV_PART_CUBEMAPS,  /* cubemaps (libwgf/gfx/src/texture/wgf_gfx_cubemap.c), after the materials */
    WGF_CORE_PRIV_PART_SPRITES,   /* a 3D layer's instanced sprites (libwgf/gfx/src/sprite/wgf_gfx_sprite_batch.c) */
    WGF_CORE_PRIV_PART_SHEETS,    /* sprites playing sheets' clips (libwgf/gfx/src/sprite/wgf_gfx_sheet.c) */
    WGF_CORE_PRIV_PART_TILEMAPS,  /* Tiled maps and their placed layers' animated tiles (libwgf/gfx/src/tilemap/) */
    WGF_CORE_PRIV_PART_SPRITE_BATCHES, /* 2D sprite batches' GPU buffers
                                          (libwgf/gfx/src/sprite/wgf_gfx_sprite_batch2d.c) */
    WGF_CORE_PRIV_PART_SPRITE_RUNS, /* 2D sprites' runs and their GPU buffer
                                       (libwgf/gfx/src/sprite/wgf_gfx_sprite_run.c) */
    WGF_CORE_PRIV_PART_PARTICLES, /* emitters (libwgf/gfx/src/emitter/wgf_gfx_emitter.c): after the ecs, which may
                                     end one */
    WGF_CORE_PRIV_PART_TRAILS,    /* 3D trails (libwgf/gfx/src/trail/wgf_gfx_trail.c) */
    WGF_CORE_PRIV_PART_LOOK3D,    /* 3D layers' bloom and grading (libwgf/gfx/src/layer/wgf_gfx_layer3d_look.c) */
    WGF_CORE_PRIV_PART_TWINS,     /* pipelines for targets unlike the screen
                                     (libwgf/gfx/src/render/wgf_gfx_render_twins.c) */
    WGF_CORE_PRIV_PART_LIGHT_VOLUMES, /* light volumes (libwgf/gfx/src/layer/wgf_gfx_light_volume.c) */
    WGF_CORE_PRIV_PART_FOG,       /* 3D layers' fog (libwgf/gfx/src/layer/wgf_gfx_fog.c) */
    WGF_CORE_PRIV_PART_DECALS,    /* 3D decals (libwgf/gfx/src/decal/wgf_gfx_decal3d.c) */
    WGF_CORE_PRIV_PART_SIMPLE_DECALS, /* a layer's at SIMPLE (libwgf/gfx/src/decal/wgf_gfx_decal3d_simple.c) */
    WGF_CORE_PRIV_PART_OUTLINES,  /* models' outlines (libwgf/gfx/src/layer/wgf_gfx_outline.c) */
    WGF_CORE_PRIV_PART_UI,        /* layout and widgets (ui/) */
    WGF_CORE_PRIV_PART_AUDIO,     /* sounds, voices, the mixer (audio/) */
    WGF_CORE_PRIV_PART_TEXT_BUFFERS, /* text buffers (libwgf/asset/src/wgf_asset_text_buffer.c), before the asset
                                        part, which locates their loads */
    WGF_CORE_PRIV_PART_ASSET,     /* where files come from: fetching, the cache (asset/) */
    WGF_CORE_PRIV_PART_HTTP,      /* HTTP requests (libwgf/net/src/wgf_net_http.c) */
    WGF_CORE_PRIV_PART_WEBSOCKETS, /* WebSockets (libwgf/net/src/wgf_net_websocket.c) */
    WGF_CORE_PRIV_PART_WEBTRANSPORT, /* WebTransport sessions (libwgf/net/src/wgf_net_webtransport.c) */
    WGF_CORE_PRIV_PART_NET_LISTENER, /* network listeners, closed at shutdown (libwgf/net/src/wgf_net.c) */
} wgf_core_priv_part_order_t;

/* The parts of a frame's work timed (wgf_debug_get_frame_part_time's, its enum's values plus 1): what a
 * part's update and tick are counted in, or what app, ecs, and gfx count by themselves. */
typedef enum wgf_core_priv_timed_t {
    WGF_CORE_PRIV_TIMED_NONE = 0,
    WGF_CORE_PRIV_TIMED_PHYSICS,
    WGF_CORE_PRIV_TIMED_ANIMATION,
    WGF_CORE_PRIV_TIMED_SKINNING,
    WGF_CORE_PRIV_TIMED_DRAW,
    WGF_CORE_PRIV_TIMED_APP,
    WGF_CORE_PRIV_TIMED_COUNT
} wgf_core_priv_timed_t;

typedef struct wgf_core_priv_part_t {
    const char *name;
    wgf_core_priv_part_layer_t layer;
    wgf_core_priv_part_order_t order;
    wgf_core_priv_timed_t timed; /* what its update and tick are counted in, while parts are timed */
    /* every frame, in the parts' order, with the frame's dt: app's runtime runs it
       (wgf_core_priv_part_update) after the ticks and before the frame callback, where
       wgrender's runtime ran its modules' updates */
    void (*update)(float dt);
    /* every frame, before its ticks, once its input is in: what the ticks and the frame read
       (the pointer over actors) */
    void (*begin_frame)(void);
    /* every tick, just before the application's: a module's state as the tick begins (ecs) */
    void (*tick_begin)(void);
    /* every tick, after the application's, with the tick's dt: a module's systems (ecs) */
    void (*tick)(float dt);
    void (*flush)(void);     /* gfx's frame end, before any pass: the frame's records to the GPU */
    void (*end_frame)(void); /* after gfx's frame is submitted */
    /* the GPU's context restored after a loss (the web's WebGL): what the part retains on the
       GPU sent again, before the frame the context is back in (gfx's; sokol's objects are made
       again under their ids first, empty but for small ones, wgf_platform_priv.h) */
    void (*restore)(void);
    void (*stop)(void);      /* when its layer stops: what it retains released */
    /* the part's state as text, for an autopilot run's dump (ecs: the world as a scene file); its
       to keep until its next dump */
    const char *(*dump)(void);
    bool installed;          /* on the list; its layer's stop clears it */
    struct wgf_core_priv_part_t *next;
} wgf_core_priv_part_t;

/* Place `part` (a static) on the list, in its order; nothing when it is already there. */
void wgf_core_priv_part_install(wgf_core_priv_part_t *part);

/* The frame's work timed by part (wgf_debug_get_frame_part_time). Timing is started at the first
 * query, on from the next frame's start, so every frame timed is timed whole, and lasts until core's
 * shutdown; until it is started, it isn't linked, and the clock isn't read. The main thread's.
 * - wgf_core_priv_timing_begin and _end: a span of work counted in `timed`, less the spans begun and
 *   ended within it, which count in their own (a layer drawn in the frame callback counts in drawing,
 *   not in the app's part). Every begin has its end, in the same frame.
 * - wgf_core_priv_timing_end_frame: this frame's figures retained as the last frame's, and the
 *   next frame's counted from 0.
 * - wgf_core_priv_timing_get: the last frame's figure for `timed`, in seconds. */
void wgf_core_priv_timing_begin(void);
void wgf_core_priv_timing_end(wgf_core_priv_timed_t timed);
void wgf_core_priv_timing_end_frame(void);

/* wgf_core_timing.c: what those reach through the hooks that start sets. */
typedef struct wgf_core_priv_timing_hooks_t {
    void (*begin)(void);
    void (*end)(wgf_core_priv_timed_t timed);
    void (*end_frame)(void);
} wgf_core_priv_timing_hooks_t;
void wgf_core_priv_timing_set_hooks(const wgf_core_priv_timing_hooks_t *hooks);
bool wgf_core_priv_timing_is_started(void);
void wgf_core_priv_timing_start(void);
double wgf_core_priv_timing_get(wgf_core_priv_timed_t timed);

/* Every part's update, in order: the frame's (app's runtime). */
void wgf_core_priv_part_update(float dt);

/* The updates of the parts from `first` to `last` in the order, for a program that doesn't run
 * libwgf's frame (net's clients, through wgf_net_update). */
void wgf_core_priv_part_update_orders(wgf_core_priv_part_order_t first, wgf_core_priv_part_order_t last, float dt);

/* That libwgf's frame runs the parts' updates, so nothing else does: set by app's runtime as it
 * starts core, cleared at core's shutdown. Whether it is set. */
void wgf_core_priv_part_set_framed(void);
bool wgf_core_priv_part_is_framed(void);

/* Every part's begin_frame, in order. */
void wgf_core_priv_part_begin_frame(void);

/* Every part's tick_begin, and every part's tick, in order. */
void wgf_core_priv_part_tick_begin(void);
void wgf_core_priv_part_tick(float dt);

/* How far the frame being drawn is into the next tick, 0 up to 1 (wgf_loop.h's tick
 * fraction), which app's runtime sets before the parts' updates, for a part drawing
 * ticked state smoothly (the ecs's actors). */
void wgf_core_priv_part_set_fraction(float fraction);
float wgf_core_priv_part_get_fraction(void);

/* Whether the game is suspended this frame: by wgf_loop_set_suspended, held against the
 * orientation it is made for, or unfocused with wgf_loop_set_suspend_unfocused. App's runtime
 * sets it at each frame's start, and what moves by itself reads it: a suspendable actor is
 * paused in the tree (gfx), a number's tween waits (ecs), physics doesn't step, and a
 * suspendable voice holds where it is (audio). */
void wgf_core_priv_set_suspended(bool suspended);
bool wgf_core_priv_is_suspended(void);

/* Every part of `layer` stopped, in order, then taken off the list, its installed and
 * next cleared: the next run's first create installs it again. */
void wgf_core_priv_part_stop(wgf_core_priv_part_layer_t layer);

/* The parts, for the frame's flush and end and for tests: the first on the list. */
const wgf_core_priv_part_t *wgf_core_priv_part_list(void);

#endif /* WGF_CORE_PART_PRIV_H */
