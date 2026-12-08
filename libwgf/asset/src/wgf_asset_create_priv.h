#ifndef WGF_ASSET_CREATE_PRIV_H
#define WGF_ASSET_CREATE_PRIV_H

#include "wgf_text_buffer.h"

#ifdef __cplusplus
extern "C" {
#endif

/* asset's creates, for libwgf's own code: each public create's private function, which does what its
 * header states and returns a reference that is the caller's, never the resource owner's
 * (wgf_resource.h). The public create is its shell, the application's (WGF_API_CREATE). */

wgf_text_buffer_t wgf_asset_priv_text_buffer_create(const char *path);
wgf_text_buffer_t wgf_asset_priv_text_buffer_create_text(const char *text);

#ifdef __cplusplus
}
#endif

#endif
