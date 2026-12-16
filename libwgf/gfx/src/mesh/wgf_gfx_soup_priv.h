#ifndef WGF_GFX_SOUP_PRIV_H
#define WGF_GFX_SOUP_PRIV_H

#include <stdbool.h>
#include <stdint.h>

#include "wgf_actor.h"
#include "wgf_mat4.h"

/* The triangles of the models at and under an actor, gathered into one array of points and one of
 * indices (wgf_gfx_soup.c): what a physics world's mesh body and a mesh collider are made of. */
typedef struct wgf_gfx_priv_soup_t {
    float *points; /* x, y, z each */
    uint32_t *indices;
    int point_count, index_count, point_capacity, index_capacity;
    bool pending; /* a model's mesh is still loading (a glTF file): what is gathered isn't whole yet */
} wgf_gfx_priv_soup_t;

/* Every model at and under `actor`, its mesh's triangles placed by `into` times the model's world
 * matrix, added to `soup` (zeroed at first). A glTF file's root doesn't have triangles of its own:
 * its nodes, under it, carry the file's meshes. `soup->pending` is set where a model's mesh is
 * still loading. */
void wgf_gfx_priv_soup_gather(wgf_actor_t actor, wgf_mat4_t into, wgf_gfx_priv_soup_t *soup);

/* The models at and under `actor`, their handles and whether each is READY, folded into one
 * number: a soup made from them is made again when it changes. */
uint32_t wgf_gfx_priv_soup_signature(wgf_actor_t actor);

/* The soup's arrays freed, and it zeroed. */
void wgf_gfx_priv_soup_free(wgf_gfx_priv_soup_t *soup);

#endif
