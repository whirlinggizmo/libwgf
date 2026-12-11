#ifndef WGF_NET_ANDROID_PRIV_H
#define WGF_NET_ANDROID_PRIV_H

#include <jni.h>
#include <stdbool.h>
#include <stddef.h>

/* A pending Java exception, cleared: its text into `why` ("java.io.FileNotFoundException:
 * https://..."). True if there was one. */
bool wgf_net_priv_android_thrown(JNIEnv *env, char *why, size_t why_size);

#endif
