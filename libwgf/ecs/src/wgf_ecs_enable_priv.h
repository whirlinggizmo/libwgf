#ifndef WGF_ECS_ENABLE_PRIV_H
#define WGF_ECS_ENABLE_PRIV_H

#ifdef __cplusplus
extern "C" {
#endif

/* The ecs's optional parts enabled: what app's public calls are shells over (wgf_app.h,
 * wgf_app_enable_arcade2d and _arcade3d), and what the ecs's own tests call. Each installs its
 * arcade body's system and sets what a scene file's lines reach it through, and is the reference
 * that links it; until it is called the body's calls, its component's add, and its scene file
 * lines are refused, each with one error naming app's call. Each lasts until the application
 * exits. */
void wgf_ecs_priv_enable_arcade2d(void);
void wgf_ecs_priv_enable_arcade3d(void); /* a scene file's collider box too */

#ifdef __cplusplus
}
#endif

#endif /* WGF_ECS_ENABLE_PRIV_H */
