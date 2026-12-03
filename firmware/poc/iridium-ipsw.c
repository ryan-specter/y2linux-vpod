/*
 * iridium-ipsw: make the vPod's guest images from an iPod firmware file.
 *
 * An iPod IPSW is a zip that holds the raw firmware partition of the iPod
 * ("Firmware-<version>"). The partition starts with a header and an image
 * directory: 40-byte "!ATA" entries from 0x1000 on, each naming an image
 * (byte-reversed: "soso" is the iPod software, "crsr" its resources) with
 * its offset (+12) and length (+16). The iPod software image follows a
 * header at its offset: 0x800 bytes on an iPod Video 5.5G partition (laid out
 * for 2048-byte sectors), 0x200 on a 5G one. It begins with ARM branch
 * vectors; an encrypted image (the Classic 6G/7G) does not, and is refused.
 *
 * The vPod presents the firmware partition on a disk of 512-byte sectors,
 * where the iPod software expects one 512-byte header before each image. A
 * 5.5G directory is therefore rewritten: every entry's offset grows by
 * 0x600 and its length shrinks by 0x600, so each image is read from where it
 * really is. A 5G partition is used unchanged.
 *
 * Any IPSW of this layout works, including one whose resources were edited
 * on a computer (a themed firmware): the images are taken as they are.
 *
 * Usage: iridium-ipsw FIRMWARE_FILE OUT_DIR
 * Writes OUT_DIR/osos.bin (the iPod software image) and OUT_DIR/firmware.bin
 * (the partition, converted). Prints "layout 5.5G" or "layout 5G" and the
 * image size. Exit status 0 on success, 1 with a reason on stderr otherwise.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DIRECTORY_FROM 0x1000u      /* the image directory follows the partition header */
#define ENTRY 40u                   /* bytes per "!ATA" directory entry */
#define HEADER_5G 0x200u            /* header before an image, 512-byte layout */
#define HEADER_55G 0x800u           /* header before an image, 2048-byte layout */

/* Little-endian 32-bit word at off. */
static uint32_t le32(const uint8_t *b, size_t off)
{
    return (uint32_t)b[off] | (uint32_t)b[off + 1] << 8 | (uint32_t)b[off + 2] << 16 |
           (uint32_t)b[off + 3] << 24;
}

/* Store a little-endian 32-bit word at off. */
static void put32(uint8_t *b, size_t off, uint32_t v)
{
    b[off] = (uint8_t)v; b[off + 1] = (uint8_t)(v >> 8);
    b[off + 2] = (uint8_t)(v >> 16); b[off + 3] = (uint8_t)(v >> 24);
}

/* 1 when the two words at off are ARM branches (an image's vectors). */
static int has_vectors(const uint8_t *b, size_t len, size_t off)
{
    return off + 8 <= len && le32(b, off) >> 24 == 0xEA && le32(b, off + 4) >> 24 == 0xEA;
}

/* Read a whole file; returns its bytes (malloc) and size in *len. */
static uint8_t *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = n > 0 ? malloc((size_t)n) : NULL;
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    *len = b ? (size_t)n : 0;
    return b;
}

/* Write len bytes to dir/name through a temporary file and a rename. */
static int spill(const char *dir, const char *name, const uint8_t *b, size_t len)
{
    char tmp[520], path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    snprintf(tmp, sizeof tmp, "%s.part", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    int ok = fwrite(b, 1, len, f) == len;
    ok = (fclose(f) == 0) && ok;
    return ok && rename(tmp, path) == 0 ? 0 : -1;
}

int main(int argc, char **argv)
{
    size_t len;
    if (argc != 3) { fprintf(stderr, "usage: iridium-ipsw FIRMWARE_FILE OUT_DIR\n"); return 1; }
    uint8_t *p = slurp(argv[1], &len);
    if (!p) { fprintf(stderr, "iridium-ipsw: cannot read %s: %s\n", argv[1], strerror(errno)); return 1; }

    /* the directory: consecutive "!ATA" entries from the first one */
    size_t first = 0;
    for (size_t i = DIRECTORY_FROM; i + 4 <= len && i < DIRECTORY_FROM + 0x10000; i++)
        if (!memcmp(p + i, "!ATA", 4)) { first = i; break; }
    if (!first) { fprintf(stderr, "iridium-ipsw: This file is not an iPod firmware.\n"); return 1; }
    size_t osos = 0, n = 0;
    for (size_t e = first; e + ENTRY <= len && !memcmp(p + e, "!ATA", 4); e += ENTRY, n++)
        if (!memcmp(p + e + 4, "soso", 4)) osos = e;
    if (!osos) { fprintf(stderr, "iridium-ipsw: This firmware has no iPod software in it.\n"); return 1; }

    uint32_t off = le32(p, osos + 12), size = le32(p, osos + 16);
    uint32_t header;
    if (has_vectors(p, len, (size_t)off + HEADER_55G)) header = HEADER_55G;
    else if (has_vectors(p, len, (size_t)off + HEADER_5G)) header = HEADER_5G;
    else {
        fprintf(stderr, "iridium-ipsw: This iPod software is encrypted (an iPod classic 6G/7G "
                        "firmware), so it cannot run here. Use an iPod Video (5G/5.5G) one.\n");
        return 1;
    }
    if ((size_t)off + header + size > len) { fprintf(stderr, "iridium-ipsw: the image runs past the partition\n"); return 1; }

    if (spill(argv[2], "osos.bin", p + off + header, size) < 0) {
        fprintf(stderr, "iridium-ipsw: cannot write osos.bin: %s\n", strerror(errno));
        return 1;
    }
    if (header == HEADER_55G) {
        uint32_t shift = HEADER_55G - HEADER_5G;
        for (size_t i = 0, e = first; i < n; i++, e += ENTRY) {
            put32(p, e + 12, le32(p, e + 12) + shift);     /* offset */
            put32(p, e + 16, le32(p, e + 16) - shift);     /* length */
        }
    }
    if (spill(argv[2], "firmware.bin", p, len) < 0) {
        fprintf(stderr, "iridium-ipsw: cannot write firmware.bin: %s\n", strerror(errno));
        return 1;
    }
    printf("layout %s\nimage %u bytes\nentries %zu\n", header == HEADER_55G ? "5.5G" : "5G", size, n);
    free(p);
    return 0;
}
