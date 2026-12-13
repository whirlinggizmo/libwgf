/* [libwgf] this file replaces libwtf's cert.c, which read certificates with OpenSSL, CryptoAPI, or
 * Security.framework. libwgf links none of them (MsQuic is loaded at run time and carries its own
 * TLS), so a certificate file is read here: DER as it is, or PEM's first CERTIFICATE block
 * decoded from base64; and SHA-256 is computed here (FIPS 180-4). */

#include "cert.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- SHA-256 ------------------------------------------------------------------------ */

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void block(uint32_t h[8], const uint8_t *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, k;
    int i;
    for (i = 0; i < 16; i++) {
        w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    }
    for (i = 16; i < 64; i++) {
        const uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (i = 0; i < 64; i++) {
        const uint32_t t1 = k + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        const uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += k;
}

bool wtf_cert_sha256(const uint8_t *data, size_t length, uint8_t digest[WTF_CERT_SHA256_SIZE])
{
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t tail[128];
    size_t whole = length & ~(size_t)63, rest = length - whole, padded, i;
    const uint64_t bits = (uint64_t)length * 8u;
    if ((data == NULL && length > 0) || digest == NULL) return false;
    for (i = 0; i < whole; i += 64) block(h, data + i);
    memset(tail, 0, sizeof(tail));
    if (rest > 0) memcpy(tail, data + whole, rest);
    tail[rest] = 0x80;
    padded = rest + 9 <= 64 ? 64 : 128;
    for (i = 0; i < 8; i++) tail[padded - 1 - i] = (uint8_t)(bits >> (8 * i));
    for (i = 0; i < padded; i += 64) block(h, tail + i);
    for (i = 0; i < 8; i++) {
        digest[i * 4] = (uint8_t)(h[i] >> 24);
        digest[i * 4 + 1] = (uint8_t)(h[i] >> 16);
        digest[i * 4 + 2] = (uint8_t)(h[i] >> 8);
        digest[i * 4 + 3] = (uint8_t)h[i];
    }
    return true;
}

/* ---- a certificate file ------------------------------------------------------------- */

static int base64_value(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

/* PEM's first CERTIFICATE block, decoded into `out` (at least as large as the text); its size,
 * or 0 for none. */
static size_t pem_certificate(const char *text, uint8_t *out)
{
    static const char begin[] = "-----BEGIN CERTIFICATE-----", end[] = "-----END CERTIFICATE-----";
    const char *at = strstr(text, begin), *stop;
    size_t size = 0;
    uint32_t bits = 0;
    int count = 0;
    if (at == NULL) return 0;
    at += sizeof(begin) - 1;
    stop = strstr(at, end);
    if (stop == NULL) return 0;
    for (; at < stop; at++) {
        const int v = base64_value((unsigned char)*at);
        if (v < 0) continue; /* line breaks, padding */
        bits = bits << 6 | (uint32_t)v;
        if (++count == 4) {
            out[size++] = (uint8_t)(bits >> 16);
            out[size++] = (uint8_t)(bits >> 8);
            out[size++] = (uint8_t)bits;
            bits = 0, count = 0;
        }
    }
    if (count == 3) {
        out[size++] = (uint8_t)(bits >> 10);
        out[size++] = (uint8_t)(bits >> 2);
    } else if (count == 2) {
        out[size++] = (uint8_t)(bits >> 4);
    }
    return size;
}

wtf_result_t wtf_cert_load_der_from_file(const char *path, uint8_t **der, size_t *der_len)
{
    FILE *file;
    long length;
    uint8_t *bytes;
    size_t got;
    if (path == NULL || der == NULL || der_len == NULL) return WTF_ERROR_INVALID_PARAMETER;
    *der = NULL;
    *der_len = 0;
    file = fopen(path, "rb");
    if (file == NULL) return WTF_ERROR_NOT_FOUND;
    if (fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return WTF_ERROR_INVALID_PARAMETER;
    }
    bytes = (uint8_t *)malloc((size_t)length + 1);
    if (bytes == NULL) {
        fclose(file);
        return WTF_ERROR_OUT_OF_MEMORY;
    }
    got = fread(bytes, 1, (size_t)length, file);
    fclose(file);
    if (got != (size_t)length) {
        free(bytes);
        return WTF_ERROR_INVALID_PARAMETER;
    }
    bytes[length] = 0;
    if (bytes[0] != 0x30) { /* not DER's SEQUENCE: PEM */
        uint8_t *decoded = (uint8_t *)malloc((size_t)length);
        const size_t size = decoded != NULL ? pem_certificate((const char *)bytes, decoded) : 0;
        free(bytes);
        if (size == 0) {
            free(decoded);
            return decoded == NULL ? WTF_ERROR_OUT_OF_MEMORY : WTF_ERROR_INVALID_PARAMETER;
        }
        *der = decoded;
        *der_len = size;
        return WTF_SUCCESS;
    }
    *der = bytes;
    *der_len = (size_t)length;
    return WTF_SUCCESS;
}
