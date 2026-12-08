#ifndef WGF_AUDIO_CREATE_PRIV_H
#define WGF_AUDIO_CREATE_PRIV_H

#include "wgf_sound.h"

#ifdef __cplusplus
extern "C" {
#endif

/* audio's creates, for libwgf's own code: each public create's private function, which does what its
 * header states and returns a reference that is the caller's, never the resource owner's
 * (wgf_resource.h). The public create is its shell, the application's (WGF_API_CREATE). */

wgf_handle_t wgf_audio_priv_sound_create(const char *path);
wgf_handle_t wgf_audio_priv_sound_create_from_samples(const float *samples, int count, int channels, int sample_rate);
wgf_handle_t wgf_audio_priv_sound_create_streamed(const char *path);

#ifdef __cplusplus
}
#endif

#endif
