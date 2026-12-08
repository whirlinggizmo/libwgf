#include "wgf_asset_priv.h"

#include <jni.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "wgf.h"
#include "wgf_core_format_priv.h"
#include "wgf_core_os_priv.h"

/* The system's HTTP client on Android: java.net.HttpURLConnection, called through JNI on the
 * download's own thread, attached to the activity's Java VM for the request (core records
 * the VM at the activity's start). The system's TLS and certificates; redirects followed
 * (never between http and https, HttpURLConnection's rule). A program without an activity
 * (a test over adb) doesn't have a VM, and its requests fail. An APK requires the INTERNET
 * permission, which wgf_apk.cmake's manifest asks for when the library has this client.
 * Android refuses an http URL unless the manifest allows cleartext, which it does unless the
 * application's packing refuses it (WGF_APK_HTTP). */

#define CONNECT_MS 15000 /* a connection that doesn't open */
#define STALL_MS 30000   /* a read that waits this long has stalled */
#define SLICE (64 * 1024)

void wgf_asset_priv_http_install(void)
{
}

/* A pending Java exception, cleared: its text into `why` ("java.io.FileNotFoundException:
 * https://..."). True if there was one. */
static bool thrown(JNIEnv *env, char *why, size_t why_size)
{
    jthrowable error;
    jclass type;
    jmethodID to_string;
    jstring text;
    if (!(*env)->ExceptionCheck(env)) return false;
    error = (*env)->ExceptionOccurred(env);
    (*env)->ExceptionClear(env);
    wgf_core_priv_format(why, why_size, "the request failed");
    type = error != NULL ? (*env)->GetObjectClass(env, error) : NULL;
    to_string = type != NULL ? (*env)->GetMethodID(env, type, "toString", "()Ljava/lang/String;") : NULL;
    text = to_string != NULL ? (jstring)(*env)->CallObjectMethod(env, error, to_string) : NULL;
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        text = NULL;
    }
    if (text != NULL) {
        const char *chars = (*env)->GetStringUTFChars(env, text, NULL);
        if (chars != NULL) {
            wgf_core_priv_format(why, why_size, "%s", chars);
            (*env)->ReleaseStringUTFChars(env, text, chars);
        }
    }
    return true;
}

static double seconds_now(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
}

/* The request, on a thread attached to the VM, inside a frame of local references. `file`
 * NULL: a HEAD, any status an answer. */
static bool perform(JNIEnv *env, const char *url, FILE *file, int timeout_ms, char *why, size_t why_size)
{
    const double began = seconds_now();
    char agent[64];
    jclass url_class, connection_class, stream_class;
    jmethodID url_new, open, set_connect, set_read, set_method, set_property, get_code, get_stream, read, close;
    jmethodID disconnect;
    jobject address, connection, stream;
    jbyteArray slice;
    jint status;
    bool ok = true;
    url_class = (*env)->FindClass(env, "java/net/URL");
    connection_class = (*env)->FindClass(env, "java/net/HttpURLConnection");
    stream_class = (*env)->FindClass(env, "java/io/InputStream");
    if (thrown(env, why, why_size) || url_class == NULL || connection_class == NULL || stream_class == NULL) {
        return false;
    }
    url_new = (*env)->GetMethodID(env, url_class, "<init>", "(Ljava/lang/String;)V");
    open = (*env)->GetMethodID(env, url_class, "openConnection", "()Ljava/net/URLConnection;");
    set_connect = (*env)->GetMethodID(env, connection_class, "setConnectTimeout", "(I)V");
    set_read = (*env)->GetMethodID(env, connection_class, "setReadTimeout", "(I)V");
    set_method = (*env)->GetMethodID(env, connection_class, "setRequestMethod", "(Ljava/lang/String;)V");
    set_property = (*env)->GetMethodID(env, connection_class, "setRequestProperty",
                                       "(Ljava/lang/String;Ljava/lang/String;)V");
    get_code = (*env)->GetMethodID(env, connection_class, "getResponseCode", "()I");
    get_stream = (*env)->GetMethodID(env, connection_class, "getInputStream", "()Ljava/io/InputStream;");
    disconnect = (*env)->GetMethodID(env, connection_class, "disconnect", "()V");
    read = (*env)->GetMethodID(env, stream_class, "read", "([B)I");
    close = (*env)->GetMethodID(env, stream_class, "close", "()V");
    if (thrown(env, why, why_size)) return false;

    address = (*env)->NewObject(env, url_class, url_new, (*env)->NewStringUTF(env, url));
    if (thrown(env, why, why_size) || address == NULL) return false;
    connection = (*env)->CallObjectMethod(env, address, open);
    if (thrown(env, why, why_size) || connection == NULL) return false;
    wgf_core_priv_format(agent, sizeof(agent), "libwgf/%s", wgf_version_get());
    (*env)->CallVoidMethod(env, connection, set_connect, (jint)CONNECT_MS);
    (*env)->CallVoidMethod(env, connection, set_read, (jint)STALL_MS);
    (*env)->CallVoidMethod(env, connection, set_property, (*env)->NewStringUTF(env, "User-Agent"),
                           (*env)->NewStringUTF(env, agent));
    if (file == NULL) (*env)->CallVoidMethod(env, connection, set_method, (*env)->NewStringUTF(env, "HEAD"));
    if (thrown(env, why, why_size)) return false;

    status = (*env)->CallIntMethod(env, connection, get_code); /* connects, sends, and waits for the answer */
    if (thrown(env, why, why_size)) {
        ok = false;
    } else if (file == NULL) {
        ok = true;
    } else if (status < 200 || status >= 300) {
        wgf_core_priv_format(why, why_size, "the host answered %d", (int)status);
        ok = false;
    } else {
        stream = (*env)->CallObjectMethod(env, connection, get_stream);
        slice = (*env)->NewByteArray(env, SLICE);
        ok = !thrown(env, why, why_size) && stream != NULL && slice != NULL;
        while (ok) {
            const jint got = (*env)->CallIntMethod(env, stream, read, slice);
            if (thrown(env, why, why_size)) {
                ok = false;
            } else if (got < 0) {
                break; /* whole */
            } else if (got > 0) {
                jbyte *bytes = (*env)->GetByteArrayElements(env, slice, NULL);
                if (bytes == NULL || fwrite(bytes, 1, (size_t)got, file) != (size_t)got) {
                    wgf_core_priv_format(why, why_size, "the file couldn't be written");
                    ok = false;
                }
                if (bytes != NULL) (*env)->ReleaseByteArrayElements(env, slice, bytes, JNI_ABORT);
            }
            if (ok && timeout_ms > 0 && (seconds_now() - began) * 1000.0 > (double)timeout_ms) {
                wgf_core_priv_format(why, why_size, "the download took longer than %d ms", timeout_ms);
                ok = false;
            }
        }
        if (stream != NULL) {
            char ignored[8];
            (*env)->CallVoidMethod(env, stream, close);
            thrown(env, ignored, sizeof(ignored));
        }
    }
    {
        char ignored[8];
        (*env)->CallVoidMethod(env, connection, disconnect);
        thrown(env, ignored, sizeof(ignored));
    }
    return ok;
}

static bool request(const char *url, FILE *file, int timeout_ms, char *why, size_t why_size)
{
    JavaVM *vm = (JavaVM *)wgf_core_priv_os_android_vm();
    JNIEnv *env = NULL;
    bool attached = false, ok;
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
        wgf_core_priv_format(why, why_size, "not an http or https URL");
        return false;
    }
    if (vm == NULL) {
        wgf_core_priv_format(why, why_size, "a program without an activity doesn't have Android's HTTP client");
        return false;
    }
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) {
        if ((*vm)->AttachCurrentThread(vm, &env, NULL) != JNI_OK) {
            wgf_core_priv_format(why, why_size, "the thread couldn't be attached to the Java VM");
            return false;
        }
        attached = true;
    }
    if ((*env)->PushLocalFrame(env, 32) != 0) {
        char ignored[8];
        thrown(env, ignored, sizeof(ignored));
        wgf_core_priv_format(why, why_size, "the Java VM is out of memory");
        ok = false;
    } else {
        ok = perform(env, url, file, timeout_ms, why, why_size);
        (*env)->PopLocalFrame(env, NULL);
    }
    if (attached) (*vm)->DetachCurrentThread(vm);
    return ok;
}

bool wgf_asset_priv_http_get(const char *url, const char *dest, int timeout_ms, char *why, size_t why_size)
{
    FILE *file = fopen(dest, "wb");
    bool ok;
    if (file == NULL) {
        wgf_core_priv_format(why, why_size, "%s couldn't be opened to write", dest);
        return false;
    }
    ok = request(url, file, timeout_ms, why, why_size);
    if (fclose(file) != 0 && ok) {
        wgf_core_priv_format(why, why_size, "%s couldn't be written whole", dest);
        ok = false;
    }
    return ok;
}

bool wgf_asset_priv_http_head(const char *url, int timeout_ms, char *why, size_t why_size)
{
    return request(url, NULL, timeout_ms, why, why_size);
}
