#ifndef WGF_UI_CREATE_PRIV_H
#define WGF_UI_CREATE_PRIV_H

#include "wgf_document.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ui's creates, for libwgf's own code: each public create's private function, which does what its
 * header states and returns a reference that is the caller's, never the resource owner's
 * (wgf_resource.h). The public create is its shell, the application's (WGF_API_CREATE). */

wgf_document_t wgf_ui_priv_document_create(const char *path);

#ifdef __cplusplus
}
#endif

#endif
