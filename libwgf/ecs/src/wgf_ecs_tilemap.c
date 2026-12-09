/* A placed Tiled map's tile layer as a 2D body's solid grid (wgf_arcade2d_set_grid_from_layer).
 * Through the map's public calls (wgf_tilemap.h, wgf_tilemap_layer.h); in a file of its own, so
 * an application that doesn't place a map doesn't link one through the ecs. */
#include "wgf_arcade2d.h"

#include <stdlib.h>

#include "actor/wgf_gfx_actor_priv.h"
#include "wgf_mat4.h"
#include "wgf_tilemap.h"
#include "wgf_tilemap_layer.h"

bool wgf_arcade2d_set_grid_from_layer(wgf_actor_t parent, wgf_actor_t layer)
{
    const wgf_tilemap_t map = wgf_tilemap_layer_get_map(layer);
    const int columns = wgf_tilemap_get_columns(map), rows = wgf_tilemap_get_rows(map);
    const int size = wgf_tilemap_get_tile_width(map);
    wgf_vec3_t corner;
    int *cells, count, i;
    bool set;
    if (map == 0 || wgf_gfx_priv_actor_of(parent) == NULL || columns <= 0 || rows <= 0 ||
        size != wgf_tilemap_get_tile_height(map) ||
        wgf_tilemap_get_orientation(map) != WGF_TILEMAP_ORIENTATION_ORTHOGONAL) {
        return false;
    }
    cells = (int *)malloc(sizeof(int) * (size_t)columns * (size_t)rows);
    if (cells == NULL) return false;
    count = wgf_tilemap_layer_get_cells(layer, cells, columns * rows);
    for (i = 0; i < count; i++) cells[i] = cells[i] != 0 ? 1 : 0;
    /* The layer's top-left cell's corner in the parent's space (an infinite map's from its origin). */
    corner = wgf_mat4_transform_point(wgf_mat4_mul(wgf_mat4_invert(wgf_gfx_priv_actor_get_world_matrix(parent)),
                                                   wgf_gfx_priv_actor_get_world_matrix(layer)),
                                      wgf_vec3_make((float)(wgf_tilemap_get_origin_column(map) * size),
                                                    (float)(wgf_tilemap_get_origin_row(map) * size), 0.0f));
    set = count == columns * rows &&
          wgf_arcade2d_set_grid(parent, cells, count, columns, (float)size, corner.x, corner.y);
    free(cells);
    return set;
}
