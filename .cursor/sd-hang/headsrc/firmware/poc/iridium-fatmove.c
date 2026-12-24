/*
 * iridium-fatmove: move the start and/or end of a FAT32 volume in place.
 *
 * The microSD card holds two FAT32 volumes side by side: Y2Linux's (the
 * card's first partition) and the vPod drive's (inside the second). Giving
 * one more room means moving the boundary between them, so one volume grows
 * or shrinks at its end and the other at its front. Common tools only resize
 * at the end, and a front move by copying would rewrite the whole volume.
 *
 * This tool leaves file data where it is. A FAT32 volume is: reserved
 * sectors (boot sector, FSInfo, backup boot sector), two FATs, then the
 * cluster heap, cluster 2 first. The new layout keeps every cluster on the
 * same sectors (the heap starts on the same sector modulo the cluster size)
 * and gives it a new number instead: when the front moves out, the clusters
 * gain the room before them as free clusters with the lowest numbers; when it
 * moves in (or the end does), the few used clusters that would fall outside
 * are first copied into free clusters that stay. Then the FATs, every
 * directory entry's first cluster (with "." and ".."), the root cluster, the
 * boot sector and FSInfo are rewritten for the new numbers.
 *
 *   iridium-fatmove DEVICE OLD_START NEW_START NEW_SECTORS [--backup FILE]
 *                   [--hidden N] [--dry-run]
 *   iridium-fatmove --undo FILE DEVICE
 *
 * Sectors are 512 bytes, absolute on DEVICE (a disk, partition or image);
 * OLD_START is where the volume's boot sector is now. --hidden sets the
 * boot sector's hidden-sectors field (the volume's start in its own
 * partition table; default: unchanged plus the move). --backup writes,
 * before anything on DEVICE changes, everything the move will overwrite
 * (the old metadata and every directory sector it edits), so --undo can put
 * the volume back exactly. --dry-run reports the plan and changes nothing.
 *
 * Refuses: not FAT32, not 512- or 4096-byte sectors, too little free space for
 * the clusters that must move, or a new volume too small for FAT32. The
 * 4096-byte sector size is the one the guest's USB mass-storage LUN presents
 * to macOS and Windows; y2Linux's own volume stays on 512-byte sectors.
 *
 * Output: one line per step, then "ok". Exit status 0 on success.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SEC 512u
#define EOC 0x0FFFFFF8u
#define BAD 0x0FFFFFF7u
#define MASK 0x0FFFFFFFu
#define NONE 0xFFFFFFFFu

static int fd = -1;

/* Print an error and exit. */
static void die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("iridium-fatmove: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

/* Read n bytes at sector lba (absolute), all or die. */
static void rd(uint64_t lba, void *buf, size_t n)
{
    size_t done = 0;
    while (done < n) {
        ssize_t r = pread(fd, (char *)buf + done, n - done, (off_t)(lba * SEC + done));
        if (r <= 0)
            die("read at sector %" PRIu64 ": %s", lba, r ? strerror(errno) : "end of device");
        done += (size_t)r;
    }
}

/* Write n bytes at sector lba (absolute), all or die. */
static void wr(uint64_t lba, const void *buf, size_t n)
{
    size_t done = 0;
    while (done < n) {
        ssize_t r = pwrite(fd, (const char *)buf + done, n - done, (off_t)(lba * SEC + done));
        if (r <= 0)
            die("write at sector %" PRIu64 ": %s", lba, strerror(errno));
        done += (size_t)r;
    }
}

/* Little-endian field access. */
static uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void put16(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; }
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

/* A volume's layout, in absolute sectors. */
struct layout {
    uint64_t start, sectors;    /* the volume */
    uint32_t reserved, fat;     /* reserved sectors, sectors per FAT */
    uint64_t heap;              /* sector of cluster 2 */
    uint32_t clusters;          /* clusters in the heap */
};

static unsigned bps = SEC;      /* bytes per FAT logical sector */
static unsigned bs = 1;         /* 512-byte blocks per FAT logical sector */
static unsigned cs;             /* FAT logical sectors per cluster */
static unsigned nfats;

/* Absolute 512-byte sector of cluster k under layout l; layout numbers are
 * in the volume's own logical sectors (the BPB's sector size). */
static uint64_t csec(const struct layout *l, uint32_t k)
{
    return (l->heap + (uint64_t)(k - 2) * cs) * bs;
}

/* The new layout for a volume at start with the given size, whose heap
 * stays on old_heap's sectors modulo the cluster size; 0 when too small. */
static int plan(struct layout *n, uint64_t start, uint64_t sectors, uint64_t old_heap)
{
    uint32_t fat = 1;
    n->start = start;
    n->sectors = sectors;
    n->reserved = 32;
    for (int i = 0; i < 64; i++) {
        uint64_t min = start + n->reserved + (uint64_t)nfats * fat;
        uint64_t heap = min + ((old_heap % cs + cs - min % cs) % cs);
        if (heap >= start + sectors)
            return 0;
        uint64_t clusters = (start + sectors - heap) / cs;
        uint32_t need = (uint32_t)(((clusters + 2) * 4 + bps - 1) / bps);
        if (need == fat || (need < fat && i > 32)) {
            n->fat = fat;
            n->heap = heap;
            n->clusters = (uint32_t)clusters;
            /* the spare sectors before the heap go to the reserved area */
            n->reserved = (uint32_t)(heap - start - (uint64_t)nfats * fat);
            return clusters >= 65525 && clusters < 0x0FFFFFF5 &&
                   n->reserved <= 0xFFFFu;
        }
        fat = need;
    }
    return 0;
}

/* The --undo file: a header, then records of (sector, count, bytes). */
#define UNDO_MAGIC "IRIDIUM-FATMOVE-UNDO-1"
static FILE *undo;

/* Save count sectors at lba into the undo file (their current contents). */
static void save(uint64_t lba, uint32_t count)
{
    if (!undo)
        return;
    uint8_t *buf = malloc((size_t)count * SEC);
    if (!buf)
        die("out of memory");
    rd(lba, buf, (size_t)count * SEC);
    if (fwrite(&lba, 8, 1, undo) != 1 || fwrite(&count, 4, 1, undo) != 1 ||
        fwrite(buf, SEC, count, undo) != count)
        die("writing the backup: %s", strerror(errno));
    free(buf);
}

/* Put back every record of an undo file. */
static int do_undo(const char *file, const char *dev)
{
    FILE *f = fopen(file, "rb");
    char magic[sizeof UNDO_MAGIC];
    if (!f || fread(magic, sizeof magic, 1, f) != 1 || memcmp(magic, UNDO_MAGIC, sizeof magic))
        die("%s is not a backup of this tool", file);
    fd = open(dev, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        die("%s: %s", dev, strerror(errno));
    uint64_t lba;
    uint32_t count;
    unsigned records = 0;
    /* the records are in the order they were saved; restore in reverse so a
     * sector saved twice ends with its oldest contents */
    long *at = NULL;
    size_t n = 0;
    while (fread(&lba, 8, 1, f) == 1 && fread(&count, 4, 1, f) == 1) {
        at = realloc(at, (n + 1) * sizeof *at);
        at[n++] = ftell(f) - 12;
        if (fseek(f, (long)count * SEC, SEEK_CUR))
            die("%s is cut short", file);
    }
    for (size_t i = n; i-- > 0;) {
        fseek(f, at[i], SEEK_SET);
        if (fread(&lba, 8, 1, f) != 1 || fread(&count, 4, 1, f) != 1)
            die("%s is cut short", file);
        uint8_t *buf = malloc((size_t)count * SEC);
        if (!buf || fread(buf, SEC, count, f) != count)
            die("%s is cut short", file);
        wr(lba, buf, (size_t)count * SEC);
        free(buf);
        records++;
    }
    fsync(fd);
    printf("restored %u records\nok\n", records);
    return 0;
}

int main(int argc, char **argv)
{
    const char *backup = NULL;
    int dry = 0;
    int64_t hidden = -1;
    char *pos[4];
    int npos = 0;
    if (argc == 4 && !strcmp(argv[1], "--undo"))
        return do_undo(argv[2], argv[3]);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--backup") && i + 1 < argc)
            backup = argv[++i];
        else if (!strcmp(argv[i], "--hidden") && i + 1 < argc)
            hidden = strtoll(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--dry-run"))
            dry = 1;
        else if (npos < 4)
            pos[npos++] = argv[i];
        else
            npos = 5;
    }
    if (npos != 4) {
        fputs("usage: iridium-fatmove DEVICE OLD_START NEW_START NEW_SECTORS [--backup FILE]\n"
              "                       [--hidden N] [--dry-run]\n"
              "       iridium-fatmove --undo FILE DEVICE\n", stderr);
        return 2;
    }
    fd = open(pos[0], (dry ? O_RDONLY : O_RDWR) | O_CLOEXEC);
    if (fd < 0)
        die("%s: %s", pos[0], strerror(errno));
    uint64_t old_start = strtoull(pos[1], NULL, 0), new_start = strtoull(pos[2], NULL, 0);
    uint64_t new_sectors = strtoull(pos[3], NULL, 0);

    /* the volume as it is */
    uint8_t head[SEC], boot[4096], info[4096];
    rd(old_start, head, SEC);
    bps = le16(head + 11);
    if (bps != 512 && bps != 4096)
        die("no FAT32 volume with 512- or 4096-byte sectors at sector %" PRIu64, old_start);
    bs = bps / SEC;
    if (old_start % bs || new_start % bs || new_sectors % bs)
        die("the volume start or size is not aligned to %u-byte sectors", bps);
    rd(old_start, boot, bps);
    if (boot[510] != 0x55 || boot[511] != 0xAA || le16(boot + 22) != 0 ||
        le32(boot + 36) == 0 || memcmp(boot + 82, "FAT32", 5))
        die("no FAT32 volume at sector %" PRIu64, old_start);
    cs = boot[13];
    nfats = boot[16];
    if (!cs || (cs & (cs - 1)) || nfats < 1 || nfats > 2)
        die("unexpected cluster size or FAT count");
    struct layout o = { .start = old_start / bs, .sectors = le32(boot + 32),
                        .reserved = le16(boot + 14), .fat = le32(boot + 36) };
    o.heap = o.start + o.reserved + (uint64_t)nfats * o.fat;
    if (o.start + o.sectors <= o.heap)
        die("invalid volume geometry");
    o.clusters = (uint32_t)((o.start + o.sectors - o.heap) / cs);
    uint32_t info_sec = le16(boot + 48), bk_sec = le16(boot + 50);
    if (info_sec == 0 || info_sec >= 32 || bk_sec >= 32)
        die("unexpected FSInfo or backup boot sector position");
    rd(old_start + (uint64_t)info_sec * bs, info, bps);

    struct layout n;
    if (!plan(&n, new_start / bs, new_sectors / bs, o.heap))
        die("the new volume (%" PRIu64 " sectors) is too small for FAT32", new_sectors);
    /* old cluster k sits on the same sectors as new cluster k + d */
    int64_t d = ((int64_t)o.heap - (int64_t)n.heap) / (int64_t)cs;
    printf("volume: %" PRIu64 "+%" PRIu64 " -> %" PRIu64 "+%" PRIu64 ", %u -> %u clusters of %u KB, shift %+" PRId64 "\n",
           o.start, o.sectors, n.start, n.sectors, o.clusters, n.clusters,
           (unsigned)((uint64_t)cs * bps / 1024u), d);

    /* the old FAT */
    uint32_t entries = o.clusters + 2;
    uint32_t *fat = malloc((size_t)o.fat * bps);
    uint32_t *map = malloc((size_t)entries * 4);
    if (!fat || !map)
        die("out of memory");
    rd((o.start + o.reserved) * bs, fat, (size_t)o.fat * bps);
    /* which old clusters keep their sectors: those inside the new heap */
    #define KEEPS(k) ((int64_t)(k) + d >= 2 && (int64_t)(k) + d < (int64_t)n.clusters + 2)
    uint32_t used = 0, moving = 0;
    for (uint32_t k = 2; k < entries; k++) {
        uint32_t v = fat[k] & MASK;
        map[k] = NONE;
        if (v == 0)
            continue;
        if (v == BAD) {
            if (KEEPS(k))
                map[k] = (uint32_t)(k + d);    /* a bad cluster stays bad */
            continue;
        }
        used++;
        if (KEEPS(k))
            map[k] = (uint32_t)(k + d);
        else
            moving++;
    }
    /* free old clusters that stay, for the ones that must move */
    uint32_t next = 2, copied = 0;
    for (uint32_t k = 2; k < entries && copied < moving; k++) {
        uint32_t v = fat[k] & MASK;
        if (v == 0 || v == BAD || map[k] != NONE)
            continue;
        /* a free cluster that stays (one taken by an earlier move is
         * marked in the FAT and so not free) */
        while (next < entries && (!KEEPS(next) || (fat[next] & MASK) != 0))
            next++;
        if (next >= entries)
            break;
        map[k] = (uint32_t)(next + d);
        fat[next] = 0x0FFFFFF0u;        /* reserved now: not free for the next move */
        next++;
        copied++;
    }
    /* clusters the new heap adds (the new number range not covered by any
     * old cluster) are free anyway */
    if (copied < moving)
        die("not enough free space: %u clusters must move, %u free clusters stay", moving, copied);
    printf("used %u clusters; %u move\n", used, moving);
    if (dry) {
        puts("dry run: nothing changed\nok");
        return 0;
    }

    /* the directories: every cluster of every directory, in old numbers */
    uint32_t root = le32(boot + 44);
    uint32_t *dirs = NULL, *parent = NULL;
    size_t ndirs = 0, cap = 0, di = 0;
    #define PUSH(c, p) do { if (ndirs == cap) { cap = cap ? cap * 2 : 256; \
        dirs = realloc(dirs, cap * 4); parent = realloc(parent, cap * 4); if (!dirs || !parent) die("out of memory"); } \
        dirs[ndirs] = (c); parent[ndirs++] = (p); } while (0)
    PUSH(root, 0);
    uint8_t *cbuf = malloc((size_t)cs * bps);
    if (!cbuf)
        die("out of memory");
    /* save everything the move overwrites: the new metadata area, and the
     * clusters that receive copies (their old contents are free space, kept
     * only so --undo is exact) */
    if (backup) {
        undo = fopen(backup, "wb");
        if (!undo || fwrite(UNDO_MAGIC, sizeof UNDO_MAGIC, 1, undo) != 1)
            die("%s: %s", backup, strerror(errno));
        save(o.start * bs, (uint32_t)((o.reserved + (uint64_t)nfats * o.fat) * bs)); /* old metadata */
        save(n.start * bs, (uint32_t)((n.heap - n.start) * bs)); /* new metadata area */
    }
    /* walk the tree: directory chains, child directories */
    for (di = 0; di < ndirs; di++) {
        uint32_t first = dirs[di];
        for (uint32_t c = first, hops = 0; c >= 2 && c < entries && hops < entries; hops++) {
            rd(csec(&o, c), cbuf, (size_t)cs * bps);
            for (size_t e = 0; e < (size_t)cs * bps; e += 32) {
                uint8_t *ent = cbuf + e;
                if (ent[0] == 0)
                    break;
                if (ent[0] == 0xE5 || ent[11] == 0x0F || (ent[11] & 0x08))
                    continue;
                uint32_t sc = le16(ent + 20) << 16 | le16(ent + 26);
                if ((ent[11] & 0x10) && ent[0] != '.' && sc >= 2 && sc < entries)
                    PUSH(sc, first);
            }
            uint32_t v = fat[c] & MASK;
            if (v >= EOC || v < 2)
                break;
            c = v;
        }
    }
    printf("directories: %zu\n", ndirs);

    /* 1. copy the clusters that move (into free space: nothing is lost yet) */
    for (uint32_t k = 2; k < entries; k++) {
        uint32_t v = fat[k] & MASK;
        if (v == 0 || v == BAD || v == 0x0FFFFFF0u || KEEPS(k))
            continue;
        rd(csec(&o, k), cbuf, (size_t)cs * bps);
        uint64_t to = csec(&n, map[k]);
        save(to, cs * bs);
        wr(to, cbuf, (size_t)cs * bps);
    }
    if (fsync(fd))
        die("fsync: %s", strerror(errno));

    /* 2. the directory entries, edited where each directory cluster now is */
    for (di = 0; di < ndirs; di++) {
        uint32_t first = dirs[di];
        for (uint32_t c = first, hops = 0; c >= 2 && c < entries && hops < entries; hops++) {
            uint64_t at = csec(&n, map[c]);
            rd(at, cbuf, (size_t)cs * bps);
            int changed = 0;
            for (size_t e = 0; e < (size_t)cs * bps; e += 32) {
                uint8_t *ent = cbuf + e;
                if (ent[0] == 0)
                    break;
                if (ent[0] == 0xE5 || ent[11] == 0x0F || (ent[11] & 0x08))
                    continue;
                uint32_t sc = le16(ent + 20) << 16 | le16(ent + 26), to;
                if (ent[0] == '.' && ent[1] == ' ')
                    to = map[first];
                else if (ent[0] == '.' && ent[1] == '.' && ent[2] == ' ')
                    to = parent[di] == root || parent[di] == 0 ? 0 : map[parent[di]];
                else if (sc >= 2 && sc < entries && map[sc] != NONE)
                    to = map[sc];
                else
                    continue;
                if (to != sc) {
                    put16(ent + 20, to >> 16);
                    put16(ent + 26, to & 0xFFFF);
                    changed = 1;
                }
            }
            if (changed) {
                save(at, cs * bs);
                wr(at, cbuf, (size_t)cs * bps);
            }
            uint32_t v = fat[c] & MASK;
            if (v >= EOC || v < 2)
                break;
            c = v;
        }
    }

    /* 3. the new FATs */
    uint32_t nentries = n.clusters + 2;
    uint32_t *nfat = calloc((size_t)n.fat * bps / 4, 4);
    if (!nfat)
        die("out of memory");
    nfat[0] = (fat[0] & MASK) | 0x0FFFFF00u;
    nfat[1] = 0x0FFFFFFFu;
    uint32_t free_count = 0;
    for (uint32_t k = 2; k < entries; k++) {
        uint32_t v = fat[k] & MASK;
        if (map[k] == NONE || v == 0 || v == 0x0FFFFFF0u)
            continue;
        uint32_t to = v >= EOC ? 0x0FFFFFFFu : v == BAD ? BAD : map[v];
        if (to == NONE)
            die("cluster %u points at cluster %u, which has no place (a damaged FAT?)", k, v);
        nfat[map[k]] = to;
    }
    for (uint32_t k = 2; k < nentries; k++)
        free_count += nfat[k] == 0;
    for (unsigned i = 0; i < nfats; i++)
        wr((n.start + n.reserved + (uint64_t)i * n.fat) * bs, nfat, (size_t)n.fat * bps);

    /* 4. boot sector, FSInfo, backup boot sector */
    put16(boot + 14, n.reserved);
    put32(boot + 28, (uint32_t)(hidden >= 0 ? (uint64_t)hidden
                                            : le32(boot + 28) + (n.start - o.start)));
    put32(boot + 32, (uint32_t)n.sectors);
    put32(boot + 36, n.fat);
    put32(boot + 44, map[root]);
    put32(info + 488, free_count);
    put32(info + 492, 2);
    uint8_t zero[4096] = {0};
    for (uint32_t s = 0; s < n.reserved; s++)       /* clear the reserved area first */
        if (s != 0 && s != info_sec && s != bk_sec && s != bk_sec + 1 && s != 2 && s != bk_sec + 2)
            wr((n.start + s) * bs, zero, bps);
    /* sector 2 of the boot area (and of its backup) is copied as it was */
    uint8_t extra[4096];
    rd((o.start + 2) * bs, extra, bps);
    wr((n.start + 2) * bs, extra, bps);
    if (bk_sec) {
        wr((n.start + bk_sec) * bs, boot, bps);
        wr((n.start + bk_sec + 1) * bs, info, bps);
        wr((n.start + bk_sec + 2) * bs, extra, bps);
    }
    wr((n.start + info_sec) * bs, info, bps);
    wr(n.start * bs, boot, bps);
    if (fsync(fd))
        die("fsync: %s", strerror(errno));
    if (undo && fclose(undo))
        die("closing the backup: %s", strerror(errno));
    printf("free clusters: %u\nok\n", free_count);
    return 0;
}
