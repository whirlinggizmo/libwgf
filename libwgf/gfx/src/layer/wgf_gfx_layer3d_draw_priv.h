#ifndef WGF_GFX_LAYER3D_DRAW_PRIV_H
#define WGF_GFX_LAYER3D_DRAW_PRIV_H

#include <stdbool.h>
#include <stdint.h>

#include "sokol_gfx.h"
#include "decal/wgf_gfx_decal3d_priv.h"
#include "layer/wgf_gfx_environment_priv.h"
#include "layer/wgf_gfx_fog_priv.h"
#include "layer/wgf_gfx_light_volume_priv.h"
#include "layer/wgf_gfx_shadow_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "wgf_mat4.h"
#include "wgf_material.h"
#include "wgf_mesh.h"

/* A model's fragment shaders (wgf_gfx_model.glsl): unlit, and lit with any of shadows,
 * environment, and maps, each with the alpha test or without. */
#define MODEL_FRAGMENTS 26

/* A layer's frame as wgf_gfx_layer3d.c records it -- its items, its draws, and the GPU's
 * objects they are drawn with -- for the code that draws an item it doesn't: a custom
 * material's (wgf_gfx_layer3d_custom.c), reached through the material's hooks
 * (material/wgf_gfx_material_priv.h), so an application without one doesn't link any of it. */

struct wgf_gfx_priv_material_t; /* material/wgf_gfx_material_priv.h */

typedef struct wgf_gfx_priv_layer3d_item_t {
    wgf_mat4_t world;
    wgf_mesh_t mesh;
    int primitive;
    wgf_material_t material;
    float tint[4];   /* linear */
    int mask_tint;   /* its model's mask tint: how far each sRGB channel is below 255, 0xRRGGBB; 0 white */
    float value;     /* its model's instance value (wgf_model_set_instance_value); 0 for what doesn't have one */
    bool blended;    /* drawn after the opaque ones, back to front, depth not written */
    bool additive;   /* an ADD emitter's: after the blended ones */
    int self_drawn;  /* an emitter's or a trail's draw, its own part's; -1, a model's part */
    void (*draw_self)(int index); /* what draws it */
    int sprite;      /* a see-through sprite's, into the frame's sprites, until it is recorded; -1 none */
    int sprite_batch, sprite_batches; /* sprites: their first batch and how many (0: in the one before) */
    int text;        /* a text's: its index into the draw's texts until recorded, then its side layer; -1 none */
    int record;      /* a model part's, in the instance texture: model parts numbered in drawing order */
    bool mirrored;   /* its placement turns its triangles' winding (a negative determinant) */
    bool sided_known, double_sided; /* its material's, read as a model's part is made; else looked up */
    bool skinned;    /* posed by its skin's joints (`world` its file root's placement) */
    int joint_base;  /* a skinned one's first joint matrix among the frame's */
    float depth;     /* along the camera's view, for the sort */
    int order;       /* as found, so equal depths preserve it */
    uint64_t group;  /* its group key's hash: alike opaque ones sorted together */
    int lights[WGF_GFX_PRIV_MAX_DRAW_LIGHTS]; /* into the draw's lights */
    int light_count;
    int volume; /* the light volume it is lit by, the frame's, from 1; 0 none */
    int cells;  /* its pixels' lights: which of the draw's lists, from 1 (wgf_gfx_light_cells.c); 0: `lights` */
    bool many_lights; /* and they may be more than 8 */
    int highlights; /* how many of them, its first, have a highlight (wgf_light_set_specular) */
    bool highlights_whole; /* and each of its lights shows all of its own */
    bool casting, receiving; /* shadows: its model's */
    int decal_count, decals[WGF_GFX_PRIV_MAX_DRAW_DECALS]; /* laid on it, into the decals' part's of the frame */
    bool receives_decals; /* at SIMPLE: a lit part that isn't skinned, on `decal_layer`s */
    int decal_layer;
    unsigned char shadowed;  /* which of its lights shadow it: a bit each, by their place in `lights` */
    int outline;             /* its model's outline among the frame's, from 1 (wgf_gfx_outline.c); 0 none */
    bool shadow_only;        /* out of view, retained for its shadow: drawn into the shadow map alone */
    wgf_vec3_t box_lo, box_hi; /* its model's box in the layer */
    /* a sprite drawn with a material: a quad shaded as a model's part is, seen from both sides,
       its texture the material's base color texture, over its region of it */
    bool material_sprite;
    sg_view base_view;
    sg_sampler base_sampler;
    float uv[4];  /* its region: its texture coordinates' scale (x, y) and offset (z, w) */
    float cutoff; /* its alpha cutoff (MASK); 0 none */
} wgf_gfx_priv_layer3d_item_t;

typedef struct wgf_gfx_priv_layer3d_draw_t {
    int first, count; /* its items */
    int first_light, light_count;
    bool volumes; /* it has baked light volumes (wgf_gfx_light_volume.c) */
    int cells; /* its table of lights read by the pixel, the frame's, from 1 (wgf_gfx_light_cells.c); 0 none */
    int simple_decals; /* its decals' batch at SIMPLE; -1: none */
    int shapes; /* its 3D shapes' side layer of immediate mode (-1: none), drawn after its opaque models */
    wgf_actor_t layer;
    bool screen;         /* drawn for the screen: in its pass, or in a target the 3D scale draws it into */
    bool flipped;        /* drawn with clip space's y flipped (a render target on GL) */
    wgf_mat4_t view_proj;
    wgf_mat4_t clip_proj; /* what its own drawing sees through: view_proj, flipped when it is */
    wgf_vec3_t camera_position;
    float ambient[3]; /* linear, times its intensity */
    int tonemap;
    float exposure;
    bool fogged; /* seen through the layer's fog, which is `fog` (wgf_gfx_fog.c) */
    wgf_gfx_priv_fog_block_t fog;
    int viewport[4]; /* the visible area, in the pass's pixels */
    wgf_gfx_priv_shadow_camera_t shadow_camera; /* what its shadows are fitted around */
    int shadow_count;                           /* its lights with a shadow slot */
    int shadow_lights[WGF_GFX_PRIV_MAX_SHADOW_LIGHTS]; /* into the frame's lights, by slot */
    wgf_gfx_priv_shadow_binding_t shadow;       /* the shadow pass's maps, valid once it drew them */
    wgf_handle_t environment, background;       /* 0: none */
    float environment_intensity, environment_rotation;
    float background_intensity, background_rotation, background_blur;
} wgf_gfx_priv_layer3d_draw_t;

typedef struct wgf_gfx_priv_layer3d_frame_t {
    wgf_gfx_priv_layer3d_item_t *items;
    int item_count, item_capacity;
    struct text_record_t *texts; /* a draw's texts, for the sort */
    int text_count, text_capacity;
    struct sprite_record_t *sprites; /* a draw's see-through sprites, for the sort */
    int sprite_count, sprite_capacity;
    wgf_gfx_priv_layer3d_draw_t *draws;
    int draw_count, draw_capacity;
    int shadowed; /* the draw the shadows were fit for (-1: none) */
    wgf_gfx_priv_layer3d_light_t *lights;
    int light_count, light_capacity;
    wgf_actor_t *todo; /* the walk's */
    int todo_capacity;
    /* the GPU's, made at the first replay */
    bool ready;
    sg_shader shaders[2 * 2 * 2 * 5 * 3 * MODEL_FRAGMENTS]; /* by the layer's shader_index; made when first required */
    bool shaders_out; /* there wasn't room for one: no more are made */
    char *fragments[2 * 2 * 2 * 5 * MODEL_FRAGMENTS]; /* each fragment shader's text in each form of its light loop,
                                                         then with decals, then all of them with a light volume, then
                                                         all of those with fog, joined when first required */
    /* by blended, double sided, mirrored, and the shader */
    sg_pipeline pipelines[8 * 2 * 2 * 2 * 5 * 3 * MODEL_FRAGMENTS];
    sg_image white_image, flat_normal_image;
    sg_view white_view, flat_normal_view;
    sg_sampler sampler;
    sg_image no_shadow_image; /* an empty depth array, bound when actors don't cast */
    sg_view no_shadow_view;
    sg_sampler no_shadow_sampler;
    sg_image no_environment_image; /* a black cube, bound with no environment */
    sg_view no_environment_view;
    sg_image no_decal_image; /* an empty array, a custom shader's decals where there are none */
    sg_view no_decal_view;
    sg_image white_cube_image; /* a white cube, a custom shader's textureCube unset or loading */
    sg_view white_cube_view;
    /* the instance records: an item's at its index, written as the frame flushes */
    float *instances;
    int instance_capacity; /* records */
    sg_image instance_image;
    sg_view instance_view;
    sg_sampler instance_sampler;
    int instance_rows;
    bool instances_written;       /* this frame's are up */
    bool instance_overflow_logged;
    /* the skins' joint matrices (wgf_gfx_instance.glsl's joint texture), 12 floats each, written
       as a skin is first drawn in the frame, up as the frame flushes */
    float *joints;
    int joint_count, joint_capacity; /* matrices */
    unsigned serial;                 /* the frame's number: which frame a tree's joints are of */
    sg_image joint_image;
    sg_view joint_view;
    int joint_rows;
    bool joints_written;
    bool joint_overflow_logged;
    int draw_calls, last_draw_calls; /* for tests: the shading pass's draws */
} wgf_gfx_priv_layer3d_frame_t;

/* The custom part's (wgf_gfx_layer3d_custom.c), the custom material's hooks' draw: items
 * `first` to `first + count - 1` of `frame`, alike (a run sharing one custom material),
 * drawn by its surface shader's model program through `draw`'s camera, shadowed by
 * `shadow`, lit by `env` (NULL: no environment). */
void wgf_gfx_priv_layer3d_draw_custom(wgf_gfx_priv_layer3d_frame_t *frame, const wgf_gfx_priv_layer3d_draw_t *draw,
                                      int first, int count, const wgf_gfx_priv_shadow_binding_t *shadow,
                                      const wgf_gfx_priv_env_lighting_t *env);

#endif
