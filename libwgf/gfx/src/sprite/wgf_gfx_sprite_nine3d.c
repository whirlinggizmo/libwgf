#include <math.h>

#include "draw/wgf_gfx_nine_slice_priv.h"
#include "sprite/wgf_gfx_sprite3d_priv.h"
#include "wgf_resource.h"
#include "wgf_texture.h"

/* A nine-slice on a 3D layer: the sprite's quad cut into up to nine, each its own instance,
 * placed by its pivot (the shader places a quad's pivot on its position, so a piece's pivot
 * specifies how far from the sprite's position it sits). Its borders are texels, a texel
 * WGF_GFX_PRIV_NINE_TEXEL units, times its actor's scale: Godot's pixel_size and Unity's
 * pixels per unit, by default. Set by the first sprite given borders
 * (wgf_sprite_set_nine_slice), so a layer whose sprites don't have one doesn't link any of it. */

#define WGF_GFX_PRIV_NINE_TEXEL 0.01f

int wgf_gfx_priv_sprite_nine3d(const wgf_gfx_priv_actor_t *actor_ptr, wgf_mat4_t world,
                               const wgf_gfx_priv_sprite_quad_t *whole, wgf_gfx_priv_sprite_quad_t *pieces)
{
    const wgf_gfx_priv_sprite_t *sprite = &actor_ptr->as.sprite;
    const wgf_vec3_t scale = wgf_mat4_get_scale(world);
    const float unit_x = WGF_GFX_PRIV_NINE_TEXEL * fabsf(scale.x), unit_y = WGF_GFX_PRIV_NINE_TEXEL * fabsf(scale.y);
    const float width = whole->size[0], height = whole->size[1];
    float region_w, region_h, xs[4], ys[4], us[4], vs[4];
    int i, j, count = 0;
    if (wgf_resource_get_status(sprite->texture) != WGF_RESOURCE_STATUS_READY || !(unit_x > 0.0f) ||
        !(unit_y > 0.0f) || !(width > 0.0f) || !(height > 0.0f)) {
        return 0; /* the placeholder, or a quad of no size: drawn whole */
    }
    if (sprite->source[2] > 0.0f && sprite->source[3] > 0.0f) {
        region_w = sprite->source[2];
        region_h = sprite->source[3];
    } else {
        region_w = (float)wgf_texture_get_width(sprite->texture);
        region_h = (float)wgf_texture_get_height(sprite->texture);
    }
    /* cut in texels, then each place back in units */
    wgf_gfx_priv_nine_slice(0.0f, 0.0f, width / unit_x, height / unit_y, whole->uv[0], whole->uv[1], whole->uv[2],
                            whole->uv[3], region_w, region_h, sprite->nine, xs, ys, us, vs);
    for (i = 0; i < 4; i++) {
        xs[i] *= unit_x;
        ys[i] *= unit_y;
    }
    for (j = 0; j < 3; j++) {
        for (i = 0; i < 3; i++) {
            const float w = xs[i + 1] - xs[i], h = ys[j + 1] - ys[j];
            wgf_gfx_priv_sprite_quad_t *piece = &pieces[count];
            if (!(w > 1e-6f) || !(h > 1e-6f)) continue; /* a border of 0: no piece there */
            *piece = *whole;
            piece->size[0] = w;
            piece->size[1] = h;
            /* the sprite's left edge is pivot x of its width left of its position, its top
               pivot y of its height up; this piece starts xs[i] right of that and ys[j] down */
            piece->pivot[0] = (whole->pivot[0] * width - xs[i]) / w;
            piece->pivot[1] = (whole->pivot[1] * height - ys[j]) / h;
            piece->uv[0] = us[i];
            piece->uv[1] = vs[j];
            piece->uv[2] = us[i + 1];
            piece->uv[3] = vs[j + 1];
            count++;
        }
    }
    return count;
}
