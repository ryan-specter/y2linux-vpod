/* The one OpenSSL type the HFS+ formatter uses, without OpenSSL.
 *
 * The formatter seeds the volume's UUID from a SHA-1 of the clock and system
 * load, so its only dependency on libcrypto is SHA-1. A static ARM libcrypto
 * is a large thing to carry onto a player for one hash, so this header and
 * sha1.c supply exactly the three calls it makes, with the same names and
 * shapes. Nothing else in the tree includes this header; it is on the include
 * path only while the formatter is compiled.
 */
#ifndef VPOD_COMPAT_OPENSSL_SHA_H
#define VPOD_COMPAT_OPENSSL_SHA_H

#include <stdint.h>
#include <stddef.h>

/* Streaming SHA-1 state. The layout is private to this header and sha1.c,
 * because the formatter only ever declares a context and passes it back. */
typedef struct {
    uint32_t h[5];          /* chaining value */
    uint64_t len;           /* bytes fed so far */
    unsigned char buf[64];  /* the unfinished block */
    size_t n;               /* bytes in buf */
} SHA_CTX;

void SHA1_Init(SHA_CTX *c);
void SHA1_Update(SHA_CTX *c, const void *data, size_t len);
/* Writes the 20-byte digest and leaves the context usable for a fresh hash
 * only after another SHA1_Init(), as the formatter does. */
void SHA1_Final(unsigned char *md, SHA_CTX *c);

#endif
