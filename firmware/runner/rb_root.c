/* Several Rockbox builds on one vPod drive.
 *
 * Rockbox keeps its program files, plugins, themes and settings in the folder
 * /.rockbox of the disk it boots from, and every build expects its own. The
 * vPod drive therefore holds one folder per build: /.rockbox for the stock
 * build and /.rockbox-<id> for each other one (ROCKBOX_ROOT names it). The
 * music and everything else stay shared, so the library is one library while
 * themes and settings are per build.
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
 * Two properties matter for isolation and both are enforced here:
 *
 *   1. The exchange is the LAST step of a guest read. The IDE model keeps the
 *      guest's writes in a RAM overlay, and a sector stored there holds the
 *      disk's own (unexchanged) fields. Applying the exchange before the
 *      overlay would hand the guest the stock folder back the first time it
 *      wrote its root directory.
 *   2. The fields are read from the disk on every exchange, not cached at
 *      boot. A folder whose cluster changed while the guest was not looking
 *      (USB disk mode, a sync) is then still mapped correctly.
 *
 * FAT32 only, partition 2 of the disk (an iPod disk); without the volume the
 * hook stays off. Without the named build folder it reports RB_ROOT_MISSING
 * rather than sharing the stock folder.
 */
#include "rb_root.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* One of the two exchanged short entries: where it is on the disk. */
struct entry {
    uint64_t lba;               /* the sector that holds it */
    uint32_t off;               /* its byte offset in that sector */
    uint32_t cluster;           /* its start cluster when it was found, for the log */
    int found;
};

static struct entry g_stock, g_build;  /* ".rockbox" and ".rockbox-<id>" */
static int g_on;
static char g_want[64];                 /* the build's folder name, for the logs */

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

/* The FAT32 volume's layout in 512-byte disk sectors (a 4096-byte FAT
 * sector is 8 of them). */
static struct { uint64_t fat, data; uint32_t spc, root; } v;

/* The FAT entry of cluster c, 0 when it cannot be read. */
static uint32_t next_cluster(uint32_t c) {
    uint8_t s[512];
    if (mach_disk_read_raw(v.fat + c / 128, 1, s)) return 0;
    return le32(s + (c % 128) * 4) & 0x0fffffffu;
}

/* Copy the cluster and size fields (bytes 20-31 except the time and date at
 * 22-25, which belong to the entry) from one directory entry to another. */
static void put_fields(uint8_t *dst, const uint8_t *src) {
    memcpy(dst + 20, src, 2);           /* cluster, high half */
    memcpy(dst + 26, src + 6, 6);       /* cluster, low half; size */
}

/* The cluster a directory entry starts at, for the log (0 for a long-name
 * entry, which has no cluster). */
static uint32_t entry_cluster(const uint8_t *e) {
    return (uint32_t)le16(e + 20) << 16 | le16(e + 26);
}

/* The checksum FAT gives a short name; a long name is only valid when its
 * pieces carry this checksum. */
static uint8_t sfn_checksum(const uint8_t name[11]) {
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++) sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + name[i]);
    return sum;
}

/* Match a long name against the two folders this build cares about. The
 * compare is case-insensitive because FAT names are. */
static struct entry *match_name(const char *name) {
    if (!strcasecmp(name, ".rockbox")) return &g_stock;
    if (g_want[0] && !strcasecmp(name, g_want)) return &g_build;
    return NULL;
}

/* Assemble long names strictly: a sequence is complete only when its count,
 * order and short-name checksum all agree, so a stray or partially deleted
 * entry can never be mistaken for a folder. */
struct lfn_state {
    uint16_t text[260];         /* UTF-16 units, 13 per long-name entry */
    int count;                  /* pieces the header says this name has */
    int seen;                   /* pieces stored so far */
    uint8_t sum;                /* checksum the pieces must carry */
    int active;
};

static void lfn_reset(struct lfn_state *s) {
    memset(s, 0, sizeof *s);
}

/* Take one long-name entry; starts a new name when its bit 6 (last piece)
 * is set, which is the first piece in disk order. */
static void lfn_piece(struct lfn_state *s, const uint8_t *e) {
    static const int at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    int seq = (int)(e[0] & 0x1fu) - 1;

    if (seq < 0 || seq > 19) return;
    if (e[0] & 0x40) {
        lfn_reset(s);
        s->count = seq + 1;
        s->sum = e[13];
        s->active = 1;
    }
    if (!s->active || s->count <= 0 || seq >= s->count || e[13] != s->sum) return;
    for (int j = 0; j < 13; j++) {
        uint32_t ch = le16(e + at[j]);
        s->text[seq * 13 + j] = (uint16_t)(ch == 0xffff ? 0 : ch);
    }
    s->seen++;
}

/* The assembled name as a C string, when the sequence is complete and every
 * character is ASCII; returns 0 otherwise. */
static int lfn_finish(const struct lfn_state *s, char *out, size_t size) {
    int n = 0;

    if (!s->active || s->seen != s->count) return 0;
    for (int i = 0; i < s->count * 13; i++) {
        uint16_t ch = s->text[i];
        if (!ch) break;
        if (ch > 127 || (size_t)n + 1 >= size) return 0;
        out[n++] = (char)ch;
    }
    out[n] = 0;
    return n > 0;
}

/* Walk the root folder and record the short entries of ".rockbox" and of
 * want (the build's folder). RB_ROOT_TRACE=1 prints every root entry with its
 * long name and cluster, which is what a device diagnosis needs. */
static void find_entries(void) {
    struct lfn_state lfn;
    int trace = getenv("RB_ROOT_TRACE") != NULL;
    uint32_t c = v.root;

    lfn_reset(&lfn);
    for (int hops = 0; c >= 2 && c < 0x0ffffff8u && hops < 4096; hops++, c = next_cluster(c)) {
        for (uint32_t k = 0; k < v.spc; k++) {
            uint8_t s[512];
            uint64_t lba = v.data + (uint64_t)(c - 2) * v.spc + k;
            if (mach_disk_read_raw(lba, 1, s)) return;
            for (uint32_t i = 0; i < 512; i += 32) {
                const uint8_t *e = s + i;
                char name[260];

                if (e[0] == 0) {                            /* end of the folder */
                    if (trace) fprintf(stderr, "rockbox root: trace: end of the root folder\n");
                    return;
                }
                if (e[0] == 0xe5) { lfn_reset(&lfn); continue; }   /* a deleted entry */
                if (e[11] == 0x0f) {                        /* a long-name piece */
                    lfn_piece(&lfn, e);
                    continue;
                }
                if ((e[11] & 0x10) && e[0] != '.') {        /* a folder with a short name */
                    struct entry *hit = NULL;
                    if (lfn_finish(&lfn, name, sizeof name) && sfn_checksum(e) == lfn.sum)
                        hit = match_name(name);
                    if (trace) {
                        char shown[260];
                        if (!lfn_finish(&lfn, shown, sizeof shown))
                            snprintf(shown, sizeof shown, "(short name only)");
                        fprintf(stderr, "rockbox root: trace: folder %s cluster %u\n",
                                shown, entry_cluster(e));
                    }
                    if (hit && !hit->found) {
                        hit->lba = lba;
                        hit->off = i;
                        hit->cluster = entry_cluster(e);
                        hit->found = 1;
                    }
                }
                lfn_reset(&lfn);
            }
        }
    }
}

int rb_root_init(void) {
    const char *want = getenv("ROCKBOX_ROOT");
    uint8_t s[512];

    g_on = 0;
    g_want[0] = 0;
    memset(&g_stock, 0, sizeof g_stock);
    memset(&g_build, 0, sizeof g_build);
    if (!want || !*want || !strcasecmp(want, ".rockbox")) return RB_ROOT_OFF;
    snprintf(g_want, sizeof g_want, "%s", want);
    if (mach_disk_read_raw(0, 1, s) || le16(s + 510) != 0xaa55) {
        fprintf(stderr, "rockbox root: %s: no partition table; the stock folder is used\n", g_want);
        return RB_ROOT_MISSING;
    }
    const uint8_t *p = s + 446 + 16;                    /* partition 2: the iPod disk's data volume */
    if (p[4] != 0x0b && p[4] != 0x0c) {                 /* FAT32 only */
        fprintf(stderr, "rockbox root: %s: partition 2 is not FAT32; the stock folder is used\n", g_want);
        return RB_ROOT_MISSING;
    }
    /* A vPod drive's own table counts 512-byte sectors; a real Classic's (and
     * the view a computer sees) counts 4 KiB blocks, as the 2.0.5 OS and
     * Rockbox both read it. Take whichever start holds a FAT32 boot sector,
     * the way Rockbox's own mount retries the start times 1..8. */
    uint64_t base = le32(p + 8);
    uint32_t bps = 0;
    for (int unit = 1; unit <= 8; unit *= 8) {
        if (mach_disk_read_raw(base * unit, 1, s) || le16(s + 510) != 0xaa55)
            continue;
        bps = le16(s + 11);
        if ((bps == 512 || bps == 4096) && s[13] && le32(s + 36)) {
            base *= unit;
            break;
        }
        bps = 0;
    }
    if (!bps) {
        fprintf(stderr, "rockbox root: %s: the FAT32 boot sector is unreadable\n", g_want);
        return RB_ROOT_MISSING;
    }
    uint32_t unit = bps / 512;
    v.spc = (uint32_t)s[13] * unit;
    v.fat = base + (uint64_t)le16(s + 14) * unit;
    v.data = v.fat + (uint64_t)s[16] * le32(s + 36) * unit;
    v.root = le32(s + 44);
    find_entries();
    if (!g_stock.found || !g_build.found) {
        fprintf(stderr,
                "rockbox root: %s: %s is missing from the vPod drive; it will not be "
                "started on the stock /.rockbox\n",
                g_want, !g_build.found ? g_want : ".rockbox");
        return RB_ROOT_MISSING;
    }
    g_on = 1;
    fprintf(stderr, "rockbox root: %s is this build's .rockbox (cluster %u; stock at %u)\n",
            g_want, g_build.cluster, g_stock.cluster);
    return RB_ROOT_MAPPED;
}

int rb_root_active(void) { return g_on; }

int rb_root_entries(uint64_t lba[2], uint32_t off[2]) {
    if (!g_on || !g_stock.found || !g_build.found) return 0;
    lba[0] = g_stock.lba;  off[0] = g_stock.off;
    lba[1] = g_build.lba;  off[1] = g_build.off;
    return 1;
}

/* Read the fields of one entry from the disk as they are now. Returns 0 on
 * success. The exchange uses fresh values, never a copy made at boot. */
static int disk_fields(const struct entry *e, uint8_t *sector) {
    if (!e->found) return -1;
    return mach_disk_read_raw(e->lba, 1, sector);
}

/* Exchange the entries in the sectors [lba, lba + n) of buf. to_guest: the
 * entry at the stock place gets the build's fields and the other way round
 * (a read); otherwise the guest's view is turned back (a write). Both
 * directions are the same exchange of the two places' contents, with each
 * place's true values read from the disk for this call. */
static void exchange(uint64_t lba, uint32_t n, uint8_t *buf, int to_guest) {
    const struct entry *at[2] = { &g_stock, &g_build };
    uint8_t disk[2][512];
    int ok[2];

    for (int i = 0; i < 2; i++)
        ok[i] = disk_fields(at[i], disk[i]) == 0;
    for (int i = 0; i < 2; i++) {
        /* The other place supplies the fields, and its own sector must be the
         * one read: the two entries are in different root sectors once the
         * root has more than 16 entries, and taking this sector with the
         * other offset wrote an unrelated entry's cluster into ".rockbox". */
        int j = to_guest ? 1 - i : i;
        const struct entry *src = at[j];

        if (!ok[i] || !ok[j]) continue;
        if (at[i]->lba < lba || at[i]->lba >= lba + n) continue;
        uint8_t *e = buf + (size_t)(at[i]->lba - lba) * 512 + at[i]->off;
        put_fields(e, disk[j] + src->off + 20);
    }
}

void rb_root_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    if (g_on) exchange(lba, n, buf, 1);
}

const uint8_t *rb_root_write(uint64_t lba, uint32_t n, const uint8_t *buf, uint8_t **copy) {
    *copy = NULL;
    if (!g_on) return buf;
    int touches = (g_stock.lba >= lba && g_stock.lba < lba + n) ||
                  (g_build.lba >= lba && g_build.lba < lba + n);
    if (!touches) return buf;
    *copy = malloc((size_t)n * 512);
    if (!*copy) return buf;
    memcpy(*copy, buf, (size_t)n * 512);
    exchange(lba, n, *copy, 0);
    return *copy;
}
