#include "wgf_net_android_priv.h"
#include "wgf_net_http_priv.h"

#include <jni.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "wgf.h"
#include "wgf_core_format_priv.h"
#include "wgf_core_os_priv.h"

/* The system's HTTP client on Android: java.net.HttpURLConnection, called through JNI on the
 * request's own thread, attached to the activity's Java VM for the request (core records
 * the VM at the activity's start). The system's TLS and certificates; redirects followed
 * (never between http and https, HttpURLConnection's rule). A program without an activity
 * (a test over adb) doesn't have a VM, and its requests fail. An APK requires the INTERNET
 * permission, which wgf_apk.cmake's manifest asks for when the library has this client.
 * Android refuses an http URL unless the manifest allows cleartext, which it does unless the
 * application's packing refuses it (WGF_APK_HTTP). */

#define CONNECT_MS 15000 /* a connection that doesn't open */
#define STALL_MS 30000   /* a read that waits this long has stalled */
#define SLICE (64 * 1024)

void wgf_net_priv_http_install(void)
{
}

bool wgf_net_priv_android_thrown(JNIEnv *env, char *why, size_t why_size)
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

/* A Java string of `size` bytes of UTF-8 text; NULL when memory runs out. */
static jstring string_of(JNIEnv *env, const char *text, size_t size)
{
    char *copy = (char *)malloc(size + 1);
    jstring string;
    if (copy == NULL) return NULL;
    memcpy(copy, text, size);
    copy[size] = '\0';
    string = (*env)->NewStringUTF(env, copy);
    free(copy);
    return string;
}

/* The request's headers, set on the connection. */
static void set_headers(JNIEnv *env, jobject connection, jmethodID set_property, const char *headers)
{
    const char *line;
    size_t at = 0, size;
    while ((line = wgf_net_priv_http_next_header(headers, &at, &size)) != NULL) {
        const char *colon = (const char *)memchr(line, ':', size);
        const char *value = colon != NULL ? colon + 1 : NULL, *end = line + size;
        jstring name_string, value_string;
        if (colon == NULL) continue;
        while (value < end && (*value == ' ' || *value == '\t')) value++;
        name_string = string_of(env, line, (size_t)(colon - line));
        value_string = string_of(env, value, (size_t)(end - value));
        if (name_string != NULL && value_string != NULL) {
            (*env)->CallVoidMethod(env, connection, set_property, name_string, value_string);
        }
        if (name_string != NULL) (*env)->DeleteLocalRef(env, name_string);
        if (value_string != NULL) (*env)->DeleteLocalRef(env, value_string);
        if ((*env)->ExceptionCheck(env)) return;
    }
}

/* The answer's headers: the connection's by number, the first (the status line) without a name. */
static void take_headers(JNIEnv *env, wgf_net_priv_http_t *http, jobject connection, jmethodID get_key,
                         jmethodID get_field)
{
    char ignored[8];
    int i;
    for (i = 0; i < 1000; i++) {
        jstring name = (jstring)(*env)->CallObjectMethod(env, connection, get_key, (jint)i);
        jstring value = wgf_net_priv_android_thrown(env, ignored, sizeof(ignored))
                            ? NULL
                            : (jstring)(*env)->CallObjectMethod(env, connection, get_field, (jint)i);
        if (wgf_net_priv_android_thrown(env, ignored, sizeof(ignored)) || value == NULL) {
            if (name != NULL) (*env)->DeleteLocalRef(env, name);
            return; /* past the last */
        }
        if (name != NULL) {
            const char *name_chars = (*env)->GetStringUTFChars(env, name, NULL);
            const char *value_chars = (*env)->GetStringUTFChars(env, value, NULL);
            if (name_chars != NULL && value_chars != NULL) {
                const size_t size = strlen(name_chars) + strlen(value_chars) + 3;
                char *line = (char *)malloc(size);
                if (line != NULL) {
                    wgf_core_priv_format(line, size, "%s: %s", name_chars, value_chars);
                    wgf_net_priv_http_add_header(http, line, size - 1);
                    free(line);
                }
            }
            if (name_chars != NULL) (*env)->ReleaseStringUTFChars(env, name, name_chars);
            if (value_chars != NULL) (*env)->ReleaseStringUTFChars(env, value, value_chars);
            (*env)->DeleteLocalRef(env, name);
        }
        (*env)->DeleteLocalRef(env, value);
    }
}

/* The request's body, written; false with `why`. */
static bool send_body(JNIEnv *env, wgf_net_priv_http_t *http, jobject connection, jmethodID get_output)
{
    const jobject output = (*env)->CallObjectMethod(env, connection, get_output);
    jclass output_class;
    jmethodID write, close;
    jbyteArray bytes;
    if (wgf_net_priv_android_thrown(env, http->why, sizeof(http->why)) || output == NULL) return false;
    output_class = (*env)->FindClass(env, "java/io/OutputStream");
    if (wgf_net_priv_android_thrown(env, http->why, sizeof(http->why)) || output_class == NULL) return false;
    write = (*env)->GetMethodID(env, output_class, "write", "([B)V");
    close = (*env)->GetMethodID(env, output_class, "close", "()V");
    bytes = (*env)->NewByteArray(env, (jsize)http->data_size);
    if (wgf_net_priv_android_thrown(env, http->why, sizeof(http->why)) || bytes == NULL) return false;
    (*env)->SetByteArrayRegion(env, bytes, 0, (jsize)http->data_size, (const jbyte *)http->data);
    (*env)->CallVoidMethod(env, output, write, bytes);
    if (!(*env)->ExceptionCheck(env)) (*env)->CallVoidMethod(env, output, close);
    return !wgf_net_priv_android_thrown(env, http->why, sizeof(http->why));
}

/* The request, on a thread attached to the VM, inside a frame of local references. */
static bool perform(JNIEnv *env, wgf_net_priv_http_t *http)
{
    const double began = seconds_now();
    const bool head = strcmp(http->method, "HEAD") == 0;
    const int stall = http->timeout_ms > 0 && http->timeout_ms < STALL_MS ? http->timeout_ms : STALL_MS;
    const int connect = stall < CONNECT_MS ? stall : CONNECT_MS;
    char *why = http->why;
    const size_t why_size = sizeof(http->why);
    char agent[64];
    jclass url_class, connection_class, stream_class;
    jmethodID url_new, open, set_connect, set_read, set_method, set_property, get_code, get_stream, get_error, read;
    jmethodID close, disconnect, get_key, get_field, set_output, get_output;
    jobject address, connection, stream;
    jbyteArray slice;
    jint status;
    bool ok = true;
    url_class = (*env)->FindClass(env, "java/net/URL");
    connection_class = (*env)->FindClass(env, "java/net/HttpURLConnection");
    stream_class = (*env)->FindClass(env, "java/io/InputStream");
    if (wgf_net_priv_android_thrown(env, why, why_size) || url_class == NULL ||
        connection_class == NULL || stream_class == NULL) {
        return false;
    }
    url_new = (*env)->GetMethodID(env, url_class, "<init>", "(Ljava/lang/String;)V");
    open = (*env)->GetMethodID(env, url_class, "openConnection", "()Ljava/net/URLConnection;");
    set_connect = (*env)->GetMethodID(env, connection_class, "setConnectTimeout", "(I)V");
    set_read = (*env)->GetMethodID(env, connection_class, "setReadTimeout", "(I)V");
    set_method = (*env)->GetMethodID(env, connection_class, "setRequestMethod", "(Ljava/lang/String;)V");
    set_property = (*env)->GetMethodID(env, connection_class, "setRequestProperty",
                                       "(Ljava/lang/String;Ljava/lang/String;)V");
    set_output = (*env)->GetMethodID(env, connection_class, "setDoOutput", "(Z)V");
    get_output = (*env)->GetMethodID(env, connection_class, "getOutputStream", "()Ljava/io/OutputStream;");
    get_code = (*env)->GetMethodID(env, connection_class, "getResponseCode", "()I");
    get_stream = (*env)->GetMethodID(env, connection_class, "getInputStream", "()Ljava/io/InputStream;");
    get_error = (*env)->GetMethodID(env, connection_class, "getErrorStream", "()Ljava/io/InputStream;");
    get_key = (*env)->GetMethodID(env, connection_class, "getHeaderFieldKey", "(I)Ljava/lang/String;");
    get_field = (*env)->GetMethodID(env, connection_class, "getHeaderField", "(I)Ljava/lang/String;");
    disconnect = (*env)->GetMethodID(env, connection_class, "disconnect", "()V");
    read = (*env)->GetMethodID(env, stream_class, "read", "([B)I");
    close = (*env)->GetMethodID(env, stream_class, "close", "()V");
    if (wgf_net_priv_android_thrown(env, why, why_size)) return false;

    address = (*env)->NewObject(env, url_class, url_new, (*env)->NewStringUTF(env, http->url));
    if (wgf_net_priv_android_thrown(env, why, why_size) || address == NULL) return false;
    connection = (*env)->CallObjectMethod(env, address, open);
    if (wgf_net_priv_android_thrown(env, why, why_size) || connection == NULL) return false;
    wgf_core_priv_format(agent, sizeof(agent), "libwgf/%s", wgf_version_get());
    (*env)->CallVoidMethod(env, connection, set_connect, (jint)connect);
    (*env)->CallVoidMethod(env, connection, set_read, (jint)stall);
    (*env)->CallVoidMethod(env, connection, set_property, (*env)->NewStringUTF(env, "User-Agent"),
                           (*env)->NewStringUTF(env, agent));
    (*env)->CallVoidMethod(env, connection, set_method, (*env)->NewStringUTF(env, http->method));
    if (wgf_net_priv_android_thrown(env, why, why_size)) return false; /* a method it doesn't have (PATCH) */
    set_headers(env, connection, set_property, http->headers);
    if (wgf_net_priv_android_thrown(env, why, why_size)) return false;
    if (http->data_size > 0) {
        (*env)->CallVoidMethod(env, connection, set_output, JNI_TRUE);
        if (wgf_net_priv_android_thrown(env, why, why_size)) return false;
        ok = send_body(env, http, connection, get_output);
    }

    status = ok ? (*env)->CallIntMethod(env, connection, get_code) : 0; /* connects, sends, and waits */
    if (!ok || wgf_net_priv_android_thrown(env, why, why_size)) {
        ok = false;
    } else if (http->file != NULL && (status < 200 || status >= 300)) {
        wgf_core_priv_format(why, why_size, "the host answered %d", (int)status);
        ok = false;
    } else {
        http->status = (int)status;
        take_headers(env, http, connection, get_key, get_field);
        /* a status of 400 or more has its body in another stream, or doesn't have one */
        stream = head ? NULL : (*env)->CallObjectMethod(env, connection, status >= 400 ? get_error : get_stream);
        slice = (*env)->NewByteArray(env, SLICE);
        ok = !wgf_net_priv_android_thrown(env, why, why_size) && slice != NULL;
        while (ok && stream != NULL) {
            const jint got = (*env)->CallIntMethod(env, stream, read, slice);
            if (wgf_net_priv_android_thrown(env, why, why_size)) {
                ok = false;
            } else if (got < 0) {
                break; /* whole */
            } else if (got > 0) {
                jbyte *bytes = (*env)->GetByteArrayElements(env, slice, NULL);
                ok = bytes != NULL && wgf_net_priv_http_add_body(http, bytes, (size_t)got);
                if (bytes != NULL) (*env)->ReleaseByteArrayElements(env, slice, bytes, JNI_ABORT);
            }
            if (ok && http->timeout_ms > 0 && (seconds_now() - began) * 1000.0 > (double)http->timeout_ms) {
                wgf_core_priv_format(why, why_size, "the request took longer than %d ms", http->timeout_ms);
                ok = false;
            }
        }
        if (stream != NULL) {
            char ignored[8];
            (*env)->CallVoidMethod(env, stream, close);
            wgf_net_priv_android_thrown(env, ignored, sizeof(ignored));
        }
    }
    {
        char ignored[8];
        (*env)->CallVoidMethod(env, connection, disconnect);
        wgf_net_priv_android_thrown(env, ignored, sizeof(ignored));
    }
    return ok;
}

bool wgf_net_priv_http_perform(wgf_net_priv_http_t *http)
{
    JavaVM *vm = (JavaVM *)wgf_core_priv_os_android_vm();
    JNIEnv *env = NULL;
    bool attached = false, ok;
    if (strncmp(http->url, "http://", 7) != 0 && strncmp(http->url, "https://", 8) != 0) {
        wgf_core_priv_format(http->why, sizeof(http->why), "not an http or https URL");
        return false;
    }
    if (vm == NULL) {
        wgf_core_priv_format(http->why, sizeof(http->why),
                             "a program without an activity doesn't have Android's HTTP client");
        return false;
    }
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) {
        if ((*vm)->AttachCurrentThread(vm, &env, NULL) != JNI_OK) {
            wgf_core_priv_format(http->why, sizeof(http->why), "the thread couldn't be attached to the Java VM");
            return false;
        }
        attached = true;
    }
    if ((*env)->PushLocalFrame(env, 48) != 0) {
        char ignored[8];
        wgf_net_priv_android_thrown(env, ignored, sizeof(ignored));
        wgf_core_priv_format(http->why, sizeof(http->why), "the Java VM is out of memory");
        ok = false;
    } else {
        ok = perform(env, http);
        (*env)->PopLocalFrame(env, NULL);
    }
    if (attached) (*vm)->DetachCurrentThread(vm);
    return ok;
}
