#ifndef WGF_GFX_LAYER3D_PRIV_H
#define WGF_GFX_LAYER3D_PRIV_H

#include <stdbool.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_mat4.h"
#include "wgf_vec3.h"

/* Layers, their lights, and their models, for gfx's own code: lighting as libwgt's
 * (wgrender's wgr_light): a layer's draw gathers its lights into a list, and each model
 * is lit by the up to 8 of them that reach it most. */

#define WGF_GFX_PRIV_MAX_DRAW_LIGHTS 8   /* lights a model is drawn with (the shader's array) */
#define WGF_GFX_PRIV_MODEL_SHADOWS 4     /* of them, how many shadow a model by default */
#define WGF_GFX_PRIV_MAX_PIXEL_LIGHTS 16 /* and a pixel, where its layer is lit so (wgf_gfx_light_cells.c) */
#define WGF_GFX_PRIV_MAX_LAYER_LIGHTS 256 /* lights considered in one layer's draw */

/* A light as it shades, in its layer's space. */
typedef struct wgf_gfx_priv_layer3d_light_t {
    wgf_actor_t actor;
    int type;             /* wgf_light_type_t */
    wgf_vec3_t radiance;  /* linear color * intensity */
    wgf_vec3_t position;
    wgf_vec3_t direction; /* normalized, the way the light travels */
    float range;          /* 0 = unlimited */
    float specular;       /* how much of its highlight shows, 0..1: at 0, the cheaper loop's */
    int priority;         /* taken before those of a lower one, whatever their strengths */
    int mask;             /* the light layers it lights */
    int volumes;          /* the frame's light volumes that have it baked in, a bit each */
    float cos_inner;
    float cos_outer;
    bool shadow_casting;  /* set to cast */
    int shadow_slot;      /* its slot among the draw's casting lights; -1 none (the layer's draw assigns it one) */
    float shadow_distance;
    int shadow_map_size;
    float shadow_strength;
    int shadow_filter; /* wgf_light_shadow_filter_t */
    wgf_vec3_t shadow_tint; /* linear */
    float shadow_bias_constant, shadow_bias_slope;
} wgf_gfx_priv_layer3d_light_t;

/* The material that a model's part `slot` is drawn with: its own, else its mesh's. */
wgf_material_t wgf_gfx_priv_model_material(const wgf_gfx_priv_actor_t *actor_ptr, wgf_mesh_t mesh, int slot);

/* Whether a model casts and receives shadows: its own settings, and a glTF file's node its root's too. */
void wgf_gfx_priv_model_shadow_settings(const wgf_gfx_priv_actor_t *actor_ptr, bool *casts, bool *receives);

/* `light` (a light actor, its record `light_ptr`) as it shades, placed by `world`. */
void wgf_gfx_priv_light_resolve(const wgf_gfx_priv_actor_t *light_ptr, wgf_mat4_t world,
                                wgf_gfx_priv_layer3d_light_t *out);

/* How much of `light` arrives at `at`, a share of its radiance, with the unit vector to it and how far it is. */
float wgf_gfx_priv_light_arriving(const wgf_gfx_priv_layer3d_light_t *light, wgf_vec3_t at, wgf_vec3_t *to,
                                  float *distance);

/* Up to `max_out` of the `count` lights for a model on the light layers `layers` whose box in the layer is
 * [world_min, world_max], strongest estimated contribution first; equal ones preserve the
 * lights' order. Those baked into a volume of `left_out` aren't taken. Writes indices into `lights` and returns
 * how many. */
int wgf_gfx_priv_light_select(const wgf_gfx_priv_layer3d_light_t *lights, int count, int layers, int left_out,
                              wgf_vec3_t world_min, wgf_vec3_t world_max, int *out_indices, int max_out);
/* The `count` selected, those with a highlight moved before those without, each kind in its order;
 * returns how many have one, and whether each of them shows all of it. The shader's first loop is theirs. */
int wgf_gfx_priv_light_highlights_first(const wgf_gfx_priv_layer3d_light_t *lights, int *indices, int count,
                                        bool *whole);

/* The particles part's hooks (wgf_gfx_emitter.c), set by the first emitter, so a layer
 * doesn't name a part: `record` records a 3D emitter's particles for the frame through
 * `view_proj` with the camera's right and up, reporting its alpha mode (wgf_alpha_mode_t),
 * and returns the draw's number (-1: nothing to draw); `draw` draws it in the open pass. */
/* A sprite drawn with a material, made a layer's item (wgf_gfx_sprite_material.c): `item`
 * (zeroed) given its quad as its mesh (one unit across in x and y, facing +z, its texture
 * coordinates 0, 0 at its top left), placed where `quad` would be drawn seen through `view`,
 * its material, its region of its texture, and how its alpha draws; false for a quad with
 * no face. Set by the first sprite given a material, so a layer whose sprites don't have one
 * doesn't link any of it. */
struct wgf_gfx_priv_layer3d_item_t;
struct wgf_gfx_priv_sprite_quad_t;
typedef bool (*wgf_gfx_priv_sprite_item_t)(const wgf_gfx_priv_actor_t *sprite,
                                           const struct wgf_gfx_priv_sprite_quad_t *quad,
                                           const wgf_gfx_priv_sprite_view_t *view,
                                           struct wgf_gfx_priv_layer3d_item_t *item);
void wgf_gfx_priv_set_sprite_item(wgf_gfx_priv_sprite_item_t fill);

/* A nine-slice sprite cut into its pieces (wgf_gfx_priv_sprite_nine3d), into nine at `pieces`: set by the first
 * sprite given borders, so a layer whose sprites don't have them doesn't link any of it. */
typedef int (*wgf_gfx_priv_sprite_nine_t)(const wgf_gfx_priv_actor_t *sprite, wgf_mat4_t world,
                                          const struct wgf_gfx_priv_sprite_quad_t *whole,
                                          struct wgf_gfx_priv_sprite_quad_t *pieces);
void wgf_gfx_priv_set_sprite_nine(wgf_gfx_priv_sprite_nine_t cut);

/* A layer's view drawn at the 3D scale (wgf_gfx_layer3d_scale.c), set by wgf_render_set_3d_scale: given the
 * layer, its camera, and what draws the view where the frame is now (`screen`: the view is the screen's), it
 * draws the view scaled and returns true, or returns false to have it drawn as it is. */
typedef bool (*wgf_gfx_priv_layer3d_scaled_t)(wgf_actor_t layer, wgf_actor_t camera,
                                              void (*draw)(wgf_actor_t layer, wgf_actor_t camera, bool screen));
void wgf_gfx_priv_set_layer3d_scaled(wgf_gfx_priv_layer3d_scaled_t scaled);
/* The scale itself, 1 until it is set. */
void wgf_gfx_priv_layer3d_set_scale(float scale);
float wgf_gfx_priv_layer3d_get_scale(void);
/* And the samples a view of the screen is drawn with, 0 the screen's (wgf_render_set_3d_msaa_samples). */
void wgf_gfx_priv_layer3d_set_samples(int samples);
int wgf_gfx_priv_layer3d_get_samples(void);
/* The same for a layer with bloom or grading (wgf_gfx_layer3d_look.c), asked before the scale's, whose scale it
 * draws at itself. */
void wgf_gfx_priv_set_layer3d_look(wgf_gfx_priv_layer3d_scaled_t look);

/* What a layer's draw lights with: its lights, its ambient light (linear, its environment's from every side
 * included), and its exposure. */
typedef struct wgf_gfx_priv_layer3d_light_here_t {
    const wgf_gfx_priv_layer3d_light_t *lights;
    int count;
    float ambient[3];
    float exposure; /* a scale, 2^EV */
    /* wgf_gfx_priv_light_select, by its address: a 2D application with particles doesn't link the lights */
    int (*select)(const wgf_gfx_priv_layer3d_light_t *lights, int count, int layers, int left_out,
                  wgf_vec3_t world_min, wgf_vec3_t world_max, int *out_indices, int max_out);
} wgf_gfx_priv_layer3d_light_here_t;

/* What draws an actor of a kind whose part draws it itself, a 3D emitter or a trail: set as its part is
 * installed, NULL as it stops. `record` is asked in the layer's walk, with where the actor is drawn in
 * the layer, the view, the camera's right and up, and the layer's light: it returns the draw's index, or
 * -1 for none, and its wgf_alpha_mode_t; `draw` then draws it in its place among the layer's. */
typedef struct wgf_gfx_priv_self_drawn_t {
    int (*record)(wgf_actor_t actor, const wgf_mat4_t *world, const float view_proj[16], wgf_vec3_t axis_x,
                  wgf_vec3_t axis_y, const wgf_gfx_priv_layer3d_light_here_t *light, int *mode);
    void (*draw)(int index);
} wgf_gfx_priv_self_drawn_t;
void wgf_gfx_priv_set_self_drawn(wgf_actor_kind_t kind, const wgf_gfx_priv_self_drawn_t *drawn);

/* How many of its lights may shadow a model: its own count, or, a glTF file's node without one, its
 * root's (wgf_model_set_max_shadows). */
int wgf_gfx_priv_model_max_shadows(const wgf_gfx_priv_actor_t *model_ptr);

/* For tests: how many parts the frame's layer draws retained (after culling), and how many
 * lights part `item` of them is lit by (-1 for none). */
int wgf_gfx_priv_layer3d_get_item_count(void);
/* For tests: the draws the last frame's shading pass made (a run of alike parts one draw). */
int wgf_gfx_priv_layer3d_get_draw_calls(void);
int wgf_gfx_priv_layer3d_get_item_lights(int item);
/* And how many of them, its first, have a highlight. */
int wgf_gfx_priv_layer3d_get_item_highlights(int item);
/* For tests: every lit fragment shader's text that is linked given a light volume's light, how many could be, and how
 * many couldn't into `unpatched`. */
int wgf_gfx_priv_layer3d_patch_all(int *unpatched);
/* And which of them shadow it, a bit each. */
int wgf_gfx_priv_layer3d_get_item_shadowed(int item);
/* For tests: item `item`'s placement (a skinned part's its root's); and the joint matrices
 * the frame's draws wrote so far, and matrix `index` of them. False for one it hasn't. */
bool wgf_gfx_priv_layer3d_get_item_world(int item, wgf_mat4_t *world);
int wgf_gfx_priv_layer3d_get_joint_count(void);
bool wgf_gfx_priv_layer3d_get_joint(int index, wgf_mat4_t *joint);
/* The box around a sphere (`center`, `radius`) placed by `m`, exact under any scale or shear: a
 * skinned part's box is its joints' spheres posed so. A sphere's radius times the matrix's
 * longest column fell short of it under shear, which culled a part in view. */
void wgf_gfx_priv_layer3d_sphere_box(const wgf_mat4_t *m, wgf_vec3_t center, float radius, wgf_vec3_t *lo,
                                     wgf_vec3_t *hi);

#endif
