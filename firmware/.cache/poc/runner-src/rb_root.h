/* Several Rockbox builds on one vPod drive (rb_root.c). */
#ifndef RB_ROOT_H
#define RB_ROOT_H
#include <stdint.h>

/* Find the folders when ROCKBOX_ROOT names a build's own folder
 * (".rockbox-<id>"); without it, or without either folder, nothing changes. */
void rb_root_init(void);

/* The guest read n sectors from lba into buf: show it the build's folder
 * as /.rockbox. */
void rb_root_read(uint64_t lba, uint32_t n, uint8_t *buf);

/* The guest writes n sectors from buf at lba: returns what goes to the disk
 * (buf, or *copy with the exchange undone; the caller frees *copy). */
const uint8_t *rb_root_write(uint64_t lba, uint32_t n, const uint8_t *buf, uint8_t **copy);

#endif
