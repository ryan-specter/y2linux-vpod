/* Several Rockbox builds on one vPod drive (rb_root.c).
 *
 * The guest sees one folder called /.rockbox, which belongs to whichever build
 * is running: the stock build's real folder, or the build's own
 * /.rockbox-<id>. Music, photos and everything else on the drive stay shared.
 */
#ifndef RB_ROOT_H
#define RB_ROOT_H
#include <stdint.h>

/* rb_root_init() results. */
#define RB_ROOT_OFF      0   /* no build folder was asked for; the stock one is used */
#define RB_ROOT_MAPPED   1   /* the build's folder is shown to the guest as /.rockbox */
#define RB_ROOT_MISSING (-1) /* a build folder was asked for and is not on the disk */

/* Find the folders when ROCKBOX_ROOT names a build's own folder
 * (".rockbox-<id>"). Reads the partition table, the FAT32 boot sector and the
 * root directory; keeps the two directory entries it finds.
 *
 * Returns RB_ROOT_MAPPED when the guest must see the build's folder,
 * RB_ROOT_OFF when this is the stock build (or the disk is not a FAT32 iPod
 * volume, where there is nothing to map), and RB_ROOT_MISSING when a build
 * folder was named but either it or /.rockbox is absent. A missing folder is
 * reported, never papered over: booting one build on another build's
 * /.rockbox is exactly the contamination this hook exists to prevent.
 *
 * Side effects: reads the disk through mach_disk_read_raw() and logs the
 * mapping it found. It changes nothing on the disk and does not touch the
 * guest's view; rb_root_read()/rb_root_write() do that. */
int rb_root_init(void);

/* 1 while a build folder is mapped. */
int rb_root_active(void);

/* Where the two exchanged entries are, for diagnostics and the mapping tests:
 * lba[0]/off[0] is the stock /.rockbox and lba[1]/off[1] the build's folder.
 * Returns 1 when the mapping is on and both entries were found. The places are
 * the disk's own, not the guest's exchanged view. */
int rb_root_entries(uint64_t lba[2], uint32_t off[2]);

/* The guest read n sectors from lba into buf: show it the build's folder as
 * /.rockbox, and the stock folder under the build folder's name. Must be the
 * last transformation applied to a guest read, after the IDE write overlay,
 * or a sector the guest wrote would come back with the unswapped entries. */
void rb_root_read(uint64_t lba, uint32_t n, uint8_t *buf);

/* The guest writes n sectors from buf at lba: returns what goes to the disk
 * (buf, or *copy with the exchange undone; the caller frees *copy). The
 * folders' own cluster numbers are read from the disk at this moment, so a
 * change made outside the guest is never written back as a stale value. */
const uint8_t *rb_root_write(uint64_t lba, uint32_t n, const uint8_t *buf, uint8_t **copy);

#endif
