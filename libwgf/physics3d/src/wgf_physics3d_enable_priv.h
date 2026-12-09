#ifndef WGF_PHYSICS3D_ENABLE_PRIV_H
#define WGF_PHYSICS3D_ENABLE_PRIV_H

#ifdef __cplusplus
extern "C" {
#endif

/* physics3d and its optional parts enabled: what app's public calls are shells over (wgf_app.h,
 * wgf_app_enable_physics3d, _characters, _vehicles), and what physics3d's own tests call. Each is
 * the reference that links its part; until it is called, a call that would start physics, a
 * character type, or a vehicle component is refused with one error naming app's call. Physics
 * starts at the first call that requires it once enabled, a body's or vehicle's add included. Each
 * lasts until the application exits. */
void wgf_physics3d_priv_enable(void);
void wgf_physics3d_priv_enable_characters(void);
void wgf_physics3d_priv_enable_vehicles(void);

#ifdef __cplusplus
}
#endif

#endif /* WGF_PHYSICS3D_ENABLE_PRIV_H */
