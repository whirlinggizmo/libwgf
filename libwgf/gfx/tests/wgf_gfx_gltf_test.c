#include <math.h>
#include <stdio.h>
#include <string.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "layer/wgf_gfx_model_priv.h"
#include "layer/wgf_gfx_layer3d_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_camera3d.h"
#include "wgf_actor.h"
#include "wgf_asset.h"
#include "wgf_color.h"
#include "wgf_core_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_fs.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_model.h"
#include "wgf_platform_priv.h"
#include "wgf_resource.h"
#include "wgf_layer3d.h"
#include "wgf_texture.h"
#include "wgf_time.h"
#include "wgf_gfx_enable_priv.h"

/* glTF files, headless: a .gltf with its buffer beside it and the same file as a .glb load
 * in the background to READY, their material and their mesh read (the file's one glTF mesh
 * is one mesh of libwgf's, shared by the two nodes showing it); a model of one is the
 * file's root, its node tree made its children (named, placed, a light where the file has
 * one), also for a model created while the mesh was pending; the same path is the same mesh;
 * a missing file, a file that isn't glTF, and a missing buffer FAILED; what isn't a glTF
 * path is refused; a file's root and its nodes retain their meshes; and drawn: each node's
 * mesh, nothing for a pending file, the placeholder for a failed one. And loaded again
 * (wgf_asset_reload): READY all the while, each retained node's actor and mesh handle retained,
 * moved and given the new triangles, a node gone with its actor, a new one created, the
 * game's own actor under a retained node retained; through its buffer saved too; a broken file
 * retaining what it had; a FAILED file that now loads creating its tree. A texture with a
 * compressed image (WGR_texture_ktx) whose variant is missing, or with no variant this GPU
 * samples, is its own image. */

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

static void remove_file(const char *path)
{
    const wgf_fs_task_t task = wgf_fs_remove(path);
    int i;
    for (i = 0; i < 1000 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(task);
}

static void write_file(const char *path, const void *data, int size)
{
    const wgf_fs_task_t task = wgf_fs_write(path, data, size);
    int i;
    for (i = 0; i < 1000 && wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_PENDING; i++) wgf_core_priv_update();
    wgf_fs_task_destroy(task);
}

/* Update until `meshes` aren't pending, as a frame loop would: a worker parses. */
static void settle(const wgf_mesh_t *meshes, int count)
{
    const double start = wgf_time_get_seconds();
    for (;;) {
        int i, pending = 0;
        for (i = 0; i < count; i++) pending += wgf_resource_get_status(meshes[i]) == WGF_RESOURCE_STATUS_PENDING;
        if (pending == 0 || wgf_time_get_seconds() - start > 30.0) return;
        wgf_core_priv_update();
    }
}

/* One triangle, its node "body" at x 1 with two children: "wheel", the same triangle 1 up,
 * and "lamp", a point light. The buffer is given as `buffer` (a .gltf's uri, or none for a
 * .glb's own). */
#define TRI_JSON(buffer)                                                                                               \
    "{\"asset\":{\"version\":\"2.0\"},\"extensionsUsed\":[\"KHR_lights_punctual\"],"                                \
    "\"extensions\":{\"KHR_lights_punctual\":{\"lights\":[{\"type\":\"point\",\"color\":[1,0.5,0],"                  \
    "\"intensity\":5,\"range\":10}]}},"                                                                                \
    "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"                                                                       \
    "\"nodes\":[{\"name\":\"body\",\"mesh\":0,\"translation\":[1,0,0],\"children\":[1,2]},"                            \
    "{\"name\":\"wheel\",\"mesh\":0,\"translation\":[0,1,0]},"                                                         \
    "{\"name\":\"lamp\",\"extensions\":{\"KHR_lights_punctual\":{\"light\":0}}}],"                                     \
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":0}]}],"                               \
    "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,0,0,1],\"metallicFactor\":0.25}}],"             \
    "\"buffers\":[{" buffer "\"byteLength\":36}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"                  \
    "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","                          \
    "\"min\":[0,0,0],\"max\":[1,1,0]}]}"

/* TRI_JSON's triangle, textured: its texture's own image crate.png, its compressed one
 * crate.ktx. */
static const char crated[] =
    "{\"asset\":{\"version\":\"2.0\"},\"extensionsUsed\":[\"WGR_texture_ktx\"],"
    "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":0}]}],"
    "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}}}],"
    "\"textures\":[{\"source\":0,\"extensions\":{\"WGR_texture_ktx\":{\"source\":1}}}],"
    "\"images\":[{\"uri\":\"crate.png\"},{\"uri\":\"crate.ktx\"}],"
    "\"buffers\":[{\"uri\":\"tri.bin\",\"byteLength\":36}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
    "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
    "\"min\":[0,0,0],\"max\":[1,1,0]}]}";

/* A 2x2 PNG. */
static const unsigned char crate_png[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xb6, 0x0d, 0x24, 0x00, 0x00, 0x00, 0x13, 0x49,
    0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x08, 0x41, 0xe0, 0x3f, 0x18, 0x00, 0x00, 0x3f,
    0xd2, 0x08, 0xf8, 0x65, 0x89, 0xa5, 0xdd, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

static const float tri[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};

/* TRI_JSON's triangle with COLOR_0, linear rgba a corner (red, green, half see-through
 * blue), after its positions in painted.bin. */
static const char painted[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"COLOR_0\":1}}]}],"
    "\"buffers\":[{\"uri\":\"painted.bin\",\"byteLength\":84}],"
    "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":36,\"byteLength\":48}],"
    "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
    "\"min\":[0,0,0],\"max\":[1,1,0]},{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"}]}";
static const float painted_bin[21] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0.5f};
static const float big[9] = {0, 0, 0, 2, 0, 0, 0, 2, 0};

/* TRI_JSON saved again, changed: "body" moved to x 3, "wheel" gone, "door" new. */
static const char car_changed[] =
    "{\"asset\":{\"version\":\"2.0\"},\"extensionsUsed\":[\"KHR_lights_punctual\"],"
    "\"extensions\":{\"KHR_lights_punctual\":{\"lights\":[{\"type\":\"point\",\"color\":[1,0.5,0],"
    "\"intensity\":5,\"range\":10}]}},"
    "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
    "\"nodes\":[{\"name\":\"body\",\"mesh\":0,\"translation\":[3,0,0],\"children\":[1,2]},"
    "{\"name\":\"door\",\"mesh\":0,\"translation\":[0,0,1]},"
    "{\"name\":\"lamp\",\"extensions\":{\"KHR_lights_punctual\":{\"light\":0}}}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":0}]}],"
    "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorFactor\":[0,1,0,1]}}],"
    "\"buffers\":[{\"uri\":\"car.bin\",\"byteLength\":36}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
    "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
    "\"min\":[0,0,0],\"max\":[1,1,0]}]}";

/* Update until `mesh` has loaded again (wgf_asset_reload). */
/* The base color texture of a file's first material; 0 for none. */
static wgf_texture_t first_texture(wgf_mesh_t file)
{
    return wgf_mesh_get_material_count(file) > 0
               ? wgf_material_get_texture(wgf_mesh_get_material(file, 0), "base_color_texture")
               : 0;
}

static void settle_reload(wgf_mesh_t mesh)
{
    const double start = wgf_time_get_seconds();
    while (wgf_core_priv_resource_is_reloading(mesh) && wgf_time_get_seconds() - start < 30.0) wgf_core_priv_update();
}

static void put32(unsigned char *at, unsigned int value)
{
    at[0] = (unsigned char)(value & 0xFF);
    at[1] = (unsigned char)((value >> 8) & 0xFF);
    at[2] = (unsigned char)((value >> 16) & 0xFF);
    at[3] = (unsigned char)((value >> 24) & 0xFF);
}

/* The same file as a .glb: its header, its JSON chunk (padded with spaces), its BIN chunk. */
static void write_glb(const char *path)
{
    static const char json[] = TRI_JSON("");
    unsigned char glb[4096];
    const unsigned int json_size = (unsigned int)((sizeof(json) - 1 + 3) & ~3u);
    const unsigned int total = 12 + 8 + json_size + 8 + (unsigned int)sizeof(tri);
    memset(glb, ' ', sizeof(glb));
    memcpy(glb, "glTF", 4);
    put32(glb + 4, 2);
    put32(glb + 8, total);
    put32(glb + 12, json_size);
    memcpy(glb + 16, "JSON", 4);
    memcpy(glb + 20, json, sizeof(json) - 1);
    put32(glb + 20 + json_size, (unsigned int)sizeof(tri));
    memcpy(glb + 24 + json_size, "BIN\0", 4);
    memcpy(glb + 28 + json_size, tri, sizeof(tri));
    write_file(path, glb, (int)total);
}

/* A file's tree under `root`, as TRI_JSON makes it. */
static void expect_tree(wgf_actor_t root, wgf_mesh_t mesh, const char *what)
{
    const wgf_actor_t body = wgf_actor_find(root, "body");
    const wgf_actor_t wheel = wgf_actor_find(root, "body/wheel");
    const wgf_actor_t lamp = wgf_actor_find(root, "body/lamp");
    const wgf_actor_t light = wgf_actor_get_child(lamp, 0);
    char line[128];
    snprintf(line, sizeof(line), "%s: the file's nodes, its root's children", what);
    expect(wgf_actor_get_child_count(root) == 1 && body != 0 && wheel != 0 && lamp != 0, line);
    snprintf(line, sizeof(line), "%s: each placed as in the file", what);
    expect(near(wgf_actor_get_position(body).x, 1.0f) && near(wgf_actor_get_position(wheel).y, 1.0f), line);
    snprintf(line, sizeof(line), "%s: a node with triangles a model of its mesh, one both nodes share;"
                                 " one without a plain actor",
             what);
    expect(wgf_actor_get_kind(body) == WGF_ACTOR_KIND_MODEL && wgf_model_get_mesh(body) != 0 &&
               wgf_model_get_mesh(body) == wgf_model_get_mesh(wheel) && wgf_model_get_mesh(wheel) != mesh &&
               wgf_actor_get_kind(lamp) == WGF_ACTOR_KIND_PLAIN,
           line);
    snprintf(line, sizeof(line), "%s: the file's light under its node", what);
    expect(light != 0 && wgf_light_get_type(light) == WGF_LIGHT_TYPE_POINT && near(wgf_light_get_intensity(light), 5) &&
               near(wgf_light_get_range(light), 10) && wgf_light_get_color(light) == wgf_color_make(255, 188, 0, 255),
           line);
    snprintf(line, sizeof(line), "%s: its nodes retain the file's mesh", what);
    expect(!wgf_model_set_mesh(wheel, 0) && !wgf_model_set_mesh(root, 0), line);
}

/* One frame drawing `layer`: how many parts it retained. */
static int drawn(wgf_actor_t layer)
{
    int count;
    wgf_gfx_priv_begin_frame();
    wgf_layer3d_draw(layer);
    count = wgf_gfx_priv_layer3d_get_item_count();
    wgf_gfx_priv_end_frame();
    return count;
}

int main(void)
{
    static const char gltf[] = TRI_JSON("\"uri\":\"tri.bin\",");
    static const char lost[] = TRI_JSON("\"uri\":\"gone.bin\",");
    static const char not_gltf[] = "{ this is not glTF";
    wgf_mesh_t mesh, glb, early, failed[3], part;
    wgf_actor_t root, early_root, layer, camera;
    wgf_vec3_t lo, hi;

    wgf_core_priv_init();
    wgf_gfx_priv_enable_gltf();
    wgf_asset_enable_reload(); /* what wgf serve does, to load its files again */
    wgf_log_set_level(WGF_LOG_LEVEL_ERROR); /* the failures below warn, on purpose */
    write_file("models/tri.gltf", gltf, (int)sizeof(gltf) - 1);
    write_file("models/tri.bin", tri, (int)sizeof(tri));
    write_file("models/lost.gltf", lost, (int)sizeof(lost) - 1);
    write_file("models/broken.gltf", not_gltf, (int)sizeof(not_gltf) - 1);
    write_glb("models/tri.glb");
    wgf_platform_priv_set_size(640, 480);
    expect(wgf_gfx_priv_start(), "gfx starts");
    layer = wgf_layer3d_create();
    camera = wgf_camera3d_create();
    wgf_layer3d_set_camera(layer, camera);
    wgf_actor_set_parent(camera, layer);
    wgf_actor_set_position(camera, 0, 0, 5);

    /* a model created while its mesh loads: its tree created when the mesh is READY */
    early = wgf_mesh_create("models/tri.gltf");
    expect(early != 0 && wgf_resource_get_status(early) == WGF_RESOURCE_STATUS_PENDING, "pending at once");
    early_root = wgf_model_create(early);
    expect(early_root != 0 && wgf_actor_get_child_count(early_root) == 0, "a model of it: no tree yet");
    wgf_actor_set_parent(early_root, layer);
    expect(drawn(layer) == 0, "a pending file doesn't draw anything");
    settle(&early, 1);
    expect(wgf_resource_get_status(early) == WGF_RESOURCE_STATUS_READY, "then READY");
    expect_tree(early_root, early, "created while pending");
    expect(drawn(layer) == 2, "then its nodes' meshes draw, the root nothing of its own");
    {
        /* the root stands for its file: its visibility and tint reach its nodes */
        const wgf_actor_t node = wgf_actor_find(early_root, "body");
        wgf_color_t tint = 0x80FF40FFu;
        expect(wgf_actor_set_visible(early_root, false) && drawn(layer) == 0,
               "its root hidden: none of its nodes drawn");
        expect(wgf_actor_set_visible(early_root, true) && drawn(layer) == 2, "shown again: they draw");
        expect(wgf_model_set_tint(node, 0x80FF40FFu) && wgf_model_set_tint(early_root, 0xFF808080u), "tints set");
        {
            float value = 0.25f; /* the node's own */
            wgf_model_set_instance_value(early_root, 0.5f);
            expect(wgf_gfx_priv_model_file_shown(wgf_gfx_priv_actor_of(node), &tint, &value) && tint == 0x80802080u &&
                       value == 0.75f,
                   "a node drawn in its own tint times its root's, its instance value plus its root's");
            wgf_model_set_instance_value(early_root, 0.0f);
        }
        tint = 0x11223344u;
        expect(wgf_gfx_priv_model_file_shown(wgf_gfx_priv_actor_of(early_root), &tint, NULL) && tint == 0x11223344u,
               "a model of no file's: its own");
        wgf_model_set_tint(node, WGF_COLOR_WHITE);
        wgf_model_set_tint(early_root, WGF_COLOR_WHITE);
    }

    mesh = wgf_mesh_create("./models/tri.gltf");
    expect(mesh == early, "the same path is the same mesh");
    expect(wgf_mesh_get_material_count(mesh) == 1 &&
               near(wgf_material_get_vec4(wgf_mesh_get_material(mesh, 0), "base_color").x, 1.0f) &&
               near(wgf_material_get_float(wgf_mesh_get_material(mesh, 0), "metallic"), 0.25f),
           "its material, the file's");
    {
        /* the file's one glTF mesh, one mesh resource: its primitive and its box; the file's own
           record doesn't contain triangles; and it is shared, referenced by the file and by each node
           showing it (early_root's body and wheel), one more a node of each further model */
        const wgf_gfx_priv_mesh_record_t *record = wgf_gfx_priv_mesh_record(mesh);
        part = record != NULL && record->part_count == 1 ? record->parts[0] : 0;
        expect(part != 0 && part != mesh && wgf_gfx_priv_mesh_get_primitive_count(part) == 1 &&
                   wgf_gfx_priv_mesh_get_bounds(part, &lo, &hi) && near(hi.x, 1.0f) && near(hi.y, 1.0f) &&
                   wgf_gfx_priv_mesh_get_primitive_count(mesh) == 0 &&
                   wgf_model_get_mesh(wgf_actor_find(early_root, "body")) == part,
               "the file's glTF mesh is one mesh of its own, the file's record not containing triangles");
        expect(part != 0 && wgf_core_priv_resource_get(part)->refs == 1 + 2,
               "referenced by the file, and once a node showing it");
    }
    root = wgf_model_create(mesh);
    expect_tree(root, mesh, "created when READY");
    expect(part != 0 && wgf_core_priv_resource_get(part)->refs == 1 + 4, "a second model's two nodes share it too");
    {
        const wgf_actor_t other = wgf_model_create(0);
        wgf_actor_set_parent(wgf_actor_create(), other);
        expect(!wgf_model_set_mesh(other, mesh), "a file's mesh doesn't go on a model with children");
        wgf_actor_destroy(other, WGF_ACTOR_DESTROY_CHILDREN);
    }
    wgf_actor_destroy(root, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_actor_destroy(early_root, WGF_ACTOR_DESTROY_CHILDREN);
    expect(wgf_resource_release(mesh), "the second reference released");

    glb = wgf_mesh_create("models/tri.glb");
    settle(&glb, 1);
    expect(wgf_resource_get_status(glb) == WGF_RESOURCE_STATUS_READY && wgf_mesh_get_material_count(glb) == 1,
           "the same file as a .glb: READY");
    root = wgf_model_create(glb);
    expect_tree(root, glb, "a .glb");
    wgf_actor_destroy(root, WGF_ACTOR_DESTROY_CHILDREN);

    { /* a file's vertex colors (COLOR_0), read back as sRGB; a file's mesh isn't changed in place */
        float colors[12] = {0}, positions[9] = {0};
        const wgf_gfx_priv_mesh_record_t *record;
        wgf_mesh_t file;
        write_file("models/painted.gltf", painted, (int)sizeof(painted) - 1);
        write_file("models/painted.bin", painted_bin, (int)sizeof(painted_bin));
        file = wgf_mesh_create("models/painted.gltf");
        settle(&file, 1);
        record = wgf_gfx_priv_mesh_record(file);
        part = record != NULL && record->part_count == 1 ? record->parts[0] : 0;
        expect(wgf_mesh_get_vertex_count(file) == 0 && wgf_mesh_get_vertex_count(part) == 3,
               "a file's own mesh doesn't have corners; its part, three");
        expect(wgf_mesh_get_colors(part, colors, 12) == 12 && near(colors[0], 1) && near(colors[1], 0) &&
                   near(colors[5], 1) && near(colors[10], 1) && near(colors[11], 0.5f),
               "its COLOR_0, a color a corner");
        expect(wgf_mesh_get_positions(part, positions, 9) == 9 && near(positions[3], 1) && near(positions[7], 1),
               "its positions");
        expect(!wgf_mesh_set_colors(part, colors, 12) && !wgf_mesh_set_positions(part, positions, 9),
               "a file's mesh isn't changed in place");
        wgf_resource_release(file);
    }

    failed[0] = wgf_mesh_create("models/missing.gltf");
    failed[1] = wgf_mesh_create("models/broken.gltf");
    failed[2] = wgf_mesh_create("models/lost.gltf");
    settle(failed, 3);
    expect(wgf_resource_get_status(failed[0]) == WGF_RESOURCE_STATUS_FAILED, "a missing file: FAILED");
    expect(wgf_resource_get_status(failed[1]) == WGF_RESOURCE_STATUS_FAILED, "a file that isn't glTF: FAILED");
    expect(wgf_resource_get_status(failed[2]) == WGF_RESOURCE_STATUS_FAILED, "a missing buffer: FAILED");
    root = wgf_model_create(failed[0]);
    expect(root != 0 && wgf_actor_get_child_count(root) == 0, "a model of a failed file: no tree");
    wgf_actor_set_parent(root, layer);
    expect(drawn(layer) == 1, "a failed file draws the placeholder");
    wgf_actor_destroy(root, WGF_ACTOR_DESTROY_CHILDREN);
    expect(wgf_mesh_create("models/tri.obj") == 0 && wgf_mesh_create("") == 0 && wgf_mesh_create(NULL) == 0,
           "a path that isn't glTF: none (logged)");

    /* loaded again, in place */
    {
        static const char car[] = TRI_JSON("\"uri\":\"car.bin\",");
        static const char broken[] = "{ not glTF any more";
        wgf_mesh_t file;
        wgf_actor_t body, mine, wheel;
        write_file("models/car.gltf", car, (int)sizeof(car) - 1);
        write_file("models/car.bin", tri, (int)sizeof(tri));
        file = wgf_mesh_create("models/car.gltf");
        root = wgf_model_create(file);
        settle(&file, 1);
        body = wgf_actor_find(root, "body");
        wheel = wgf_actor_find(root, "body/wheel");
        part = wgf_model_get_mesh(body);
        mine = wgf_actor_create(); /* the game's own, on a node of the file */
        wgf_actor_set_parent(mine, body);
        expect(body != 0 && wheel != 0 && part != 0, "a file's tree, before");

        write_file("models/car.gltf", car_changed, (int)sizeof(car_changed) - 1);
        expect(wgf_asset_reload("models/car.gltf") == 1, "one resource created from it, loading again");
        expect(wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_READY &&
                   wgf_actor_find(root, "body/wheel") == wheel,
               "READY all the while, what it had retained until the new file is in");
        settle_reload(file);
        expect(wgf_actor_find(root, "body") == body && near(wgf_actor_get_position(body).x, 3.0f) &&
                   wgf_model_get_mesh(body) == part,
               "a retained node: its actor and its mesh's handle retained, moved as the file specifies");
        expect(wgf_actor_find(root, "body/wheel") == 0 && wgf_actor_find(root, "body/door") != 0 &&
                   wgf_model_get_mesh(wgf_actor_find(root, "body/door")) == part,
               "a node gone with its actor, a new one created");
        expect(wgf_actor_get_parent(mine) == body,
               "the game's own actor on a retained node retained");
        {
            int lights = 0, i;
            const wgf_actor_t lamp = wgf_actor_find(root, "body/lamp");
            for (i = 0; lamp != 0 && i < wgf_actor_get_child_count(lamp); i++) {
                lights += wgf_actor_get_kind(wgf_actor_get_child(lamp, i)) == WGF_ACTOR_KIND_LIGHT;
            }
            expect(lights == 1, "its light created again, once");
        }
        expect(near(wgf_material_get_vec4(wgf_mesh_get_material(part, 0), "base_color").y, 1.0f),
               "the new material drawn by the retained mesh");

        write_file("models/car.bin", big, (int)sizeof(big));
        expect(wgf_asset_can_reload("models/car.bin") && wgf_asset_can_reload("models/car.gltf"),
               "a file and the buffer it names: both can load again");
        expect(wgf_asset_reload("models/car.bin") == 1, "its buffer saved: the file that names it, loading again");
        settle_reload(file);
        expect(wgf_gfx_priv_mesh_get_bounds(part, &lo, &hi) && near(hi.x, 2.0f) && wgf_model_get_mesh(body) == part,
               "the new triangles, in the same mesh");

        write_file("models/car.gltf", broken, (int)sizeof(broken) - 1);
        expect(wgf_asset_reload("models/car.gltf") == 1, "a broken file, loading again");
        settle_reload(file);
        expect(wgf_resource_get_status(file) == WGF_RESOURCE_STATUS_READY && wgf_actor_find(root, "body/door") != 0 &&
                   wgf_gfx_priv_mesh_get_bounds(part, &lo, &hi) && near(hi.x, 2.0f),
               "a broken file retains what it had (one error logged)");
        expect(wgf_asset_reload("models/nothing.gltf") == 0, "nothing created from a path: none");
        wgf_actor_destroy(root, WGF_ACTOR_DESTROY_CHILDREN);
        wgf_resource_release(file);

        root = wgf_model_create(failed[0]);
        write_file("models/missing.gltf", gltf, (int)sizeof(gltf) - 1);
        expect(wgf_asset_reload("models/missing.gltf") == 1, "a FAILED file there now, loading again");
        settle_reload(failed[0]);
        expect(wgf_resource_get_status(failed[0]) == WGF_RESOURCE_STATUS_READY, "READY now");
        expect_tree(root, failed[0], "a FAILED file's model, its tree created once it loads");
        wgf_actor_destroy(root, WGF_ACTOR_DESTROY_CHILDREN);
        remove_file("models/missing.gltf"); /* missing again for the next run */
    }

    /* a compressed texture's image: its own where there isn't a variant to use */
    {
        static const int masks[2] = {0, 1}; /* no variant sampled; BC7, whose file is missing */
        static const char *const paths[2] = {"models/crated.gltf", "models/crated_bc7.gltf"};
        int i;
        for (i = 0; i < 2; i++) write_file(paths[i], crated, (int)sizeof(crated) - 1);
        write_file("models/crate.png", crate_png, (int)sizeof(crate_png));
        for (i = 0; i < 2; i++) {
            wgf_mesh_t crated_mesh;
            wgf_texture_t texture;
            wgf_gfx_priv_texture_set_ktx_support(masks[i]);
            crated_mesh = wgf_mesh_create(paths[i]);
            settle(&crated_mesh, 1);
            texture = wgf_mesh_get_material_count(crated_mesh) == 1
                          ? wgf_material_get_texture(wgf_mesh_get_material(crated_mesh, 0), "base_color_texture")
                          : 0;
            expect(wgf_resource_get_status(crated_mesh) == WGF_RESOURCE_STATUS_READY && texture != 0 &&
                       wgf_texture_get_width(texture) == 2,
                   i == 0 ? "no compressed format sampled: the texture's own image"
                          : "its variant missing: the texture's own image");
            wgf_resource_release(crated_mesh);
        }
        /* a variant that isn't a KTX file: the texture's own image, after the variant's load FAILED */
        {
            wgf_mesh_t crated_mesh;
            wgf_texture_t texture;
            write_file("models/broken/crate.png", crate_png, (int)sizeof(crate_png));
            write_file("models/broken/crate.bc7.ktx", "not a KTX file", 14);
            write_file("models/broken/tri.bin", tri, (int)sizeof(tri));
            write_file("models/broken/crated.gltf", crated, (int)sizeof(crated) - 1);
            wgf_gfx_priv_texture_set_ktx_support(1);
            crated_mesh = wgf_mesh_create("models/broken/crated.gltf");
            settle(&crated_mesh, 1);
            texture = first_texture(crated_mesh);
            expect(texture != 0 && wgf_texture_get_width(texture) == 2 &&
                       strcmp(wgf_resource_get_path(texture), "models/broken/crate.png") == 0,
                   "its variant broken: the texture's own image");
            wgf_resource_release(crated_mesh);
        }
        wgf_gfx_priv_texture_set_ktx_support(-1);
    }

    /* two files naming one image, and a texture created by its path: one texture */
    {
        wgf_mesh_t files[2];
        wgf_texture_t own;
        files[0] = wgf_mesh_create("models/crated.gltf");
        files[1] = wgf_mesh_create("models/crated_bc7.gltf");
        settle(files, 2);
        own = wgf_texture_create("models/crate.png");
        expect(own != 0 && first_texture(files[0]) == own && first_texture(files[1]) == own,
               "an image two files name, and its path's texture: one texture");
        wgf_resource_release(own);
        expect(wgf_resource_release(files[0]) && wgf_texture_get_width(own) == 2, "retained by the other file");
        wgf_resource_release(files[1]);
        expect(wgf_resource_get_status(own) == WGF_RESOURCE_STATUS_NONE, "freed with the last");
    }

    /* a mesh released while it loads */
    early = wgf_mesh_create("models/tri.gltf#again");
    expect(wgf_resource_release(early), "released while pending");
    {
        int i;
        for (i = 0; i < 200; i++) wgf_core_priv_update();
    }

    wgf_actor_destroy(layer, WGF_ACTOR_DESTROY_CHILDREN);
    wgf_gfx_priv_stop();
    expect(wgf_resource_get_status(glb) == WGF_RESOURCE_STATUS_NONE &&
               wgf_resource_get_status(early) == WGF_RESOURCE_STATUS_NONE,
           "gfx's stop frees the meshes");
    wgf_core_priv_shutdown();

    printf("%s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
