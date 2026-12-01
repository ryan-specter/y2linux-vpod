/* Several Rockbox builds on one vPod drive.
 *
 * Rockbox keeps its program files, plugins, themes and settings in the
 * folder /.rockbox of the disk it boots from, and every build expects its
 * own. The vPod drive therefore holds one folder per build: /.rockbox for
 * the stock build and /.rockbox-<id> for each other one (ROCKBOX_ROOT names
 * it). The music and everything else stay shared.
 *
 * While a build with its own folder runs, the guest sees the two root
 * directory entries with their places exchanged: ".rockbox" leads to the
 * build's folder and ".rockbox-<id>" to the stock one. Only the start
 * cluster (bytes 20-21 and 26-27) and the size (bytes 28-31) of the two
 * short entries change; their names and long-name entries stay, and a long
 * name's checksum covers the short name only, so the directory stays valid.
 * Reads get the exchange (rb_root_read), and sectors the guest writes back
 * get it undone on the way to the disk (rb_root_write), so the disk itself
 * never changes. The folders' own "." and ".." entries need nothing: "."
 * names the folder's real cluster and ".." the root.
 *
 * FAT32 only, partition 2 of the disk (an iPod disk); without the volume or
 * either folder the hook stays off and the stock folder is used.
 */
#include "rb_root.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* One of the two exchanged short entries: where it is on the disk and what
 * it holds there. */
struct entry {
    uint64_t lba;               /* the sector that holds it */
    uint32_t off;               /* its byte offset in that sector */
    uint8_t fields[12];         /* bytes 20-31 as on the disk: cluster high, time, date, cluster low, size */
    int found;
};
static struct entry g_stock, g_build;  /* ".rockbox" and ".rockbox-<id>" */
static int g_on;

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

/* The FAT32 volume's layout (sectors). */
static struct { uint64_t fat, data; uint32_t spc, root; } v;

/* The FAT entry of cluster c, 0 when it cannot be read. */
static uint32_t next_cluster(uint32_t c) {
    uint8_t s[512];
    if (mach_disk_read_raw(v.fat + c / 128, 1, s)) return 0;
    return le32(s + (c % 128) * 4) & 0x0fffffffu;
}

/* Copy the cluster and size fields (bytes 20-31 except the time and date
 * at 22-25, which belong to the entry) from one entry image to another. */
static void put_fields(uint8_t *dst, const uint8_t *src) {
    memcpy(dst + 20, src, 2);           /* cluster, high half */
    memcpy(dst + 26, src + 6, 6);       /* cluster, low half; size */
}

/* Walk the root folder and record the short entries of ".rockbox" and of
 * want (the build's folder), matched by their long names. */
static void find_entries(const char *want) {
    char lfn[256] = "";
    uint32_t c = v.root;
    for (int hops = 0; c >= 2 && c < 0x0ffffff8u && hops < 4096; hops++, c = next_cluster(c)) {
        for (uint32_t k = 0; k < v.spc; k++) {
            uint8_t s[512];
            uint64_t lba = v.data + (uint64_t)(c - 2) * v.spc + k;
            if (mach_disk_read_raw(lba, 1, s)) return;
            for (uint32_t i = 0; i < 512; i += 32) {
                const uint8_t *e = s + i;
                if (e[0] == 0) return;                          /* end of the folder */
                if (e[0] == 0xe5) { lfn[0] = 0; continue; }     /* a deleted entry */
                if (e[11] == 0x0f) {                            /* a long-name piece: 13 characters */
                    static const int at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
                    int seq = (e[0] & 0x1f) - 1;
                    if (seq < 0 || seq > 18) continue;
                    if (e[0] & 0x40) memset(lfn, 0, sizeof lfn);
                    for (int j = 0; j < 13; j++) {
                        uint32_t ch = le16(e + at[j]);
                        if (ch && ch != 0xffff) lfn[seq * 13 + j] = ch < 128 ? (char)ch : '?';
                    }
                    continue;
                }
                struct entry *hit = NULL;
                if ((e[11] & 0x10) && lfn[0]) {                 /* a folder with a long name */
                    if (!strcasecmp(lfn, ".rockbox")) hit = &g_stock;
                    else if (!strcasecmp(lfn, want)) hit = &g_build;
                }
                lfn[0] = 0;
                if (hit && !hit->found) {
                    hit->lba = lba;
                    hit->off = i;
                    memcpy(hit->fields, e + 20, 12);
                    hit->found = 1;
                }
            }
        }
    }
}

void rb_root_init(void) {
    const char *want = getenv("ROCKBOX_ROOT");
    uint8_t s[512];
    g_on = 0;
    memset(&g_stock, 0, sizeof g_stock);
    memset(&g_build, 0, sizeof g_build);
    if (!want || !*want || !strcasecmp(want, ".rockbox")) return;
    if (mach_disk_read_raw(0, 1, s) || le16(s + 510) != 0xaa55) return;
    const uint8_t *p = s + 446 + 16;                    /* partition 2: the iPod disk's data volume */
    if (p[4] != 0x0b && p[4] != 0x0c) return;           /* FAT32 only */
    uint64_t base = le32(p + 8);
    if (mach_disk_read_raw(base, 1, s) || le16(s + 11) != 512 || !s[13]) return;
    v.spc = s[13];
    v.fat = base + le16(s + 14);
    v.data = v.fat + (uint64_t)s[16] * le32(s + 36);
    v.root = le32(s + 44);
    find_entries(want);
    if (!g_stock.found || !g_build.found) {
        fprintf(stderr, "rockbox root: %s or .rockbox not on the disk; the stock folder is used\n", want);
        return;
    }
    g_on = 1;
    fprintf(stderr, "rockbox root: %s is this build's .rockbox\n", want);
}

/* Exchange the entries in the sectors [lba, lba + n) of buf. to_guest: the
 * entry at the stock place gets the build's fields and the other way round
 * (a read); otherwise the guest's view is turned back (a write). Both
 * directions are the same exchange of the two places' contents. */
static void exchange(uint64_t lba, uint32_t n, uint8_t *buf, int to_guest) {
    const struct entry *at[2] = { &g_stock, &g_build };
    for (int i = 0; i < 2; i++) {
        const struct entry *here = at[i], *other = at[1 - i];
        if (here->lba < lba || here->lba >= lba + n) continue;
        uint8_t *e = buf + (here->lba - lba) * 512 + here->off;
        if (to_guest) {
            put_fields(e, other->fields);
        } else {
            /* The guest wrote the sector with the other place's fields in
             * this entry; the disk keeps its own. A guest change of the
             * folder itself (new cluster or size) is unlikely for a folder
             * and is not carried over. */
            put_fields(e, here->fields);
        }
    }
}

void rb_root_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    if (g_on) exchange(lba, n, buf, 1);
}

const uint8_t *rb_root_write(uint64_t lba, uint32_t n, const uint8_t *buf, uint8_t **copy) {
    *copy = NULL;
    if (!g_on) return buf;
    int touches = (g_stock.lba >= lba && g_stock.lba < lba + n) || (g_build.lba >= lba && g_build.lba < lba + n);
    if (!touches) return buf;
    *copy = malloc((size_t)n * 512);
    if (!*copy) return buf;
    memcpy(*copy, buf, (size_t)n * 512);
    exchange(lba, n, *copy, 0);
    return *copy;
}
