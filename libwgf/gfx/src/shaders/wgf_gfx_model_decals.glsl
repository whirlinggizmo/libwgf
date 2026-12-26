/* A layer's models that decals reach (wgf_gfx_decal3d.c): each lit fragment shader of wgf_gfx_model.glsl again,
 * with the decals laid on the surface before it is lit (lay_decals, wgf_gfx_model_blocks.glsl). A file of its own,
 * whose text the decals' part contains, so an application without decals doesn't download it; the functions it
 * shares with wgf_gfx_model.glsl's are that file's (tools/gen_shaders.py). */
@include wgf_gfx_model_blocks.glsl

@fs fs_lit_test_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
@include_block model_fs
@end

@fs fs_lit_decals
#define WGF_DECALS
@include_block model_fs
@end

@fs fs_lit_shadows_test_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
@include_block model_fs
@end

@fs fs_lit_shadows_decals
#define WGF_DECALS
#define WGF_SHADOWS
@include_block model_fs
@end

@fs fs_lit_env_test_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_env_decals
#define WGF_DECALS
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_shadows_env_test_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_shadows_env_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_maps_test_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_maps_decals
#define WGF_DECALS
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_maps_test_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_maps_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_env_maps_test_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_env_maps_decals
#define WGF_DECALS
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps_test_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_sun_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_SUN
@include_block model_fs
@end

@fs fs_lit_sun_maps_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_sun_env_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_sun_env_maps_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_local_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_LOCAL
@include_block model_fs
@end

@fs fs_lit_local_maps_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_local_env_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
@include_block model_fs
@end

@fs fs_lit_local_env_maps_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
#define WGF_MAPS
@include_block model_fs
@end

@fs fs_lit_test_some_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_some_decals
#define WGF_DECALS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_test_some_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_test_some_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_some_decals
#define WGF_DECALS
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_test_some_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_maps_test_some_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_maps_some_decals
#define WGF_DECALS
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_maps_test_some_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_maps_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_maps_test_some_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_env_maps_some_decals
#define WGF_DECALS
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps_test_some_decals
#define WGF_DECALS
#define WGF_ALPHA_TEST
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_shadows_env_maps_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_maps_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_env_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_sun_env_maps_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_SUN
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_maps_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_env_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@fs fs_lit_local_env_maps_some_decals
#define WGF_DECALS
#define WGF_SHADOWS
#define WGF_LOCAL
#define WGF_ENVIRONMENT
#define WGF_MAPS
#define WGF_LIGHTS_MIXED
@include_block model_fs
@end

@program decal_model vs fs_lit_shadows_env_maps_test_decals
@program decal_model_skinned vs_skinned fs_lit_shadows_env_maps_test_decals
@program decal_model_rigid vs_skinned_rigid fs_lit_shadows_env_maps_test_decals
@program lit_test_decals vs fs_lit_test_decals
@program lit_decals vs fs_lit_decals
@program lit_shadows_test_decals vs fs_lit_shadows_test_decals
@program lit_shadows_decals vs fs_lit_shadows_decals
@program lit_env_test_decals vs fs_lit_env_test_decals
@program lit_env_decals vs fs_lit_env_decals
@program lit_shadows_env_test_decals vs fs_lit_shadows_env_test_decals
@program lit_shadows_env_decals vs fs_lit_shadows_env_decals
@program lit_maps_test_decals vs fs_lit_maps_test_decals
@program lit_maps_decals vs fs_lit_maps_decals
@program lit_shadows_maps_test_decals vs fs_lit_shadows_maps_test_decals
@program lit_shadows_maps_decals vs fs_lit_shadows_maps_decals
@program lit_env_maps_test_decals vs fs_lit_env_maps_test_decals
@program lit_env_maps_decals vs fs_lit_env_maps_decals
@program lit_shadows_env_maps_test_decals vs fs_lit_shadows_env_maps_test_decals
@program lit_shadows_env_maps_decals vs fs_lit_shadows_env_maps_decals
@program lit_sun_decals vs fs_lit_sun_decals
@program lit_sun_maps_decals vs fs_lit_sun_maps_decals
@program lit_sun_env_decals vs fs_lit_sun_env_decals
@program lit_sun_env_maps_decals vs fs_lit_sun_env_maps_decals
@program lit_local_decals vs fs_lit_local_decals
@program lit_local_maps_decals vs fs_lit_local_maps_decals
@program lit_local_env_decals vs fs_lit_local_env_decals
@program lit_local_env_maps_decals vs fs_lit_local_env_maps_decals
@program lit_test_some_decals vs fs_lit_test_some_decals
@program lit_some_decals vs fs_lit_some_decals
@program lit_shadows_test_some_decals vs fs_lit_shadows_test_some_decals
@program lit_shadows_some_decals vs fs_lit_shadows_some_decals
@program lit_env_test_some_decals vs fs_lit_env_test_some_decals
@program lit_env_some_decals vs fs_lit_env_some_decals
@program lit_shadows_env_test_some_decals vs fs_lit_shadows_env_test_some_decals
@program lit_shadows_env_some_decals vs fs_lit_shadows_env_some_decals
@program lit_maps_test_some_decals vs fs_lit_maps_test_some_decals
@program lit_maps_some_decals vs fs_lit_maps_some_decals
@program lit_shadows_maps_test_some_decals vs fs_lit_shadows_maps_test_some_decals
@program lit_shadows_maps_some_decals vs fs_lit_shadows_maps_some_decals
@program lit_env_maps_test_some_decals vs fs_lit_env_maps_test_some_decals
@program lit_env_maps_some_decals vs fs_lit_env_maps_some_decals
@program lit_shadows_env_maps_test_some_decals vs fs_lit_shadows_env_maps_test_some_decals
@program lit_shadows_env_maps_some_decals vs fs_lit_shadows_env_maps_some_decals
@program lit_sun_some_decals vs fs_lit_sun_some_decals
@program lit_sun_maps_some_decals vs fs_lit_sun_maps_some_decals
@program lit_sun_env_some_decals vs fs_lit_sun_env_some_decals
@program lit_sun_env_maps_some_decals vs fs_lit_sun_env_maps_some_decals
@program lit_local_some_decals vs fs_lit_local_some_decals
@program lit_local_maps_some_decals vs fs_lit_local_maps_some_decals
@program lit_local_env_some_decals vs fs_lit_local_env_some_decals
@program lit_local_env_maps_some_decals vs fs_lit_local_env_maps_some_decals
