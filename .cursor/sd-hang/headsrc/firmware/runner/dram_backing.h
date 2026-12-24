/* Which memory holds guest DRAM, and why the choice is restricted.
 *
 * Guest DRAM is not an ordinary buffer: the runner maps the same bytes at
 * several guest addresses (0x10000000, 0x0, 0x14000000, 0x90000000), so the
 * backing object must be mappable more than once. That rules out a plain
 * anonymous mapping: it is RAM, but no second mapping can refer to it, so
 * the guest's aliases would see unrelated zero pages instead of the same
 * DRAM. An fd-backed object is therefore required, and the object behind it
 * must be RAM: a MAP_SHARED file on /data makes the kernel write every dirty
 * guest page back to the flash, and a store under write-back waits for the
 * card (measured audio stalls of up to 150 ms).
 *
 * The player runs Linux 6.18.56-y2linux (measured; docs/USB-BRIDGE.md), so
 * memfd_create (Linux 3.17+) is the normal mechanism. Android kernels before
 * 5.18 offer /dev/ashmem instead; it is tried next so an older kernel still
 * gets RAM-backed DRAM. If neither works, open fails: there is no fallback
 * to guest-dram.bin unless DRAM_FILE=1 asks for it deliberately, because
 * that fallback is the defect this module exists to prevent.
 *
 * DRAM_BACKING=memfd|ashmem forces one mechanism; DRAM_BACKING=none pretends
 * the kernel offers neither, to prove the failure path; DRAM_BACKING=anon is
 * refused with the alias reason above. DRAM_FILE=1 (or DRAM_BACKING=file)
 * selects the file A/B path. The decision goes to stderr, including the
 * stable marker "DRAM_BACKING_OK <mechanism>" that the deploy script
 * requires before it accepts a start.
 */
#ifndef DRAM_BACKING_H
#define DRAM_BACKING_H

#include <stdint.h>

/* One mechanism. NONE is not a mechanism: it is the forced-failure value
 * DRAM_BACKING=none. */
enum dram_backing_kind {
    DRAM_BACKING_MEMFD = 0,     /* memfd_create: an unnamed file in RAM */
    DRAM_BACKING_ASHMEM,        /* /dev/ashmem: the Android shared-memory device */
    DRAM_BACKING_FILE,          /* guest-dram.bin on the card: A/B only */
    DRAM_BACKING_NONE
};

/* An open backing. fd is -1 before a successful open. ram is 1 for memfd and
 * ashmem and 0 for the file; the snapshot code copies DRAM to and from
 * guest-dram.bin only when ram is 1. */
struct dram_backing {
    int fd;
    int ram;
    enum dram_backing_kind kind;
};

/* Open `size` bytes for guest DRAM. `file_path` is opened only on the
 * deliberate file path. Returns 0 with b->fd set, or -1 after logging why
 * every permitted mechanism failed; the caller must not map DRAM then.
 * Side effects: creates a memfd or opens /dev/ashmem, or creates/truncates
 * file_path for the A/B path, and writes the decision to stderr. */
int dram_backing_open(struct dram_backing *b, uint64_t size, const char *file_path);

/* The mechanism's log name: "memfd", "ashmem", "file", "none". */
const char *dram_backing_name(enum dram_backing_kind kind);

#endif
