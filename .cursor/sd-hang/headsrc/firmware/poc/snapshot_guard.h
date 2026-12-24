#ifndef PODIUM_SNAPSHOT_GUARD_H
#define PODIUM_SNAPSHOT_GUARD_H

/*
 * Snapshot freshness for a guest that may have been suspended while something
 * else wrote its disk. A snapshot holds the guest's cached library and FAT
 * state; resuming one from before a sync can make the first track open read
 * stale clusters. The guard drops such a snapshot so the guest cold boots.
 *
 * Inputs:
 *   tmp     directory holding snap.bin and guest-dram.bin
 *   drive   drive image or block-device node
 *   stamp   optional file whose mtime marks an external library write
 *   stamp2  optional second marker (USB sync and library sync are separate)
 *
 * Returns 1 when a snapshot was dropped, 0 when it is fresh, absent, or
 * PODIUM_RESUME=1 is set. A missing drive or snapshot is not an error.
 */
int snapshot_drop_stale(const char *tmp, const char *drive,
                        const char *stamp, const char *stamp2);

#endif
