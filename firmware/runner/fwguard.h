/*
 * The firmware range on a whole-disk iPod image.
 *
 * A host may replace the media volume, but the firmware is a separate area:
 * APM Apple_MDFW or the MBR type-0 entry at sector 63. This detector is shared
 * by the Linux disk responder and the guest's own IDE write-through path so
 * both enforce the same boundary. It reads the map once; the range it returns
 * is the one the device shipped with, not a range the host just rewrote.
 */
#ifndef PODIUM_FWGUARD_H
#define PODIUM_FWGUARD_H

#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

typedef struct {
    uint64_t start;
    uint64_t blocks;
} fwguard_range;

static uint32_t fwguard_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t fwguard_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Find the firmware partition in an opened disk. A bare media volume has no
 * map and leaves start/blocks zero. */
static void fwguard_detect(int fd, fwguard_range *out) {
    uint8_t b[512], map[512];
    out->start = 0;
    out->blocks = 0;
    if (fd < 0 || pread(fd, b, sizeof b, 0) != (ssize_t)sizeof b) return;
    if (b[0] == 'E' && b[1] == 'R') {
        if (pread(fd, map, sizeof map, 512) != (ssize_t)sizeof map) return;
        if (map[0] != 'P' || map[1] != 'M') return;
        uint32_t n = fwguard_be32(map + 4);
        if (n > 64) n = 64;
        for (uint32_t i = 1; i <= n; i++) {
            uint8_t e[512];
            if (pread(fd, e, sizeof e, (off_t)i * 512) != (ssize_t)sizeof e) return;
            if (memcmp(e + 48, "Apple_MDFW", 10) == 0) {
                out->start = fwguard_be32(e + 8);
                out->blocks = fwguard_be32(e + 12);
                return;
            }
        }
        return;
    }
    if (b[510] != 0x55 || b[511] != 0xAA) return;
    for (int i = 0; i < 4; i++) {
        const uint8_t *e = b + 446 + i * 16;
        if (e[4] == 0) {
            uint32_t start = fwguard_le32(e + 8);
            uint32_t count = fwguard_le32(e + 12);
            if (start && count) {
                out->start = start;
                out->blocks = count;
                return;
            }
        }
    }
}

/* Subtraction-only test: a malformed map or CDB cannot overflow either end
 * and produce a false "no overlap" for the firmware range. */
static int fwguard_overlaps(const fwguard_range *r, uint64_t lba, uint32_t n) {
    if (!r->blocks || !n) return 0;
    if (lba >= r->start) return lba - r->start < r->blocks;
    return r->start - lba < n;
}

#endif
