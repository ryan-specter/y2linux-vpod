/* The disk's extent map: one drive, bytes from more than one place (disk_extent.c).
 *
 * The vPod drive is one iPod disk to the guest and to a computer, but not all
 * of its bytes have to live on the same hardware. The firmware partition is
 * read once at boot and never grows; keeping it on the internal MMC makes that
 * read as fast as the board allows and leaves the card for the library. The
 * map below is how the runtime is told which sectors come from where without
 * changing a single byte of the partition table the guest parses.
 */
#ifndef DISK_EXTENT_H
#define DISK_EXTENT_H
#include <stdint.h>

/* Load the map at path into the table, replacing any earlier one. A missing
 * path, an unreadable file or a file with no usable line leaves the table
 * empty (every sector then comes from the disk itself), which is the state a
 * player without an extent map is in. Returns the number of extents loaded. */
int disk_extent_load(const char *path);

/* Release the table and close the stores it opened. Safe to call twice. */
void disk_extent_close(void);

/* 1 while at least one extent is loaded. */
int disk_extent_active(void);

/* Overwrite the sectors of buf that an extent covers with the extent's bytes.
 * The caller fills buf from the disk first, so an unmapped sector keeps the
 * disk's content. Reads that touch no extent cost one loop over the table.
 * Inputs: lba is the disk sector, n the count, buf n*512 bytes. Side effects:
 * pread on the extent stores. A store that cannot answer leaves the disk's
 * bytes in place. */
void disk_extent_apply_read(uint64_t lba, uint32_t n, uint8_t *buf);

/* Mirror the covered sectors of a write into their stores, so a store never
 * drifts from the disk it stands in for. The caller has already written the
 * disk. Inputs: lba, n and buf as a write. Returns the number of sectors
 * mirrored. A store opened read-only, or a file shorter than the write, is
 * skipped once with a log line (the disk still has the bytes). */
uint32_t disk_extent_write(uint64_t lba, uint32_t n, const uint8_t *buf);

/* Flush the stores to their media (guest sleep, reboot, power off). */
void disk_extent_sync(void);

#endif
