/* The disk's extent map: one drive, bytes from more than one place.
 *
 * Why this exists. A real iPod is one disk: the partition table, the firmware
 * partition the boot ROM loads and the data volume iTunes syncs. The vPod
 * keeps that disk on the microSD card because the library is large and the
 * card is what the owner buys more of. But the firmware is small, fixed and
 * read at every boot, and the internal MMC is faster and never removed, so it
 * is the better home for it - as long as the guest cannot tell. This table is
 * the "cannot tell": sector 63..N still answer exactly what a firmware
 * partition answers, they just answer it from a file on the MMC while the
 * partition table and every data sector come from the card.
 *
 * The map is a text file, one extent per line:
 *
 *   # comment
 *   <start sector> <sectors> <store path> <offset sector in the store> [w]
 *
 * Extents override the disk: a sector in no extent is read from and written
 * to the disk itself. A store is read-only unless the line ends with `w`, and
 * read-only is the right default: the firmware file is what the installer
 * put there, so a write a host makes to the firmware partition must land on
 * the disk (where prepare-apm keeps the same bytes) and never rewrite the
 * installed image. A store marked `w` mirrors writes because it is the
 * authority for those sectors.
 *
 * Limits, deliberately: 8 extents, and an extent never merges with its
 * neighbour, because the map is a handful of hand-written lines and a merged
 * table would hide which hardware a sector really came from.
 */
#define _GNU_SOURCE
#include "disk_extent.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SECTOR 512u
#define MAX_EXTENTS 8

struct extent {
    uint64_t start;          /* first disk sector */
    uint64_t sectors;        /* how many sectors it covers */
    uint64_t store_lba;      /* first sector in the store */
    int fd;
    int writable;            /* opened read-write: writes mirror into it */
    int warned;              /* the one log line for a skipped write */
    char path[256];
};

static struct extent ext[MAX_EXTENTS];
static int nextents;

/* Close every store opened by disk_extent_load(). Called by load() before it
 * replaces the table, so a reload cannot leak descriptors on a player that
 * reloads only when a guest starts. */
void disk_extent_close(void)
{
    for (int i = 0; i < nextents; i++) {
        if (ext[i].fd >= 0) close(ext[i].fd);
        ext[i].fd = -1;
    }
    nextents = 0;
}

int disk_extent_active(void) { return nextents > 0; }

/* Open one store. Read-write when possible, because a host may write a mapped
 * sector; read-only is enough for a store that is replaced by whoever writes
 * the disk (the firmware file). Returns the descriptor or -1. */
static int open_store(const char *path, int want_writable, int *writable)
{
    if (want_writable) {
        int fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd >= 0) {
            *writable = 1;
            return fd;
        }
        /* A store that asked for writes and did not get them is still worth
         * reading: its sectors answer correctly and the disk keeps writes. */
        fprintf(stderr, "disk extent: %s cannot be opened read-write (%s)\n",
                path, strerror(errno));
    }
    *writable = 0;
    return open(path, O_RDONLY | O_CLOEXEC);
}

int disk_extent_load(const char *path)
{
    disk_extent_close();
    if (!path || !*path) return 0;
    FILE *f = fopen(path, "re");
    if (!f) return 0;
    char line[512];
    while (nextents < MAX_EXTENTS && fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == 0) continue;
        unsigned long long start = 0, sectors = 0, store_lba = 0;
        char store[256] = "", attrs[8] = "";
        int fields = sscanf(p, "%llu %llu %255s %llu %7s", &start, &sectors, store, &store_lba, attrs);
        if (fields < 3)
            continue;
        if (!sectors || !store[0]) continue;
        int writable = 0;
        int fd = open_store(store, strchr(attrs, 'w') != NULL, &writable);
        if (fd < 0) {
            /* A map that names a store the player does not have must not stop
             * the guest: its sectors fall back to the disk, which holds the
             * same bytes or zeroes. */
            fprintf(stderr, "disk extent: %s is unavailable (%s); its sectors come from the disk\n",
                    store, strerror(errno));
            continue;
        }
        struct extent *e = &ext[nextents++];
        e->start = start;
        e->sectors = sectors;
        e->store_lba = store_lba;
        e->fd = fd;
        e->writable = writable;
        snprintf(e->path, sizeof e->path, "%s", store);
        fprintf(stderr, "disk extent: sectors %llu..%llu from %s+%llu (%s)\n",
                (unsigned long long)start, (unsigned long long)(start + sectors - 1),
                store, (unsigned long long)store_lba, writable ? "read-write" : "read-only");
    }
    fclose(f);
    return nextents;
}

/* The byte offset a disk sector has inside an extent, or -1 when outside. */
static int64_t extent_offset(const struct extent *e, uint64_t lba)
{
    if (lba < e->start || lba >= e->start + e->sectors) return -1;
    return (int64_t)((lba - e->start + e->store_lba) * SECTOR);
}

void disk_extent_apply_read(uint64_t lba, uint32_t n, uint8_t *buf)
{
    for (int i = 0; i < nextents; i++) {
        struct extent *e = &ext[i];
        uint64_t end = lba + n;
        uint64_t first = lba > e->start ? lba : e->start;
        uint64_t stop = end < e->start + e->sectors ? end : e->start + e->sectors;
        if (first >= stop) continue;
        uint64_t count = stop - first;
        int64_t off = extent_offset(e, first);
        if (off < 0) continue;
        size_t bytes = (size_t)count * SECTOR;
        ssize_t got = pread(e->fd, buf + (size_t)(first - lba) * SECTOR, bytes, (off_t)off);
        if (got < 0 || (size_t)got != bytes) {
            /* Keep whatever the disk answered for the part the store could
             * not: a short store means its tail is still on the disk. */
            if (got < 0) got = 0;
            fprintf(stderr, "disk extent: %s short at sector %llu (%zd of %zu)\n",
                    e->path, (unsigned long long)first, got, bytes);
        }
    }
}

uint32_t disk_extent_write(uint64_t lba, uint32_t n, const uint8_t *buf)
{
    uint32_t mirrored = 0;
    for (int i = 0; i < nextents; i++) {
        struct extent *e = &ext[i];
        uint64_t end = lba + n;
        uint64_t first = lba > e->start ? lba : e->start;
        uint64_t stop = end < e->start + e->sectors ? end : e->start + e->sectors;
        if (first >= stop) continue;
        uint64_t count = stop - first;
        int64_t off = extent_offset(e, first);
        if (off < 0) continue;
        if (!e->writable) {
            if (!e->warned) {
                e->warned = 1;
                fprintf(stderr, "disk extent: %s is read-only; the disk keeps writes to "
                                "sectors %llu..%llu\n", e->path,
                        (unsigned long long)first, (unsigned long long)(stop - 1));
            }
            continue;
        }
        size_t bytes = (size_t)count * SECTOR;
        ssize_t put = pwrite(e->fd, buf + (size_t)(first - lba) * SECTOR, bytes, (off_t)off);
        if (put < 0 || (size_t)put != bytes) {
            if (!e->warned) {
                e->warned = 1;
                fprintf(stderr, "disk extent: %s would not take a write at sector %llu: %s\n",
                        e->path, (unsigned long long)first, strerror(errno));
            }
            continue;
        }
        mirrored += (uint32_t)count;
    }
    return mirrored;
}
