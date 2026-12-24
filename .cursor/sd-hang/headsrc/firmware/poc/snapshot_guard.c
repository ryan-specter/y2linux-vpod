/*
 * snapshot_guard.c: keep a guest snapshot only while it is newer than every
 * source that can have changed its disk.
 *
 * A block device is the important case: writing through /dev/mmcblk1p2 does
 * not update the device node's inode mtime, so a library sync can be invisible
 * to a snapshot comparison that looks only at the drive. The sync markers on
 * /data are normal files and do get an mtime, so they are compared as well.
 */
#define _GNU_SOURCE
#include "snapshot_guard.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* True when a's modification time is strictly newer than b's. Nanoseconds
 * matter: a sync and the snapshot it follows can land in the same second on a
 * fast card, and a seconds-only comparison would resume the older state. */
static int newer_than(const struct stat *a, const struct stat *b)
{
    if (a->st_mtim.tv_sec != b->st_mtim.tv_sec)
        return a->st_mtim.tv_sec > b->st_mtim.tv_sec;
    return a->st_mtim.tv_nsec > b->st_mtim.tv_nsec;
}

/* Remove one snapshot component; returns 1 when it existed. */
static int remove_one(const char *dir, const char *name)
{
    char path[4096];

    if (snprintf(path, sizeof(path), "%s/%s", dir, name) >= (int)sizeof(path))
        return 0;
    return unlink(path) == 0;
}

/*
 * Return 1 when a snapshot is older than the drive or either marker, after
 * removing snap.bin, guest-dram.bin and a partial snap.bin.tmp. The caller
 * must pass the same tmp directory the runtime uses. Only the literal value
 * PODIUM_RESUME=1 is an explicit owner override for debugging; 0 (or any
 * other value) keeps the normal freshness check.
 */
int snapshot_drop_stale(const char *tmp, const char *drive,
                        const char *stamp, const char *stamp2)
{
    char snap[4096];
    struct stat st_snap, st_other;
    int stale = 0;

    const char *resume = getenv("PODIUM_RESUME");

    if (!tmp || !drive || (resume && strcmp(resume, "1") == 0))
        return 0;
    if (snprintf(snap, sizeof(snap), "%s/snap.bin", tmp) >= (int)sizeof(snap))
        return 0;
    if (stat(snap, &st_snap) != 0 || stat(drive, &st_other) != 0)
        return 0;

    stale = newer_than(&st_other, &st_snap);
    for (int i = 0; !stale && i < 2; i++) {
        const char *marker = i == 0 ? stamp : stamp2;
        if (marker && marker[0] && stat(marker, &st_other) == 0)
            stale = newer_than(&st_other, &st_snap);
    }
    if (!stale)
        return 0;

    remove_one(tmp, "snap.bin");
    remove_one(tmp, "guest-dram.bin");
    remove_one(tmp, "snap.bin.tmp");
    return 1;
}
