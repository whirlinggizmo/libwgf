#ifndef WGF_GFX_TRAIL_PRIV_H
#define WGF_GFX_TRAIL_PRIV_H

#include <stdint.h>

/* A corner of a ribbon's triangles: where it is in the layer, and its color (wgf_gfx_trail.c). */
typedef struct wgf_gfx_priv_trail_vertex_t {
    float x, y, z;
    uint8_t color[4];
} wgf_gfx_priv_trail_vertex_t;

/* For tests: the triangles recorded so far this frame, every trail's, three corners each, the oldest part of
 * a ribbon first (borrowed until the frame ends), and how many corners. */
const wgf_gfx_priv_trail_vertex_t *wgf_gfx_priv_trail_get_vertices(int *count);

#endif /* WGF_GFX_TRAIL_PRIV_H */
