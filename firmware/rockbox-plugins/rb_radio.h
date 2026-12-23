/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host radio and YouTube Music hypercall bridge (0x101) for Rockbox plugins.
 *
 * Speaks the exact wire contract in docs/GUEST-MENUS.md and
 * firmware/runner/s5l8702.c (s5l8702_radio_data), returning tab-separated
 * replies from podium-radio-ctl and iridium-youtube-ctl on the Linux host.
 *
 * Calls are synchronous and can take up to the host tool's deadline (10 s for
 * scans, 20-35 s for Wi-Fi/BT connect or YouTube lists), so plugins invoke
 * them on screen open or item selection, never inside list_get_name callbacks. */

#ifndef RB_RADIO_H
#define RB_RADIO_H

#include <stdint.h>

/* Wire operation numbers matching firmware/runner/s5l8702.c. */
enum rb_radio_op {
    RB_OP_FEATURES       = 1,
    RB_OP_BT_STATE       = 2,
    RB_OP_BT_SCAN        = 3,
    RB_OP_BT_PAIR        = 4,
    RB_OP_BT_CONNECT     = 5,
    RB_OP_BT_FORGET      = 6,
    RB_OP_WIFI_STATE     = 7,
    RB_OP_WIFI_SCAN      = 8,
    RB_OP_WIFI_JOIN      = 9,
    RB_OP_AUDIO_ROUTES   = 10,
    RB_OP_AUDIO_ROUTE    = 11,
    RB_OP_ASK_TEXT       = 12,
    RB_OP_BT_LIST        = 13,
    RB_OP_BT_DISCONNECT  = 14,
    RB_OP_BT_POWER       = 15,
    RB_OP_WIFI_POWER     = 16,
    RB_OP_WIFI_SAVED     = 17,
    RB_OP_WIFI_FORGET    = 18,
    RB_OP_YTM_STATE      = 19,
    RB_OP_YTM_AUTH_BEGIN = 20,
    RB_OP_YTM_AUTH_POLL  = 21,
    RB_OP_YTM_LOGOUT     = 22,
    RB_OP_YTM_LIKED      = 23,
    RB_OP_YTM_PLAYLISTS  = 24,
    RB_OP_YTM_PLAYLIST   = 25,
    RB_OP_YTM_DOWNLOAD   = 26,
    RB_OP_YTM_SEARCH     = 27,
    RB_OP_SYSTEM_POWEROFF = 39,
};

/* Return codes from rb_radio_call(), matching the host runner's values. */
enum rb_radio_status {
    RB_RADIO_ANSWERED   = 0,
    RB_RADIO_NO_CONTROL = -1, /* host has no radio bridge or tool missing */
    RB_RADIO_FAILED     = -2, /* tool ran and exited non-zero */
    RB_RADIO_TIMED_OUT  = -3, /* tool exceeded host deadline and was killed */
};

/* Execute hypercall 0x101 with `op` and optional NUL-terminated `request`.
 * Writes NUL-terminated host stdout into `reply` (at most `capacity` bytes).
 * Returns RB_RADIO_ANSWERED (0) or a negative enum rb_radio_status code. */
int rb_radio_call(enum rb_radio_op op, const char *request,
                  char *reply, uint32_t capacity);

/* Human-readable error text for negative rb_radio_status values, or NULL. */
const char *rb_radio_status_text(int status);

/* Pointer to non-empty line `index` (0-based) within `reply`, or NULL. */
const char *rb_radio_line(const char *reply, uint32_t index);

/* Number of non-empty lines in `reply`. */
uint32_t rb_radio_line_count(const char *reply);

/* Copy tab-separated field `index` (0-based) from `line` into `out` (NUL-terminated).
 * Returns 1 if the field exists, 0 if the line ended before that field. */
int rb_radio_field(const char *line, uint32_t index, char *out, uint32_t capacity);

/* Returns 1 if the last non-empty line of `reply` has first field "ok". */
int rb_radio_is_ok(const char *reply);

/* Finds the first "error\t<detail>" line in `reply`; copies detail into `out`
 * (if non-NULL and capacity > 0) and returns 1, else returns 0. */
int rb_radio_error_detail(const char *reply, char *out, uint32_t capacity);

/* Freestanding string helpers (zero libc dependency). */
uint32_t rb_str_len(const char *s);
int rb_str_eq(const char *a, const char *b);
int rb_str_has(const char *s, char c);
void rb_str_copy(char *dst, uint32_t capacity, const char *src);
void rb_str_add(char *dst, uint32_t capacity, const char *src);
void rb_mem_zero(void *dst, uint32_t n);

#ifdef RB_HOST_TEST
/* Parameter block exposed to host unit tests so mocks can inspect requests
 * and write replies through the exact same layout as the guest trap. */
struct rb_radio_block {
    uint32_t op;
    uintptr_t request;
    uint32_t request_len;
    uintptr_t reply;
    uint32_t reply_size;
    uint32_t ticket;
};

/* Provided by host unit tests instead of executing ARM UDF 0xe7f600f5. */
int rb_radio_trap(uintptr_t block_addr);
#endif

#endif /* RB_RADIO_H */
