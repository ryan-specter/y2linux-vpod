/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Minimal Rockbox 4.0 plugin runtime startup: emits the 28-byte .header
 * section checked by Rockbox's loader, zeroes .bss, flushes dcache, and
 * forwards freestanding compiler-emitted memset/memcpy calls to rb->*. */

#include "rb_api.h"

extern unsigned char plugin_start_addr[];
extern unsigned char plugin_bss_start[];
extern unsigned char plugin_end_addr[];

/* Placed explicitly in .data so clearing .bss never zeroes the API table
 * pointer that Rockbox's loader populated before calling plugin__start(). */
const struct rb_plugin_api *rb __attribute__((section(".data"), used)) = NULL;

enum rb_plugin_status plugin__start(const void *parameter)
{
    uintptr_t bss_lo = (uintptr_t)&plugin_bss_start[0];
    uintptr_t bss_hi = (uintptr_t)&plugin_end_addr[0];

    if (bss_hi > bss_lo)
        rb->memset(plugin_bss_start, 0, (size_t)(bss_hi - bss_lo));
    rb->commit_dcache();
    return plugin_start(parameter);
}

const struct rb_plugin_header __header
    __attribute__((section(".header"), used)) = {
    .magic       = RB_PLUGIN_MAGIC,
    .target_id   = RB_TARGET_ID_IPOD6G,
    .api_version = RB_PLUGIN_API_VERSION,
    .load_addr   = plugin_start_addr,
    .end_addr    = plugin_end_addr,
    .entry_point = plugin__start,
    .api         = &rb,
    .api_size    = sizeof(struct rb_plugin_api),
};

/* GCC may synthesize calls to memset/memcpy for struct copies or zeroing.
 * Forward them to Rockbox's own implementations in the API table. */
void *memset(void *dst, int c, size_t n)
{
    return rb->memset(dst, c, n);
}

void *memcpy(void *dst, const void *src, size_t n)
{
    return rb->memcpy(dst, src, n);
}
