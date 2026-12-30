#include "wgf_mesh.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cgltf.h"
#include "material/wgf_gfx_material_priv.h"
#include "mesh/wgf_gfx_mesh_priv.h"
#include "mesh/wgf_gfx_mesh_record_priv.h"
#include "render/wgf_gfx_render_priv.h"
#include "layer/wgf_gfx_model_priv.h"
#include "texture/wgf_gfx_texture_priv.h"
#include "wgf_asset_priv.h" /* a resource made from a path: the asset part locates it */
#include "wgf_core_fs_priv.h"
#include "wgf_core_handle_priv.h"
#include "wgf_core_load_priv.h"
#include "wgf_core_resource_priv.h"
#include "wgf_light.h"
#include "wgf_log.h"
#include "wgf_material.h"
#include "wgf_resource.h"
#include "wgf_texture.h"
#include "wgf_core_format_priv.h"
#include "wgf_gfx_create_priv.h"
#include "wgf_gfx_enable_priv.h"

/* A mesh from a glTF file (`.gltf` with its buffers and images, or `.glb`), read by cgltf:
 * its loader (prepare on a worker, finish on the main thread a step at a time), the files
 * it names for the asset part (the lister, registered when this object is linked), and
 * wgf_mesh_create and glTF's enable, the calls that reference this object, so an application with no glTF
 * doesn't link any of cgltf (libwgt's design; its HISTORY, "The glTF leak"). libwgt's
 * wgt_gfx_mesh_gltf.c, with every skin (libwgt read the first) and the file's animations,
 * and with the file's lights (KHR_lights_punctual), which libwgt didn't read. The file's
 * node tree is stored in the mesh, for a model to make actors of, and each of the file's
 * meshes is a mesh of its own, shared by the nodes showing it. */

typedef wgf_gfx_priv_mesh_record_primitive_t primitive_t;
typedef wgf_gfx_priv_mesh_record_t mesh_t;

/* An image of the file being loaded. One in a file of its own is the texture of that path, as
 * wgf_texture_create's is: created while finishing, and waited for, so the files naming it share one
 * download, one decode, and one texture. One inside the glTF file is its own: decoded while preparing (in a
 * page, its decode started, and waited for as it is uploaded), uploaded as a texture while finishing. The
 * loader retains one reference to each texture; materials add their own. */
typedef struct gltf_image_t {
    bool shared;          /* a file's, by its path */
    void *decoded;        /* freed once uploaded */
    wgf_texture_t texture; /* 0: not uploaded (yet) */
    bool failed;          /* couldn't be read or decoded (warned) */
} gltf_image_t;

/* A glTF file loaded into CPU data (prepare, any thread), made on the main thread in steps:
 * buffers, then one texture a step, then materials. */
typedef struct prepared_t {
    mesh_t mesh;         /* its primitives (the glTF meshes' in order) and tree, moved into meshes when finished */
    int *mesh_first, *mesh_count; /* each glTF mesh's run of the primitives */
    unsigned char *file; /* the file's bytes: a .glb's buffers point into them */
    cgltf_data *gltf;
    gltf_image_t *images;
    char path[WGF_CORE_PRIV_FS_PATH_MAX];
    int step; /* 0: buffers, then images, then materials */
    size_t next_image;
    bool texcoord_warned;
} prepared_t;

/* `uri`, relative to the file at `path`, as a path under fs's root, into `out`: false for a
 * URI that isn't relative (a scheme, or absolute) or leaves the root. */
static bool join_relative(const char *path, const char *uri, char *out, size_t out_size)
{
    char joined[WGF_CORE_PRIV_FS_PATH_MAX];
    const char *slash = strrchr(path, '/');
    const int dir = slash != NULL ? (int)(slash - path) + 1 : 0;
    if (uri[0] == '/' || uri[0] == '\\' || strchr(uri, ':') != NULL) return false;
    if (wgf_core_priv_format(joined, sizeof(joined), "%.*s%s", dir, path, uri) >= (int)sizeof(joined)) return false;
    cgltf_decode_uri(joined + dir); /* "%20" and the like, as cgltf does for buffers */
    return wgf_core_priv_fs_normalize_path(joined, out, out_size);
}

/* cgltf reads a .gltf's buffer files through these, so they come from fs. */
static cgltf_result read_gltf_file(const cgltf_memory_options *memory, const cgltf_file_options *file, const char *path,
                                   cgltf_size *size, void **data)
{
    char normalized[WGF_CORE_PRIV_FS_PATH_MAX];
    unsigned char *bytes;
    int n = 0;
    (void)memory;
    (void)file;
    if (!wgf_core_priv_fs_normalize_path(path, normalized, sizeof(normalized)) ||
        !wgf_core_priv_fs_read(normalized, &bytes, &n)) {
        return cgltf_result_file_not_found;
    }
    *data = bytes;
    *size = (cgltf_size)n;
    return cgltf_result_success;
}

static void release_gltf_file(const cgltf_memory_options *memory, const cgltf_file_options *file, void *data,
                              cgltf_size size)
{
    (void)memory;
    (void)file;
    (void)size;
    wgf_core_priv_fs_read_free((unsigned char *)data);
}

/* `img`'s file as a path under fs's root, into `out`: false for one inside the glTF file, or outside the root. */
static bool image_path(const prepared_t *prepared, const cgltf_image *img, char *out, size_t out_size)
{
    return img->buffer_view == NULL && img->uri != NULL && strncmp(img->uri, "data:", 5) != 0 &&
           join_relative(prepared->path, img->uri, out, out_size);
}

/* Prepare a glTF image (any thread): one in a file is left to its texture's own load; one in a buffer view or
 * a data: URI is decoded. Failures are warned and marked. */
static void prepare_image(prepared_t *prepared, const cgltf_image *img)
{
    gltf_image_t *image = &prepared->images[img - prepared->gltf->images];
    const unsigned char *bytes = NULL;
    void *owned = NULL;
    char path[WGF_CORE_PRIV_FS_PATH_MAX];
    int size = 0;

    if (image->decoded != NULL || image->shared || image->failed) return;
    if (image_path(prepared, img, path, sizeof(path)) && wgf_core_priv_fs_exists(path)) {
        image->shared = true;
        return;
    }
    if (img->buffer_view != NULL) {
        const cgltf_buffer_view *view = img->buffer_view;
        if (view->buffer != NULL && view->buffer->data != NULL) {
            bytes = (const unsigned char *)view->buffer->data + view->offset;
            size = (int)view->size;
        }
    } else if (img->uri != NULL && strncmp(img->uri, "data:", 5) == 0) {
        const char *base64 = strstr(img->uri, ";base64,");
        if (base64 != NULL) {
            size_t len, padding = 0;
            cgltf_options options;
            memset(&options, 0, sizeof(options));
            base64 += 8;
            len = strlen(base64);
            while (len > 0 && base64[len - 1] == '=') len--, padding++;
            size = (int)((len + padding) / 4 * 3 - padding);
            if (cgltf_load_buffer_base64(&options, (cgltf_size)size, base64, &owned) == cgltf_result_success) {
                bytes = (const unsigned char *)owned;
            }
        }
    }
    if (bytes == NULL) {
        wgf_log_warn("wgf_gfx_mesh: %s: image %d (%s) couldn't be read; using the placeholder texture",
                     prepared->path, (int)(img - prepared->gltf->images),
                     img->uri != NULL && strncmp(img->uri, "data:", 5) != 0 ? img->uri : "embedded");
        image->failed = true;
        return;
    }
    image->decoded = wgf_gfx_priv_texture_decode(bytes, size, prepared->path);
    image->failed = image->decoded == NULL; /* warned */
    free(owned);
}

/* Compressed textures: tools/compress_textures.py --gltf assigns a texture the
 * WGR_texture_ktx extension, {"source": <image>}, an image named "name.ktx" beside its
 * own. The variant this GPU can sample (name.bc7.ktx, ...) is loaded instead of decoding
 * the texture's own image; without one, or if it can't be read, the texture's own image
 * is. libwgt's (wgrender's); the extension retains wgrender's name, so the files its tool
 * wrote load as they are. */
#define KTX_EXTENSION "WGR_texture_ktx"

static const cgltf_image *ktx_image(const cgltf_data *g, const cgltf_texture *t)
{
    cgltf_size i;
    for (i = 0; t != NULL && i < t->extensions_count; i++) {
        const char *source;
        long index;
        if (t->extensions[i].name == NULL || strcmp(t->extensions[i].name, KTX_EXTENSION) != 0 ||
            t->extensions[i].data == NULL || (source = strstr(t->extensions[i].data, "\"source\"")) == NULL ||
            (source = strchr(source, ':')) == NULL) {
            continue;
        }
        index = strtol(source + 1, NULL, 10);
        if (index >= 0 && (cgltf_size)index < g->images_count) return &g->images[index];
    }
    return NULL;
}

/* The path of the variant this GPU can use of a texture's compressed image `img`, into `out` (any thread):
 * false when it doesn't have one. */
static bool ktx_variant(const prepared_t *prepared, const cgltf_image *img, char *out, size_t out_size)
{
    char uri[WGF_CORE_PRIV_FS_PATH_MAX];
    const size_t n = img->uri != NULL ? strlen(img->uri) : 0;
    return img->buffer_view == NULL && n >= 4 && strcmp(img->uri + n - 4, ".ktx") == 0 &&
           wgf_gfx_priv_texture_ktx_path(img->uri, uri, sizeof(uri)) && strcmp(uri + strlen(uri) - 4, ".ktx") == 0 &&
           join_relative(prepared->path, uri, out, out_size);
}

/* Whether a texture's compressed image is used (any thread): shared by its variant's path. False when this GPU
 * doesn't have a variant, or its file isn't here, so the texture's own image is. */
static bool prepare_ktx(prepared_t *prepared, const cgltf_image *img)
{
    gltf_image_t *image = &prepared->images[img - prepared->gltf->images];
    char path[WGF_CORE_PRIV_FS_PATH_MAX];
    if (image->shared) return true;
    if (image->failed || !ktx_variant(prepared, img, path, sizeof(path))) return false; /* not for this GPU */
    image->shared = wgf_core_priv_fs_exists(path); /* where it isn't, the asset part fell back to the own image */
    image->failed = !image->shared;
    return image->shared;
}

/* The texture of image `img`'s file, created: the variant's for a compressed one. */
static wgf_texture_t shared_texture(const prepared_t *prepared, const cgltf_image *img)
{
    char path[WGF_CORE_PRIV_FS_PATH_MAX];
    if (!ktx_variant(prepared, img, path, sizeof(path)) && !image_path(prepared, img, path, sizeof(path))) return 0;
    return wgf_gfx_priv_texture_create(path);
}

/* The compressed image `img` couldn't be used: the own image of each texture that has it is. */
static void use_own_images(prepared_t *prepared, const cgltf_image *img)
{
    cgltf_size t;
    for (t = 0; t < prepared->gltf->textures_count; t++) {
        const cgltf_texture *texture = &prepared->gltf->textures[t];
        if (texture->image != NULL && texture->image != img && ktx_image(prepared->gltf, texture) == img) {
            prepare_image(prepared, texture->image);
        }
    }
}

static wgf_texture_wrap_t gltf_wrap(cgltf_wrap_mode mode)
{
    switch (mode) {
        case cgltf_wrap_mode_clamp_to_edge: return WGF_TEXTURE_WRAP_CLAMP;
        case cgltf_wrap_mode_mirrored_repeat: return WGF_TEXTURE_WRAP_MIRROR;
        default: return WGF_TEXTURE_WRAP_REPEAT;
    }
}

/* Sets material parameter `name` to a glTF texture, with its texture coordinate set,
 * KHR_texture_transform, and sampler. An image that couldn't be loaded leaves a data
 * texture (normal, metallic-roughness, occlusion) unset, where a checker would only distort
 * the lighting, and sets a color one to the placeholder texture, so the problem shows. */
static void set_texture(prepared_t *prepared, wgf_material_t material, const char *name,
                        const cgltf_texture_view *view)
{
    const cgltf_sampler *sampler;
    wgf_texture_t texture = 0;
    char param[64];
    int texcoord;

    if (view->texture == NULL) return;
    {
        const cgltf_image *compressed = ktx_image(prepared->gltf, view->texture);
        if (compressed != NULL) texture = prepared->images[compressed - prepared->gltf->images].texture;
    }
    if (texture == 0 && view->texture->image == NULL) {
        wgf_log_warn("wgf_gfx_mesh: %s: a texture doesn't have an image in a format it reads (PNG, JPEG); "
                     "using the placeholder texture",
                     prepared->path);
    } else if (texture == 0) {
        texture = prepared->images[view->texture->image - prepared->gltf->images].texture;
    }
    if (texture == 0) {
        if (strcmp(name, "base_color_texture") != 0 && strcmp(name, "emissive_texture") != 0) return;
        texture = wgf_gfx_priv_texture_get_placeholder();
    }
    wgf_material_set_texture(material, name, texture);

    texcoord = view->has_transform && view->transform.has_texcoord ? view->transform.texcoord : view->texcoord;
    wgf_core_priv_format(param, sizeof(param), "%s_texcoord", name);
    if (texcoord > 1) {
        if (!prepared->texcoord_warned) {
            wgf_log_warn("wgf_gfx_mesh: %s: texture coordinate set %d isn't supported (0 and 1 are); set 0 is used",
                         prepared->path, texcoord);
            prepared->texcoord_warned = true;
        }
        texcoord = 0;
    }
    wgf_material_set_int(material, param, texcoord);

    if (view->has_transform) {
        wgf_core_priv_format(param, sizeof(param), "%s_offset", name);
        wgf_material_set_vec2(material, param, view->transform.offset[0], view->transform.offset[1]);
        wgf_core_priv_format(param, sizeof(param), "%s_rotation", name);
        wgf_material_set_float(material, param, view->transform.rotation);
        wgf_core_priv_format(param, sizeof(param), "%s_scale", name);
        wgf_material_set_vec2(material, param, view->transform.scale[0], view->transform.scale[1]);
    }

    sampler = view->texture->sampler;
    if (sampler != NULL) {
        const cgltf_filter_type min = sampler->min_filter, mag = sampler->mag_filter;
        const bool nearest_min = min == cgltf_filter_type_nearest || min == cgltf_filter_type_nearest_mipmap_nearest ||
                                 min == cgltf_filter_type_nearest_mipmap_linear;
        /* one filter for both: magnification decides when given (it's what shows up close) */
        const bool nearest = mag == cgltf_filter_type_nearest || (mag == cgltf_filter_type_undefined && nearest_min);
        wgf_material_set_texture_sampling(material, name, gltf_wrap(sampler->wrap_s), gltf_wrap(sampler->wrap_t),
                                          nearest ? WGF_TEXTURE_FILTER_NEAREST : WGF_TEXTURE_FILTER_LINEAR);
        wgf_gfx_priv_material_set_texture_mipmaps(material, name,
                                                  min != cgltf_filter_type_nearest && min != cgltf_filter_type_linear);
    }
}

/* A material from a glTF material; NULL returns glTF's default material. */
static wgf_material_t create_gltf_material(prepared_t *prepared, const cgltf_material *src)
{
    const wgf_material_t material =
        wgf_gfx_priv_material_create(src != NULL && src->unlit ? WGF_MATERIAL_SHADING_UNLIT : WGF_MATERIAL_SHADING_PBR);
    float strength;

    if (material == 0 || src == NULL) return material;
    switch (src->alpha_mode) {
        case cgltf_alpha_mode_mask:
            wgf_material_set_alpha_mode(material, WGF_ALPHA_MODE_MASK, src->alpha_cutoff);
            break;
        case cgltf_alpha_mode_blend:
            wgf_material_set_alpha_mode(material, WGF_ALPHA_MODE_BLEND, src->alpha_cutoff);
            break;
        default: break;
    }
    wgf_material_set_double_sided(material, src->double_sided);
    if (src->has_pbr_metallic_roughness) {
        const cgltf_pbr_metallic_roughness *pbr = &src->pbr_metallic_roughness;
        wgf_material_set_vec4(material, "base_color", pbr->base_color_factor[0], pbr->base_color_factor[1],
                              pbr->base_color_factor[2], pbr->base_color_factor[3]);
        wgf_material_set_float(material, "metallic", pbr->metallic_factor);
        wgf_material_set_float(material, "roughness", pbr->roughness_factor);
        set_texture(prepared, material, "base_color_texture", &pbr->base_color_texture);
        set_texture(prepared, material, "metallic_roughness_texture", &pbr->metallic_roughness_texture);
    }
    if (src->normal_texture.texture != NULL) {
        set_texture(prepared, material, "normal_texture", &src->normal_texture);
        wgf_material_set_float(material, "normal_scale", src->normal_texture.scale);
    }
    if (src->occlusion_texture.texture != NULL) {
        set_texture(prepared, material, "occlusion_texture", &src->occlusion_texture);
        wgf_material_set_float(material, "occlusion_strength", src->occlusion_texture.scale);
    }
    strength = src->has_emissive_strength ? src->emissive_strength.emissive_strength : 1.0f;
    wgf_material_set_vec3(material, "emissive", src->emissive_factor[0] * strength, src->emissive_factor[1] * strength,
                          src->emissive_factor[2] * strength);
    set_texture(prepared, material, "emissive_texture", &src->emissive_texture);
    return material;
}

/* One material per glTF material, plus glTF's default material, last, if a primitive uses
 * it. */
static void load_materials(prepared_t *prepared)
{
    mesh_t *mesh = &prepared->mesh;
    const int count = (int)prepared->gltf->materials_count;
    bool uses_default = false;
    int p, i;

    for (p = 0; p < mesh->primitive_count; p++) uses_default = uses_default || mesh->primitives[p].material == count;
    mesh->material_count = count + (uses_default ? 1 : 0);
    if (mesh->material_count == 0) return;
    mesh->materials = (wgf_material_t *)calloc((size_t)mesh->material_count, sizeof(wgf_material_t));
    if (mesh->materials == NULL) {
        mesh->material_count = 0;
        return;
    }
    for (i = 0; i < mesh->material_count; i++) {
        mesh->materials[i] = create_gltf_material(prepared, i < count ? &prepared->gltf->materials[i] : NULL);
    }
}

/* A primitive's CPU data (any thread), in its node's space, in the vertex layout every
 * shader takes: tangents from the file, or made from texture coordinate set 0. */
static bool build_primitive(const cgltf_data *g, const cgltf_primitive *prim, int default_material, primitive_t *out)
{
    const cgltf_accessor *pos = NULL, *nrm = NULL, *uv[2] = {NULL, NULL}, *tan = NULL, *col = NULL, *jnt = NULL,
                         *wgt = NULL;
    const size_t stride = WGF_GFX_PRIV_MESH_VERTEX_FLOATS;
    cgltf_size vcount, icount, i, a;
    float *verts = NULL, *positions = NULL, *normals = NULL, *uvs[2] = {NULL, NULL}, *tangents = NULL, *colors = NULL;
    uint32_t *indices = NULL;
    bool ok = false;
    int set;

    for (a = 0; a < prim->attributes_count; a++) {
        const cgltf_attribute *attr = &prim->attributes[a];
        switch (attr->type) {
            case cgltf_attribute_type_position: pos = attr->data; break;
            case cgltf_attribute_type_normal: nrm = attr->data; break;
            case cgltf_attribute_type_tangent: tan = attr->data; break;
            case cgltf_attribute_type_texcoord:
                if (attr->index < 2) uv[attr->index] = attr->data;
                break;
            case cgltf_attribute_type_color:
                if (attr->index == 0) col = attr->data;
                break;
            case cgltf_attribute_type_joints:
                if (attr->index == 0) jnt = attr->data;
                break;
            case cgltf_attribute_type_weights:
                if (attr->index == 0) wgt = attr->data;
                break;
            default: break;
        }
    }
    if (pos == NULL || pos->count == 0) return false;
    vcount = pos->count;
    memset(out, 0, sizeof(*out));
    positions = (float *)calloc(vcount * 3, sizeof(float));
    normals = (float *)calloc(vcount * 3, sizeof(float));
    uvs[0] = (float *)calloc(vcount * 2, sizeof(float));
    uvs[1] = (float *)calloc(vcount * 2, sizeof(float));
    colors = (float *)malloc(vcount * 4 * sizeof(float));
    tangents = (float *)calloc(vcount * 4, sizeof(float));
    verts = (float *)calloc(vcount * stride, sizeof(float));
    icount = prim->indices != NULL ? prim->indices->count : vcount;
    indices = (uint32_t *)calloc(icount > 0 ? icount : 1, sizeof(uint32_t));
    if (positions == NULL || normals == NULL || uvs[0] == NULL || uvs[1] == NULL || colors == NULL ||
        tangents == NULL || verts == NULL || indices == NULL) {
        goto done;
    }

    out->bounds_min = wgf_vec3_make(1e30f, 1e30f, 1e30f);
    out->bounds_max = wgf_vec3_make(-1e30f, -1e30f, -1e30f);
    for (i = 0; i < vcount; i++) {
        float p[3] = {0, 0, 0}, n[3] = {0, 1, 0}, c[4] = {1, 1, 1, 1};
        cgltf_accessor_read_float(pos, i, p, 3);
        memcpy(&positions[i * 3], p, sizeof(p));
        out->bounds_min = wgf_vec3_make(fminf(out->bounds_min.x, p[0]), fminf(out->bounds_min.y, p[1]),
                                        fminf(out->bounds_min.z, p[2]));
        out->bounds_max = wgf_vec3_make(fmaxf(out->bounds_max.x, p[0]), fmaxf(out->bounds_max.y, p[1]),
                                        fmaxf(out->bounds_max.z, p[2]));
        if (nrm != NULL) cgltf_accessor_read_float(nrm, i, n, 3);
        memcpy(&normals[i * 3], n, sizeof(n));
        for (set = 0; set < 2; set++) {
            if (uv[set] != NULL) cgltf_accessor_read_float(uv[set], i, &uvs[set][i * 2], 2);
        }
        /* linear rgba; normalized integer colors are read as 0..1 */
        if (col != NULL) cgltf_accessor_read_float(col, i, c, col->type == cgltf_type_vec4 ? 4 : 3);
        memcpy(&colors[i * 4], c, sizeof(c));
    }
    for (i = 0; i < icount; i++) {
        indices[i] = prim->indices != NULL ? (uint32_t)cgltf_accessor_read_index(prim->indices, i) : (uint32_t)i;
        if (indices[i] >= vcount) indices[i] = 0; /* a broken file: never read past the vertices */
    }
    if (tan != NULL) {
        for (i = 0; i < vcount; i++) {
            float t[4] = {1, 0, 0, 1};
            cgltf_accessor_read_float(tan, i, t, 4);
            memcpy(&tangents[i * 4], t, sizeof(t));
        }
    } else {
        /* from texture coordinate set 0: normal maps using set 1 require tangents in the file */
        wgf_gfx_priv_mesh_generate_tangents(positions, normals, uvs[0], (int)vcount, indices, (int)icount, tangents);
    }
    for (i = 0; i < vcount; i++) {
        float *v = &verts[i * stride];
        memcpy(v, &positions[i * 3], 3 * sizeof(float));
        memcpy(v + 3, &normals[i * 3], 3 * sizeof(float));
        memcpy(v + 6, &uvs[0][i * 2], 2 * sizeof(float));
        memcpy(v + 8, &uvs[1][i * 2], 2 * sizeof(float));
        memcpy(v + 10, &tangents[i * 4], 4 * sizeof(float));
        memcpy(v + 14, &colors[i * 4], 4 * sizeof(float));
    }
    if (jnt != NULL && wgt != NULL && jnt->count >= vcount && wgt->count >= vcount) {
        /* its 4 joints and their weights, beside the vertices (a further set, JOINTS_1, is
           left out: up to 4 weights a vertex) */
        out->skin = (float *)calloc(vcount * WGF_GFX_PRIV_MESH_SKIN_FLOATS, sizeof(float));
        if (out->skin == NULL) goto done;
        for (i = 0; i < vcount; i++) {
            float *k = &out->skin[i * WGF_GFX_PRIV_MESH_SKIN_FLOATS], sum;
            cgltf_uint joints[4] = {0, 0, 0, 0};
            int j;
            cgltf_accessor_read_uint(jnt, i, joints, 4);
            cgltf_accessor_read_float(wgt, i, k + 4, 4);
            for (j = 0; j < 4; j++) {
                k[j] = (float)joints[j];
                if (!(k[4 + j] > 0.0f)) k[4 + j] = 0.0f; /* NaN and negatives don't weigh anything */
            }
            /* glTF requires the weights to sum to 1, and exported files often miss: a vertex
               would be drawn pulled toward the origin (libwgt's) */
            sum = k[4] + k[5] + k[6] + k[7];
            if (sum > 0.0f) {
                for (j = 4; j < 8; j++) k[j] /= sum;
            } else {
                k[4] = 1.0f; /* not weighing anything: its first joint's */
            }
        }
    }
    out->vertices = verts;
    out->vertex_count = (int)vcount;
    out->indices = indices;
    out->index_count = (int)icount;
    out->material = prim->material != NULL ? (int)(prim->material - g->materials) : default_material;
    out->position_buffer.id = out->attribute_buffer.id = SG_INVALID_ID;
    out->index_buffer.id = SG_INVALID_ID;
    out->skin_buffer.id = SG_INVALID_ID;
    out->shadow_index_buffer.id = SG_INVALID_ID;
    verts = NULL;
    indices = NULL;
    ok = true;

done:
    free(positions);
    free(normals);
    free(uvs[0]);
    free(uvs[1]);
    free(colors);
    free(tangents);
    free(verts);
    free(indices);
    return ok;
}

/* A node's transform as position, rotation, and scale: a matrix is taken apart. */
static void node_local_trs(const cgltf_node *n, wgf_gfx_priv_mesh_node_t *out)
{
    out->position = wgf_vec3_make(0.0f, 0.0f, 0.0f);
    out->rotation = wgf_quat_identity();
    out->scale = wgf_vec3_make(1.0f, 1.0f, 1.0f);
    if (n->has_matrix) {
        const float *m = n->matrix;
        const float sx = sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
        const float sy = sqrtf(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
        const float sz = sqrtf(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
        out->position = wgf_vec3_make(m[12], m[13], m[14]);
        out->scale = wgf_vec3_make(sx, sy, sz);
        if (sx > 1e-6f && sy > 1e-6f && sz > 1e-6f) {
            const float tr = m[0] / sx + m[5] / sy + m[10] / sz;
            if (tr > 0.0f) {
                const float qs = sqrtf(tr + 1.0f) * 2.0f;
                out->rotation = wgf_quat_make((m[6] / sy - m[9] / sz) / qs, (m[8] / sz - m[2] / sx) / qs,
                                              (m[1] / sx - m[4] / sy) / qs, 0.25f * qs);
            }
        }
        return;
    }
    if (n->has_translation) out->position = wgf_vec3_make(n->translation[0], n->translation[1], n->translation[2]);
    if (n->has_rotation) out->rotation = wgf_quat_make(n->rotation[0], n->rotation[1], n->rotation[2], n->rotation[3]);
    if (n->has_scale) out->scale = wgf_vec3_make(n->scale[0], n->scale[1], n->scale[2]);
}

static char *copy_name(const char *name)
{
    const size_t n = name != NULL ? strlen(name) : 0;
    char *copy = (char *)malloc(n + 1);
    if (copy != NULL) {
        if (n > 0) memcpy(copy, name, n);
        copy[n] = '\0';
    }
    return copy;
}

/* Template node for glTF node `n` under `parent`, its primitives, its light, and then its
 * children's, depth first. `built` maps the file's nodes to the tree's (-1: not built), and
 * guards against a file whose nodes loop. */
static void add_node(mesh_t *mesh, const cgltf_data *g, const cgltf_node *n, int parent, int *built, const int *counts)
{
    wgf_gfx_priv_mesh_node_t *node;
    const int index = mesh->node_count;
    cgltf_size c;
    if (built[n - g->nodes] >= 0) return;
    built[n - g->nodes] = index;
    node = &mesh->nodes[mesh->node_count++];
    memset(node, 0, sizeof(*node));
    node->name = copy_name(n->name);
    node->parent = parent;
    node->light = n->light != NULL ? (int)(n->light - g->lights) : -1;
    node->skin = n->skin != NULL && n->mesh != NULL ? (int)(n->skin - g->skins) : -1;
    node_local_trs(n, node);
    node->mesh = n->mesh != NULL && counts[n->mesh - g->meshes] > 0 ? (int)(n->mesh - g->meshes) : -1;
    for (c = 0; c < n->children_count; c++) add_node(mesh, g, n->children[c], index, built, counts);
}

/* The file's lights (KHR_lights_punctual): their type, linear color, intensity, range, and
 * cone, as the extension specifies them (its defaults where it doesn't specify one: a cone of 0 to a
 * quarter turn's half). */
static bool parse_lights(mesh_t *mesh, const cgltf_data *g)
{
    cgltf_size i;
    if (g->lights_count == 0) return true;
    mesh->lights = (wgf_gfx_priv_mesh_light_t *)calloc(g->lights_count, sizeof(wgf_gfx_priv_mesh_light_t));
    if (mesh->lights == NULL) return false;
    for (i = 0; i < g->lights_count; i++) {
        const cgltf_light *src = &g->lights[i];
        wgf_gfx_priv_mesh_light_t *light = &mesh->lights[i];
        light->type = src->type == cgltf_light_type_directional ? WGF_LIGHT_TYPE_DIRECTIONAL
                      : src->type == cgltf_light_type_spot      ? WGF_LIGHT_TYPE_SPOT
                                                                : WGF_LIGHT_TYPE_POINT;
        memcpy(light->color, src->color, sizeof(light->color));
        light->intensity = src->intensity;
        light->range = src->range;
        light->inner = src->spot_inner_cone_angle;
        light->outer = src->spot_outer_cone_angle;
    }
    mesh->light_count = (int)g->lights_count;
    return true;
}

/* The file's skins (libwgt read the first alone): each joint the node it is in the tree
 * (`built`, -1 outside it), its inverse bind matrix, and what bounds the skin: its place in
 * the bind pose, and the reach of the vertices it weights, over every skinned primitive a
 * node shows with it. A joint index past the skin's joints doesn't weigh anything (a broken file). */
static bool parse_skins(prepared_t *prepared, const cgltf_data *g, const int *built)
{
    mesh_t *mesh = &prepared->mesh;
    cgltf_size s, n;
    if (g->skins_count == 0) return true;
    mesh->skins = (wgf_gfx_priv_mesh_skin_t *)calloc(g->skins_count, sizeof(wgf_gfx_priv_mesh_skin_t));
    if (mesh->skins == NULL) return false;
    mesh->skin_count = (int)g->skins_count;
    for (s = 0; s < g->skins_count; s++) {
        const cgltf_skin *src = &g->skins[s];
        wgf_gfx_priv_mesh_skin_t *skin = &mesh->skins[s];
        int j, count = (int)src->joints_count;
        if (count > WGF_GFX_PRIV_MESH_MAX_JOINTS) {
            wgf_log_warn("wgf_gfx_mesh: %s: a skin of %d joints; the first %d are used", prepared->path, count,
                         WGF_GFX_PRIV_MESH_MAX_JOINTS);
            count = WGF_GFX_PRIV_MESH_MAX_JOINTS;
        }
        skin->joints = (int *)calloc((size_t)count + 1, sizeof(int));
        skin->inverse_bind = (wgf_mat4_t *)calloc((size_t)count + 1, sizeof(wgf_mat4_t));
        skin->centers = (wgf_vec3_t *)calloc((size_t)count + 1, sizeof(wgf_vec3_t));
        skin->radii = (float *)calloc((size_t)count + 1, sizeof(float));
        if (skin->joints == NULL || skin->inverse_bind == NULL || skin->centers == NULL || skin->radii == NULL) {
            return false;
        }
        skin->joint_count = count;
        for (j = 0; j < count; j++) {
            skin->joints[j] = src->joints[j] != NULL ? built[src->joints[j] - g->nodes] : -1;
            skin->inverse_bind[j] = wgf_mat4_identity();
            if (src->inverse_bind_matrices != NULL && (cgltf_size)j < src->inverse_bind_matrices->count) {
                cgltf_accessor_read_float(src->inverse_bind_matrices, (cgltf_size)j, skin->inverse_bind[j].m, 16);
            }
            skin->centers[j] = wgf_mat4_get_translation(wgf_mat4_invert(skin->inverse_bind[j]));
            skin->radii[j] = -1.0f;
        }
    }
    for (n = 0; n < g->nodes_count; n++) { /* each skinned primitive shown with a skin: its joints checked, its reach */
        const cgltf_node *node = &g->nodes[n];
        wgf_gfx_priv_mesh_skin_t *skin;
        int p;
        if (node->skin == NULL || node->mesh == NULL || built[n] < 0) continue;
        skin = &mesh->skins[node->skin - g->skins];
        for (p = 0; p < prepared->mesh_count[node->mesh - g->meshes]; p++) {
            primitive_t *prim = &mesh->primitives[prepared->mesh_first[node->mesh - g->meshes] + p];
            int v, k;
            for (v = 0; prim->skin != NULL && v < prim->vertex_count; v++) {
                float *w = &prim->skin[(size_t)v * WGF_GFX_PRIV_MESH_SKIN_FLOATS];
                const float *at = &prim->vertices[(size_t)v * WGF_GFX_PRIV_MESH_VERTEX_FLOATS];
                float kept = 0.0f;
                bool dropped = false;
                for (k = 0; k < 4; k++) { /* a joint past the skin's dropped */
                    if ((int)w[k] < skin->joint_count) {
                        kept += w[4 + k];
                    } else {
                        dropped = dropped || w[4 + k] > 0.0f;
                        w[k] = 0.0f;
                        w[4 + k] = 0.0f;
                    }
                }
                /* the weights left made to sum to 1 again, as they were read: a vertex would
                   otherwise be drawn pulled toward the origin; none left, its first joint's */
                if (dropped && kept > 0.0f) {
                    for (k = 4; k < 8; k++) w[k] /= kept;
                } else if (dropped) {
                    w[4] = 1.0f;
                }
                for (k = 0; k < 4; k++) {
                    const int j = (int)w[k];
                    float d;
                    if (w[4 + k] <= 0.0f) continue;
                    d = wgf_vec3_length(wgf_vec3_sub(wgf_vec3_make(at[0], at[1], at[2]), skin->centers[j]));
                    if (d > skin->radii[j]) skin->radii[j] = d;
                }
            }
        }
    }
    return true;
}

/* The events in a clip's `extras` (its JSON, valid: cgltf read past it), added to the mesh being loaded: each
 * property "event.NAME", wherever in it, its value a time or a list of them. A time past the clip's end by less
 * than a thousandth of a second is the exporter's rounding, and the end; one further is warned and left out. A
 * name is as the file writes it, as a clip's and a node's are. */
static void read_events(prepared_t *prepared, const wgf_gfx_priv_mesh_animation_t *clip, const char *p)
{
    while (p != NULL && *p != '\0') {
        char name[256];
        int n;
        if (strncmp(p, "\"event.", 7) != 0) {
            p++;
            continue;
        }
        p += 7;
        n = (int)strcspn(p, "\"");
        wgf_core_priv_format(name, sizeof(name), "%.*s", n, p);
        p += n;
        if (*p != '\0') p++;
        for (n = 0;; n++) { /* its times: up to what isn't a number, the list's end or the next property */
            char *end;
            float time;
            p += strspn(p, n == 0 ? " \t\r\n:[" : " \t\r\n,");
            time = (float)wgf_core_priv_parse_double(p, &end);
            if (end == p) break;
            p = end;
            if (!(time >= 0.0f && time <= clip->duration + 0.001f) ||
                !wgf_gfx_priv_mesh_add_event(&prepared->mesh, clip->name, fminf(time, clip->duration), name, true)) {
                wgf_log_warn("wgf_gfx_mesh: %s: %s: event \"%s\" at %g left out", prepared->path, clip->name, name,
                             (double)time);
            }
        }
    }
}

/* The file's animations (libwgt's parse_animations): each channel moving a node of the tree's
 * translation, rotation, or scale (morph weights aren't read), its keys' times and values,
 * a cubic spline's with their tangents. A channel whose keys are missing or out of order is
 * left out, warned; an animation's length is its last key's time. Which nodes any of them
 * moves is stored, a node at a time. */
static bool parse_animations(prepared_t *prepared, const cgltf_data *g, const int *built)
{
    mesh_t *mesh = &prepared->mesh;
    cgltf_size a, c;
    if (g->animations_count == 0) return true;
    mesh->animations =
        (wgf_gfx_priv_mesh_animation_t *)calloc(g->animations_count, sizeof(wgf_gfx_priv_mesh_animation_t));
    mesh->animated = (unsigned char *)calloc((size_t)g->nodes_count + g->meshes_count + 1, 1);
    if (mesh->animations == NULL || mesh->animated == NULL) return false;
    mesh->animation_count = (int)g->animations_count;
    for (a = 0; a < g->animations_count; a++) {
        const cgltf_animation *src = &g->animations[a];
        wgf_gfx_priv_mesh_animation_t *animation = &mesh->animations[a];
        animation->name = copy_name(src->name);
        animation->channels =
            (wgf_gfx_priv_mesh_channel_t *)calloc(src->channels_count + 1, sizeof(wgf_gfx_priv_mesh_channel_t));
        if (animation->name == NULL || animation->channels == NULL) return false;
        for (c = 0; c < src->channels_count; c++) {
            const cgltf_animation_channel *from = &src->channels[c];
            const cgltf_animation_sampler *sampler = from->sampler;
            wgf_gfx_priv_mesh_channel_t *channel = &animation->channels[animation->channel_count];
            bool cubic, ordered = true;
            float tolerance = 0.0f; /* how near two keys are the same (set below for a linear or step channel) */
            int comp, k, path;
            if (from->target_path == cgltf_animation_path_type_translation) path = WGF_GFX_PRIV_MESH_PATH_TRANSLATION;
            else if (from->target_path == cgltf_animation_path_type_rotation) path = WGF_GFX_PRIV_MESH_PATH_ROTATION;
            else if (from->target_path == cgltf_animation_path_type_scale) path = WGF_GFX_PRIV_MESH_PATH_SCALE;
            else continue; /* morph weights */
            if (from->target_node == NULL || built[from->target_node - g->nodes] < 0 || sampler == NULL ||
                sampler->input == NULL || sampler->output == NULL) {
                continue; /* a node outside the tree */
            }
            cubic = sampler->interpolation == cgltf_interpolation_type_cubic_spline;
            comp = path == WGF_GFX_PRIV_MESH_PATH_ROTATION ? 4 : 3;
            channel->node = built[from->target_node - g->nodes];
            channel->path = path;
            channel->interpolation = cubic ? WGF_GFX_PRIV_MESH_LERP_CUBIC
                                     : sampler->interpolation == cgltf_interpolation_type_step
                                         ? WGF_GFX_PRIV_MESH_LERP_STEP
                                         : WGF_GFX_PRIV_MESH_LERP_LINEAR;
            channel->key_count = (int)sampler->input->count;
            if (sampler->input->count == 0 || sampler->input->count > (1u << 24) ||
                sampler->output->count < sampler->input->count * (cubic ? 3u : 1u)) {
                wgf_log_warn("wgf_gfx_mesh: %s: animation %d has a channel with its keys missing; left out",
                             prepared->path, (int)a);
                memset(channel, 0, sizeof(*channel));
                continue;
            }
            channel->times = (float *)malloc((size_t)channel->key_count * sizeof(float));
            channel->values =
                (float *)malloc((size_t)channel->key_count * (size_t)comp * (cubic ? 3u : 1u) * sizeof(float));
            if (channel->times == NULL || channel->values == NULL) {
                free(channel->times);
                free(channel->values);
                memset(channel, 0, sizeof(*channel));
                return false;
            }
            for (k = 0; k < channel->key_count * (cubic ? 3 : 1); k++) {
                cgltf_accessor_read_float(sampler->output, (cgltf_size)k, &channel->values[k * comp], (cgltf_size)comp);
            }
            /* a rotation's keys made unit once, here, so a key used as it is (a clip's ends, a step,
               a channel of one key) isn't normalized again each frame; a cubic channel's tangents,
               between its keys, are left as they are */
            for (k = 0; path == WGF_GFX_PRIV_MESH_PATH_ROTATION && k < channel->key_count; k++) {
                float *v = &channel->values[(size_t)k * (size_t)comp * (cubic ? 3u : 1u) + (cubic ? (size_t)comp : 0u)];
                const wgf_quat_t q = wgf_quat_normalize(wgf_quat_make(v[0], v[1], v[2], v[3]));
                v[0] = q.x, v[1] = q.y, v[2] = q.z, v[3] = q.w;
            }
            for (k = 0; k < channel->key_count; k++) {
                cgltf_accessor_read_float(sampler->input, (cgltf_size)k, &channel->times[k], 1);
                if (!isfinite(channel->times[k]) || (k > 0 && channel->times[k] < channel->times[k - 1])) {
                    ordered = false;
                }
            }
            if (!ordered) {
                wgf_log_warn("wgf_gfx_mesh: %s: animation %d has a channel whose keys' times aren't in order; left out",
                             prepared->path, (int)a);
                free(channel->times);
                free(channel->values);
                memset(channel, 0, sizeof(*channel));
                continue;
            }
            if (channel->times[channel->key_count - 1] > animation->duration) {
                animation->duration = channel->times[channel->key_count - 1];
            }
            /* A channel whose keys are all the same is kept as its first key alone, so it is copied
               each frame, not interpolated. A key is the same when each of its numbers is within a
               ten-thousandth of the first key's, measured against the channel's largest number (a
               rotation's against 1): an exporter's keys for a bone that doesn't move differ by that
               little, in a model's units whatever they are, and a model scaled later scales them
               alike. Most of a clip's channels are such, where a rig's bones only turn. The clip's
               length was read from the channel's last key above. */
            if (!cubic) {
                float largest = 1.0f;
                if (path != WGF_GFX_PRIV_MESH_PATH_ROTATION) {
                    largest = 0.0f;
                    for (k = 0; k < channel->key_count * comp; k++) largest = fmaxf(largest, fabsf(channel->values[k]));
                }
                tolerance = 1e-4f * largest;
            }
            if (!cubic && channel->key_count > 1) {
                bool same = true;
                int v;
                for (k = comp; same && k < channel->key_count * comp; k += comp) {
                    for (v = 0; same && v < comp; v++) {
                        same = fabsf(channel->values[k + v] - channel->values[v]) <= tolerance;
                    }
                }
                if (same) channel->key_count = 1;
            }
            /* Between two keys a rotation is nlerped, slerp to the eye where keys are close (an
               exporter's, sampled at 30 or 60 a second): at most 0.03 degrees off up to 30 degrees
               apart. A channel with two keys further apart than that (sparse keys set by hand) is
               slerped instead, which turns evenly and exactly (0.11 degrees off nlerped at 45, 0.9
               at 90). Chosen here, once. */
            if (path == WGF_GFX_PRIV_MESH_PATH_ROTATION && channel->interpolation == WGF_GFX_PRIV_MESH_LERP_LINEAR) {
                for (k = 1; !channel->slerp && k < channel->key_count; k++) {
                    const float *p = &channel->values[(size_t)(k - 1) * 4u], *q = &channel->values[(size_t)k * 4u];
                    /* cos(15 degrees): half the angle between them, as a unit quaternion's dot holds it */
                    channel->slerp = fabsf(p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3]) < 0.96592583f;
                }
            }
            if (!cubic && channel->key_count == 1) {
                const wgf_gfx_priv_mesh_node_t *rest = &mesh->nodes[channel->node];
                const float *v = channel->values;
                float r[4], sign = 1.0f;
                int i;
                bool at_rest = true;
                if (path == WGF_GFX_PRIV_MESH_PATH_ROTATION) {
                    r[0] = rest->rotation.x, r[1] = rest->rotation.y;
                    r[2] = rest->rotation.z, r[3] = rest->rotation.w;
                    /* q and -q turn alike */
                    if (v[0] * r[0] + v[1] * r[1] + v[2] * r[2] + v[3] * r[3] < 0.0f) sign = -1.0f;
                } else {
                    const wgf_vec3_t t = path == WGF_GFX_PRIV_MESH_PATH_TRANSLATION ? rest->position : rest->scale;
                    r[0] = t.x, r[1] = t.y, r[2] = t.z;
                }
                for (i = 0; i < comp; i++) at_rest = at_rest && fabsf(v[i] * sign - r[i]) <= tolerance;
                channel->at_rest = at_rest;
            }
            mesh->animated[channel->node] = 1;
            animation->channel_count++;
        }
        read_events(prepared, animation, src->extras.data); /* once its length is known */
    }
    return true;
}

/* The whole mesh's box: its nodes' primitives', each in its own node's space (a model
 * culls each node by its own box; this one is a whole mesh's, unplaced). */
static void merge_bounds(mesh_t *mesh)
{
    int p;
    mesh->bounds_min = wgf_vec3_make(1e30f, 1e30f, 1e30f);
    mesh->bounds_max = wgf_vec3_make(-1e30f, -1e30f, -1e30f);
    for (p = 0; p < mesh->primitive_count; p++) {
        const primitive_t *prim = &mesh->primitives[p];
        mesh->bounds_min = wgf_vec3_make(fminf(mesh->bounds_min.x, prim->bounds_min.x),
                                         fminf(mesh->bounds_min.y, prim->bounds_min.y),
                                         fminf(mesh->bounds_min.z, prim->bounds_min.z));
        mesh->bounds_max = wgf_vec3_make(fmaxf(mesh->bounds_max.x, prim->bounds_max.x),
                                         fmaxf(mesh->bounds_max.y, prim->bounds_max.y),
                                         fmaxf(mesh->bounds_max.z, prim->bounds_max.z));
    }    if (mesh->primitive_count == 0) { /* lights or animations alone: no extent */
        mesh->bounds_min = wgf_vec3_make(0.0f, 0.0f, 0.0f);
        mesh->bounds_max = mesh->bounds_min;
    }
}

/* A glTF file parsed into a mesh's primitives, tree, and lights (any thread): the default
 * scene's nodes (or, with no scene, every node without a parent), depth first. A file whose
 * nodes don't show a mesh receives a node for each of its meshes instead. On success the parsed file
 * stays, for its images and materials. */
static bool parse_model(prepared_t *prepared, int size)
{
    cgltf_options options;
    mesh_t *mesh = &prepared->mesh;
    const cgltf_scene *scene;
    cgltf_data *g = NULL;
    int *built;
    bool shown;
    size_t total = 0;
    cgltf_size m, n, p;
    int i;

    memset(&options, 0, sizeof(options));
    options.file.read = read_gltf_file;
    options.file.release = release_gltf_file;
    if (cgltf_parse(&options, prepared->file, (cgltf_size)size, &g) != cgltf_result_success) return false;
    prepared->gltf = g;
    if (cgltf_load_buffers(&options, g, prepared->path) != cgltf_result_success) {
        wgf_log_warn("wgf_gfx_mesh: %s: its buffers couldn't be read", prepared->path);
        return false;
    }
    if (cgltf_validate(g) != cgltf_result_success) {
        wgf_log_warn("wgf_gfx_mesh: %s: not a valid glTF file", prepared->path);
        return false;
    }
    for (m = 0; m < g->meshes_count; m++) total += g->meshes[m].primitives_count;
    mesh->primitives = (primitive_t *)calloc(total > 0 ? total : 1, sizeof(primitive_t));
    mesh->nodes =
        (wgf_gfx_priv_mesh_node_t *)calloc(g->nodes_count + g->meshes_count + 1, sizeof(wgf_gfx_priv_mesh_node_t));
    prepared->mesh_first = (int *)calloc(g->meshes_count + 1, sizeof(int));
    prepared->mesh_count = (int *)calloc(g->meshes_count + 1, sizeof(int));
    built = (int *)malloc((g->nodes_count + 1) * sizeof(int));
    if (mesh->primitives == NULL || mesh->nodes == NULL || prepared->mesh_first == NULL ||
        prepared->mesh_count == NULL || built == NULL || !parse_lights(mesh, g)) {
        free(built);
        return false;
    }
    /* each glTF mesh once, however many nodes show it: they share it */
    for (m = 0; m < g->meshes_count; m++) {
        prepared->mesh_first[m] = mesh->primitive_count;
        for (p = 0; p < g->meshes[m].primitives_count; p++) {
            if (g->meshes[m].primitives[p].type != cgltf_primitive_type_triangles) continue;
            if (build_primitive(g, &g->meshes[m].primitives[p], (int)g->materials_count,
                                &mesh->primitives[mesh->primitive_count])) {
                mesh->primitive_count++;
            }
        }
        prepared->mesh_count[m] = mesh->primitive_count - prepared->mesh_first[m];
    }
    for (n = 0; n < g->nodes_count; n++) built[n] = -1;
    scene = g->scene != NULL ? g->scene : (g->scenes_count > 0 ? &g->scenes[0] : NULL);
    if (scene != NULL) {
        for (n = 0; n < scene->nodes_count; n++) add_node(mesh, g, scene->nodes[n], -1, built, prepared->mesh_count);
    } else {
        for (n = 0; n < g->nodes_count; n++) {
            if (g->nodes[n].parent == NULL) add_node(mesh, g, &g->nodes[n], -1, built, prepared->mesh_count);
        }
    }
    if (!parse_skins(prepared, g, built) || !parse_animations(prepared, g, built)) {
        free(built);
        return false;
    }
    free(built);
    shown = false;
    for (i = 0; i < mesh->node_count; i++) shown = shown || mesh->nodes[i].mesh >= 0;
    if (!shown) { /* the nodes don't show a mesh: a node for each mesh */
        for (m = 0; m < g->meshes_count; m++) {
            wgf_gfx_priv_mesh_node_t *node;
            if (prepared->mesh_count[m] == 0) continue;
            node = &mesh->nodes[mesh->node_count++];
            memset(node, 0, sizeof(*node));
            node->name = copy_name(g->meshes[m].name);
            node->parent = -1;
            node->light = -1;
            node->skin = -1;
            node->rotation = wgf_quat_identity();
            node->scale = wgf_vec3_make(1.0f, 1.0f, 1.0f);
            node->mesh = (int)m;
        }
    }
    for (i = 0; i < mesh->node_count; i++) {
        if (mesh->nodes[i].name == NULL) return false; /* out of memory */
    }
    if (mesh->primitive_count == 0 && mesh->light_count == 0 && mesh->animation_count == 0) {
        wgf_log_warn("wgf_gfx_mesh: %s: no triangles, lights, or animations in it", prepared->path);
        return false;
    }
    merge_bounds(mesh);
    return true;
}

static void discard(void *data)
{
    prepared_t *prepared = (prepared_t *)data;
    cgltf_size i;
    if (prepared == NULL) return;
    if (prepared->images != NULL) {
        for (i = 0; i < prepared->gltf->images_count; i++) {
            wgf_gfx_priv_texture_decoded_free(prepared->images[i].decoded);
            /* materials retain theirs */
            if (prepared->images[i].texture != 0) wgf_core_priv_resource_release(prepared->images[i].texture);
        }
    }
    free(prepared->images);
    free(prepared->mesh_first);
    free(prepared->mesh_count);
    wgf_gfx_priv_mesh_free_data(&prepared->mesh); /* empty once moved into the mesh */
    free(prepared->mesh.events);
    cgltf_free(prepared->gltf);
    if (prepared->file != NULL) wgf_core_priv_fs_read_free(prepared->file);
    free(prepared);
}

static void *prepare(const char *path)
{
    prepared_t *prepared = (prepared_t *)calloc(1, sizeof(prepared_t));
    int size = 0;
    cgltf_size t;

    if (prepared == NULL) return NULL;
    wgf_core_priv_format(prepared->path, sizeof(prepared->path), "%s", path);
    if (!wgf_core_priv_fs_read(path, &prepared->file, &size)) {
        wgf_log_warn("wgf_gfx_mesh: %s: couldn't be read", path);
        discard(prepared);
        return NULL;
    }
    if (!parse_model(prepared, size)) {
        wgf_log_warn("wgf_gfx_mesh: %s: couldn't be loaded", path);
        discard(prepared);
        return NULL;
    }
    prepared->images = (gltf_image_t *)calloc(prepared->gltf->images_count + 1, sizeof(gltf_image_t));
    if (prepared->images == NULL) {
        discard(prepared);
        return NULL;
    }
    /* the images textures use, those inside the file decoded here: the slow part of most models */
    for (t = 0; t < prepared->gltf->textures_count; t++) {
        const cgltf_texture *texture = &prepared->gltf->textures[t];
        const cgltf_image *compressed = ktx_image(prepared->gltf, texture);
        if (compressed != NULL && prepare_ktx(prepared, compressed)) continue; /* uploaded as it is: no decoding */
        if (texture->image != NULL) prepare_image(prepared, texture->image);
    }
    return prepared;
}

/* The buffers, then a texture a step, then the materials, and the mesh is ready, and the
 * models waiting for it create their trees. */
/* Each glTF mesh made a mesh of its own, its primitives moved into it, drawn with the
 * file's materials: the file's meshes, which the nodes showing them share (Rob's decision
 * over a copy a node: the toy car's four wheels are one mesh). The skin a node specifies with
 * its mesh is the file's, retained by the node, never in the mesh, so a skinned mesh is shared
 * too: its primitives carry their joints and weights, the skin's joints place them. Made
 * before the file's record is resolved again: each is a resource added, and the pool may
 * move. Into `out`, of `out_count`; false (the parts made released) out of memory. */
static bool make_parts(prepared_t *prepared, wgf_mesh_t **out, int *out_count)
{
    const int count = (int)prepared->gltf->meshes_count;
    wgf_mesh_t *parts = (wgf_mesh_t *)calloc((size_t)(count > 0 ? count : 1), sizeof(wgf_mesh_t));
    int m;
    if (parts == NULL) return false;
    for (m = 0; m < count; m++) {
        const int n = prepared->mesh_count[m];
        primitive_t *own;
        if (n == 0) continue;
        own = (primitive_t *)malloc(sizeof(primitive_t) * (size_t)n);
        if (own != NULL) {
            memcpy(own, &prepared->mesh.primitives[prepared->mesh_first[m]], sizeof(primitive_t) * (size_t)n);
            memset(&prepared->mesh.primitives[prepared->mesh_first[m]], 0, sizeof(primitive_t) * (size_t)n); /* moved */
            parts[m] = wgf_gfx_priv_mesh_create_from(own, n, prepared->mesh.materials, prepared->mesh.material_count);
        }
        if (parts[m] == 0) {
            int made;
            for (made = 0; made < m; made++) {
                if (parts[made] != 0) wgf_core_priv_resource_release(parts[made]);
            }
            free(parts);
            return false;
        }
    }
    free(prepared->mesh.primitives); /* every one moved */
    prepared->mesh.primitives = NULL;
    prepared->mesh.primitive_count = 0;
    *out = parts;
    *out_count = count;
    return true;
}

/* A file's mesh loaded again (wgf_asset_reload): each of its meshes retains its handle, which
 * the models of its nodes retain, given the new one's triangles and materials (the new handle
 * released with the old ones); one the file no longer has is released (its models retain it
 * until their tree is made again), and a new one is the new handle. The old tree, lights,
 * and materials freed. `parts` taken. */
static void reload_into(mesh_t *mesh_ptr, wgf_mesh_t *parts, int part_count)
{
    mesh_t old;
    int m;
    memset(&old, 0, sizeof(old));
    old.parts = mesh_ptr->parts;
    old.part_count = mesh_ptr->part_count;
    old.nodes = mesh_ptr->nodes;
    old.node_count = mesh_ptr->node_count;
    old.lights = mesh_ptr->lights;
    old.light_count = mesh_ptr->light_count;
    old.materials = mesh_ptr->materials;
    old.material_count = mesh_ptr->material_count;
    old.skins = mesh_ptr->skins;
    old.skin_count = mesh_ptr->skin_count;
    old.animations = mesh_ptr->animations;
    old.animation_count = mesh_ptr->animation_count;
    old.animated = mesh_ptr->animated;
    for (m = 0; m < part_count && m < old.part_count; m++) {
        if (parts[m] == 0 || old.parts[m] == 0) continue;
        wgf_gfx_priv_mesh_swap(old.parts[m], parts[m]);
        { /* the handle swapped: the new contains what the old drew, freed with it */
            const wgf_mesh_t kept = old.parts[m];
            old.parts[m] = parts[m];
            parts[m] = kept;
        }
    }
    mesh_ptr->parts = parts;
    mesh_ptr->part_count = part_count;
    wgf_gfx_priv_mesh_free_data(&old); /* releases a mesh the models no longer retain */
}

/* The file's events, taken from the mesh loaded; and those added in code to the one it replaces, after them. */
static void take_events(mesh_t *mesh_ptr, mesh_t *loaded)
{
    int i;
    for (i = 0; i < mesh_ptr->event_count; i++) {
        const wgf_gfx_priv_mesh_event_t *e = &mesh_ptr->events[i];
        if (!e->from_file) wgf_gfx_priv_mesh_add_event(loaded, e->clip, e->time, e->name, false);
    }
    free(mesh_ptr->events);
    mesh_ptr->events = loaded->events;
    mesh_ptr->event_count = loaded->event_count;
}

/* The textures of the images in files: created all at once, so that they load together, then waited for.
 * False while one is loading. */
static bool finish_shared(prepared_t *prepared)
{
    const cgltf_size count = prepared->gltf->images_count;
    bool loading = false;
    cgltf_size i;
    for (i = 0; i < count; i++) {
        gltf_image_t *image = &prepared->images[i];
        if (!image->shared || image->failed || image->texture != 0) continue;
        image->texture = shared_texture(prepared, &prepared->gltf->images[i]);
        image->failed = image->texture == 0;
    }
    for (i = 0; i < count; i++) {
        gltf_image_t *image = &prepared->images[i];
        wgf_resource_status_t status;
        if (!image->shared || image->texture == 0) continue;
        status = wgf_resource_get_status(image->texture);
        if (status == WGF_RESOURCE_STATUS_PENDING) loading = true;
        if (status != WGF_RESOURCE_STATUS_FAILED) continue;
        wgf_log_warn("wgf_gfx_mesh: %s: image %d (%s) couldn't be loaded", prepared->path, (int)i,
                     prepared->gltf->images[i].uri);
        wgf_core_priv_resource_release(image->texture);
        image->texture = 0;
        image->failed = true;
        use_own_images(prepared, &prepared->gltf->images[i]);
        loading = true; /* an own image may be one to create now */
    }
    return !loading;
}

static wgf_core_priv_load_step_t finish(void *data, wgf_handle_t resource)
{
    prepared_t *prepared = (prepared_t *)data;
    mesh_t *mesh_ptr = wgf_gfx_priv_mesh_record(resource);
    wgf_mesh_t *parts = NULL;
    wgf_texture_t *images = NULL;
    int p, part_count = 0;
    size_t i;

    if (mesh_ptr == NULL) return WGF_CORE_PRIV_LOAD_FAILED;
    if (!wgf_gfx_priv_render_is_running()) return WGF_CORE_PRIV_LOAD_MORE; /* no GPU yet: wait for one */
    if (wgf_gfx_priv_render_is_lost()) return WGF_CORE_PRIV_LOAD_WAIT; /* the GPU's context lost: until it is back */
    if (prepared->step == 0) {
        for (p = 0; p < prepared->mesh.primitive_count; p++) {
            prepared->mesh.primitives[p].position_buffer.id = SG_INVALID_ID;
            prepared->mesh.primitives[p].attribute_buffer.id = SG_INVALID_ID;
            prepared->mesh.primitives[p].index_buffer.id = SG_INVALID_ID;
            prepared->mesh.primitives[p].skin_buffer.id = SG_INVALID_ID;
            prepared->mesh.primitives[p].shadow_index_buffer.id = SG_INVALID_ID;
            if (!wgf_gfx_priv_mesh_upload(&prepared->mesh.primitives[p])) return WGF_CORE_PRIV_LOAD_FAILED;
        }
        prepared->step = 1;
        return WGF_CORE_PRIV_LOAD_MORE;
    }
    if (!finish_shared(prepared)) return WGF_CORE_PRIV_LOAD_WAIT;
    while (prepared->next_image < prepared->gltf->images_count) {
        gltf_image_t *image = &prepared->images[prepared->next_image++];
        if (image->decoded != NULL) { /* in a page, the browser's decode waited for */
            const wgf_gfx_priv_decode_state_t state = wgf_gfx_priv_texture_decoded_wait(image->decoded, prepared->path);
            if (state == WGF_GFX_PRIV_DECODE_PENDING) {
                prepared->next_image--;
                return WGF_CORE_PRIV_LOAD_WAIT;
            }
            if (state == WGF_GFX_PRIV_DECODE_FAILED) { /* warned: the placeholder */
                wgf_gfx_priv_texture_decoded_free(image->decoded);
                image->decoded = NULL;
                image->failed = true;
                return WGF_CORE_PRIV_LOAD_MORE;
            }
            image->texture = wgf_gfx_priv_texture_create_decoded(image->decoded); /* takes it */
            image->decoded = NULL;
            image->failed = image->texture == 0;
            return WGF_CORE_PRIV_LOAD_MORE;
        }
    }
    load_materials(prepared);
    if (!make_parts(prepared, &parts, &part_count)) return WGF_CORE_PRIV_LOAD_FAILED;
    images = prepared->gltf->images_count > 0
                 ? (wgf_texture_t *)calloc(prepared->gltf->images_count, sizeof(wgf_texture_t))
                 : NULL;
    for (i = 0; images != NULL && i < prepared->gltf->images_count; i++) { /* a file's makes itself again */
        images[i] = prepared->images[i].shared ? 0 : prepared->images[i].texture;
    }
    mesh_ptr = wgf_gfx_priv_mesh_record(resource); /* resolved again: the parts' adds may have moved the pool */
    if (wgf_core_priv_resource_is_reloading(resource)) {
        reload_into(mesh_ptr, parts, part_count);
        mesh_ptr = wgf_gfx_priv_mesh_record(resource); /* releases may free, never move: resolved again all the same */
    } else {
        mesh_ptr->parts = parts;
        mesh_ptr->part_count = part_count;
    }
    mesh_ptr->nodes = prepared->mesh.nodes;
    mesh_ptr->node_count = prepared->mesh.node_count;
    mesh_ptr->lights = prepared->mesh.lights;
    mesh_ptr->light_count = prepared->mesh.light_count;
    mesh_ptr->materials = prepared->mesh.materials;
    mesh_ptr->material_count = prepared->mesh.material_count;
    mesh_ptr->skins = prepared->mesh.skins;
    mesh_ptr->skin_count = prepared->mesh.skin_count;
    mesh_ptr->animations = prepared->mesh.animations;
    mesh_ptr->animation_count = prepared->mesh.animation_count;
    mesh_ptr->animated = prepared->mesh.animated;
    take_events(mesh_ptr, &prepared->mesh);
    mesh_ptr->rest_known = false;
    mesh_ptr->bounds_min = prepared->mesh.bounds_min;
    mesh_ptr->bounds_max = prepared->mesh.bounds_max;
    free(mesh_ptr->images); /* loaded again: the old file's */
    mesh_ptr->images = images;
    mesh_ptr->image_count = images != NULL ? (int)prepared->gltf->images_count : 0;
    memset(&prepared->mesh, 0, sizeof(prepared->mesh));
    wgf_core_priv_resource_loaded(resource, NULL);
    wgf_gfx_priv_model_mesh_done(resource);
    return WGF_CORE_PRIV_LOAD_DONE;
}

/* The GPU's context restored: the file read again (as this run has it) and only the images inside it
 * made again (one in a file of its own is its texture's to), each into the texture it made before (its
 * handle, which its materials retain), one a step; its triangles, retained on the CPU, are the meshes'
 * part's to send again. */
static wgf_core_priv_load_step_t finish_images(void *data, wgf_handle_t resource)
{
    prepared_t *prepared = (prepared_t *)data;
    const mesh_t *mesh_ptr = wgf_gfx_priv_mesh_record(resource);
    if (mesh_ptr == NULL) return WGF_CORE_PRIV_LOAD_FAILED;
    if (!wgf_gfx_priv_render_is_running()) return WGF_CORE_PRIV_LOAD_MORE;
    if (wgf_gfx_priv_render_is_lost()) return WGF_CORE_PRIV_LOAD_WAIT; /* lost again: until it is back */
    while (prepared->next_image < prepared->gltf->images_count) {
        const size_t at = prepared->next_image++;
        gltf_image_t *image = &prepared->images[at];
        const wgf_texture_t texture = (int)at < mesh_ptr->image_count ? mesh_ptr->images[at] : 0;
        if (texture == 0) continue;
        if (image->decoded != NULL) {
            const wgf_gfx_priv_decode_state_t state = wgf_gfx_priv_texture_decoded_wait(image->decoded, prepared->path);
            if (state == WGF_GFX_PRIV_DECODE_PENDING) {
                prepared->next_image--;
                return WGF_CORE_PRIV_LOAD_WAIT;
            }
            if (state == WGF_GFX_PRIV_DECODE_FAILED) { /* warned: the old image retained */
                wgf_gfx_priv_texture_decoded_free(image->decoded);
                image->decoded = NULL;
                return WGF_CORE_PRIV_LOAD_MORE;
            }
            wgf_gfx_priv_texture_refill_decoded(texture, image->decoded); /* takes it */
            image->decoded = NULL;
            return WGF_CORE_PRIV_LOAD_MORE;
        }
    }
    wgf_core_priv_resource_loaded(resource, NULL); /* no longer loading again */
    return WGF_CORE_PRIV_LOAD_DONE;
}

static void fail_images(wgf_handle_t resource)
{
    wgf_core_priv_resource_failed(resource); /* loading again: retained as it was, logged */
}

static void fail(wgf_handle_t resource)
{
    const bool reloading = wgf_core_priv_resource_is_reloading(resource);
    if (wgf_gfx_priv_mesh_record(resource) == NULL) return;
    wgf_core_priv_resource_failed(resource); /* loading again: retained as it was, and its trees with it */
    if (!reloading) wgf_gfx_priv_model_mesh_done(resource);
}

static const wgf_core_priv_loader_t loader = {"mesh", prepare, finish, discard, fail, NULL, true, NULL};
static const wgf_core_priv_loader_t images_loader = {"mesh's images", prepare, finish_images, discard,
                                                     fail_images,   NULL,    false,         NULL};

static void load_images_again(wgf_mesh_t file)
{
    wgf_core_priv_resource_load_again(file, &images_loader);
}

static bool is_file_uri(const cgltf_image *img)
{
    return img != NULL && img->uri != NULL && img->buffer_view == NULL && strncmp(img->uri, "data:", 5) != 0;
}

/* The files a glTF names, for the asset part to make local with it (core's lister,
 * wgf_core_load_priv.h): its buffers, required; its images, optional (a missing one receives the
 * placeholder), and for a texture with a compressed file this GPU can use, that file
 * instead of its own image, which is its fallback. libwgt's. */
static void list_gltf_dependencies(const unsigned char *data, int size, wgf_core_priv_load_add_fn add, void *context)
{
    cgltf_options options;
    cgltf_data *g = NULL;
    cgltf_size i, t;
    unsigned char *need;
    memset(&options, 0, sizeof(options));
    if (cgltf_parse(&options, data, (cgltf_size)size, &g) != cgltf_result_success) {
        return; /* wgf_mesh_create reports the broken file */
    }
    for (i = 0; i < g->buffers_count; i++) {
        if (g->buffers[i].uri != NULL && strncmp(g->buffers[i].uri, "data:", 5) != 0) {
            add(g->buffers[i].uri, NULL, true, context);
        }
    }
    need = (unsigned char *)calloc(g->images_count + 1, 1); /* 0 unknown, 1 yes, 2 no */
    if (need != NULL) {
        for (t = 0; t < g->textures_count; t++) {
            const cgltf_image *compressed = ktx_image(g, &g->textures[t]);
            if (compressed != NULL) need[compressed - g->images] = 2; /* only its variant */
        }
        for (t = 0; t < g->textures_count; t++) {
            const cgltf_image *compressed = ktx_image(g, &g->textures[t]), *own = g->textures[t].image;
            char uri[WGF_CORE_PRIV_FS_PATH_MAX];
            if (is_file_uri(compressed) && wgf_gfx_priv_texture_ktx_path(compressed->uri, uri, sizeof(uri)) &&
                strcmp(uri + strlen(uri) - 4, ".ktx") == 0) {
                add(uri, is_file_uri(own) ? own->uri : NULL, false, context); /* its own image if it's missing */
                if (own != NULL && need[own - g->images] == 0) need[own - g->images] = 2; /* unless another uses it */
            } else if (own != NULL) {
                need[own - g->images] = 1;
            }
        }
    }
    for (i = 0; i < g->images_count; i++) {
        if (is_file_uri(&g->images[i]) && (need == NULL || need[i] != 2)) add(g->images[i].uri, NULL, false, context);
    }
    free(need);
    cgltf_free(g);
}

/* glTF enabled (wgf_app_enable_gltf): what the asset part ensures with a glTF, and a file's models,
 * which a scene file's model path= reaches too. A create is refused until then. */
void wgf_gfx_priv_enable_gltf(void)
{
    wgf_core_priv_load_set_lister(".gltf", list_gltf_dependencies);
    wgf_core_priv_load_set_lister(".glb", list_gltf_dependencies);
    wgf_gfx_priv_model_file_install();
}

/* Whether `path` names a .gltf or a .glb, in any case, before a "?" or "#" it ends with. */
static bool is_gltf_path(const char *path)
{
    static const char *const extensions[] = {".gltf", ".glb"};
    const size_t length = strcspn(path, "?#");
    size_t e, k;
    for (e = 0; e < sizeof(extensions) / sizeof(extensions[0]); e++) {
        const size_t n = strlen(extensions[e]);
        bool same = length > n;
        for (k = 0; same && k < n; k++) {
            same = tolower((unsigned char)path[length - n + k]) == extensions[e][k];
        }
        if (same) return true;
    }
    return false;
}

wgf_mesh_t wgf_gfx_priv_mesh_create(const char *path)
{
    static bool logged;
    wgf_mesh_t mesh;
    wgf_gfx_priv_mesh_record_t *record;
    if (!wgf_gfx_priv_model_has_file()) {
        if (!logged) wgf_log_error("wgf_mesh_create: glTF files aren't enabled (wgf_app_enable_gltf)");
        logged = true;
        return 0;
    }
    if (path == NULL || !is_gltf_path(path)) {
        wgf_log_error("wgf_mesh_create: \"%s\" isn't a glTF file's path (.gltf or .glb)", path != NULL ? path : "");
        return 0;
    }
    if (!wgf_gfx_priv_mesh_ensure_pool()) return 0;
    wgf_gfx_priv_mesh_set_loader(&loader, load_images_again); /* this object's: what a mesh from a path loads through */
    mesh = wgf_asset_priv_resource_create(WGF_CORE_PRIV_HANDLE_KIND_MESH, path);
    record = wgf_gfx_priv_mesh_record(mesh);
    if (record != NULL) record->from_file = true;
    return mesh;
}

/* ---- the application's creates: each its private function's result, its reference the
 * resource owner's where one is set (wgf_resource.h; WGF_API_CREATE) ---- */

wgf_mesh_t wgf_mesh_create(const char *path)
{
    return wgf_core_priv_resource_own(wgf_gfx_priv_mesh_create(path));
}
