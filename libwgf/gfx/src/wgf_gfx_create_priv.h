#ifndef WGF_GFX_CREATE_PRIV_H
#define WGF_GFX_CREATE_PRIV_H

#include "wgf_cubemap.h"
#include "wgf_environment.h"
#include "wgf_font.h"
#include "wgf_image.h"
#include "wgf_material.h"
#include "wgf_mesh.h"
#include "wgf_shader.h"
#include "wgf_sheet.h"
#include "wgf_texture.h"
#include "wgf_tilemap.h"

#ifdef __cplusplus
extern "C" {
#endif

/* gfx's creates, for libwgf's own code: each public create's private function, which does what its
 * header states and returns a reference that is the caller's, never the resource owner's
 * (wgf_resource.h). The public create is its shell, the application's (WGF_API_CREATE). */

wgf_cubemap_t wgf_gfx_priv_cubemap_create(const char *path, wgf_cubemap_layout_t layout);
wgf_cubemap_t wgf_gfx_priv_cubemap_create_faces(const char *positive_x, const char *negative_x,
                                                const char *positive_y, const char *negative_y,
                                                const char *positive_z, const char *negative_z);
wgf_environment_t wgf_gfx_priv_environment_create(const char *path);
wgf_handle_t wgf_gfx_priv_font_create(const char *path);
wgf_image_t wgf_gfx_priv_image_create(const char *path);
wgf_image_t wgf_gfx_priv_image_create_cellular(int width, int height, int tile_size, int seed);
wgf_image_t wgf_gfx_priv_image_create_checked(int width, int height, int check_width, int check_height,
                                              wgf_color_t a, wgf_color_t b);
wgf_image_t wgf_gfx_priv_image_create_color(int width, int height, wgf_color_t color);
wgf_image_t wgf_gfx_priv_image_create_from_read(wgf_texture_read_t read);
wgf_image_t wgf_gfx_priv_image_create_gradient_linear(int width, int height, float angle, wgf_color_t start,
                                                      wgf_color_t end);
wgf_image_t wgf_gfx_priv_image_create_gradient_radial(int width, int height, float density, wgf_color_t inner,
                                                      wgf_color_t outer);
wgf_image_t wgf_gfx_priv_image_create_gradient_square(int width, int height, float density, wgf_color_t inner,
                                                      wgf_color_t outer);
wgf_image_t wgf_gfx_priv_image_create_perlin_noise(int width, int height, int offset_x, int offset_y, float scale,
                                                   int seed);
wgf_image_t wgf_gfx_priv_image_create_white_noise(int width, int height, float factor, int seed);
wgf_material_t wgf_gfx_priv_material_create(wgf_material_shading_t shading);
wgf_material_t wgf_gfx_priv_material_create_custom(wgf_shader_t shader);
wgf_mesh_t wgf_gfx_priv_mesh_create(const char *path);
wgf_mesh_t wgf_gfx_priv_mesh_create_capsule(float radius, float height, int rings, int segments);
wgf_mesh_t wgf_gfx_priv_mesh_create_cone(float radius, float height, int segments);
wgf_mesh_t wgf_gfx_priv_mesh_create_cube(float width, float height, float length);
wgf_mesh_t wgf_gfx_priv_mesh_create_cylinder(float radius, float height, int segments);
wgf_mesh_t wgf_gfx_priv_mesh_create_heightmap(const float *heights, int height_count, int columns, float width,
                                              float height, float length);
wgf_mesh_t wgf_gfx_priv_mesh_create_merged(const wgf_mesh_t *meshes, int count, wgf_mesh_t skeleton);
wgf_mesh_t wgf_gfx_priv_mesh_create_plane(float width, float length, int subdivisions);
wgf_mesh_t wgf_gfx_priv_mesh_create_sphere(float radius, int rings, int segments);
wgf_mesh_t wgf_gfx_priv_mesh_create_torus(float radius, float thickness, int rings, int segments);
wgf_mesh_t wgf_gfx_priv_mesh_create_triangles(const float *positions, int position_count, const float *normals,
                                              int normal_count, const float *uvs, int uv_count, const int *indices,
                                              int index_count);
wgf_shader_t wgf_gfx_priv_shader_create(const char *path);
wgf_sheet_t wgf_gfx_priv_sheet_create(const char *path);
wgf_sheet_t wgf_gfx_priv_sheet_create_grid(wgf_texture_t texture, int frame_width, int frame_height, int count,
                                           int margin, int spacing);
wgf_texture_t wgf_gfx_priv_texture_create(const char *path);
wgf_texture_t wgf_gfx_priv_texture_create_blank(int width, int height);
wgf_texture_t wgf_gfx_priv_texture_create_from_image(wgf_image_t image);
wgf_texture_t wgf_gfx_priv_texture_create_target(int width, int height);
wgf_texture_t wgf_gfx_priv_texture_create_view(wgf_texture_t texture, int x, int y, int width, int height);
wgf_tilemap_t wgf_gfx_priv_tilemap_create(const char *path);

#ifdef __cplusplus
}
#endif

#endif
