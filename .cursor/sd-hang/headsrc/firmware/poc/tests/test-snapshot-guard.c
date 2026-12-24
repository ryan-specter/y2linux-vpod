/* test-snapshot-guard: exercise the rule that drops a guest snapshot when its
 * disk or a library-sync marker is newer than the saved memory.
 *
 * Usage: compiled and run by test-snapshot-guard.sh.
 */
#define _GNU_SOURCE
#include "../snapshot_guard.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Report one failed assertion with a stable prefix and count it. */
static int fail(const char *why)
{
    fprintf(stderr, "test-snapshot-guard: FAIL: %s\n", why);
    return 1;
}

/* Create or truncate an empty fixture file. */
static int write_file(const char *path)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return -1;
    return close(fd);
}

/* Set both atime and mtime to a whole second for ordering assertions. */
static int set_time(const char *path, time_t sec)
{
    struct timespec ts[2];

    ts[0].tv_sec = ts[1].tv_sec = sec;
    ts[0].tv_nsec = ts[1].tv_nsec = 0;
    return utimensat(AT_FDCWD, path, ts, 0);
}

/* Set a timestamp with nanoseconds, for the same-second write case. */
static int set_time_ns(const char *path, time_t sec, long nsec)
{
    struct timespec ts[2];

    ts[0].tv_sec = ts[1].tv_sec = sec;
    ts[0].tv_nsec = ts[1].tv_nsec = nsec;
    return utimensat(AT_FDCWD, path, ts, 0);
}

/* True when path exists, used to prove a dropped snapshot is gone. */
static int exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

/* Run the freshness matrix: fresh, drive-old, each marker, override, and
 * missing inputs. */
int main(void)
{
    char tmp[] = "/tmp/snapshot-guard-XXXXXX";
    char drive[512], stamp[512], stamp2[512], snap[512], dram[512];
    char folder[512], parent[512], nested[512], nested_db[1024];
    int failures = 0;

    if (!mkdtemp(tmp))
        return fail("mkdtemp");
    snprintf(drive, sizeof(drive), "%s/drive", tmp);
    snprintf(stamp, sizeof(stamp), "%s/stamp1", tmp);
    snprintf(stamp2, sizeof(stamp2), "%s/stamp2", tmp);
    snprintf(snap, sizeof(snap), "%s/snap.bin", tmp);
    snprintf(dram, sizeof(dram), "%s/guest-dram.bin", tmp);
    snprintf(folder, sizeof(folder), "%s/folder-disk", tmp);
    snprintf(parent, sizeof(parent), "%s/folder-disk/iPod_Control", tmp);
    snprintf(nested, sizeof(nested), "%s/folder-disk/iPod_Control/iTunes", tmp);
    snprintf(nested_db, sizeof(nested_db), "%s/iTunesDB", nested);
    (void)mkdir(folder, 0700);
    (void)mkdir(parent, 0700);
    (void)mkdir(nested, 0700);
    (void)write_file(drive);
    (void)write_file(stamp);
    (void)write_file(stamp2);

    /* A snapshot newer than every source is a real resume. */
    (void)write_file(snap);
    (void)write_file(dram);
    (void)set_time(snap, 300); (void)set_time(dram, 300);
    (void)set_time(drive, 100); (void)set_time(stamp, 100); (void)set_time(stamp2, 100);
    if (snapshot_drop_stale(tmp, drive, stamp, stamp2))
        failures += fail("a fresh snapshot was dropped") != 0;
    if (!exists(snap))
        failures += fail("the fresh snapshot disappeared") != 0;

    /* A block device's mtime is not updated by writes; either marker must. */
    (void)set_time(stamp, 400);
    if (!snapshot_drop_stale(tmp, drive, stamp, stamp2))
        failures += fail("a snapshot older than the sync marker was kept") != 0;
    if (exists(snap) || exists(dram))
        failures += fail("stale snapshot files were left behind") != 0;

    /* The second marker has the same power (library sync vs USB sync). */
    (void)write_file(snap);
    (void)write_file(dram);
    (void)set_time(snap, 100); (void)set_time(dram, 100);
    (void)set_time(drive, 50); (void)set_time(stamp, 50); (void)set_time(stamp2, 200);
    if (!snapshot_drop_stale(tmp, drive, stamp, stamp2))
        failures += fail("a snapshot older than the USB marker was kept") != 0;

    /* A folder disk's root mtime does not follow a nested iTunesDB rewrite;
     * the nested database is therefore passed as the folder generation. */
    (void)write_file(nested_db);
    (void)write_file(snap);
    (void)write_file(dram);
    (void)set_time(folder, 50); (void)set_time(nested, 50);
    (void)set_time(nested_db, 200);
    (void)set_time(snap, 100); (void)set_time(dram, 100);
    (void)set_time(stamp, 50); (void)set_time(stamp2, 50);
    if (!snapshot_drop_stale(tmp, folder, nested_db, stamp2))
        failures += fail("a newer nested iTunesDB did not invalidate the snapshot") != 0;

    /* The drive itself still works for a regular image. */
    (void)write_file(snap);
    (void)write_file(dram);
    (void)set_time(snap, 100); (void)set_time(dram, 100);
    (void)set_time(drive, 200); (void)set_time(stamp, 50); (void)set_time(stamp2, 50);
    if (!snapshot_drop_stale(tmp, drive, stamp, stamp2))
        failures += fail("a snapshot older than its image was kept") != 0;

    /* Same second, later nanoseconds: a fast sync must still invalidate. */
    (void)write_file(snap);
    (void)write_file(dram);
    (void)set_time_ns(snap, 100, 100); (void)set_time_ns(dram, 100, 100);
    (void)set_time_ns(drive, 50, 0); (void)set_time_ns(stamp, 100, 200);
    (void)set_time_ns(stamp2, 50, 0);
    if (!snapshot_drop_stale(tmp, drive, stamp, stamp2))
        failures += fail("a same-second marker did not invalidate the snapshot") != 0;

    /* PODIUM_RESUME=0 is not the override; only the literal 1 is. */
    (void)write_file(snap);
    (void)write_file(dram);
    (void)set_time(snap, 100); (void)set_time(dram, 100);
    (void)set_time(drive, 900);
    setenv("PODIUM_RESUME", "0", 1);
    if (!snapshot_drop_stale(tmp, drive, stamp, stamp2))
        failures += fail("PODIUM_RESUME=0 disabled the freshness check") != 0;
    unsetenv("PODIUM_RESUME");

    /* The explicit resume override keeps it. */
    (void)write_file(snap);
    (void)write_file(dram);
    (void)set_time(snap, 100); (void)set_time(dram, 100);
    (void)set_time(drive, 900);
    setenv("PODIUM_RESUME", "1", 1);
    if (snapshot_drop_stale(tmp, drive, stamp, stamp2))
        failures += fail("PODIUM_RESUME did not keep the snapshot") != 0;
    unsetenv("PODIUM_RESUME");

    /* Missing snapshot or drive is not an error. */
    unlink(snap);
    if (snapshot_drop_stale(tmp, drive, stamp, stamp2))
        failures += fail("a missing snapshot was reported as dropped") != 0;
    unlink(drive);
    if (snapshot_drop_stale(tmp, drive, stamp, stamp2))
        failures += fail("a missing drive was reported as dropped") != 0;

    if (failures)
        return 1;
    puts("test-snapshot-guard: ok");
    return 0;
}
