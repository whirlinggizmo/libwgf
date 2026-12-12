#include "wgf_net_stream_priv.h"

#include <jni.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "wgf_core_format_priv.h"
#include "wgf_core_os_priv.h"
#include "wgf_net_android_priv.h"

/* A stream on Android: Java's socket, through JNI, encrypted by the system's TLS. An SSLSocket
 * checks that its host's certificate is trusted, and not whose it is, unless it is told to: its
 * endpoint identification is set to HTTPS's, so a handshake with another host's certificate
 * fails. */

#define CONNECT_MS 15000

struct wgf_net_priv_stream_t {
    jobject socket, input, output; /* global references */
    jbyteArray in;
    jsize in_size;
    jmethodID read, write, flush, close, set_timeout;
    bool waited_out;
};

static JNIEnv *env_of_thread(void)
{
    JavaVM *vm = (JavaVM *)wgf_core_priv_os_android_vm();
    JNIEnv *env = NULL;
    if (vm == NULL || (*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) return NULL;
    return env;
}

void wgf_net_priv_stream_thread_begin(void)
{
    JavaVM *vm = (JavaVM *)wgf_core_priv_os_android_vm();
    JNIEnv *env = NULL;
    if (vm != NULL) (*vm)->AttachCurrentThread(vm, &env, NULL);
}

void wgf_net_priv_stream_thread_end(void)
{
    JavaVM *vm = (JavaVM *)wgf_core_priv_os_android_vm();
    if (vm != NULL) (*vm)->DetachCurrentThread(vm);
}

/* `plain`, connected, as an encrypted socket whose handshake has passed; NULL with `why`. */
static jobject encrypted(JNIEnv *env, jobject plain, const char *host, int port, char *why, size_t why_size)
{
    jclass factory_class, socket_class, parameters_class;
    jmethodID get_default, create, get_parameters, set_parameters, identify, handshake;
    jobject factory, socket, parameters;
    factory_class = (*env)->FindClass(env, "javax/net/ssl/SSLSocketFactory");
    socket_class = (*env)->FindClass(env, "javax/net/ssl/SSLSocket");
    parameters_class = (*env)->FindClass(env, "javax/net/ssl/SSLParameters");
    if (wgf_net_priv_android_thrown(env, why, why_size)) return NULL;
    get_default = (*env)->GetStaticMethodID(env, factory_class, "getDefault", "()Ljavax/net/SocketFactory;");
    create = (*env)->GetMethodID(env, factory_class, "createSocket",
                                 "(Ljava/net/Socket;Ljava/lang/String;IZ)Ljava/net/Socket;");
    get_parameters = (*env)->GetMethodID(env, socket_class, "getSSLParameters", "()Ljavax/net/ssl/SSLParameters;");
    set_parameters = (*env)->GetMethodID(env, socket_class, "setSSLParameters", "(Ljavax/net/ssl/SSLParameters;)V");
    handshake = (*env)->GetMethodID(env, socket_class, "startHandshake", "()V");
    identify =
        (*env)->GetMethodID(env, parameters_class, "setEndpointIdentificationAlgorithm", "(Ljava/lang/String;)V");
    if (wgf_net_priv_android_thrown(env, why, why_size)) return NULL;
    factory = (*env)->CallStaticObjectMethod(env, factory_class, get_default);
    if (wgf_net_priv_android_thrown(env, why, why_size) || factory == NULL) return NULL;
    socket = (*env)->CallObjectMethod(env, factory, create, plain, (*env)->NewStringUTF(env, host), (jint)port,
                                      JNI_TRUE);
    if (wgf_net_priv_android_thrown(env, why, why_size) || socket == NULL) return NULL;
    parameters = (*env)->CallObjectMethod(env, socket, get_parameters);
    if (wgf_net_priv_android_thrown(env, why, why_size) || parameters == NULL) return NULL;
    (*env)->CallVoidMethod(env, parameters, identify, (*env)->NewStringUTF(env, "HTTPS"));
    if (wgf_net_priv_android_thrown(env, why, why_size)) return NULL;
    (*env)->CallVoidMethod(env, socket, set_parameters, parameters);
    if (wgf_net_priv_android_thrown(env, why, why_size)) return NULL;
    (*env)->CallVoidMethod(env, socket, handshake); /* the host's certificate, and whose it is */
    return wgf_net_priv_android_thrown(env, why, why_size) ? NULL : socket;
}

static bool open_in_frame(JNIEnv *env, wgf_net_priv_stream_t *stream, const char *host, int port, bool secure,
                          char *why, size_t why_size)
{
    jclass socket_class, address_class, input_class, output_class;
    jmethodID socket_new, address_new, connect, set_timeout, set_no_delay, get_input, get_output;
    jobject plain, socket, address, input, output;
    jbyteArray in;
    char ignored[8];
    socket_class = (*env)->FindClass(env, "java/net/Socket");
    address_class = (*env)->FindClass(env, "java/net/InetSocketAddress");
    input_class = (*env)->FindClass(env, "java/io/InputStream");
    output_class = (*env)->FindClass(env, "java/io/OutputStream");
    if (wgf_net_priv_android_thrown(env, why, why_size)) return false;
    socket_new = (*env)->GetMethodID(env, socket_class, "<init>", "()V");
    address_new = (*env)->GetMethodID(env, address_class, "<init>", "(Ljava/lang/String;I)V");
    connect = (*env)->GetMethodID(env, socket_class, "connect", "(Ljava/net/SocketAddress;I)V");
    set_timeout = (*env)->GetMethodID(env, socket_class, "setSoTimeout", "(I)V");
    set_no_delay = (*env)->GetMethodID(env, socket_class, "setTcpNoDelay", "(Z)V");
    get_input = (*env)->GetMethodID(env, socket_class, "getInputStream", "()Ljava/io/InputStream;");
    get_output = (*env)->GetMethodID(env, socket_class, "getOutputStream", "()Ljava/io/OutputStream;");
    stream->close = (*env)->GetMethodID(env, socket_class, "close", "()V");
    stream->read = (*env)->GetMethodID(env, input_class, "read", "([BII)I");
    stream->write = (*env)->GetMethodID(env, output_class, "write", "([B)V");
    stream->flush = (*env)->GetMethodID(env, output_class, "flush", "()V");
    if (wgf_net_priv_android_thrown(env, why, why_size)) return false;

    plain = (*env)->NewObject(env, socket_class, socket_new);
    if (wgf_net_priv_android_thrown(env, why, why_size) || plain == NULL) return false;
    address = (*env)->NewObject(env, address_class, address_new, (*env)->NewStringUTF(env, host), (jint)port);
    if (wgf_net_priv_android_thrown(env, why, why_size) || address == NULL) return false;
    (*env)->CallVoidMethod(env, plain, connect, address, (jint)CONNECT_MS);
    if (wgf_net_priv_android_thrown(env, why, why_size)) return false;
    (*env)->CallVoidMethod(env, plain, set_no_delay, JNI_TRUE); /* a message goes as it is sent */
    if (!(*env)->ExceptionCheck(env)) (*env)->CallVoidMethod(env, plain, set_timeout, (jint)CONNECT_MS);
    wgf_net_priv_android_thrown(env, ignored, sizeof(ignored));
    socket = secure ? encrypted(env, plain, host, port, why, why_size) : plain;
    if (socket == NULL) {
        (*env)->CallVoidMethod(env, plain, stream->close);
        wgf_net_priv_android_thrown(env, ignored, sizeof(ignored));
        return false;
    }
    (*env)->CallVoidMethod(env, socket, set_timeout, (jint)0); /* a read waits as long as a message takes */
    stream->set_timeout = set_timeout;
    input = (*env)->ExceptionCheck(env) ? NULL : (*env)->CallObjectMethod(env, socket, get_input);
    output = (*env)->ExceptionCheck(env) ? NULL : (*env)->CallObjectMethod(env, socket, get_output);
    in = (*env)->ExceptionCheck(env) ? NULL : (*env)->NewByteArray(env, stream->in_size);
    if (!wgf_net_priv_android_thrown(env, why, why_size) && input != NULL && output != NULL && in != NULL) {
        stream->socket = (*env)->NewGlobalRef(env, socket);
        stream->input = (*env)->NewGlobalRef(env, input);
        stream->output = (*env)->NewGlobalRef(env, output);
        stream->in = (jbyteArray)(*env)->NewGlobalRef(env, in);
    }
    if (stream->socket != NULL && stream->input != NULL && stream->output != NULL && stream->in != NULL) return true;
    (*env)->CallVoidMethod(env, socket, stream->close);
    wgf_net_priv_android_thrown(env, ignored, sizeof(ignored));
    return false;
}

static void free_references(JNIEnv *env, wgf_net_priv_stream_t *stream)
{
    if (stream->socket != NULL) (*env)->DeleteGlobalRef(env, stream->socket);
    if (stream->input != NULL) (*env)->DeleteGlobalRef(env, stream->input);
    if (stream->output != NULL) (*env)->DeleteGlobalRef(env, stream->output);
    if (stream->in != NULL) (*env)->DeleteGlobalRef(env, stream->in);
}

wgf_net_priv_stream_t *wgf_net_priv_stream_open(const char *host, int port, bool secure, char *why, size_t why_size)
{
    JNIEnv *env = env_of_thread();
    wgf_net_priv_stream_t *stream;
    bool ok;
    if (env == NULL) {
        wgf_core_priv_format(why, why_size, "a program without an activity doesn't have Android's network");
        return NULL;
    }
    stream = (wgf_net_priv_stream_t *)calloc(1, sizeof(*stream));
    if (stream == NULL) return NULL;
    stream->in_size = 16 * 1024;
    if ((*env)->PushLocalFrame(env, 48) != 0) {
        wgf_net_priv_android_thrown(env, why, why_size);
        free(stream);
        return NULL;
    }
    ok = open_in_frame(env, stream, host, port, secure, why, why_size);
    (*env)->PopLocalFrame(env, NULL);
    if (ok) return stream;
    free_references(env, stream);
    free(stream);
    return NULL;
}

size_t wgf_net_priv_stream_read(wgf_net_priv_stream_t *stream, unsigned char *out, size_t size)
{
    JNIEnv *env = env_of_thread();
    char thrown[256];
    const jint most = size < (size_t)stream->in_size ? (jint)size : stream->in_size;
    jint got;
    stream->waited_out = false;
    if (env == NULL) return 0;
    got = (*env)->CallIntMethod(env, stream->input, stream->read, stream->in, (jint)0, most);
    if (wgf_net_priv_android_thrown(env, thrown, sizeof(thrown))) { /* its socket's timeout: SocketTimeoutException */
        stream->waited_out = strstr(thrown, "SocketTimeoutException") != NULL;
        return 0;
    }
    if (got <= 0) return 0;
    (*env)->GetByteArrayRegion(env, stream->in, 0, got, (jbyte *)out);
    return (size_t)got;
}

void wgf_net_priv_stream_set_wait(wgf_net_priv_stream_t *stream, int ms)
{
    JNIEnv *env = env_of_thread();
    char ignored[8];
    if (env == NULL) return;
    /* a read waiting longer throws SocketTimeoutException, which reads as its end */
    (*env)->CallVoidMethod(env, stream->socket, stream->set_timeout, (jint)(ms > 0 ? ms : 0));
    wgf_net_priv_android_thrown(env, ignored, sizeof(ignored));
}

bool wgf_net_priv_stream_waited_out(const wgf_net_priv_stream_t *stream)
{
    return stream->waited_out;
}

bool wgf_net_priv_stream_write(wgf_net_priv_stream_t *stream, const unsigned char *data, size_t size)
{
    JNIEnv *env = env_of_thread();
    char ignored[8];
    jbyteArray bytes = env != NULL && size <= INT32_MAX ? (*env)->NewByteArray(env, (jsize)size) : NULL;
    if (bytes == NULL) {
        if (env != NULL) wgf_net_priv_android_thrown(env, ignored, sizeof(ignored));
        return false;
    }
    (*env)->SetByteArrayRegion(env, bytes, 0, (jsize)size, (const jbyte *)data);
    (*env)->CallVoidMethod(env, stream->output, stream->write, bytes);
    if (!(*env)->ExceptionCheck(env)) (*env)->CallVoidMethod(env, stream->output, stream->flush);
    (*env)->DeleteLocalRef(env, bytes);
    return !wgf_net_priv_android_thrown(env, ignored, sizeof(ignored));
}

void wgf_net_priv_stream_stop(wgf_net_priv_stream_t *stream)
{
    JNIEnv *env = env_of_thread();
    char ignored[8];
    if (env == NULL) return;
    (*env)->CallVoidMethod(env, stream->socket, stream->close); /* a read waiting on it throws */
    wgf_net_priv_android_thrown(env, ignored, sizeof(ignored));
}

void wgf_net_priv_stream_close(wgf_net_priv_stream_t *stream)
{
    JNIEnv *env = env_of_thread();
    wgf_net_priv_stream_stop(stream);
    if (env != NULL) free_references(env, stream);
    free(stream);
}
