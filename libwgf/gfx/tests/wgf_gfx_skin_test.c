#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mesh/wgf_gfx_mesh_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "layer/wgf_gfx_blend_space_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "wgf_actor.h"
#include "wgf_blend_space.h"
#include "wgf_asset.h"
#include "wgf_camera3d.h"
#include "wgf_color.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_fs.h"
#include "wgf_log.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_platform_priv.h"
#include "wgf_resource.h"
#include "wgf_layer3d.h"
#include "wgf_time.h"
#include "wgf_gfx_enable_priv.h"

/* Skins and animations, headless: a glTF file of two joints ("hip", and "arm" a unit above
 * it) and a triangle the arm's joint weights, with three animations -- "raise" (the arm's
 * place, linear, 1 to 3 up over 2 s; the hip's turn, a step to a quarter turn about z at
 * 1 s), "spline" (the arm's place on a cubic spline, 1 to 9 up over 1 s, flat tangents), and
 * "empty" (no channels) -- read: its clips listed and found by name with their lengths, the
 * triangle's joints and weights and the skin retained; played on the file's root (before it has
 * loaded too), its joints' actors posed at known times, the time moved on by the part's update,
 * wrapped looping and COMPLETE not, paused, resumed, stopped, backwards; a crossfade's weight
 * and its blended pose; the skinned part drawn placed by the root, its joint matrices among
 * the frame's as the pose specifies, worked out in the frame's skinning part, and the part's
 * update in its animation part (wgf_debug_get_frame_part_time's parts); the file loaded again
 * under a clip and a layer playing, its clips in another order; and refusals: a model that
 * isn't a file's root, an animation the file doesn't contain, numbers that aren't finite. A
 * second file ("stray") of two triangles, a vertex of one weighting a joint the skin doesn't
 * contain: that joint dropped and the vertex's weights made to sum
 * to 1 again; the other triangle rigid, drawn first and apart, but in the file's order, all
 * blended, when the part is see-through. And the box around a joint's sphere posed by a sheared
 * matrix. A third ("keys"): a quarter turn between two keys, slerped (nlerp is 0.9 degrees off at
 * its quarter); a place in small units moving a little, kept; one in large units barely moving,
 * kept as one key. */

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
    return fabsf(a - b) < 1e-4f;
}

static void write_file(const char *path, const void *data, int size)
{
    const wgf_fs_task_t task = wgf_fs_write(path, data, size);
    int i;
    for (i = 0; i < 1000 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(task);
}

static void settle(wgf_mesh_t mesh)
{
    const double start = wgf_time_get_seconds();
    while (wgf_resource_get_status(mesh) == WGF_RESOURCE_STATUS_PENDING && wgf_time_get_seconds() - start < 30.0) {
        wgf_core_priv_update();
    }
}

static void put32(unsigned char *at, unsigned int value)
{
    at[0] = (unsigned char)(value & 0xFF);
    at[1] = (unsigned char)((value >> 8) & 0xFF);
    at[2] = (unsigned char)((value >> 16) & 0xFF);
    at[3] = (unsigned char)((value >> 24) & 0xFF);
}

#define S2 0.70710678f

/* The file's buffer: what each accessor below reads, at its offset. */
static int make_bin(unsigned char *bin)
{
    static const float positions[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};                       /* 0 */
    static const unsigned char joints[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};          /* 36 */
    static const float weights[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};                 /* 48 */
    static const float bind[32] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,        /* 96: the hip's */
                                   1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1};      /* the arm's, 1 up */
    static const float raise_times[2] = {0, 2};                                           /* 224 */
    static const float raise_places[6] = {0, 1, 0, 0, 3, 0};                              /* 232 */
    static const float step_times[2] = {0, 1};                                            /* 256 */
    static const float step_turns[8] = {0, 0, 0, 1, 0, 0, S2, S2};                        /* 264 */
    static const float spline_times[2] = {0, 1};                                          /* 296 */
    static const float spline_places[18] = {0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 9, 0, 0, 0, 0}; /* 304 */
    /* "stray": two triangles; its first vertex weights joint 5, which the skin of 2 hasn't */
    static const float stray_positions[18] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 2, 0, 0, 3, 0, 0, 2, 1, 0}; /* 376 */
    static const unsigned char stray_joints[24] = {1, 5, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0,                /* 448 */
                                                   1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    static const float stray_weights[24] = {0.5f, 0.25f, 0.25f, 0, 1, 0, 0, 0, 1, 0, 0, 0,             /* 472 */
                                            1,    0,     0,     0, 1, 0, 0, 0, 1, 0, 0, 0};
    /* "keys": a quarter turn about z; 0.5 to 0.55 thousandths up; 1000 to 1000.05 up */
    static const float quarter_turn[8] = {0, 0, 0, 1, 0, 0, S2, S2};                           /* 568 */
    static const float small_places[6] = {0, 0.0005f, 0, 0, 0.00055f, 0};                     /* 600 */
    static const float large_places[6] = {0, 1000.0f, 0, 0, 1000.05f, 0};                     /* 624 */
    memcpy(bin + 0, positions, sizeof(positions));
    memcpy(bin + 36, joints, sizeof(joints));
    memcpy(bin + 48, weights, sizeof(weights));
    memcpy(bin + 96, bind, sizeof(bind));
    memcpy(bin + 224, raise_times, sizeof(raise_times));
    memcpy(bin + 232, raise_places, sizeof(raise_places));
    memcpy(bin + 256, step_times, sizeof(step_times));
    memcpy(bin + 264, step_turns, sizeof(step_turns));
    memcpy(bin + 296, spline_times, sizeof(spline_times));
    memcpy(bin + 304, spline_places, sizeof(spline_places));
    memcpy(bin + 376, stray_positions, sizeof(stray_positions));
    memcpy(bin + 448, stray_joints, sizeof(stray_joints));
    memcpy(bin + 472, stray_weights, sizeof(stray_weights));
    memcpy(bin + 568, quarter_turn, sizeof(quarter_turn));
    memcpy(bin + 600, small_places, sizeof(small_places));
    memcpy(bin + 624, large_places, sizeof(large_places));
    return 648;
}

#define ACCESSOR_LIST \
    "{\"bufferView\":0,\"byteOffset\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0]," \
    "\"max\":[1,1,0]}," \
    "{\"bufferView\":0,\"byteOffset\":36,\"componentType\":5121,\"count\":3,\"type\":\"VEC4\"}," \
    "{\"bufferView\":0,\"byteOffset\":48,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"}," \
    "{\"bufferView\":0,\"byteOffset\":96,\"componentType\":5126,\"count\":2,\"type\":\"MAT4\"}," \
    "{\"bufferView\":0,\"byteOffset\":224,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\",\"min\":[0]," \
    "\"max\":[2]}," \
    "{\"bufferView\":0,\"byteOffset\":232,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"}," \
    "{\"bufferView\":0,\"byteOffset\":256,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\",\"min\":[0]," \
    "\"max\":[1]}," \
    "{\"bufferView\":0,\"byteOffset\":264,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"}," \
    "{\"bufferView\":0,\"byteOffset\":296,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\",\"min\":[0]," \
    "\"max\":[1]}," \
    "{\"bufferView\":0,\"byteOffset\":304,\"componentType\":5126,\"count\":6,\"type\":\"VEC3\"}," \
    "{\"bufferView\":0,\"byteOffset\":376,\"componentType\":5126,\"count\":6,\"type\":\"VEC3\",\"min\":[0,0,0]," \
    "\"max\":[3,1,0]}," \
    "{\"bufferView\":0,\"byteOffset\":448,\"componentType\":5121,\"count\":6,\"type\":\"VEC4\"}," \
    "{\"bufferView\":0,\"byteOffset\":472,\"componentType\":5126,\"count\":6,\"type\":\"VEC4\"}," \
    "{\"bufferView\":0,\"byteOffset\":568,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"}," \
    "{\"bufferView\":0,\"byteOffset\":600,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"}," \
    "{\"bufferView\":0,\"byteOffset\":624,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"}]}"

#define ACCESSORS \
    "\"buffers\":[{\"byteLength\":648}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":648}],"           \
    "\"accessors\":["                                                                                       \
    ACCESSOR_LIST

static const char json[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,2]}],"
    "\"nodes\":[{\"name\":\"hip\",\"children\":[1]},{\"name\":\"arm\",\"translation\":[0,1,0]},"
    "{\"name\":\"body\",\"mesh\":0,\"skin\":0}],"
    "\"skins\":[{\"joints\":[0,1],\"inverseBindMatrices\":3}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":1,\"WEIGHTS_0\":2}}]}],"
    "\"animations\":["
    "{\"name\":\"raise\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}},"
    "{\"sampler\":1,\"target\":{\"node\":0,\"path\":\"rotation\"}}],"
    "\"samplers\":[{\"input\":4,\"output\":5},{\"input\":6,\"output\":7,\"interpolation\":\"STEP\"}]},"
    "{\"name\":\"spline\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}}],"
    "\"samplers\":[{\"input\":8,\"output\":9,\"interpolation\":\"CUBICSPLINE\"}]},"
    "{\"name\":\"empty\",\"channels\":[],\"samplers\":[]}],"
    ACCESSORS;

/* A root that travels, under an armature laid on its side (a quarter turn about -x) and half its size. */
static const char json_travel[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,3]}],"
    "\"nodes\":[{\"name\":\"Armature\",\"children\":[1],\"rotation\":[-0.70710678,0,0,0.70710678],"
    "\"scale\":[0.5,0.5,0.5]},"
    "{\"name\":\"root\",\"children\":[2],\"translation\":[0,1,0]},{\"name\":\"tip\",\"translation\":[1,0,2]},"
    "{\"name\":\"body\",\"mesh\":0,\"skin\":0}],"
    "\"skins\":[{\"joints\":[2,1],\"inverseBindMatrices\":3}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":1,\"WEIGHTS_0\":2}}]}],"
    "\"animations\":["
    "{\"name\":\"lunge\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}}],"
    "\"samplers\":[{\"input\":4,\"output\":5}]},"
    "{\"name\":\"spin\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}},"
    "{\"sampler\":1,\"target\":{\"node\":1,\"path\":\"rotation\"}}],"
    "\"samplers\":[{\"input\":4,\"output\":5},{\"input\":4,\"output\":13}]}],"
    ACCESSORS;

/* The file saved changed: a node more ("tail"), "spline" before "raise", and no "empty". */
static const char json_reordered[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,2,3]}],"
    "\"nodes\":[{\"name\":\"hip\",\"children\":[1]},{\"name\":\"arm\",\"translation\":[0,1,0]},"
    "{\"name\":\"body\",\"mesh\":0,\"skin\":0},{\"name\":\"tail\"}],"
    "\"skins\":[{\"joints\":[0,1],\"inverseBindMatrices\":3}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":1,\"WEIGHTS_0\":2}}]}],"
    "\"animations\":["
    "{\"name\":\"spline\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}}],"
    "\"samplers\":[{\"input\":8,\"output\":9,\"interpolation\":\"CUBICSPLINE\"}]},"
    "{\"name\":\"raise\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}},"
    "{\"sampler\":1,\"target\":{\"node\":0,\"path\":\"rotation\"}}],"
    "\"samplers\":[{\"input\":4,\"output\":5},{\"input\":6,\"output\":7,\"interpolation\":\"STEP\"}]}],"
    ACCESSORS;

/* And with "spline" alone. */
static const char json_spline[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,2,3]}],"
    "\"nodes\":[{\"name\":\"hip\",\"children\":[1]},{\"name\":\"arm\",\"translation\":[0,1,0]},"
    "{\"name\":\"body\",\"mesh\":0,\"skin\":0},{\"name\":\"tail\"}],"
    "\"skins\":[{\"joints\":[0,1],\"inverseBindMatrices\":3}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":1,\"WEIGHTS_0\":2}}]}],"
    "\"animations\":["
    "{\"name\":\"spline\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}}],"
    "\"samplers\":[{\"input\":8,\"output\":9,\"interpolation\":\"CUBICSPLINE\"}]}],"
    ACCESSORS;

/* The same, saved again with "wave" before "raise". */
static const char clips_two_json[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[1]}],"
    "\"nodes\":[{\"name\":\"arm\",\"translation\":[0,1,0]},{\"name\":\"hip\",\"children\":[0]}],"
    "\"animations\":["
    "{\"name\":\"wave\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"translation\"}}],"
    "\"samplers\":[{\"input\":4,\"output\":5}]},"
    "{\"name\":\"raise\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"translation\"}},"
    "{\"sampler\":1,\"target\":{\"node\":1,\"path\":\"rotation\"}}],"
    "\"samplers\":[{\"input\":4,\"output\":5},{\"input\":6,\"output\":7,\"interpolation\":\"STEP\"}]}],"
    ACCESSORS;

/* A file of animations alone, its skeleton's nodes in another order (the arm first): "raise"
 * by the nodes' names, as Wardens' Animations.glb is for its part models. */
static const char clips_json[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[1]}],"
    "\"nodes\":[{\"name\":\"arm\",\"translation\":[0,1,0]},{\"name\":\"hip\",\"children\":[0]}],"
    "\"animations\":["
    "{\"name\":\"raise\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"translation\"}},"
    "{\"sampler\":1,\"target\":{\"node\":1,\"path\":\"rotation\"}}],"
    "\"samplers\":[{\"input\":4,\"output\":5},{\"input\":6,\"output\":7,\"interpolation\":\"STEP\"}]}],"
    ACCESSORS;

/* "raise" (2 s) with events of its own, among other data; some of them aren't ones. */
static const char json_events[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,2]}],"
    "\"nodes\":[{\"name\":\"hip\",\"children\":[1]},{\"name\":\"arm\",\"translation\":[0,1,0]},"
    "{\"name\":\"body\",\"mesh\":0,\"skin\":0}],"
    "\"skins\":[{\"joints\":[0,1],\"inverseBindMatrices\":3}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":1,\"WEIGHTS_0\":2}}]}],"
    "\"animations\":["
    "{\"name\":\"raise\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}}],"
    "\"samplers\":[{\"input\":4,\"output\":5}],"
    "\"extras\":{\"note\":{\"inside\":[\"event.none\",0.1],\"b\":[{\"c\":1}]},\"event.step\":[1.5,0.5],\"event.hit\":1,"
    "\"count\":3,\"event.end\":2.0004,\"event.late\":2.5,\"event.word\":\"1\",\"event.yes\":true,\"event.\":1,"
    "\"event.half\":[0.25,\"x\",0.75],\"event.none\":[]}}],"
    ACCESSORS;

/* Saved again: "step" once, "hit" gone. */
static const char json_events_again[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,2]}],"
    "\"nodes\":[{\"name\":\"hip\",\"children\":[1]},{\"name\":\"arm\",\"translation\":[0,1,0]},"
    "{\"name\":\"body\",\"mesh\":0,\"skin\":0}],"
    "\"skins\":[{\"joints\":[0,1],\"inverseBindMatrices\":3}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":1,\"WEIGHTS_0\":2}}]}],"
    "\"animations\":["
    "{\"name\":\"raise\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"translation\"}}],"
    "\"samplers\":[{\"input\":4,\"output\":5}],"
    "\"extras\":{\"event.step\":1.25}}],"
    ACCESSORS;

/* "stray": the skin's two joints, its mesh the two triangles of accessors 10 to 12, no clips. */
static const char json_stray[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,2]}],"
    "\"nodes\":[{\"name\":\"hip\",\"children\":[1]},{\"name\":\"arm\",\"translation\":[0,1,0]},"
    "{\"name\":\"body\",\"mesh\":0,\"skin\":0}],"
    "\"skins\":[{\"joints\":[0,1],\"inverseBindMatrices\":3}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":10,\"JOINTS_0\":11,\"WEIGHTS_0\":12}}]}],"
    ACCESSORS;

/* "keys": three nodes, one clip of three linear channels over 1 s (accessor 6's times): a's
   quarter turn (13), b's small place (14), c's large one (15). */
static const char json_keys[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0,1,2]}],"
    "\"nodes\":[{\"name\":\"a\"},{\"name\":\"b\"},{\"name\":\"c\"}],"
    "\"animations\":[{\"name\":\"keys\",\"channels\":["
    "{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"rotation\"}},"
    "{\"sampler\":1,\"target\":{\"node\":1,\"path\":\"translation\"}},"
    "{\"sampler\":2,\"target\":{\"node\":2,\"path\":\"translation\"}}],"
    "\"samplers\":[{\"input\":6,\"output\":13},{\"input\":6,\"output\":14},{\"input\":6,\"output\":15}]}],"
    ACCESSORS;

/* Update until `mesh` has loaded again (wgf_asset_reload). */
static void settle_reload(wgf_mesh_t mesh)
{
    const double start = wgf_time_get_seconds();
    while (wgf_core_priv_resource_is_reloading(mesh) && wgf_time_get_seconds() - start < 30.0) wgf_core_priv_update();
}

/* `text` and the buffer as a .glb file at `path`. */
static void write_glb(const char *path, const char *text)
{
    static unsigned char glb[8192];
    unsigned char bin[768];
    const int bin_size = make_bin(bin);
    const size_t text_size = strlen(text);
    const unsigned int json_size = (unsigned int)((text_size + 3) & ~3u);
    const unsigned int total = 12 + 8 + json_size + 8 + (unsigned int)bin_size;
    memset(glb, ' ', sizeof(glb));
    memcpy(glb, "glTF", 4);
    put32(glb + 4, 2);
    put32(glb + 8, total);
    put32(glb + 12, json_size);
    memcpy(glb + 16, "JSON", 4);
    memcpy(glb + 20, text, text_size);
    put32(glb + 20 + json_size, (unsigned int)bin_size);
    memcpy(glb + 24 + json_size, "BIN\0", 4);
    memcpy(glb + 28 + json_size, bin, (size_t)bin_size);
    write_file(path, glb, (int)total);
}

/* The events `model` passed, popped until none is left: each name with a space after it. */
static const char *passed(wgf_actor_t model)
{
    static char names[1024];
    const char *name;
    names[0] = '\0';
    while ((name = wgf_model_pop_animation_event(model))[0] != '\0') {
        snprintf(names + strlen(names), sizeof(names) - strlen(names), "%s ", name);
    }
    return names;
}

/* Where the player is, briefly. */
static float time_of(wgf_actor_t root)
{
    return wgf_model_get_animation_time(root);
}

static wgf_play_state_t state_of(wgf_actor_t root)
{
    return wgf_model_get_animation_state(root);
}

static float length_of(wgf_actor_t root, int animation)
{
    return wgf_model_get_animation_duration(root, animation);
}

/* The arm's height above the hip, as its actor has it now. */
static float arm_y(wgf_actor_t root)
{
    return wgf_actor_get_position(wgf_actor_find(root, "hip/arm")).y;
}

int main(void)
{
    wgf_mesh_t mesh;
    wgf_actor_t root, layer, camera, body, hip, plain;

    wgf_core_priv_init();
    wgf_gfx_priv_enable_gltf();
    wgf_asset_enable_reload(); /* what wgf serve does, to load its files again */
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* the refusals below warn, on purpose */
    write_glb("models/arm.glb", json);
    write_glb("models/clips.glb", clips_json);
    write_glb("models/travel.glb", json_travel);
    write_glb("models/stray.glb", json_stray);
    write_glb("models/keys.glb", json_keys);
    wgf_platform_priv_set_size(640, 480);
    expect(wgf_gfx_priv_start(), "gfx starts");
    layer = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_parent(camera, layer);
    wgf_actor_set_position(camera, 0, 0, 10);

    /* played before the file has loaded: it plays once the file is there */
    mesh = wgf_mesh_create("models/arm.glb");
    root = wgf_model_create(mesh);
    wgf_actor_set_parent(root, layer);
    expect(wgf_model_get_animation_count(root) == 0 && wgf_model_find_animation(root, "raise") == -1,
           "no animations while the file loads");
    expect(wgf_model_play_animation(root, 0, 0.0f, true), "played while it loads");
    expect(state_of(root) == WGF_PLAY_STATE_PLAYING && wgf_model_get_animation(root) == 0,
           "PLAYING it");
    settle(mesh);
    expect(wgf_resource_get_status(mesh) == WGF_RESOURCE_STATUS_READY, "the file READY");

    /* the clips */
    expect(wgf_model_get_animation_count(root) == 3, "three animations");
    expect(strcmp(wgf_model_get_animation_name(root, 1), "spline") == 0 &&
               strcmp(wgf_model_get_animation_name(root, 7), "") == 0,
           "their names; \"\" for one it hasn't");
    expect(wgf_model_find_animation(root, "raise") == 0 && wgf_model_find_animation(root, "empty") == 2 &&
               wgf_model_find_animation(root, "nope") == -1 && wgf_model_find_animation(root, NULL) == -1,
           "found by name");
    expect(near(length_of(root, 0), 2.0f) && near(length_of(root, 1), 1.0f) && near(length_of(root, 2), 0.0f) &&
               near(length_of(root, 9), 0.0f),
           "their lengths, the last key's time");
    {
        const wgf_gfx_priv_mesh_record_t *record = wgf_gfx_priv_mesh_record(mesh);
        const wgf_gfx_priv_mesh_record_t *part;
        expect(record != NULL && record->skin_count == 1 && record->skins[0].joint_count == 2 &&
                   record->skins[0].joints[0] == 0 && record->skins[0].joints[1] == 1 &&
                   near(record->skins[0].inverse_bind[1].m[13], -1.0f) && near(record->skins[0].centers[1].y, 1.0f),
               "the skin: its joints the hip's and the arm's nodes, the arm's bind a unit up");
        expect(record != NULL && record->animated != NULL && record->animated[0] && record->animated[1] &&
                   !record->animated[2],
               "the nodes an animation moves: the hip and the arm, not the body");
        part = record != NULL && record->part_count == 1 ? wgf_gfx_priv_mesh_record(record->parts[0]) : NULL;
        expect(part != NULL && part->primitive_count == 1 && part->primitives[0].skin != NULL &&
                   near(part->primitives[0].skin[0], 1.0f) && near(part->primitives[0].skin[4], 1.0f),
               "the triangle's joints and weights retained, the arm's whole");
    }
    body = wgf_actor_find(root, "body");
    hip = wgf_actor_find(root, "hip");
    expect(body != 0 && hip != 0 && near(arm_y(root), 1.0f), "posed at its start once loaded: the arm 1 up");

    /* a joint's pose at known times */
    expect(wgf_model_set_animation_time(root, 1.0f), "set to 1 s");
    expect(near(arm_y(root), 2.0f), "at 1 s the arm halfway, 2 up");
    {
        const wgf_vec3_t turn = wgf_actor_get_rotation(hip);
        expect(near(turn.z, 1.5707963f), "at 1 s the hip's step to its quarter turn");
    }
    wgf_model_set_animation_time(root, 0.5f);
    expect(near(arm_y(root), 1.5f) && near(wgf_actor_get_rotation(hip).z, 0.0f),
           "at 0.5 s the arm 1.5 up, the hip's step not yet taken");

    /* an actor the arm holds, a unit above it, follows the pose, as the joint's world does */
    {
        const wgf_actor_t arm = wgf_actor_find(root, "hip/arm"), held = wgf_actor_create();
        wgf_vec3_t at;
        wgf_actor_set_parent(held, arm);
        wgf_actor_set_position(held, 0, 1, 0);
        at = wgf_actor_get_world_position(held);
        expect(near(at.x, 0.0f) && near(at.y, 2.5f), "held at 0.5 s: 2.5 up");
        wgf_model_set_animation_time(root, 1.0f);
        at = wgf_actor_get_world_position(held);
        expect(near(wgf_actor_get_world_position(arm).x, -2.0f) && near(at.x, -3.0f) && near(at.y, 0.0f),
               "held at 1 s: the hip's quarter turn takes the arm 2 left, and what it holds 3");
        wgf_model_set_animation_time(root, 0.5f);
        at = wgf_actor_get_world_position(held);
        expect(near(at.x, 0.0f) && near(at.y, 2.5f), "held at 0.5 s again: 2.5 up");
        wgf_actor_destroy(held, WGF_ACTOR_DESTROY_CHILDREN);
    }

    /* drawn: the skinned part placed by the root, its joint matrices as the pose specifies */
    wgf_actor_set_position(root, 10, 0, 0);
    wgf_actor_set_position(camera, 10, 0, 10);
    wgf_core_priv_timing_start();
    wgf_core_priv_timing_end_frame(); /* timed from here, as from a frame's start */
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    {
        wgf_mat4_t world, arm;
        expect(wgf_gfx_priv_layer3d_get_item_count() == 1, "the skinned part drawn");
        expect(wgf_gfx_priv_layer3d_get_item_world(0, &world) && near(world.m[12], 10.0f),
               "placed by its root, not its node");
        expect(wgf_gfx_priv_layer3d_get_joint_count() == 2 && wgf_gfx_priv_layer3d_get_joint(1, &arm) &&
                   near(arm.m[13], 0.5f) && near(arm.m[12], 0.0f) && near(arm.m[0], 1.0f),
               "the arm's joint matrix: half a unit up from its bind, in the root's space");
    }
    wgf_gfx_priv_end_frame();

    /* moved on by the part's update: wrapped looping, COMPLETE not */
    wgf_core_priv_part_update(1.0f);
    expect(near(time_of(root), 1.5f) && near(arm_y(root), 2.5f), "moved on 1 s, posed there");
    wgf_core_priv_timing_end_frame();
    expect(wgf_core_priv_timing_get(WGF_CORE_PRIV_TIMED_SKINNING) > 0.0 &&
               wgf_core_priv_timing_get(WGF_CORE_PRIV_TIMED_DRAW) > 0.0,
           "its joint matrices counted in the frame's skinning, the rest of its drawing in drawing's");
    expect(wgf_core_priv_timing_get(WGF_CORE_PRIV_TIMED_ANIMATION) > 0.0,
           "the update counted in the frame's animation");
    wgf_core_priv_part_update(1.0f);
    expect(near(time_of(root), 0.5f) && state_of(root) == WGF_PLAY_STATE_PLAYING,
           "looping: wrapped at its end");
    expect(wgf_model_set_animation_loop(root, false) && !wgf_model_is_animation_loop(root), "not looping");
    wgf_core_priv_part_update(5.0f);
    expect(state_of(root) == WGF_PLAY_STATE_COMPLETE && near(time_of(root), 2.0f) &&
               near(arm_y(root), 3.0f),
           "COMPLETE at its end, held there");
    expect(!wgf_model_pause_animation(root) && !wgf_model_resume_animation(root),
           "pause and resume only from where they apply");

    /* play, pause, resume, stop */
    expect(wgf_model_play_animation(root, 0, 0.0f, false) && near(time_of(root), 0.0f), "played again from its start");
    wgf_core_priv_part_update(0.5f);
    expect(wgf_model_pause_animation(root) && state_of(root) == WGF_PLAY_STATE_PAUSED, "paused");
    wgf_core_priv_part_update(1.0f);
    expect(near(time_of(root), 0.5f), "held while paused");
    expect(wgf_model_resume_animation(root) && state_of(root) == WGF_PLAY_STATE_PLAYING, "resumed");
    wgf_core_priv_part_update(0.25f);
    expect(near(time_of(root), 0.75f), "moving again");
    expect(wgf_model_stop_animation(root) && state_of(root) == WGF_PLAY_STATE_STOPPED &&
               near(time_of(root), 0.0f) && near(arm_y(root), 1.0f),
           "stopped: at its start, its first pose");
    wgf_core_priv_part_update(1.0f);
    expect(near(time_of(root), 0.0f), "stopped stays");

    /* backwards: from its end */
    expect(wgf_model_set_animation_time_scale(root, -1.0f) && near(wgf_model_get_animation_time_scale(root), -1.0f),
           "time scale -1");
    wgf_model_play_animation(root, 0, 0.0f, false);
    expect(near(time_of(root), 2.0f) && near(arm_y(root), 3.0f), "backwards: from its end");
    wgf_core_priv_part_update(0.5f);
    expect(near(time_of(root), 1.5f), "moving toward its start");
    wgf_core_priv_part_update(3.0f);
    expect(state_of(root) == WGF_PLAY_STATE_COMPLETE && near(time_of(root), 0.0f),
           "COMPLETE at its start");
    wgf_model_set_animation_time_scale(root, 1.0f);

    /* a cubic spline: flat tangents, halfway between its keys at half its time */
    wgf_model_play_animation(root, 1, 0.0f, false);
    wgf_model_set_animation_time(root, 0.5f);
    expect(near(arm_y(root), 5.0f), "the spline halfway at 0.5 s");
    wgf_model_set_animation_time(root, 0.25f);
    expect(near(arm_y(root), 1.0f + 8.0f * (3.0f * 0.0625f - 2.0f * 0.015625f)), "and its curve at 0.25 s");

    /* a crossfade: from "raise" held at its end into "spline", over 1 s */
    wgf_model_play_animation(root, 0, 0.0f, false);
    wgf_core_priv_part_update(5.0f); /* not looping: COMPLETE at its end, the arm 3 up */
    expect(near(arm_y(root), 3.0f) && near(wgf_model_get_animation_weight(root), 1.0f),
           "the weight 1 with no crossfade");
    expect(wgf_model_play_animation(root, 1, 1.0f, false), "crossfaded into the spline");
    expect(near(wgf_model_get_animation_weight(root), 0.0f) && near(arm_y(root), 3.0f) &&
               wgf_model_get_animation(root) == 1,
           "the weight 0 as it begins: the pose the one before's");
    wgf_core_priv_part_update(0.5f);
    expect(near(wgf_model_get_animation_weight(root), 0.5f), "halfway through, the weight 0.5");
    expect(near(arm_y(root), 0.5f * 3.0f + 0.5f * 5.0f),
           "the pose blended: halfway between the held 3 and the spline's 5");
    wgf_core_priv_part_update(0.75f);
    expect(near(wgf_model_get_animation_weight(root), 1.0f) && near(arm_y(root), 9.0f), "through: the spline's alone");

    /* a crossfade from one still moving: it moves on as it fades */
    wgf_model_play_animation(root, 0, 0.0f, true); /* the arm 1 up, rising a unit a second */
    expect(wgf_model_play_animation(root, 2, 1.0f, true), "into the empty clip, from one moving");
    wgf_core_priv_part_update(0.5f);
    expect(near(arm_y(root), 0.5f * 1.5f + 0.5f * 1.0f),
           "the one faded from moved on (1.5 up), blended with the rest (1)");

    /* and it ends as it was played, whether or not the one played now loops */
    wgf_model_play_animation(root, 0, 0.0f, false);
    wgf_core_priv_part_update(1.75f);
    expect(wgf_model_play_animation(root, 2, 1.0f, true) && wgf_model_is_animation_loop(root), "played looping");
    wgf_core_priv_part_update(0.5f);
    expect(near(arm_y(root), 0.5f * 3.0f + 0.5f * 1.0f), "played once, into one that loops: held at its end (3 up)");
    wgf_model_play_animation(root, 0, 0.0f, true);
    wgf_core_priv_part_update(1.75f);
    expect(wgf_model_play_animation(root, 2, 1.0f, false) && !wgf_model_is_animation_loop(root), "played once");
    wgf_core_priv_part_update(0.5f);
    expect(near(arm_y(root), 0.5f * 1.25f + 0.5f * 1.0f), "looping, into one played once: wrapped (1.25 up)");

    { /* paused: its animation held */
        float before;
        wgf_model_set_animation_time_scale(root, 1.0f);
        wgf_model_play_animation(root, 0, 0.0f, true);
        before = wgf_model_get_animation_time(root);
        wgf_actor_set_paused(root, true);
        wgf_core_priv_part_update(0.5f);
        expect(near(wgf_model_get_animation_time(root), before), "a paused model's animation held");
        wgf_actor_set_paused(root, false);
        wgf_core_priv_part_update(0.5f);
        expect(near(wgf_model_get_animation_time(root), before + 0.5f), "resumed: moving on");
        before = wgf_model_get_animation_time(root);
        wgf_actor_set_enabled(root, false);
        wgf_core_priv_part_update(0.25f);
        expect(near(wgf_model_get_animation_time(root), before), "a disabled model's animation held");
        wgf_actor_set_enabled(root, true);
        wgf_core_priv_part_update(0.25f);
        expect(near(wgf_model_get_animation_time(root), before + 0.25f), "enabled again: moving on");
    }
    { /* a layer over the clip below, on a bone and what is under it */
        const wgf_actor_t hip_now = wgf_actor_find(root, "hip");
        wgf_model_set_animation_time_scale(root, 1.0f);
        wgf_model_set_animation_loop(root, true);
        expect(wgf_model_play_animation(root, 0, 0.0f, true) && wgf_model_set_animation_time(root, 0.0f),
               "raise playing below");
        expect(wgf_model_play_layer_animation(root, 0, 1, "arm", 0.0f, false) &&
                   wgf_model_get_layer_animation(root, 0) == 1 &&
                   wgf_model_get_layer_state(root, 0) == WGF_PLAY_STATE_PLAYING &&
                   near(wgf_model_get_layer_weight(root, 0), 1.0f),
               "spline layered on the arm, at once");
        wgf_core_priv_part_update(0.5f);
        expect(near(arm_y(root), 5.0f), "the arm the layer's, halfway up its spline: 5");
        expect(near(wgf_actor_get_rotation(hip_now).z, 0.0f) && near(wgf_model_get_animation_time(root), 0.5f),
               "the hip, outside the mask, the clip below's");
        wgf_core_priv_part_update(0.6f);
        expect(wgf_model_get_layer_state(root, 0) == WGF_PLAY_STATE_COMPLETE &&
                   wgf_model_get_layer_animation(root, 0) == -1 &&
                   near(arm_y(root), 2.1f),
               "played once, ended: gone, the arm the clip below's again");
        expect(wgf_model_play_layer_animation(root, 0, 1, "arm", 1.0f, true) &&
                   near(wgf_model_get_layer_weight(root, 0), 0.0f),
               "a layer fading in, from nothing");
        wgf_core_priv_part_update(0.5f);
        expect(near(wgf_model_get_layer_weight(root, 0), 0.5f), "halfway in");
        expect(wgf_model_stop_layer_animation(root, 0, 0.0f) && wgf_model_get_layer_animation(root, 0) == -1 &&
                   near(wgf_model_get_layer_weight(root, 0), 0.0f),
               "stopped at once");
        expect(!wgf_model_play_layer_animation(root, 0, 1, "nothing", 0.0f, true) &&
                   !wgf_model_play_layer_animation(root, 0, 9, "arm", 0.0f, true) &&
                   !wgf_model_play_layer_animation(root, 0, 1, NULL, 0.0f, true) &&
                   !wgf_model_play_layer_animation(body, 0, 1, "arm", 0.0f, true),
               "a bone or an animation it hasn't, no bone, a model that isn't the root: refused");
    }

    { /* a clip played on a busy layer: crossfaded into from the layer's own last clip */
        wgf_model_play_animation(root, 0, 0.0f, true);
        wgf_model_set_animation_time_scale(root, 0.0f);
        wgf_model_set_animation_time(root, 0.0f); /* the clip below held: the arm at 1 */
        wgf_model_set_layer_time_scale(root, 0, 0.0f);
        wgf_model_play_layer_animation(root, 0, 1, "arm", 0.0f, true);
        wgf_model_set_layer_time(root, 0, 0.5f);
        expect(near(arm_y(root), 5.0f), "the layer's spline held halfway: 5");
        wgf_model_play_layer_animation(root, 0, 0, "arm", 1.0f, true);
        wgf_model_set_layer_time(root, 0, 1.0f);
        expect(near(arm_y(root), 5.0f) && near(wgf_model_get_layer_weight(root, 0), 1.0f),
               "raise played over it: from the spline's place, the layer's weight as it was");
        wgf_core_priv_part_update(0.5f);
        expect(near(arm_y(root), 3.5f) && near(wgf_model_get_layer_weight(root, 0), 1.0f),
               "halfway from the spline (5) to raise (2), with a time scale of 0; the clip below not showing");
        wgf_model_play_layer_animation(root, 0, 1, "arm", 1.0f, true);
        wgf_model_play_layer_animation(root, 0, 1, "arm", 1.0f, true);
        wgf_model_set_layer_time(root, 0, 0.5f);
        expect(near(arm_y(root), 3.5f), "another played amid it, twice in a frame: from the pose held there");
        wgf_core_priv_part_update(0.5f);
        expect(near(arm_y(root), 4.25f), "halfway from it (3.5) to the spline (5)");
        wgf_model_stop_layer_animation(root, 0, 1.0f);
        wgf_core_priv_part_update(0.5f);
        expect(near(arm_y(root), 3.0f) && near(wgf_model_get_layer_weight(root, 0), 0.5f),
               "stopped amid it: halfway out to the clip below (1)");
        wgf_core_priv_part_update(0.5f);
        expect(near(arm_y(root), 1.0f) && wgf_model_get_layer_animation(root, 0) == -1, "and gone");
        wgf_model_set_layer_time_scale(root, 0, 1.0f);
        wgf_model_play_layer_animation(root, 0, 1, "arm", 0.5f, false);
        wgf_core_priv_part_update(0.5f);
        wgf_core_priv_part_update(0.6f);
        expect(wgf_model_get_layer_state(root, 0) == WGF_PLAY_STATE_COMPLETE &&
                   near(wgf_model_get_layer_weight(root, 0), 1.0f) && near(arm_y(root), 9.0f),
               "played once, seen COMPLETE: at its end, its whole weight");
        wgf_model_play_layer_animation(root, 0, 0, "arm", 0.5f, true);
        wgf_core_priv_part_update(0.25f);
        expect(near(arm_y(root), 0.5f * 9.0f + 0.5f * 1.25f), "the next played then: halfway from that end");
        wgf_model_stop_layer_animation(root, 0, 0.0f);
        wgf_model_set_animation_time_scale(root, 1.0f);
    }

    { /* root motion: a root under an armature laid on its side and half its size, as an exporter
         writes one; "lunge" carries it 1 along -z in the model's space over 2 s, "spin" turns it a
         quarter turn as well */
        const wgf_mesh_t file = wgf_mesh_create("models/travel.glb");
        const wgf_actor_t mover = wgf_model_create(file), shown = wgf_model_create(file);
        const wgf_resource_status_t early = wgf_resource_get_status(file);
        wgf_vec3_t travel, a, b;
        float t;
        int lunge, spin;
        expect(early != WGF_RESOURCE_STATUS_PENDING ||
                   (!wgf_mesh_set_root_node(file, "root") && wgf_mesh_find_animation(file, "spin") == -1),
               "before it is READY: refused, none");
        wgf_actor_set_parent(mover, layer);
        wgf_actor_set_parent(shown, layer);
        settle(file);
        wgf_core_priv_update();
        lunge = wgf_mesh_find_animation(file, "lunge");
        spin = wgf_mesh_find_animation(file, "spin");
        expect(lunge == 0 && spin == 1 && wgf_mesh_find_animation(file, "nope") == -1 &&
                   wgf_mesh_find_animation(file, NULL) == -1 &&
                   near(wgf_mesh_get_animation_duration(file, spin), 2.0f) &&
                   wgf_mesh_get_animation_duration(file, 9) == 0.0f,
               "its clips by name and their lengths, without a model");
        expect(strcmp(wgf_mesh_get_root_node(file), "root") == 0, "its root: the skin's top joint, not the armature");
        travel = wgf_mesh_get_root_motion(file, lunge, 1.0f);
        expect(near(travel.x, 0.0f) && near(travel.y, 0.0f) && near(travel.z, -0.5f) &&
                   near(wgf_mesh_get_root_turn(file, lunge, 1.0f), 0.0f),
               "halfway: half the way along -z, through the armature's turn and scale; not turned");
        expect(near(wgf_mesh_get_root_motion(file, lunge, 0.0f).z, 0.0f) &&
                   near(wgf_mesh_get_root_motion(file, lunge, 2.0f).z, -1.0f) &&
                   near(wgf_mesh_get_root_motion(file, lunge, 7.0f).z, -1.0f) &&
                   wgf_mesh_get_root_motion(file, lunge, NAN).z == 0.0f &&
                   wgf_mesh_get_root_motion(file, 9, 1.0f).z == 0.0f && wgf_mesh_get_root_motion(0, 0, 1.0f).z == 0.0f,
               "none at its start, all of it at its end and past it; no time, clip, or file: 0");
        expect(near(wgf_mesh_get_root_turn(file, spin, 2.0f), 1.5707963f) &&
                   near(wgf_mesh_get_root_turn(file, spin, 1.0f), 0.78539816f),
               "a quarter turn about up, half of it halfway");
        /* the contract: moved and turned by the motion with its root held, it shows what the clip does */
        expect(!wgf_model_is_root_motion_held(mover) && wgf_model_set_root_motion_held(mover, true) &&
                   wgf_model_is_root_motion_held(mover) && !wgf_model_set_root_motion_held(body, true) &&
                   !wgf_model_is_root_motion_held(shown),
               "held: the model's own setting; one that isn't a file's root refused");
        wgf_model_play_animation(mover, spin, 0.0f, false); /* once, or 2 s would be its start again */
        wgf_model_play_animation(shown, spin, 0.0f, false);
        for (t = 0.0f; t <= 2.0f; t += 0.5f) {
            wgf_model_set_animation_time(mover, t);
            wgf_model_set_animation_time(shown, t);
            a = wgf_actor_get_world_position(wgf_model_find_node(mover, "root"));
            expect(near(a.x, 0.0f) && near(a.z, -0.5f), "held: its root stays there");
            travel = wgf_mesh_get_root_motion(file, spin, t);
            wgf_actor_set_position(mover, travel.x, travel.y, travel.z);
            wgf_actor_set_rotation(mover, 0.0f, wgf_mesh_get_root_turn(file, spin, t), 0.0f);
            a = wgf_actor_get_world_position(wgf_model_find_node(mover, "tip"));
            b = wgf_actor_get_world_position(wgf_model_find_node(shown, "tip"));
            expect(near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z),
                   "moved and turned by the motion: a node under the root where the clip has it");
            wgf_actor_set_position(mover, 0.0f, 0.0f, 0.0f);
            wgf_actor_set_rotation(mover, 0.0f, 0.0f, 0.0f);
        }
        wgf_model_set_root_motion_held(mover, false);
        expect(near(wgf_actor_get_world_position(wgf_model_find_node(mover, "root")).z, -1.5f),
               "let go: posed at once where the clip has it");
        expect(!wgf_mesh_set_root_node(file, "nope") && wgf_mesh_set_root_node(file, "Armature") &&
                   strcmp(wgf_mesh_get_root_node(file), "Armature") == 0 &&
                   near(wgf_mesh_get_root_motion(file, lunge, 2.0f).z, 0.0f),
               "another node named: one the clip doesn't move, no motion; one it hasn't refused");
        wgf_core_priv_update();
        write_glb("models/travel.glb", json_travel);
        expect(wgf_asset_reload("models/travel.glb") == 1, "saved again");
        settle_reload(file);
        expect(strcmp(wgf_mesh_get_root_node(file), "Armature") == 0 && wgf_mesh_set_root_node(file, "") &&
                   strcmp(wgf_mesh_get_root_node(file), "root") == 0 &&
                   near(wgf_mesh_get_root_motion(file, lunge, 2.0f).z, -1.0f),
               "retained as the file loads again; \"\": the file's own again");
        wgf_actor_destroy(mover, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(shown, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_resource_release(file);
    }

    { /* events the file has: read from its clips' extras */
        wgf_mesh_t file, merged;
        wgf_actor_t fighter, other;
        write_glb("models/events.glb", json_events);
        file = wgf_mesh_create("models/events.glb");
        settle(file);
        fighter = wgf_model_create(file);
        wgf_actor_set_parent(fighter, layer);
        expect(wgf_model_play_animation(fighter, 0, 0.0f, false), "its clip played, once");
        wgf_core_priv_part_update(3.0f);
        expect(strcmp(passed(fighter), "half step hit step end ") == 0,
               "each at its time, one a hair past the end at the end; those that aren't a time, or are outside "
               "the clip, left out");
        merged = wgf_mesh_create_merged(&file, 1, file);
        wgf_core_priv_part_update(0.0f); /* merged as a frame is: its piece is READY */
        settle(merged);
        other = wgf_model_create(merged);
        wgf_actor_set_parent(other, layer);
        expect(wgf_model_play_animation(other, 0, 0.0f, false), "a merged mesh's clip played");
        wgf_core_priv_part_update(1.1f);
        expect(strcmp(passed(other), "half step hit ") == 0, "it has its skeleton's clips' events");
        wgf_actor_destroy(other, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_resource_release(merged);
        expect(wgf_mesh_add_animation_event(file, 0, 0.1f, "mine") && wgf_mesh_remove_animation_events(file, 0, "half"),
               "one added in code, and one of the file's removed");
        wgf_model_play_animation(fighter, 0, 0.0f, false);
        wgf_core_priv_part_update(1.1f);
        expect(strcmp(passed(fighter), "mine step hit ") == 0, "with the file's others");
        write_glb("models/events.glb", json_events_again);
        expect(wgf_asset_reload("models/events.glb") == 1, "saved with other events");
        settle_reload(file);
        wgf_model_play_animation(fighter, 0, 0.0f, false);
        wgf_core_priv_part_update(2.0f);
        expect(strcmp(passed(fighter), "mine step ") == 0,
               "the file's are the new ones; the one added in code retained");
        wgf_actor_destroy(fighter, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_resource_release(file);
    }

    { /* clips from another file: its channels on this file's nodes of the same names */
        const wgf_mesh_t clips = wgf_mesh_create("models/clips.glb");
        const wgf_actor_t other = wgf_model_create(mesh);
        wgf_actor_set_parent(other, layer);
        settle(clips);
        expect(wgf_resource_get_status(clips) == WGF_RESOURCE_STATUS_READY,
               "a file of animations alone loads: no triangles, no lights");
        expect(wgf_model_set_animations(other, clips) && wgf_model_get_animations(other) == clips &&
                   wgf_model_get_animation_count(other) == 1,
               "another file's clips");
        wgf_resource_release(clips); /* the model retains them */
        expect(wgf_model_play_animation(other, wgf_model_find_animation(other, "raise"), 0.0f, true) &&
                   wgf_model_set_animation_time(other, 1.0f) && near(arm_y(other), 2.0f),
               "played: the arm moved by name, halfway up");
        expect(near(wgf_actor_get_rotation(wgf_actor_find(other, "hip")).z, 1.5707963f), "the hip turned by name");
        write_glb("models/clips.glb", clips_two_json);
        expect(wgf_asset_reload("models/clips.glb") == 1, "the clips' file saved with a clip before raise");
        settle_reload(clips); /* the model's reference retains the handle */
        expect(wgf_model_get_animation_count(other) == 2 && wgf_model_get_animation(other) == 1 &&
                   near(wgf_model_get_animation_time(other), 1.0f) && near(arm_y(other), 2.0f),
               "the model taking them goes on in raise, its number another now, at its time");
        expect(wgf_model_set_animations(other, 0) && wgf_model_get_animations(other) == 0 &&
                   wgf_model_get_animation_state(other) == WGF_PLAY_STATE_STOPPED &&
                   !wgf_model_set_animations(other, 12345),
               "its own again, what played stopped; a mesh that isn't one refused");
        wgf_actor_destroy(other, WGF_ACTOR_DESTROY_CHILDREN);
    }

    { /* two layers at once: the later over the earlier, each over what is under it */
        float spline_y;
        wgf_model_set_animation_time_scale(root, 1.0f);
        wgf_model_play_animation(root, 0, 0.0f, true);
        wgf_model_set_animation_time(root, 0.0f);
        expect(wgf_model_play_layer_animation(root, 0, 1, "arm", 0.0f, true), "layer 0: spline on the arm");
        wgf_core_priv_part_update(0.5f);
        spline_y = arm_y(root);
        expect(near(spline_y, 5.0f), "the arm layer 0's, halfway up its spline");
        expect(wgf_model_play_layer_animation(root, 1, 0, "hip", 0.0f, true) &&
                   wgf_model_get_layer_animation(root, 1) == 0 &&
                   wgf_model_get_layer_animation(root, 0) == 1,
               "layer 1: raise on the hip and what is under it, the arm too");
        wgf_core_priv_part_update(0.0f);
        expect(near(arm_y(root), 1.0f), "the arm layer 1's, over layer 0's: raise at its start, 1 up");
        expect(wgf_model_stop_layer_animation(root, 1, 0.0f), "layer 1 stopped");
        wgf_core_priv_part_update(0.0f);
        expect(near(arm_y(root), spline_y), "the arm layer 0's again");
        expect(!wgf_model_play_layer_animation(root, WGF_MODEL_LAYERS, 1, "arm", 0, true) &&
                   !wgf_model_play_layer_animation(root, -1, 1, "arm", 0, true) &&
                   wgf_model_get_layer_animation(root, 9) == -1,
               "a layer index outside them: refused, none");
        wgf_model_stop_layer_animation(root, 0, 0.0f);
    }

    { /* a layer's own time scale: an attack sped up while the clip below keeps its pace */
        expect(near(wgf_model_get_layer_time_scale(root, 0), 1.0f) && wgf_model_get_layer_time_scale(root, 9) == 0.0f,
               "a layer's time scale 1 until set; 0 outside the layers");
        wgf_model_play_animation(root, 0, 0.0f, true);
        wgf_model_set_animation_time(root, 0.0f);
        expect(wgf_model_set_animation_time_scale(root, 0.5f) && wgf_model_set_layer_time_scale(root, 0, 2.0f) &&
                   wgf_model_play_layer_animation(root, 0, 1, "arm", 0.0f, true) &&
                   near(wgf_model_get_layer_time_scale(root, 0), 2.0f),
               "the clip below at 0.5, layer 0 at 2, retained as a clip is played on it");
        wgf_core_priv_part_update(0.25f);
        expect(near(wgf_model_get_layer_time(root, 0), 0.5f) && near(arm_y(root), 5.0f) &&
                   near(wgf_model_get_animation_time(root), 0.125f),
               "the layer half a second into its spline, the clip below an eighth");
        expect(wgf_model_set_layer_time(root, 0, 1.25f) && near(wgf_model_get_layer_time(root, 0), 0.25f),
               "a layer's time set: wrapped, as it loops");
        expect(!wgf_model_set_layer_time_scale(root, 0, -1.0f) && !wgf_model_set_layer_time_scale(root, 0, NAN) &&
                   !wgf_model_set_layer_time_scale(root, WGF_MODEL_LAYERS, 1.0f) &&
                   !wgf_model_set_layer_time_scale(body, 0, 1.0f) && !wgf_model_set_layer_time(root, 1, 0.0f) &&
                   !wgf_model_set_layer_time(root, 0, INFINITY) && wgf_model_get_layer_time(root, 1) == 0.0f,
               "a negative or non-finite scale, a layer outside them, a model that isn't the root, a layer "
               "without a clip, a time that isn't finite: refused");
        wgf_model_stop_layer_animation(root, 0, 0.0f);
        wgf_model_set_layer_time_scale(root, 0, 1.0f);
        wgf_model_set_animation_time_scale(root, 1.0f);
    }

    { /* a model synced to another: its clip, time, and layer; a socket found by name */
        const wgf_actor_t part = wgf_model_create(mesh);
        wgf_actor_set_parent(part, layer);
        wgf_model_set_animation_time_scale(root, 1.0f);
        wgf_model_play_animation(root, 0, 0.0f, true);
        wgf_model_set_animation_time(root, 1.5f);
        wgf_model_play_layer_animation(root, 0, 1, "arm", 0.0f, true);
        wgf_core_priv_part_update(0.25f);
        expect(wgf_model_sync_animation(part, root) && wgf_model_get_animation(part) == 0 &&
                   near(wgf_model_get_animation_time(part), wgf_model_get_animation_time(root)) &&
                   wgf_model_get_layer_animation(part, 0) == 1 && near(arm_y(part), arm_y(root)),
               "synced: the same clip, time, layer, and pose");
        wgf_core_priv_part_update(0.25f);
        expect(near(wgf_model_get_animation_time(part), wgf_model_get_animation_time(root)) &&
                   near(arm_y(part), arm_y(root)),
               "and they go on together");
        expect(wgf_model_find_node(root, "arm") == wgf_actor_find(root, "hip/arm") &&
                   wgf_model_find_node(root, "nope") == 0 &&
                   wgf_model_find_node(part, "") == 0 && wgf_model_find_node(body, "arm") == 0,
               "a socket by name at any depth; none, an empty name, not a root: 0");
        expect(!wgf_model_sync_animation(part, part) && !wgf_model_sync_animation(body, root),
               "itself, or not a root: refused");
        wgf_model_stop_layer_animation(root, 0, 0.0f);
        wgf_actor_destroy(part, WGF_ACTOR_DESTROY_CHILDREN);
    }

    { /* the file loaded again in place while its clip and a layer play: on in the clips of
         their names, whatever their numbers are now, the layer's mask created for one node more */
        float before;
        wgf_model_set_animation_time_scale(root, 1.0f);
        wgf_model_play_animation(root, 0, 0.0f, true); /* raise */
        wgf_model_set_animation_time(root, 0.5f);
        wgf_model_play_layer_animation(root, 0, 1, "arm", 0.0f, true); /* spline, on the arm */
        wgf_core_priv_part_update(0.25f); /* both moved on, and posed */
        before = arm_y(root);
        write_glb("models/arm.glb", json_reordered);
        expect(wgf_asset_reload("models/arm.glb") == 1, "the file saved changed, loading again");
        settle_reload(mesh);
        expect(wgf_model_get_animation_count(root) == 2 && wgf_model_find_animation(root, "raise") == 1,
               "its clips in another order, one fewer");
        expect(wgf_model_get_animation(root) == 1 && state_of(root) == WGF_PLAY_STATE_PLAYING &&
                   near(time_of(root), 0.75f),
               "the clip playing: on in the clip of its name, at its time");
        expect(wgf_model_get_layer_animation(root, 0) == 0 && near(arm_y(root), before),
               "its layer too, and the pose as it was");
        wgf_core_priv_part_update(0.25f);
        expect(near(time_of(root), 1.0f), "and it moves on");
        write_glb("models/arm.glb", json_spline);
        expect(wgf_asset_reload("models/arm.glb") == 1, "saved without the clip playing");
        settle_reload(mesh);
        expect(wgf_model_get_animation(root) == -1 && state_of(root) == WGF_PLAY_STATE_STOPPED,
               "the clip gone from the file: stopped");
        expect(wgf_model_get_layer_animation(root, 0) == 0, "the layer's clip still there: on");
        wgf_core_priv_part_update(0.25f);
        wgf_model_stop_layer_animation(root, 0, 0.0f);
        write_glb("models/arm.glb", json); /* as it was, for what follows */
        expect(wgf_asset_reload("models/arm.glb") == 1, "the first file again");
        settle_reload(mesh);
        expect(wgf_model_get_animation_count(root) == 3, "its three clips");
    }

    /* a joint the skin hasn't dropped, the weights left made whole; a see-through part in the
       file's order */
    {
        const wgf_mesh_t stray_mesh = wgf_mesh_create("models/stray.glb");
        const wgf_actor_t stray = wgf_model_create(stray_mesh);
        const wgf_gfx_priv_mesh_record_t *record, *part;
        wgf_actor_t node;
        wgf_gfx_priv_mesh_primitive_t primitive;
        sg_buffer uploaded;
        int draws;
        memset(&primitive, 0, sizeof(primitive)); /* read below though get_primitive may not fill it */
        settle(stray_mesh);
        record = wgf_gfx_priv_mesh_record(stray_mesh);
        part = record != NULL && record->part_count == 1 ? wgf_gfx_priv_mesh_record(record->parts[0]) : NULL;
        expect(part != NULL && part->primitive_count == 1 && part->primitives[0].skin != NULL &&
                   near(part->primitives[0].skin[1], 0.0f) && near(part->primitives[0].skin[5], 0.0f) &&
                   near(part->primitives[0].skin[4], 2.0f / 3.0f) && near(part->primitives[0].skin[6], 1.0f / 3.0f),
               "a joint the skin hasn't dropped, and the weights left made to sum to 1 again");
        expect(part != NULL && wgf_gfx_priv_mesh_get_primitive(record->parts[0], 0, &primitive) &&
                   primitive.index_count == 6 && primitive.rigid_index_count == 3,
               "its rigid triangle uploaded first, apart");
        uploaded = primitive.indices;
        wgf_gfx_priv_mesh_use_file_order(record->parts[0], 0, &primitive);
        expect(primitive.indices.id != uploaded.id && primitive.indices.id != SG_INVALID_ID &&
                   primitive.rigid_index_count == 0,
               "see-through: drawn from its indices in the file's order, every triangle blended");
        {
            const sg_buffer first = primitive.indices;
            wgf_gfx_priv_mesh_get_primitive(record->parts[0], 0, &primitive);
            wgf_gfx_priv_mesh_use_file_order(record->parts[0], 0, &primitive);
            expect(primitive.indices.id == first.id, "made once");
        }
        wgf_actor_set_parent(stray, layer);
        wgf_actor_set_visible(root, false); /* the stray's draws alone */
        wgf_actor_set_position(camera, 1, 0, 10);
        node = wgf_actor_find(stray, "body");
        wgf_gfx_priv_begin_frame();
        wgf_layer3d_draw(layer);
        wgf_gfx_priv_end_frame();
        draws = wgf_gfx_priv_layer3d_get_draw_calls();
        expect(draws == 2, "opaque: its rigid triangle and the other, two draws");
        expect(node != 0 && wgf_model_set_tint(node, wgf_color_make(255, 255, 255, 128)), "made see-through");
        wgf_gfx_priv_begin_frame();
        wgf_layer3d_draw(layer);
        wgf_gfx_priv_end_frame();
        draws = wgf_gfx_priv_layer3d_get_draw_calls();
        expect(draws == 1, "see-through: one draw, in the file's order");
        wgf_actor_destroy(stray, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_set_visible(root, true);
        wgf_resource_release(stray_mesh);
    }

    /* a joint's sphere posed by a sheared matrix: its box reaches, along x, the row's length */
    {
        wgf_mat4_t sheared = wgf_mat4_identity();
        wgf_vec3_t lo, hi;
        sheared.m[4] = 1.0f; /* y feeds x */
        sheared.m[5] = 0.1f; /* and y squashed: no column is longer than about 1 */
        wgf_gfx_priv_layer3d_sphere_box(&sheared, wgf_vec3_make(0, 0, 0), 1.0f, &lo, &hi);
        expect(near(hi.x, sqrtf(2.0f)) && near(lo.x, -sqrtf(2.0f)) && near(hi.y, 0.1f) && near(hi.z, 1.0f),
               "the sheared sphere's box: x reaches the square root of 2, past its longest column's 1.005");
    }

    /* keys far apart slerped; a channel the same within its own numbers' ten-thousandth */
    {
        const wgf_mesh_t keys_mesh = wgf_mesh_create("models/keys.glb");
        const wgf_actor_t keys = wgf_model_create(keys_mesh);
        const wgf_gfx_priv_mesh_record_t *record;
        const wgf_gfx_priv_mesh_channel_t *channels;
        settle(keys_mesh);
        record = wgf_gfx_priv_mesh_record(keys_mesh);
        channels = record != NULL && record->animation_count == 1 && record->animations[0].channel_count == 3
                       ? record->animations[0].channels
                       : NULL;
        expect(channels != NULL && channels[0].slerp && channels[0].key_count == 2,
               "a quarter turn between two keys: slerped");
        expect(channels != NULL && channels[1].key_count == 2 && !channels[1].slerp,
               "a place in small units moving a twentieth of a thousandth: kept, not one key");
        expect(channels != NULL && channels[2].key_count == 1,
               "a place in large units moving a twentieth: the same within its ten-thousandth, one key");
        expect(wgf_model_play_animation(keys, 0, 0.0f, true) && wgf_model_set_animation_time(keys, 0.25f),
               "played at a quarter of its turn");
        expect(fabsf(wgf_actor_get_rotation(wgf_actor_find(keys, "a")).z - 0.39269908f) < 1e-3f,
               "turned an eighth of a half turn, as slerp turns (nlerp: 0.9 degrees short)");
        wgf_actor_destroy(keys, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_resource_release(keys_mesh);
    }

    /* refusals */
    plain = wgf_model_create(0);
    expect(!wgf_model_play_animation(plain, 0, 0.0f, true) && wgf_model_get_animation_count(plain) == 0 &&
               wgf_model_get_animation(plain) == -1 && !wgf_model_stop_animation(plain) &&
               !wgf_model_set_animation_time_scale(plain, 1.0f),
           "a model that isn't a file's root doesn't have any");
    expect(!wgf_model_play_animation(body, 0, 0.0f, true), "nor a node of a file");
    expect(!wgf_model_play_animation(root, 3, 0.0f, true) && !wgf_model_play_animation(root, -1, 0.0f, true),
           "an animation the file hasn't refused");
    expect(!wgf_model_play_animation(root, 0, NAN, true) && !wgf_model_set_animation_time_scale(root, INFINITY) &&
               !wgf_model_set_animation_time(root, NAN),
           "numbers that aren't refused");
    { /* a blend space's weights: Idle at the middle, four runs around it */
        const wgf_blend_space_t cross = wgf_blend_space_create();
        const wgf_blend_space_t line = wgf_blend_space_create();
        int points[3], n, i;
        float weights[3], idle, run, right;
        wgf_blend_space_add(cross, "Idle", 0, 0);
        wgf_blend_space_add(cross, "Run", 0, 1);
        wgf_blend_space_add(cross, "Run_Back", 0, -1);
        wgf_blend_space_add(cross, "Run_Left", -1, 0);
        wgf_blend_space_add(cross, "Run_Right", 1, 0);
        expect(wgf_blend_space_get_count(cross) == 5 &&
                   strcmp(wgf_blend_space_get_animation(cross, 4), "Run_Right") == 0 &&
                   near(wgf_blend_space_get_point(cross, 2).y, -1.0f) &&
                   strcmp(wgf_blend_space_get_animation(cross, 5), "") == 0,
               "a blend space's points, in the order added");
        n = wgf_gfx_priv_blend_space_weights(cross, 0.25f, 0.5f, points, weights);
        idle = run = right = 0.0f;
        for (i = 0; i < n; i++) {
            if (points[i] == 0) idle = weights[i];
            if (points[i] == 1) run = weights[i];
            if (points[i] == 4) right = weights[i];
        }
        expect(n == 3 && near(idle, 0.25f) && near(run, 0.5f) && near(right, 0.25f),
               "inside a triangle: its three corners, weighted by how near");
        n = wgf_gfx_priv_blend_space_weights(cross, 0.0f, 3.0f, points, weights);
        expect(n == 2 && ((points[0] == 1 && near(weights[0], 1.0f)) || (points[1] == 1 && near(weights[1], 1.0f))),
               "outside: moved to the nearest place on the outline, Run's point");
        wgf_blend_space_add(line, "a", 0, 0);
        n = wgf_gfx_priv_blend_space_weights(line, 5.0f, 5.0f, points, weights);
        expect(n == 1 && points[0] == 0 && near(weights[0], 1.0f), "a single point plays alone");
        wgf_blend_space_add(line, "c", 2, 0);
        wgf_blend_space_add(line, "b", 1, 0);
        n = wgf_gfx_priv_blend_space_weights(line, 1.5f, 3.0f, points, weights);
        expect(n == 2 && ((points[0] == 2 && points[1] == 1) || (points[0] == 1 && points[1] == 2)) &&
                   near(weights[0], 0.5f) && near(weights[1], 0.5f),
               "points on one line: the two either side, in their order along it");
        expect(!wgf_blend_space_add(line, "", 0, 0) && !wgf_blend_space_add(line, NULL, 0, 0) &&
                   !wgf_blend_space_add(line, "x", NAN, 0) && !wgf_blend_space_add(12345, "x", 0, 0) &&
                   !wgf_blend_space_add(line, "sixty-four bytes, over the most a point's animation name has....", 0, 0),
               "an empty, long, or missing name, a number that isn't, a handle that isn't one refused");
        for (i = wgf_blend_space_get_count(line); i < WGF_GFX_PRIV_BLEND_SPACE_POINTS; i++) {
            wgf_blend_space_add(line, "a", (float)i, (float)(i * i));
        }
        expect(wgf_blend_space_get_count(line) == 32 && !wgf_blend_space_add(line, "a", 99, 99),
               "32 points at most");
        wgf_resource_release(cross);
        wgf_resource_release(line);
    }

    { /* a model playing a blend space of raise (arm 1 to 3 over 2 s) and spline (1 to 9 over 1 s) */
        const wgf_blend_space_t space = wgf_blend_space_create();
        const wgf_actor_t blended = wgf_model_create(mesh), part = wgf_model_create(mesh);
        const int raise = wgf_model_find_animation(root, "raise"), spline = wgf_model_find_animation(root, "spline");
        int i;
        wgf_actor_set_parent(blended, layer);
        wgf_actor_set_parent(part, layer);
        wgf_blend_space_add(space, "raise", 0, 0);
        wgf_blend_space_add(space, "spline", 1, 0);
        expect(wgf_model_play_blend_space(blended, space, 0.0f) && wgf_model_get_blend_space(blended) == space &&
                   state_of(blended) == WGF_PLAY_STATE_PLAYING,
               "a blend space played");
        wgf_resource_release(space); /* the model retains it */
        expect(wgf_model_set_blend_position(blended, 0.5f, 0.0f) && near(wgf_model_get_blend_position(blended).x, 0.5f),
               "its position set");
        expect(wgf_model_set_animation_time(blended, 0.75f) && near(arm_y(blended), 3.5f),
               "halfway through its 1.5 s: raise's 2 and spline's 5, half each");
        wgf_model_set_animation_time(blended, 0.0f);
        wgf_core_priv_part_update(0.75f);
        expect(near(time_of(blended), 0.75f) && near(arm_y(blended), 3.5f), "moved on in step: the same place");
        wgf_core_priv_part_update(0.75f);
        expect(near(arm_y(blended), 1.0f) && state_of(blended) == WGF_PLAY_STATE_PLAYING, "looping: back at the start");
        /* raise alone, its 2 s, its point a quarter ahead */
        wgf_model_set_blend_position(blended, 0.0f, 0.0f);
        expect(wgf_blend_space_get_offset(space, 0) == 0.0f && wgf_blend_space_set_offset(space, 0, 1.25f) &&
                   near(wgf_blend_space_get_offset(space, 0), 0.25f) && wgf_blend_space_set_offset(space, 1, -0.25f) &&
                   near(wgf_blend_space_get_offset(space, 1), 0.75f),
               "offsets set, wrapped into [0, 1)");
        expect(wgf_model_set_animation_time(blended, 0.0f) && near(arm_y(blended), 1.5f),
               "at the blend's 0, raise a quarter through: 0.5 s");
        expect(wgf_model_set_animation_time(blended, 1.75f) && near(arm_y(blended), 1.25f),
               "at its 1.75 s, raise past its end and from its start again: 0.25 s");
        expect(!wgf_blend_space_set_offset(space, 2, 0.5f) && !wgf_blend_space_set_offset(space, -1, 0.5f) &&
                   !wgf_blend_space_set_offset(space, 0, NAN) && !wgf_blend_space_set_offset(12345, 0, 0.5f) &&
                   wgf_blend_space_get_offset(space, 2) == 0.0f && wgf_blend_space_get_offset(12345, 0) == 0.0f,
               "a point it hasn't, a number that isn't, a handle that isn't one refused; 0 outside them");
        wgf_blend_space_set_offset(space, 0, 0.0f);
        wgf_blend_space_set_offset(space, 1, 0.0f);
        wgf_model_set_blend_position(blended, 0.25f, 0.0f);
        expect(wgf_model_get_animation(blended) == raise, "the clip weighed most: raise");
        wgf_model_set_blend_position(blended, 3.0f, 0.0f);
        expect(wgf_model_get_animation(blended) == spline && wgf_model_set_animation_time(blended, 0.5f) &&
                   near(arm_y(blended), 5.0f),
               "past spline's point: spline alone, its length the blend's");
        expect(wgf_model_sync_animation(part, blended) && wgf_model_get_blend_space(part) == space &&
                   near(wgf_model_get_blend_position(part).x, 3.0f) && near(arm_y(part), 5.0f),
               "a part synced to it: the same space, position, and place");

        /* events: raise's at 0 and 1 s, the blend passing its heaviest clip's alone */
        expect(wgf_mesh_add_animation_event(mesh, raise, 1.0f, "hit") &&
                   wgf_mesh_add_animation_event(mesh, raise, 0.0f, "start") &&
                   wgf_mesh_add_animation_event(mesh, raise, 1.0f, "hit") &&
                   wgf_mesh_add_animation_event(mesh, spline, 0.5f, "peak"),
               "events added to the clips, one of them twice");
        expect(!wgf_mesh_add_animation_event(mesh, raise, 2.5f, "late") &&
                   !wgf_mesh_add_animation_event(mesh, raise, -0.5f, "early") &&
                   !wgf_mesh_add_animation_event(mesh, raise, NAN, "never") &&
                   !wgf_mesh_add_animation_event(mesh, 99, 0.0f, "none") &&
                   !wgf_mesh_add_animation_event(mesh, raise, 0.5f, "") &&
                   !wgf_mesh_add_animation_event(mesh, raise, 0.5f, NULL) &&
                   !wgf_mesh_add_animation_event(
                       mesh, raise, 0.5f, "a name of sixty-four bytes, one more than an event's name may be") &&
                   !wgf_mesh_add_animation_event(0, raise, 0.5f, "none") &&
                   !wgf_mesh_remove_animation_events(mesh, 99, NULL),
               "a time outside the clip, a number that isn't, a clip it hasn't, no name, and one too long refused");
        passed(blended);
        wgf_model_set_blend_position(blended, 0.25f, 0.0f); /* raise weighs most; a length of 1.75 s */
        wgf_model_play_blend_space(blended, wgf_model_get_blend_space(blended), 0.0f);
        wgf_core_priv_part_update(0.875f); /* half through: raise from 0 to 1 s */
        expect(strcmp(passed(blended), "start hit ") == 0, "the blend passed raise's start and its 1 s, not spline's");
        wgf_core_priv_resource_retain(space); /* or the clip would let go of the last of it */
        wgf_model_play_animation(blended, raise, 0.0f, false);
        expect(wgf_model_play_blend_space(blended, space, 0.0f) && wgf_model_is_animation_loop(blended),
               "a blend space loops, whatever was played before it");
        wgf_core_priv_resource_release(space);
        passed(blended);
        expect(wgf_model_play_animation(blended, raise, 0.0f, true), "raise played alone");
        wgf_core_priv_part_update(0.5f);
        wgf_core_priv_part_update(0.6f);
        wgf_core_priv_part_update(1.0f); /* 2.1 s: through its end, and its start again */
        expect(strcmp(wgf_model_pop_animation_event(blended), "start") == 0 &&
                   strcmp(passed(blended), "hit start ") == 0,
               "a clip's events in order, each loop's again: the first popped, and the rest after");
        wgf_model_set_animation_time(blended, 0.0f);
        expect(strcmp(passed(blended), "") == 0, "setting the time passes none");
        expect(wgf_model_play_layer_animation(blended, 0, raise, "arm", 0.0f, false), "raise on a layer");
        wgf_core_priv_part_update(0.1f);
        expect(strcmp(passed(blended), "start ") == 0, "the layer passed its clip's start too");
        wgf_model_stop_layer_animation(blended, 0, 0.0f);
        expect(wgf_model_play_layer_animation(blended, 0, spline, "arm", 0.0f, false) &&
                   wgf_model_set_layer_time_scale(blended, 0, 2.0f),
               "spline on a layer at 2: its event at 0.5 s of the clip");
        wgf_core_priv_part_update(0.2f);
        expect(strcmp(passed(blended), "") == 0, "not passed before 0.25 s of play");
        wgf_core_priv_part_update(0.1f);
        expect(strcmp(passed(blended), "peak ") == 0, "and passed there: the clip's own time");
        expect(wgf_model_set_layer_time(blended, 0, 0.2f) && strcmp(passed(blended), "") == 0,
               "a layer's time set back passes none");
        wgf_model_stop_layer_animation(blended, 0, 0.0f);
        wgf_model_set_layer_time_scale(blended, 0, 1.0f);
        for (i = 0; i < 20; i++) wgf_model_play_animation(blended, raise, 0.0f, true), wgf_core_priv_part_update(1.1f);
        for (i = 0; wgf_model_pop_animation_event(blended)[0] != '\0'; i++) {
        }
        expect(i == 32, "32 kept at most");
        expect(wgf_mesh_remove_animation_events(mesh, raise, "start") &&
                   wgf_mesh_remove_animation_events(mesh, raise, "nope") &&
                   wgf_model_play_animation(blended, raise, 0.0f, true),
               "an event removed, and one it hasn't");
        wgf_core_priv_part_update(1.1f);
        expect(strcmp(passed(blended), "hit ") == 0, "the other still passed");
        expect(wgf_mesh_remove_animation_events(mesh, raise, NULL) &&
                   wgf_mesh_remove_animation_events(mesh, spline, "") &&
                   wgf_model_play_animation(blended, raise, 0.0f, true),
               "each removed");
        wgf_core_priv_part_update(1.1f);
        wgf_model_play_animation(blended, spline, 0.0f, true);
        wgf_core_priv_part_update(0.6f);
        expect(strcmp(passed(blended), "") == 0 && strcmp(wgf_model_pop_animation_event(plain), "") == 0,
               "none passed; nor by a model that isn't a file's");
        wgf_model_play_blend_space(blended, space, 0.0f);
        expect(!wgf_model_play_blend_space(blended, 12345, 0.0f) && !wgf_model_play_blend_space(plain, space, 0.0f) &&
                   !wgf_model_set_blend_position(blended, NAN, 0.0f),
               "a space that isn't one, a model that isn't a file's root, a position that isn't refused");
        expect(wgf_model_play_animation(blended, raise, 0.0f, true) && wgf_model_get_blend_space(blended) == 0,
               "a clip played: the blend space let go of");
        wgf_actor_destroy(blended, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_actor_destroy(part, WGF_ACTOR_DESTROY_CHILDREN);
    }

    wgf_actor_destroy(root, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_core_priv_part_update(0.5f); /* a destroyed player leaves the list */
    expect(state_of(root) == WGF_PLAY_STATE_STOPPED, "a destroyed model reads STOPPED");

    wgf_resource_release(mesh);
    wgf_gfx_priv_stop();
    wgf_core_priv_shutdown();
    if (failures == 0) printf("wgf_gfx_skin_test: all passed\n");
    return failures == 0 ? 0 : 1;
}
