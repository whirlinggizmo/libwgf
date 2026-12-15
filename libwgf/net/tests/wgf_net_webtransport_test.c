#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "wgf_core_os_priv.h"
#include "wgf_core_part_priv.h"
#include "wgf_core_priv.h"
#include "wgf_net_webtransport_priv.h"
#include "wgf_net_echo.h"
#include "wgf_net_quic_priv.h"
#include "wgf_webtransport.h"

/* WebTransport, natively (wgf_webtransport.h), to the echo server's WebTransport half
 * (echo/wgf_net_echo.c, libwtf directly) in this process on 127.0.0.1, pinning its certificate.
 * Datagrams and messages back, messages in order and of each length the framing's size has its
 * own form for; ended by the server, with its code and reason, and by the client, which the
 * server is told of at once; a pin that doesn't match; a server that isn't there; and the calls
 * refused. The framing's integers are RFC 9000's own examples. Skipped (77) without MsQuic.
 * WGF_TEST_ECHO_URL, an echo server's https URL elsewhere (wgf-echo's, on the test certificate),
 * tests against it in place of its own: on Android, which doesn't have a listener, from the phone
 * to another machine (tools/run_adb.py passes it); what requires its own server is left out. */

#define CERT WGF_NET_TEST_DIR "/wgf_net_webtransport_test_cert.pem"
#define KEY WGF_NET_TEST_DIR "/wgf_net_webtransport_test_key.pem"
#define HASH "cf:e5:c7:d9:5b:b5:42:87:1e:c4:ae:96:d3:8a:59:2c:40:6e:95:19:74:ac:a4:86:8b:f7:17:c7:46:78:36:f1"

static int failures;

#define CHECK(x)                                                                                                     \
    do {                                                                                                             \
        if (!(x)) {                                                                                                  \
            printf("FAIL: %s:%d: %s\n", __FILE__, __LINE__, #x);                                                    \
            failures++;                                                                                              \
        }                                                                                                            \
    } while (0)

/* Frames until `done` holds, up to about 10 seconds. */
static bool wait_until(bool (*done)(void *), void *context)
{
    int i;
    for (i = 0; i < 2000; i++) {
        wgf_core_priv_part_update(0.0f);
        if (done(context)) return true;
        wgf_core_priv_os_sleep(0.005);
    }
    return false;
}

static wgf_webtransport_t client;

static bool disconnected_once_more(void *before)
{
    return wgf_net_echo_wt_disconnects() > *(int *)before;
}

static bool client_settled(void *unused)
{
    (void)unused;
    return wgf_webtransport_get_status(client) != WGF_WEBTRANSPORT_STATUS_CONNECTING;
}

static bool has_message(void *session)
{
    return wgf_webtransport_get_message_count(*(wgf_webtransport_t *)session) > 0;
}

static bool has_datagram(void *session)
{
    return wgf_webtransport_get_datagram_count(*(wgf_webtransport_t *)session) > 0;
}

static bool is_closed(void *session)
{
    return wgf_webtransport_get_status(*(wgf_webtransport_t *)session) == WGF_WEBTRANSPORT_STATUS_CLOSED;
}

static bool next_message_is(wgf_webtransport_t session, const unsigned char *data, int size)
{
    return wait_until(has_message, &session) && wgf_webtransport_pop_message(session) &&
           wgf_webtransport_get_data_size(session) == size &&
           (size == 0 || memcmp(wgf_webtransport_get_data(session), data, (size_t)size) == 0) &&
           wgf_webtransport_get_data(session)[size] == '\0';
}

/* The framing alone: RFC 9000's integers (section A.1), and messages split across arrivals. */
static unsigned char *framed_data[4];
static size_t framed_size[4];
static int framed_count;

static void framed(void *context, unsigned char *data, size_t size)
{
    (void)context;
    if (framed_count < 4) {
        framed_data[framed_count] = data;
        framed_size[framed_count++] = size;
    } else {
        free(data);
    }
}

static void framing(void)
{
    static const unsigned char two[] = {0x7b, 0xbd}, four[] = {0x9d, 0x7f, 0x3e, 0x7d};
    unsigned char out[8], stream[16];
    wgf_net_priv_wt_frames_t frames;
    size_t i;
    CHECK(wgf_net_priv_wt_varint(37, out) == 1 && out[0] == 0x25);
    CHECK(wgf_net_priv_wt_varint(15293, out) == 2 && memcmp(out, two, 2) == 0);
    CHECK(wgf_net_priv_wt_varint(494878333, out) == 4 && memcmp(out, four, 4) == 0);
    memset(&frames, 0, sizeof(frames));
    stream[0] = 0x03, memcpy(stream + 1, "abc", 3); /* "abc" */
    stream[4] = 0x40, stream[5] = 0x00;            /* an empty one, its size in two bytes */
    stream[6] = 0x01, stream[7] = 'z';
    for (i = 0; i < 8; i++) CHECK(wgf_net_priv_wt_frames_feed(&frames, stream + i, 1, framed, NULL));
    CHECK(framed_count == 3 && framed_size[0] == 3 && memcmp(framed_data[0], "abc", 4) == 0 && framed_size[1] == 0 &&
          framed_data[1][0] == '\0' && framed_size[2] == 1 && framed_data[2][0] == 'z');
    stream[0] = 0xC0, memset(stream + 1, 0xFF, 7); /* past 16 MB */
    CHECK(!wgf_net_priv_wt_frames_feed(&frames, stream, 8, framed, NULL));
    wgf_net_priv_wt_frames_free(&frames);
    for (i = 0; i < (size_t)framed_count; i++) free(framed_data[i]);
}

int main(void)
{
    static const int sizes[] = {0, 1, 63, 64, 16383, 16384, 300000};
    unsigned char datagram[64], *bytes;
    int other;
    char url[64];
    const char *elsewhere = getenv("WGF_TEST_ECHO_URL");
    int port, i;
    framing();
    wgf_core_priv_init();

    /* refused */
    CHECK(wgf_webtransport_create("http://127.0.0.1:1/", NULL) == 0);
    CHECK(wgf_webtransport_create("https://127.0.0.1:1/#x", NULL) == 0);
    CHECK(wgf_webtransport_create("https://127.0.0.1:1/", "not a hash") == 0);
    CHECK(wgf_webtransport_create("https://127.0.0.1:1/", "cfe5") == 0);
    CHECK(wgf_webtransport_get_status(0) == WGF_WEBTRANSPORT_STATUS_NONE && !wgf_webtransport_destroy(0) &&
          !wgf_webtransport_send_message(0, NULL, 0));

    port = 40000 + (int)(time(NULL) % 20000);
    if (elsewhere != NULL && elsewhere[0] == '\0') elsewhere = NULL;
    if (elsewhere != NULL) {
        snprintf(url, sizeof(url), "%s", elsewhere);
        printf("wgf_net_webtransport_test: against %s\n", url);
    } else if (wgf_net_echo_wt_start(port, CERT, KEY)) {
        snprintf(url, sizeof(url), "https://127.0.0.1:%d/play", port);
    } else {
        printf("wgf_net_webtransport_test: SKIP (an echo server couldn't be started here: %s; "
               "WGF_TEST_ECHO_URL names one elsewhere)\n",
               wgf_net_priv_quic_why()[0] != '\0' ? wgf_net_priv_quic_why() : "the error above says why");
        wgf_core_priv_shutdown();
        return failures == 0 ? 77 : 1;
    }

    /* connected, pinned */
    client = wgf_webtransport_create(url, HASH);
    CHECK(client != 0 && wgf_webtransport_get_status(client) == WGF_WEBTRANSPORT_STATUS_CONNECTING);
    CHECK(!wgf_webtransport_send_message(client, (const unsigned char *)"early", 5) &&
          wgf_webtransport_get_max_datagram_size(client) == 0);
    CHECK(wgf_webtransport_get_stat(client, WGF_NET_STAT_RTT) == WGF_NET_STAT_NONE); /* not OPEN yet */
    CHECK(wait_until(client_settled, NULL) && wgf_webtransport_get_status(client) == WGF_WEBTRANSPORT_STATUS_OPEN);
    if (wgf_webtransport_get_status(client) != WGF_WEBTRANSPORT_STATUS_OPEN) {
        printf("wgf_net_webtransport_test: FAIL (%s)\n", wgf_webtransport_get_close_reason(client));
        return 1;
    }
    CHECK(wgf_webtransport_get_max_datagram_size(client) >= 1000);
    /* its statistics, MsQuic's: a round trip measured in its handshake, packets sent */
    CHECK(wgf_webtransport_get_stat(client, WGF_NET_STAT_RTT) >= 0.0);
    CHECK(wgf_webtransport_get_stat(client, WGF_NET_STAT_RTT_MIN) >= 0.0);
    CHECK(wgf_webtransport_get_stat(client, WGF_NET_STAT_PACKETS_SENT) > 0.0);
    CHECK(wgf_webtransport_get_stat(client, WGF_NET_STAT_BYTES_RECEIVED) > 0.0);

    /* messages back, in order, of each length */
    bytes = (unsigned char *)malloc(300000);
    for (i = 0; i < 300000; i++) bytes[i] = (unsigned char)(i * 7 + 3);
    for (i = 0; i < (int)(sizeof(sizes) / sizeof(sizes[0])); i++) {
        CHECK(wgf_webtransport_send_message(client, bytes, sizes[i]));
    }
    for (i = 0; i < (int)(sizeof(sizes) / sizeof(sizes[0])); i++) CHECK(next_message_is(client, bytes, sizes[i]));
    CHECK(!wgf_webtransport_send_message(client, NULL, 1));
    free(bytes);

    /* datagrams back; on a machine's own address none is lost */
    for (i = 0; i < 64; i++) datagram[i] = (unsigned char)i;
    CHECK(wgf_webtransport_send_datagram(client, datagram, 64));
    CHECK(wait_until(has_datagram, &client) && wgf_webtransport_pop_datagram(client) &&
          wgf_webtransport_get_data_size(client) == 64 &&
          memcmp(wgf_webtransport_get_data(client), datagram, 64) == 0);
    CHECK(!wgf_webtransport_send_datagram(client, datagram, wgf_webtransport_get_max_datagram_size(client) + 1));
    CHECK(!wgf_webtransport_pop_datagram(client) && wgf_webtransport_get_data(client) == NULL &&
          wgf_webtransport_get_data_size(client) == 0);

    /* ended by the server: CLOSED with its code and reason */
    CHECK(wgf_webtransport_send_datagram(client, (const unsigned char *)"close", 5));
    CHECK(wait_until(is_closed, &client) && wgf_webtransport_get_close_code(client) == 7 &&
          strcmp(wgf_webtransport_get_close_reason(client), "bye") == 0);
    CHECK(!wgf_webtransport_send_message(client, (const unsigned char *)"late", 4) &&
          wgf_webtransport_get_max_datagram_size(client) == 0);
    CHECK(wgf_webtransport_destroy(client) && wgf_webtransport_get_status(client) == WGF_WEBTRANSPORT_STATUS_NONE);

    /* ended by the client: the server is told at once (libwtf's server reports the connection's
       close, its code HTTP/3's for 0); a server elsewhere isn't asked */
    client = wgf_webtransport_create(url, HASH);
    CHECK(wait_until(client_settled, NULL) && wgf_webtransport_get_status(client) == WGF_WEBTRANSPORT_STATUS_OPEN);
    other = wgf_net_echo_wt_disconnects();
    CHECK(wgf_webtransport_destroy(client));
    CHECK(elsewhere != NULL || wait_until(disconnected_once_more, &other));

    /* a pin that doesn't match: CLOSED, never OPEN */
    client = wgf_webtransport_create(url, "00000000000000000000000000000000000000000000000000000000000000ff");
    CHECK(wait_until(client_settled, NULL) && wgf_webtransport_get_status(client) == WGF_WEBTRANSPORT_STATUS_CLOSED &&
          wgf_webtransport_get_close_code(client) == -1);
    CHECK(wgf_webtransport_destroy(client));

    /* no server: CLOSED with -1 and why (one elsewhere: a port nothing listens on there) */
    if (elsewhere == NULL) {
        wgf_net_echo_wt_stop();
    } else {
        snprintf(url, sizeof(url), "https://127.0.0.1:%d/play", port);
    }
    client = wgf_webtransport_create(url, HASH);
    CHECK(wait_until(client_settled, NULL) && wgf_webtransport_get_status(client) == WGF_WEBTRANSPORT_STATUS_CLOSED &&
          wgf_webtransport_get_close_code(client) == -1 && wgf_webtransport_get_close_reason(client)[0] != '\0');

    wgf_core_priv_shutdown(); /* the client's left to the part's stop */
    if (failures == 0) printf("wgf_net_webtransport_test: PASS\n");
    return failures == 0 ? 0 : 1;
}
