#ifndef WGF_PHYSICS2D_ENABLE_PRIV_H
#define WGF_PHYSICS2D_ENABLE_PRIV_H

#ifdef __cplusplus
extern "C" {
#endif

/* physics2d enabled: what app's public call is a shell over (wgf_app.h, wgf_app_enable_physics2d),
 * and what physics2d's own tests call. It is the reference that links physics2d; until it is
 * called, a call that would start physics is refused with one error naming app's call. Physics
 * starts at the first call that requires it once enabled, a body's or joint's add included. It
 * lasts until the application exits. */
void wgf_physics2d_priv_enable(void);

#ifdef __cplusplus
}
#endif

#endif /* WGF_PHYSICS2D_ENABLE_PRIV_H */
