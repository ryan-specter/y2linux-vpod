/*
 * test-rbroot-guest - the guest's view of /.rockbox on a multi-build drive.
 *
 * The runner shows one Rockbox build the folder /.rockbox-<id> on the vPod
 * drive, under the name /.rockbox, while the stock folder keeps its contents
 * under the build's name. This test builds a disk image in the same shape the
 * vPod uses (partition table, FAT32 in partition 2), maps each build through
 * rb_root exactly as the IDE read path does, and checks:
 *
 *   - the stock build maps nothing and sees its own /.rockbox;
 *   - each build sees its own folder at /.rockbox and the stock one under its
 *     own name, so the three builds cannot read each other's settings;
 *   - the mapping survives a sector the guest wrote (the IDE write overlay),
 *     which is the case a swap applied before the overlay loses;
 *   - a build whose folder is absent is reported missing, not mapped onto the
 *     stock folder.
 *
 * mach_disk_read_raw() is provided here, reading the image file, so rb_root.c
 * is exercised as it is built for the runner.
 *
 * Usage:
 *   test-rbroot-guest --make-disk DISK FS     assemble DISK from a FAT32 FS
 *   test-rbroot-guest DISK ROOT EXPECT        EXPECT: stock | fork | missing
 */
#define _GNU_SOURCE
#include "rb_root.h"
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SECTOR 512u
#define PART_LBA 32768u

static int g_fd = -1;

/* rb_root's window on the image: sectors as stored, no exchange. */
int mach_disk_read_raw(uint64_t lba, uint32_t n, uint8_t *buf) {
    ssize_t got;
    size_t len = (size_t)n * SECTOR;

    if (g_fd < 0) return -1;
    got = pread(g_fd, buf, len, (off_t)lba * SECTOR);
    if (got < 0) return -1;
    memset(buf + got, 0, len - (size_t)got);
    return 0;
}

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

/* Assemble a disk image from a FAT32 filesystem: one partition table with the
 * filesystem as partition 2, which is where the vPod keeps the iPod volume. */
static int make_disk(const char *disk, const char *fs) {
    int in, out;
    uint8_t mbr[SECTOR], s[SECTOR];
    ssize_t n;
    uint64_t lba = PART_LBA, total = 0;

    in = open(fs, O_RDONLY);
    if (in < 0) { perror(fs); return 1; }
    out = open(disk, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) { perror(disk); close(in); return 1; }
    while ((n = pread(in, s, SECTOR, (off_t)total * SECTOR)) > 0) total++;
    /* MBR_4K=1: the table counts 4 KiB blocks, as a real Classic's does and
     * as the view a computer is shown does; the bytes stay where they are. */
    uint32_t unit = getenv("MBR_4K") ? 8u : 1u;
    memset(mbr, 0, sizeof mbr);
    mbr[0x1ce + 4] = 0x0b;                      /* partition 2: FAT32, LBA */
    put32(mbr + 0x1ce + 8, PART_LBA / unit);    /* first sector or block */
    put32(mbr + 0x1ce + 12, (uint32_t)(total / unit)); /* count in the same unit */
    mbr[510] = 0x55; mbr[511] = 0xaa;
    if (pwrite(out, mbr, sizeof mbr, 0) != (ssize_t)sizeof mbr) { perror("mbr"); goto fail; }
    for (uint64_t i = 0; i < total; i++) {
        if (pread(in, s, SECTOR, (off_t)i * SECTOR) <= 0) break;
        if (pwrite(out, s, SECTOR, (off_t)(lba + i) * SECTOR) != (ssize_t)SECTOR) { perror("copy"); goto fail; }
    }
    close(in);
    if (close(out) != 0) { perror("close"); return 1; }
    return 0;
fail:
    close(in);
    close(out);
    return 1;
}

/* The FAT32 volume of the image: where the root folder is. */
struct volume { uint64_t fat, data; uint32_t spc, root; };

static int volume(struct volume *v) {
    uint8_t s[SECTOR];
    const uint8_t *p;

    if (mach_disk_read_raw(0, 1, s) || le16(s + 510) != 0xaa55) return -1;
    p = s + 446 + 16;
    if (p[4] != 0x0b && p[4] != 0x0c) return -1;
    uint64_t base = le16(p + 8) | (uint64_t)(le16(p + 10) << 16);
    uint32_t bps = 0;
    for (unsigned unit = 1; unit <= 8 && !bps; unit *= 8) {
        if (mach_disk_read_raw(base * unit, 1, s)) return -1;
        bps = le16(s + 11);
        if (bps == 512 || bps == 4096) base *= unit;
        else bps = 0;
    }
    if (!bps) return -1;
    uint32_t unit = bps / SECTOR;
    v->spc = (uint32_t)s[13] * unit;
    v->fat = base + (uint64_t)le16(s + 14) * unit;
    v->data = v->fat + (uint64_t)s[16] *
        (le16(s + 36) | (uint32_t)le16(s + 38) << 16) * unit;
    v->root = le16(s + 44) | (uint32_t)le16(s + 46) << 16;
    return 0;
}

/* The start cluster of the folder with long name want in a root folder image,
 * 0 when it is not there. Names here are ASCII, so the assembly is direct. */
static uint32_t find_folder(const uint8_t *dir, const char *want) {
    char lfn[260] = "";
    for (unsigned i = 0; i + 32 <= SECTOR; i += 32) {
        const uint8_t *e = dir + i;
        if (e[0] == 0) break;
        if (e[0] == 0xe5) { lfn[0] = 0; continue; }
        if (e[11] == 0x0f) {
            static const int at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
            int seq = (e[0] & 0x1f) - 1;
            if (seq < 0 || seq > 19) continue;
            if (e[0] & 0x40) memset(lfn, 0, sizeof lfn);
            for (int j = 0; j < 13; j++) {
                uint32_t ch = le16(e + at[j]);
                if (ch && ch != 0xffff) lfn[seq * 13 + j] = ch < 128 ? (char)ch : '?';
            }
            continue;
        }
        if ((e[11] & 0x10) && !strcasecmp(lfn, want))
            return (uint32_t)le16(e + 20) << 16 | le16(e + 26);
        lfn[0] = 0;
    }
    return 0;
}

/* The next cluster in a FAT32 chain, 0 when it cannot be read. */
static uint32_t fat_next(const struct volume *v, uint32_t c) {
    uint8_t s[SECTOR];
    if (c < 2 || c >= 0x0ffffff8u) return 0;
    if (mach_disk_read_raw(v->fat + c / 128, 1, s)) return 0;
    uint32_t e = le16(s + (c % 128) * 4) | (uint32_t)le16(s + (c % 128) * 4 + 2) << 16;
    e &= 0x0fffffffu;
    return e >= 0x0ffffff8u ? 0 : e;
}

/* Find a folder anywhere in the root folder's cluster chain: the sector that
 * holds its short entry and the cluster it starts at. A root with more than
 * 16 entries no longer fits one sector, so the two folders this test cares
 * about can sit in different sectors or even different clusters. */
static int root_find(const struct volume *v, const char *want, uint64_t *lba_out,
                     uint32_t *cluster_out) {
    uint32_t c = v->root;

    for (int hops = 0; c && hops < 64; hops++, c = fat_next(v, c)) {
        for (uint32_t k = 0; k < v->spc; k++) {
            uint64_t lba = v->data + (uint64_t)(c - 2) * v->spc + k;
            uint8_t s[SECTOR];
            uint32_t found;
            if (mach_disk_read_raw(lba, 1, s)) return -1;
            found = find_folder(s, want);
            if (found) {
                if (lba_out) *lba_out = lba;
                if (cluster_out) *cluster_out = found;
                return 0;
            }
        }
    }
    return -1;
}

/* Read one root folder sector and return what the guest sees: disk, then the
 * IDE write overlay (empty here unless one is passed), then the exchange. */
static int guest_root(const struct volume *v, uint64_t lba, uint8_t *buf,
                      const uint8_t *overlay) {
    (void)v;
    if (mach_disk_read_raw(lba, 1, buf)) return -1;
    if (overlay) memcpy(buf, overlay, SECTOR);
    rb_root_read(lba, 1, buf);
    return 0;
}

static int fail(const char *what, const char *root) {
    fprintf(stderr, "FAIL (%s): %s\n", root, what);
    return 1;
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "--make-disk"))
        return make_disk(argv[2], argv[3]);

    if (argc != 4) {
        fprintf(stderr, "usage: %s DISK ROOT stock|fork|missing\n", argv[0]);
        return 2;
    }
    const char *disk = argv[1], *root = argv[2], *expect = argv[3];
    struct volume v;
    uint8_t guest[SECTOR], overlay[SECTOR];
    uint64_t lba = 0;

    g_fd = open(disk, O_RDWR);
    if (g_fd < 0) { perror(disk); return 1; }

    setenv("ROCKBOX_ROOT", root, 1);
    int mapped = rb_root_init();
    if (!strcmp(expect, "missing")) {
        if (mapped != RB_ROOT_MISSING) return fail("a missing folder was not reported missing", root);
        if (rb_root_active()) return fail("a missing folder left the mapping on", root);
        printf("test-rbroot-guest: %s missing: ok\n", root);
        return 0;
    }
    if (volume(&v)) return fail("the test disk is not a FAT32 iPod volume", root);
    lba = v.data + (uint64_t)(v.root - 2) * v.spc;      /* the root's first sector */
    if (guest_root(&v, lba, guest, NULL)) return fail("cannot read the root folder", root);
    if (!strcmp(expect, "stock")) {
        uint64_t sa;
        uint32_t own = 0;
        if (mapped != RB_ROOT_OFF) return fail("the stock build mapped a folder", root);
        if (root_find(&v, ".rockbox", &sa, &own)) return fail("the stock .rockbox is not on the disk", root);
        printf("test-rbroot-guest: stock build sees its own .rockbox (cluster %u)\n", own);
        return 0;
    }
    if (mapped != RB_ROOT_MAPPED) return fail("a build with its own folder did not map it", root);

    /* Both entries by their own sectors: with more than 16 entries they no
     * longer share one, and a write-back that takes one entry's sector with
     * the other's offset stores an unrelated entry's cluster into .rockbox.
     * The fields the exchange moves are compared byte for byte at the places
     * rb_root itself reported, so the check does not depend on how a name is
     * stored. */
    {
        uint64_t at[2];
        uint32_t off[2], ca = 0, cb = 0;
        uint8_t raw[2][SECTOR];
        static const int field[8] = { 20, 21, 26, 27, 28, 29, 30, 31 };

        if (!rb_root_entries(at, off)) return fail("rb_root did not report its two entries", root);
        for (int i = 0; i < 2; i++) {
            uint32_t c;
            if (mach_disk_read_raw(at[i], 1, raw[i])) return fail("cannot read a root sector", root);
            c = (uint32_t)le16(raw[i] + off[i] + 20) << 16 | le16(raw[i] + off[i] + 26);
            if (i == 0) ca = c; else cb = c;
        }
        if (ca == cb) return fail("both names lead to one folder", root);
        if (!strcmp(expect, "fork-cross") && at[0] == at[1])
            return fail("the fixture keeps both folders in one sector", root);
        if (at[0] == at[1] && off[0] == off[1])
            return fail("both names are one entry", root);

        for (int t = 0; t < 2; t++) {
            uint8_t g[SECTOR], *copy = NULL;
            const uint8_t *out;
            int other = 1 - t;

            if (guest_root(&v, at[t], g, NULL)) return fail("cannot read a root sector", root);
            for (int k = 0; k < 8; k++) {
                uint32_t here = off[t] + (uint32_t)field[k];
                /* The sector of the entry whose fields must appear here: when
                 * both entries share a sector, the other place is in the same
                 * buffer at its own offset. */
                uint32_t there = off[other] + (uint32_t)field[k];
                uint8_t want = (at[t] == at[other]) ? g[there] : raw[other][there];
                if (at[t] == at[other]) want = raw[other][there];   /* the disk's own value */
                if (g[here] != want)
                    return fail("the guest's view does not carry the other folder's fields", root);
            }
            out = rb_root_write(at[t], 1, g, &copy);
            if (!copy) return fail("a root-directory write was not turned back", root);
            for (int k = 0; k < 8; k++) {
                uint32_t here = off[t] + (uint32_t)field[k];
                if (out[here] != raw[t][here])
                    return fail("the write-back did not restore this entry's fields", root);
            }

            /* The IDE overlay keeps that stored form; the next guest read adds
             * the exchange on top and the build's view is intact. */
            if (t) {
                memcpy(overlay, out, SECTOR);
                if (guest_root(&v, at[t], g, overlay)) return fail("cannot read after a guest write", root);
                for (int k = 0; k < 8; k++) {
                    uint32_t here = off[t] + (uint32_t)field[k];
                    uint8_t want = (at[t] == at[other]) ? raw[other][off[other] + (uint32_t)field[k]]
                                                        : raw[other][off[other] + (uint32_t)field[k]];
                    if (g[here] != want)
                        return fail("the mapping was lost after a guest write", root);
                }
            }
            free(copy);
        }
        printf("test-rbroot-guest: %s maps cluster %u at /.rockbox (stock %u), %s, "
               "sectors %llu and %llu\n", root, cb, ca,
               at[0] == at[1] ? "one root sector" : "two root sectors",
               (unsigned long long)at[0], (unsigned long long)at[1]);
    }

    close(g_fd);
    return 0;
}
