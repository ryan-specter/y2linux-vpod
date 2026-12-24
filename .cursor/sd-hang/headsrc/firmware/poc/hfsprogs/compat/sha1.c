/* SHA-1 for the HFS+ formatter, so the player does not need libcrypto.
 *
 * Standard FIPS 180-1 SHA-1 over a 64-byte block, streaming, big-endian. It
 * exists because the formatter hashes the clock and system load once per
 * volume to seed the volume UUID, and a static ARM libcrypto is far more than
 * that call needs. Not for anything security-relevant: a volume UUID is an
 * identifier, not a secret.
 */
#include <string.h>
#include "openssl/sha.h"

#define ROL(v, b) (((v) << (b)) | ((v) >> (32 - (b))))

static void sha1_block(SHA_CTX *c, const unsigned char *p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    for (int i = 16; i < 80; i++)
        w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

    uint32_t a = c->h[0], b = c->h[1], d = c->h[2], e = c->h[3], f = c->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t k, t;
        if (i < 20) {
            k = 0x5a827999u;
            t = (b & d) | (~b & e);
        } else if (i < 40) {
            k = 0x6ed9eba1u;
            t = b ^ d ^ e;
        } else if (i < 60) {
            k = 0x8f1bbcdcu;
            t = (b & d) | (b & e) | (d & e);
        } else {
            k = 0xca62c1d6u;
            t = b ^ d ^ e;
        }
        t += ROL(a, 5) + f + k + w[i];
        f = e;
        e = d;
        d = ROL(b, 30);
        b = a;
        a = t;
    }
    c->h[0] += a;
    c->h[1] += b;
    c->h[2] += d;
    c->h[3] += e;
    c->h[4] += f;
}

void SHA1_Init(SHA_CTX *c)
{
    c->h[0] = 0x67452301u;
    c->h[1] = 0xefcdab89u;
    c->h[2] = 0x98badcfeu;
    c->h[3] = 0x10325476u;
    c->h[4] = 0xc3d2e1f0u;
    c->len = 0;
    c->n = 0;
}

void SHA1_Update(SHA_CTX *c, const void *data, size_t len)
{
    const unsigned char *p = data;
    c->len += len;
    if (c->n) {
        size_t take = 64 - c->n;
        if (take > len) take = len;
        memcpy(c->buf + c->n, p, take);
        c->n += take;
        p += take;
        len -= take;
        if (c->n < 64) return;
        sha1_block(c, c->buf);
        c->n = 0;
    }
    while (len >= 64) {
        sha1_block(c, p);
        p += 64;
        len -= 64;
    }
    if (len) {
        memcpy(c->buf, p, len);
        c->n = len;
    }
}

void SHA1_Final(unsigned char *md, SHA_CTX *c)
{
    uint64_t bits = c->len * 8;
    unsigned char pad = 0x80;
    SHA1_Update(c, &pad, 1);
    unsigned char zero = 0;
    while (c->n != 56)
        SHA1_Update(c, &zero, 1);
    unsigned char tail[8];
    for (int i = 0; i < 8; i++)
        tail[i] = (unsigned char)(bits >> (56 - i * 8));
    /* Fed directly, so the length written here cannot count itself. */
    memcpy(c->buf + 56, tail, 8);
    sha1_block(c, c->buf);
    c->n = 0;
    for (int i = 0; i < 5; i++) {
        md[i * 4] = (unsigned char)(c->h[i] >> 24);
        md[i * 4 + 1] = (unsigned char)(c->h[i] >> 16);
        md[i * 4 + 2] = (unsigned char)(c->h[i] >> 8);
        md[i * 4 + 3] = (unsigned char)c->h[i];
    }
}
