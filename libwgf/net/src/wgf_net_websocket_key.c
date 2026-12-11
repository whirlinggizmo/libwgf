#include "wgf_net_websocket_key_priv.h"

#include <stdint.h>
#include <string.h>

#include "wgf_core_format_priv.h"

static uint32_t rotated(uint32_t x, int bits)
{
    return (x << bits) | (x >> (32 - bits));
}

/* SHA-1 (FIPS 180-4) of at most 119 bytes: what the protocol's answer is proved with, not a
 * secret's keeping. */
static void sha1(const unsigned char *data, size_t size, unsigned char out[20])
{
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    unsigned char padded[128] = {0};
    const size_t blocks = size + 9 <= 64 ? 1 : 2;
    const uint64_t bits = (uint64_t)size * 8;
    size_t block;
    int i;
    memcpy(padded, data, size);
    padded[size] = 0x80;
    for (i = 0; i < 8; i++) padded[blocks * 64 - 1 - (size_t)i] = (unsigned char)(bits >> (8 * i));
    for (block = 0; block < blocks; block++) {
        uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (i = 0; i < 16; i++) {
            const unsigned char *p = padded + block * 64 + (size_t)i * 4;
            w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
        }
        for (; i < 80; i++) w[i] = rotated(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        for (i = 0; i < 80; i++) {
            const uint32_t f = i < 20   ? (b & c) | (~b & d)
                               : i < 40 ? b ^ c ^ d
                               : i < 60 ? (b & c) | (b & d) | (c & d)
                                        : b ^ c ^ d;
            const uint32_t k = i < 20 ? 0x5A827999u : i < 40 ? 0x6ED9EBA1u : i < 60 ? 0x8F1BBCDCu : 0xCA62C1D6u;
            const uint32_t t = rotated(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotated(b, 30);
            b = a;
            a = t;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
    }
    for (i = 0; i < 20; i++) out[i] = (unsigned char)(h[i / 4] >> (24 - 8 * (i % 4)));
}

void wgf_net_priv_ws_base64(const unsigned char *data, size_t size, char *out)
{
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t i;
    for (i = 0; i < size; i += 3) {
        const uint32_t three = (uint32_t)data[i] << 16 | (i + 1 < size ? (uint32_t)data[i + 1] << 8 : 0) |
                               (i + 2 < size ? data[i + 2] : 0);
        *out++ = digits[three >> 18];
        *out++ = digits[three >> 12 & 63];
        *out++ = i + 1 < size ? digits[three >> 6 & 63] : '=';
        *out++ = i + 2 < size ? digits[three & 63] : '=';
    }
    *out = '\0';
}

void wgf_net_priv_ws_accept_of(const char *key, char out[32])
{
    char text[96];
    unsigned char hash[20];
    const int size = wgf_core_priv_format(text, sizeof(text), "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);
    sha1((const unsigned char *)text, (size_t)size, hash);
    wgf_net_priv_ws_base64(hash, sizeof(hash), out);
}
