#ifndef WGF_ECS_CREATE_PRIV_H
#define WGF_ECS_CREATE_PRIV_H

#include "wgf_scene_file.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ecs's creates, for libwgf's own code: each public create's private function, which does what its
 * header states and returns a reference that is the caller's, never the resource owner's
 * (wgf_resource.h). The public create is its shell, the application's (WGF_API_CREATE). */

wgf_scene_file_t wgf_ecs_priv_scene_file_create(const char *path);

#ifdef __cplusplus
}
#endif

#endif
