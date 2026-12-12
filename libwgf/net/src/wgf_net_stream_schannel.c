#include "wgf_net_stream_priv.h"

#include <stdlib.h>
#include <string.h>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#define SECURITY_WIN32
#define SCHANNEL_USE_BLACKLISTS /* SCH_CREDENTIALS */
#include <subauth.h>
#include <schannel.h>
#include <security.h>

#include "wgf_core_format_priv.h"
#include "wgf_core_thread_priv.h"

/* A stream on Windows: a Winsock connection, encrypted by Schannel where it is secure, the host's
 * certificate checked against the system's roots and the host's name. WinHTTP's own WebSockets
 * aren't used: Wine's (Proton 11) loses the connection at a ping with data, and doesn't check the
 * answer's key. The socket doesn't block, and each wait on it is short, so a stream that is stopped
 * is seen to be. One thread reads and another writes: Schannel's calls on the context are made under
 * a lock, and the waiting outside it. */

#define WAIT_MS 250
#define CONNECT_MS 15000
#define IN_SIZE (64 * 1024) /* received and not yet decrypted: a record, or the host's handshake */

struct wgf_net_priv_stream_t {
    SOCKET socket;
    volatile LONG stopped;
    int wait_ms; /* the reading thread's: a read's longest wait, 0 none */
    bool waited_out;
    bool secure;
    wchar_t *host; /* the certificate's name, and the handshake's */
    CredHandle credentials;
    CtxtHandle context;
    bool has_credentials, has_context;
    SecPkgContext_StreamSizes sizes;
    wgf_core_priv_mutex_t context_lock; /* over Schannel's calls on the context */
    wgf_core_priv_mutex_t send_lock;    /* over the socket's sends, so records aren't interleaved */
    unsigned char *in;                  /* [0, in_end) received; its last `extra` not yet decrypted */
    size_t in_end, extra;
    unsigned char *plain; /* decrypted and not yet read, inside `in` */
    size_t plain_size;
    unsigned char *out; /* a record, encrypted */
};

static const ULONG REQUESTS = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY |
                              ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM | ISC_REQ_USE_SUPPLIED_CREDS;

static bool stopped(const wgf_net_priv_stream_t *stream)
{
    return stream->stopped != 0;
}

static void wait_for(const wgf_net_priv_stream_t *stream, bool reading, long ms)
{
    fd_set set;
    struct timeval wait;
    FD_ZERO(&set);
    FD_SET(stream->socket, &set);
    wait.tv_sec = ms / 1000;
    wait.tv_usec = (ms % 1000) * 1000;
    select(0, reading ? &set : NULL, reading ? NULL : &set, NULL, &wait);
}

/* Up to `size` bytes from the socket, once there are some: how many, or 0 once it has ended. */
static size_t receive(wgf_net_priv_stream_t *stream, unsigned char *out, size_t size)
{
    const ULONGLONG until = GetTickCount64() + (ULONGLONG)stream->wait_ms;
    stream->waited_out = false;
    while (!stopped(stream)) {
        const int got = recv(stream->socket, (char *)out, size > INT_MAX ? INT_MAX : (int)size, 0);
        if (got > 0) return (size_t)got;
        if (got == 0 || WSAGetLastError() != WSAEWOULDBLOCK) return 0;
        if (stream->wait_ms > 0 && GetTickCount64() >= until) {
            stream->waited_out = true;
            return 0;
        }
        wait_for(stream, true, WAIT_MS);
    }
    return 0;
}

static bool send_all(wgf_net_priv_stream_t *stream, const unsigned char *data, size_t size)
{
    bool ok = true;
    wgf_core_priv_mutex_lock(&stream->send_lock);
    while (ok && size > 0) {
        const int count = size > INT_MAX ? INT_MAX : (int)size;
        const int sent = stopped(stream) ? -1 : send(stream->socket, (const char *)data, count, 0);
        if (sent > 0) {
            data += sent;
            size -= (size_t)sent;
        } else if (sent < 0 && !stopped(stream) && WSAGetLastError() == WSAEWOULDBLOCK) {
            wait_for(stream, false, WAIT_MS);
        } else {
            ok = false;
        }
    }
    wgf_core_priv_mutex_unlock(&stream->send_lock);
    return ok;
}

/* ---- the connection ---------------------------------------------------------------------- */

static bool connected(SOCKET socket, const struct addrinfo *address)
{
    u_long on = 1;
    fd_set set, failed;
    struct timeval wait;
    int error = 0, error_size = sizeof(error);
    if (ioctlsocket(socket, FIONBIO, &on) != 0) return false;
    if (connect(socket, address->ai_addr, (int)address->ai_addrlen) == 0) return true;
    if (WSAGetLastError() != WSAEWOULDBLOCK) return false;
    FD_ZERO(&set);
    FD_SET(socket, &set);
    FD_ZERO(&failed);
    FD_SET(socket, &failed);
    wait.tv_sec = CONNECT_MS / 1000;
    wait.tv_usec = 0;
    if (select(0, NULL, &set, &failed, &wait) != 1 || !FD_ISSET(socket, &set)) return false;
    return getsockopt(socket, SOL_SOCKET, SO_ERROR, (char *)&error, &error_size) == 0 && error == 0;
}

static SOCKET connect_to(const char *host, int port, char *why, size_t why_size)
{
    struct addrinfo hints, *found = NULL, *address;
    SOCKET socket_at = INVALID_SOCKET;
    char service[16];
    int code;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    wgf_core_priv_format(service, sizeof(service), "%d", port);
    code = getaddrinfo(host, service, &hints, &found);
    if (code != 0) {
        wgf_core_priv_format(why, why_size, "%s wasn't found (Winsock error %d)", host, code);
        return INVALID_SOCKET;
    }
    for (address = found; address != NULL && socket_at == INVALID_SOCKET; address = address->ai_next) {
        socket_at = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (socket_at != INVALID_SOCKET && !connected(socket_at, address)) {
            code = WSAGetLastError();
            closesocket(socket_at);
            socket_at = INVALID_SOCKET;
        }
    }
    freeaddrinfo(found);
    if (socket_at == INVALID_SOCKET) {
        wgf_core_priv_format(why, why_size, "%s:%d couldn't be connected to (Winsock error %d)", host, port, code);
    } else {
        const BOOL on = TRUE; /* a frame sent at once, as libcurl's are */
        setsockopt(socket_at, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof(on));
    }
    return socket_at;
}

/* ---- Schannel ---------------------------------------------------------------------------- */

static bool credentials(wgf_net_priv_stream_t *stream)
{
    static wchar_t package[] = UNISP_NAME_W;
    /* the certificate is checked here (trusted), the same on Windows and under Wine */
    const DWORD flags = SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS | SCH_USE_STRONG_CRYPTO;
    SCH_CREDENTIALS current; /* TLS 1.3 where the system has it */
    SCHANNEL_CRED older;
    memset(&current, 0, sizeof(current));
    current.dwVersion = SCH_CREDENTIALS_VERSION;
    current.dwFlags = flags;
    if (AcquireCredentialsHandleW(NULL, package, SECPKG_CRED_OUTBOUND, NULL, &current, NULL, NULL,
                                  &stream->credentials, NULL) == SEC_E_OK) {
        return stream->has_credentials = true;
    }
    memset(&older, 0, sizeof(older));
    older.dwVersion = SCHANNEL_CRED_VERSION;
    older.dwFlags = flags;
    return stream->has_credentials = AcquireCredentialsHandleW(NULL, package, SECPKG_CRED_OUTBOUND, NULL, &older, NULL,
                                                               NULL, &stream->credentials, NULL) == SEC_E_OK;
}

/* More of the host's bytes, after what is in `in`. */
static bool receive_more(wgf_net_priv_stream_t *stream)
{
    const size_t room = IN_SIZE - stream->in_end;
    const size_t got = room > 0 ? receive(stream, stream->in + stream->in_end, room) : 0;
    stream->in_end += got;
    return got > 0;
}

/* The handshake, until the context is made: from its start, or from the host's message in `in`
 * (TLS 1.3's after the handshake, a ticket, which DecryptMessage hands back). */
static bool handshake(wgf_net_priv_stream_t *stream, bool start, char *why, size_t why_size)
{
    for (;;) {
        SecBuffer inputs[2], outputs[1];
        SecBufferDesc input_list, output_list;
        ULONG got_flags = 0;
        SECURITY_STATUS status;
        inputs[0].BufferType = SECBUFFER_TOKEN;
        inputs[0].pvBuffer = stream->in;
        inputs[0].cbBuffer = (unsigned long)stream->in_end;
        inputs[1].BufferType = SECBUFFER_EMPTY;
        inputs[1].pvBuffer = NULL;
        inputs[1].cbBuffer = 0;
        input_list.ulVersion = SECBUFFER_VERSION;
        input_list.cBuffers = 2;
        input_list.pBuffers = inputs;
        outputs[0].BufferType = SECBUFFER_TOKEN;
        outputs[0].pvBuffer = NULL;
        outputs[0].cbBuffer = 0;
        output_list.ulVersion = SECBUFFER_VERSION;
        output_list.cBuffers = 1;
        output_list.pBuffers = outputs;
        status = InitializeSecurityContextW(&stream->credentials, start ? NULL : &stream->context, stream->host,
                                            REQUESTS, 0, 0, start ? NULL : &input_list, 0,
                                            start ? &stream->context : NULL, &output_list, &got_flags, NULL);
        if (start) stream->has_context = status == SEC_E_OK || status == SEC_I_CONTINUE_NEEDED;
        start = false;
        if (outputs[0].pvBuffer != NULL) {
            const bool sent = outputs[0].cbBuffer == 0 ||
                              send_all(stream, (const unsigned char *)outputs[0].pvBuffer, outputs[0].cbBuffer);
            FreeContextBuffer(outputs[0].pvBuffer);
            if (!sent) {
                wgf_core_priv_format(why, why_size, "the connection was lost in its handshake");
                return false;
            }
        }
        if (status == SEC_E_INCOMPLETE_MESSAGE) {
            if (receive_more(stream)) continue;
            wgf_core_priv_format(why, why_size, "the connection was lost in its handshake");
            return false;
        }
        if (inputs[1].BufferType == SECBUFFER_EXTRA) { /* the host's next, already received */
            memmove(stream->in, stream->in + stream->in_end - inputs[1].cbBuffer, inputs[1].cbBuffer);
            stream->in_end = inputs[1].cbBuffer;
        } else {
            stream->in_end = 0;
        }
        if (status == SEC_E_OK) return true;
        if (status != SEC_I_CONTINUE_NEEDED) {
            wgf_core_priv_format(why, why_size, "the secure connection wasn't made (Schannel error 0x%08lx)",
                                 (unsigned long)status);
            return false;
        }
        if (stream->in_end == 0 && !receive_more(stream)) {
            wgf_core_priv_format(why, why_size, "the connection was lost in its handshake");
            return false;
        }
    }
}

/* Whether the host's certificate chains to a root the system trusts, and is for the host. */
static bool trusted(wgf_net_priv_stream_t *stream, char *why, size_t why_size)
{
    static char server[] = szOID_PKIX_KP_SERVER_AUTH;
    LPSTR usages[1];
    PCCERT_CONTEXT certificate = NULL;
    PCCERT_CHAIN_CONTEXT chain = NULL;
    CERT_CHAIN_PARA request;
    SSL_EXTRA_CERT_CHAIN_POLICY_PARA ssl;
    CERT_CHAIN_POLICY_PARA policy;
    CERT_CHAIN_POLICY_STATUS outcome;
    DWORD error = 0;
    usages[0] = server;
    if (QueryContextAttributesW(&stream->context, SECPKG_ATTR_REMOTE_CERT_CONTEXT, (void *)&certificate) != SEC_E_OK ||
        certificate == NULL) {
        wgf_core_priv_format(why, why_size, "the host didn't present a certificate");
        return false;
    }
    memset(&request, 0, sizeof(request));
    request.cbSize = sizeof(request);
    request.RequestedUsage.dwType = USAGE_MATCH_TYPE_OR;
    request.RequestedUsage.Usage.cUsageIdentifier = 1;
    request.RequestedUsage.Usage.rgpszUsageIdentifier = usages;
    if (!CertGetCertificateChain(NULL, certificate, NULL, certificate->hCertStore, &request, 0, NULL, &chain)) {
        error = GetLastError();
    } else {
        memset(&ssl, 0, sizeof(ssl));
        ssl.cbStruct = sizeof(ssl);
        ssl.dwAuthType = AUTHTYPE_SERVER;
        ssl.pwszServerName = stream->host;
        memset(&policy, 0, sizeof(policy));
        policy.cbSize = sizeof(policy);
        policy.pvExtraPolicyPara = &ssl;
        memset(&outcome, 0, sizeof(outcome));
        outcome.cbSize = sizeof(outcome);
        error = CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &policy, &outcome) ? outcome.dwError
                                                                                                  : GetLastError();
        CertFreeCertificateChain(chain);
    }
    CertFreeCertificateContext(certificate);
    if (error == 0) return true;
    switch ((unsigned long)error) {
    case (unsigned long)CERT_E_EXPIRED:
        wgf_core_priv_format(why, why_size, "the host's certificate has expired");
        break;
    case (unsigned long)CERT_E_CN_NO_MATCH:
        wgf_core_priv_format(why, why_size, "the host's certificate is for another host");
        break;
    case (unsigned long)CERT_E_UNTRUSTEDROOT:
    case (unsigned long)CERT_E_CHAINING:
        wgf_core_priv_format(why, why_size, "the host's certificate isn't trusted");
        break;
    default:
        wgf_core_priv_format(why, why_size, "the host's certificate wasn't accepted (error 0x%08lx)",
                             (unsigned long)error);
    }
    return false;
}

static bool secured(wgf_net_priv_stream_t *stream, const char *host, char *why, size_t why_size)
{
    const int count = MultiByteToWideChar(CP_UTF8, 0, host, -1, NULL, 0);
    stream->host = count > 0 ? (wchar_t *)malloc(sizeof(wchar_t) * (size_t)count) : NULL;
    stream->in = (unsigned char *)malloc(IN_SIZE);
    if (stream->host == NULL || stream->in == NULL) {
        wgf_core_priv_format(why, why_size, "the secure connection wasn't made (out of memory)");
        return false;
    }
    MultiByteToWideChar(CP_UTF8, 0, host, -1, stream->host, count);
    if (!credentials(stream)) {
        wgf_core_priv_format(why, why_size, "Schannel couldn't start a secure connection");
        return false;
    }
    if (!handshake(stream, true, why, why_size) || !trusted(stream, why, why_size)) return false;
    if (QueryContextAttributesW(&stream->context, SECPKG_ATTR_STREAM_SIZES, &stream->sizes) != SEC_E_OK) {
        wgf_core_priv_format(why, why_size, "the secure connection wasn't made (its sizes)");
        return false;
    }
    stream->out = (unsigned char *)malloc(stream->sizes.cbHeader + stream->sizes.cbMaximumMessage +
                                          stream->sizes.cbTrailer);
    stream->extra = stream->in_end; /* the host's first records may have come with its handshake */
    if (stream->out == NULL) wgf_core_priv_format(why, why_size, "the secure connection wasn't made (out of memory)");
    return stream->out != NULL;
}

/* ---- the stream -------------------------------------------------------------------------- */

wgf_net_priv_stream_t *wgf_net_priv_stream_open(const char *host, int port, bool secure, char *why, size_t why_size)
{
    WSADATA winsock;
    wgf_net_priv_stream_t *stream;
    if (WSAStartup(MAKEWORD(2, 2), &winsock) != 0) {
        wgf_core_priv_format(why, why_size, "Winsock didn't start");
        return NULL;
    }
    stream = (wgf_net_priv_stream_t *)calloc(1, sizeof(*stream));
    if (stream == NULL) {
        wgf_core_priv_format(why, why_size, "out of memory");
        WSACleanup();
        return NULL;
    }
    wgf_core_priv_mutex_init(&stream->context_lock);
    wgf_core_priv_mutex_init(&stream->send_lock);
    stream->secure = secure;
    stream->socket = connect_to(host, port, why, why_size);
    if (stream->socket == INVALID_SOCKET || (secure && !secured(stream, host, why, why_size))) {
        wgf_net_priv_stream_close(stream);
        return NULL;
    }
    return stream;
}

/* Drops what was decrypted and read, keeping what wasn't yet decrypted. */
static void keep_extra(wgf_net_priv_stream_t *stream)
{
    memmove(stream->in, stream->in + stream->in_end - stream->extra, stream->extra);
    stream->in_end = stream->extra;
    stream->extra = 0;
}

size_t wgf_net_priv_stream_read(wgf_net_priv_stream_t *stream, unsigned char *out, size_t size)
{
    if (!stream->secure) return receive(stream, out, size);
    for (;;) {
        if (stream->plain_size > 0) {
            const size_t count = size < stream->plain_size ? size : stream->plain_size;
            memcpy(out, stream->plain, count);
            stream->plain += count;
            stream->plain_size -= count;
            if (stream->plain_size == 0) keep_extra(stream);
            return count;
        }
        if (stream->in_end > 0) {
            SecBuffer buffers[4];
            SecBufferDesc list;
            SECURITY_STATUS status;
            int i;
            buffers[0].BufferType = SECBUFFER_DATA;
            buffers[0].pvBuffer = stream->in;
            buffers[0].cbBuffer = (unsigned long)stream->in_end;
            for (i = 1; i < 4; i++) {
                buffers[i].BufferType = SECBUFFER_EMPTY;
                buffers[i].pvBuffer = NULL;
                buffers[i].cbBuffer = 0;
            }
            list.ulVersion = SECBUFFER_VERSION;
            list.cBuffers = 4;
            list.pBuffers = buffers;
            wgf_core_priv_mutex_lock(&stream->context_lock);
            status = DecryptMessage(&stream->context, &list, 0, NULL);
            if (status == SEC_E_OK || status == SEC_I_RENEGOTIATE) {
                stream->extra = 0;
                for (i = 1; i < 4; i++) {
                    if (buffers[i].BufferType == SECBUFFER_DATA) {
                        stream->plain = (unsigned char *)buffers[i].pvBuffer;
                        stream->plain_size = buffers[i].cbBuffer;
                    } else if (buffers[i].BufferType == SECBUFFER_EXTRA) {
                        stream->extra = buffers[i].cbBuffer;
                    }
                }
            }
            if (status == SEC_I_RENEGOTIATE) { /* the host's message, handed to the handshake */
                char why[8];
                stream->plain_size = 0;
                keep_extra(stream);
                if (!handshake(stream, false, why, sizeof(why))) status = SEC_E_INTERNAL_ERROR;
                stream->extra = stream->in_end; /* what came after the host's message: kept */
            }
            wgf_core_priv_mutex_unlock(&stream->context_lock);
            if (status == SEC_E_OK || status == SEC_I_RENEGOTIATE) {
                if (stream->plain_size == 0) keep_extra(stream);
                continue;
            }
            if (status != SEC_E_INCOMPLETE_MESSAGE) return 0; /* its end (SEC_I_CONTEXT_EXPIRED), or broken */
        }
        if (!receive_more(stream)) return 0;
    }
}

bool wgf_net_priv_stream_write(wgf_net_priv_stream_t *stream, const unsigned char *data, size_t size)
{
    if (!stream->secure) return send_all(stream, data, size);
    while (size > 0) {
        const size_t count = size < stream->sizes.cbMaximumMessage ? size : stream->sizes.cbMaximumMessage;
        SecBuffer buffers[4];
        SecBufferDesc list;
        SECURITY_STATUS status;
        buffers[0].BufferType = SECBUFFER_STREAM_HEADER;
        buffers[0].pvBuffer = stream->out;
        buffers[0].cbBuffer = stream->sizes.cbHeader;
        buffers[1].BufferType = SECBUFFER_DATA;
        buffers[1].pvBuffer = stream->out + stream->sizes.cbHeader;
        buffers[1].cbBuffer = (unsigned long)count;
        buffers[2].BufferType = SECBUFFER_STREAM_TRAILER;
        buffers[2].pvBuffer = stream->out + stream->sizes.cbHeader + count;
        buffers[2].cbBuffer = stream->sizes.cbTrailer;
        buffers[3].BufferType = SECBUFFER_EMPTY;
        buffers[3].pvBuffer = NULL;
        buffers[3].cbBuffer = 0;
        list.ulVersion = SECBUFFER_VERSION;
        list.cBuffers = 4;
        list.pBuffers = buffers;
        memcpy(buffers[1].pvBuffer, data, count);
        wgf_core_priv_mutex_lock(&stream->context_lock);
        status = EncryptMessage(&stream->context, 0, &list, 0);
        wgf_core_priv_mutex_unlock(&stream->context_lock);
        if (status != SEC_E_OK ||
            !send_all(stream, stream->out, buffers[0].cbBuffer + buffers[1].cbBuffer + buffers[2].cbBuffer)) {
            return false;
        }
        data += count;
        size -= count;
    }
    return true;
}

void wgf_net_priv_stream_set_wait(wgf_net_priv_stream_t *stream, int ms)
{
    stream->wait_ms = ms > 0 ? ms : 0;
}

bool wgf_net_priv_stream_waited_out(const wgf_net_priv_stream_t *stream)
{
    return stream->waited_out;
}

void wgf_net_priv_stream_stop(wgf_net_priv_stream_t *stream)
{
    InterlockedExchange(&stream->stopped, 1);
    shutdown(stream->socket, SD_BOTH);
}

void wgf_net_priv_stream_close(wgf_net_priv_stream_t *stream)
{
    if (stream->has_context) DeleteSecurityContext(&stream->context);
    if (stream->has_credentials) FreeCredentialsHandle(&stream->credentials);
    if (stream->socket != INVALID_SOCKET) closesocket(stream->socket);
    wgf_core_priv_mutex_destroy(&stream->context_lock);
    wgf_core_priv_mutex_destroy(&stream->send_lock);
    free(stream->host);
    free(stream->in);
    free(stream->out);
    free(stream);
    WSACleanup();
}

void wgf_net_priv_stream_thread_begin(void)
{
}

void wgf_net_priv_stream_thread_end(void)
{
}

bool wgf_net_priv_stream_random(unsigned char *out, size_t size)
{
    return BCryptGenRandom(NULL, out, (ULONG)size, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}
