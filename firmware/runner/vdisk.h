/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* The virtual disk: the iPod's disk built from a folder (vdisk.c). */
#ifndef VDISK_H
#define VDISK_H
#include <stdint.h>

struct vdisk_config {
    const char *root;           /* the folder of the FAT32 volume; guest writes persist here by default */
    const char *firmware;       /* the firmware partition: the Firmware-* file of the IPSW */
    const char *manifest;       /* NULL, or lines "path in the volume<TAB>host file": more files */
    const char *manifest_extra; /* NULL, or a second such list, added after the first */
    uint64_t size_bytes;        /* the disk size */
    uint64_t free_bytes;        /* the free space the volume shows */
    uint32_t sector_size;       /* 0 = auto, 512 = Video 5G, 4096 = Classic logical blocks */
};

/* Build the disk. Returns 0 on success. */
int vdisk_open(const struct vdisk_config *cfg);
void vdisk_close(void);

/* 1 after vdisk_open() succeeded */
int vdisk_active(void);

/* The size in 512-byte sectors */
uint64_t vdisk_sectors(void);

/* Read n sectors from lba. Never fails: a sector without content is zero. */
void vdisk_read(uint64_t lba, uint32_t n, uint8_t *buf);

/* 1 when the folder is live: guest writes go back into the host folder.
 * VDISK_READONLY=1 keeps the old read-only folder disk with an IDE overlay. */
int vdisk_live(void);

/* Write sectors from the guest. Returns 0 when accepted. */
int vdisk_write(uint64_t lba, uint32_t n, const uint8_t *buf);

/* 1 when sectors changed since the last successful flush. */
int vdisk_dirty(void);

/* Write guest file changes back to the host folder. Returns 0 on success. */
int vdisk_flush(void);

/* A hash of the layout (names, sizes, dates, size): written sectors (the
 * overlay) fit only the same layout */
uint32_t vdisk_layout_id(void);


#endif
