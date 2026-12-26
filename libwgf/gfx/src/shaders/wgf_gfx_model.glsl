/* A layer's models: the programs, each a fragment shader of wgf_gfx_model_blocks.glsl with only the parts a draw
 * uses, and what they are made of is described there. tools/gen_shaders.py generates wgf_gfx_model.glsl.h. */
@include wgf_gfx_model_blocks.glsl

@fs fs_unlit_test
#define WGF_ALPHA_TEST
@include_block model_fs_unlit
@end

@fs fs_unlit
@include_block model_fs_unlit
@end

@fs fs_lit_test
#define WGF_ALPHA_TEST
@include_block model_fs
@end

@fs fs_lit
@include_block model_fs
@end

@fs fs_lit_shadows_test
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
@include_block model_fs
@end

@fs fs_lit_shadows
#define WGF_SHADOWS
@include_block model_fs
@end

@fs fs_lit_env_test
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_env
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_shadows_env_test
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_shadows_env
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_maps_test
#define WGF_ALPHA_TEST
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_maps
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_maps_test
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_maps
#define WGF_SHADOWS
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_env_maps_test
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_env_maps
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps_test
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_sun
#define WGF_SHADOWS
#define WGF_SUN
@include_block model_fs
@end

@fs fs_lit_sun_maps
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_sun_env
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_sun_env_maps
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_local
#define WGF_SHADOWS
#define WGF_LOCAL
@include_block model_fs
@end

@fs fs_lit_local_maps
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_local_env
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_local_env_maps
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

/* The programs: one with everything a vertex shader's draw may bind, for each vertex shader, which the
 * layer makes every variant from, putting in the variant's fragment shader and leaving out the
 * bindings it doesn't declare; and one for each fragment shader, so its text is generated. */
/* Each lit shader again for a part whose lights don't all have a highlight (lit_by): as compiled, for some of
 * them; for none, the layer swaps in lit_by as fs_donor_plain has it, which isn't a shader a draw uses. */
@fs fs_lit_test_some
#define WGF_ALPHA_TEST
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_some
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_test_some
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_some
#define WGF_SHADOWS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_test_some
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_some
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_test_some
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_some
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_maps_test_some
#define WGF_ALPHA_TEST
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_maps_some
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_maps_test_some
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_maps_some
#define WGF_SHADOWS
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_maps_test_some
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_maps_some
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps_test_some
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps_some
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_some
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_maps_some
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_env_some
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_env_maps_some
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_some
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_maps_some
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_env_some
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_env_maps_some
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_donor_plain
#define WGF_LIGHTS_PLAIN
@include_block model_fs
@end

@program model vs fs_lit_shadows_env_maps_test
@program model_skinned vs_skinned fs_lit_shadows_env_maps_test
@program model_rigid vs_skinned_rigid fs_lit_shadows_env_maps_test
@program model_unlit_test vs fs_unlit_test
@program model_unlit vs fs_unlit
@program model_lit_test vs fs_lit_test
@program model_lit vs fs_lit
@program model_lit_shadows_test vs fs_lit_shadows_test
@program model_lit_shadows vs fs_lit_shadows
@program model_lit_env_test vs fs_lit_env_test
@program model_lit_env vs fs_lit_env
@program model_lit_shadows_env_test vs fs_lit_shadows_env_test
@program model_lit_shadows_env vs fs_lit_shadows_env
@program model_lit_maps_test vs fs_lit_maps_test
@program model_lit_maps vs fs_lit_maps
@program model_lit_shadows_maps_test vs fs_lit_shadows_maps_test
@program model_lit_shadows_maps vs fs_lit_shadows_maps
@program model_lit_env_maps_test vs fs_lit_env_maps_test
@program model_lit_env_maps vs fs_lit_env_maps
@program model_lit_shadows_env_maps_test vs fs_lit_shadows_env_maps_test
@program model_lit_shadows_env_maps vs fs_lit_shadows_env_maps
@program model_lit_sun vs fs_lit_sun
@program model_lit_sun_maps vs fs_lit_sun_maps
@program model_lit_sun_env vs fs_lit_sun_env
@program model_lit_sun_env_maps vs fs_lit_sun_env_maps
@program model_lit_local vs fs_lit_local
@program model_lit_local_maps vs fs_lit_local_maps
@program model_lit_local_env vs fs_lit_local_env
@program model_lit_local_env_maps vs fs_lit_local_env_maps
@program lit_test_some vs fs_lit_test_some
@program lit_some vs fs_lit_some
@program lit_shadows_test_some vs fs_lit_shadows_test_some
@program lit_shadows_some vs fs_lit_shadows_some
@program lit_env_test_some vs fs_lit_env_test_some
@program lit_env_some vs fs_lit_env_some
@program lit_shadows_env_test_some vs fs_lit_shadows_env_test_some
@program lit_shadows_env_some vs fs_lit_shadows_env_some
@program lit_maps_test_some vs fs_lit_maps_test_some
@program lit_maps_some vs fs_lit_maps_some
@program lit_shadows_maps_test_some vs fs_lit_shadows_maps_test_some
@program lit_shadows_maps_some vs fs_lit_shadows_maps_some
@program lit_env_maps_test_some vs fs_lit_env_maps_test_some
@program lit_env_maps_some vs fs_lit_env_maps_some
@program lit_shadows_env_maps_test_some vs fs_lit_shadows_env_maps_test_some
@program lit_shadows_env_maps_some vs fs_lit_shadows_env_maps_some
@program lit_sun_some vs fs_lit_sun_some
@program lit_sun_maps_some vs fs_lit_sun_maps_some
@program lit_sun_env_some vs fs_lit_sun_env_some
@program lit_sun_env_maps_some vs fs_lit_sun_env_maps_some
@program lit_local_some vs fs_lit_local_some
@program lit_local_maps_some vs fs_lit_local_maps_some
@program lit_local_env_some vs fs_lit_local_env_some
@program lit_local_env_maps_some vs fs_lit_local_env_maps_some
@program donor_plain vs fs_donor_plain
