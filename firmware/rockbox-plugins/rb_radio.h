/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host radio and YouTube Music hypercall bridge (0x101) for Rockbox plugins.
 *
 * Speaks the exact wire contract in docs/GUEST-MENUS.md and
 * firmware/runner/s5l8702.c (s5l8702_radio_data), returning tab-separated
 * replies from podium-radio-ctl and iridium-youtube-ctl on the Linux host.
 *
 * Slow operations can run as host jobs (ops 29 to 32) so the guest keeps
 * running and the plugin can draw its own progress splash. Short state
 * queries use the synchronous form, never inside list_get_name callbacks. */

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
    RB_OP_JOB_START      = 29,
    RB_OP_JOB_LOOK       = 30,
    RB_OP_JOB_STOP       = 31,
    RB_OP_JOB_READ       = 32,
    RB_OP_SYSTEM_POWEROFF = 39,
    RB_OP_THEMES_LIST    = 42,
    RB_OP_THEMES_INFO    = 43,
    RB_OP_THEMES_PREVIEW = 44,
    RB_OP_THEMES_GET     = 45,
    /* FM radio: state, mode (off|on|alt) and opening Iridium's Radio GUI. */
    RB_OP_FM_STATE       = 46,
    RB_OP_FM_MODE        = 47,
    RB_OP_FM_OPEN        = 48,
    /* FM radio controls for the Rockbox theme GUI: power on|off, tune GHz,
     * seek up|down, scan step, station list, host audio relay on|off|status
     * and the platform RDS psn/rt text. */
    RB_OP_FM_POWER       = 51,
    RB_OP_FM_TUNE        = 52,
    RB_OP_FM_SEEK        = 53,
    RB_OP_FM_SCAN        = 54,
    RB_OP_FM_STATIONS    = 55,
    RB_OP_FM_AUDIO       = 56,
    RB_OP_FM_RDS         = 57,
    /* USB cable prompt: state (ask, pref, answer) and the answer word
     * (shown, charge or sync; the plugin's Connect button sends sync). */
    RB_OP_USB_CABLE_STATE  = 49,
    RB_OP_USB_CABLE_ANSWER = 50,
};

/* A host job started with rb_radio_job_start(). */
struct rb_radio_job {
    int id;
    int percent;      /* -1 when the tool has not reported one */
    uint32_t done;
    uint32_t total;
    uint32_t speed;
    int left;
    char text[96];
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

/* Start `op` as a host job. Returns 1 when it runs (job->id set), 0 when the
 * host refused (reply has its error line), or -1 when the bridge has no job
 * support (caller should use the synchronous operation instead). */
int rb_radio_job_start(struct rb_radio_job *job, enum rb_radio_op op,
                       const char *request, char *reply, uint32_t capacity);

/* Poll a job. Returns 1 while it runs (updating `job`), 0 when it has ended
 * (reply holds the tool's own lines), or -1 on transport failure. */
int rb_radio_job_look(struct rb_radio_job *job, char *reply, uint32_t capacity);

/* Read from the file a finished job made. `bytes` must not reach past its
 * end. Returns 1 when all of them are in `out`. */
int rb_radio_job_read(const struct rb_radio_job *job, uint32_t offset,
                      void *out, uint32_t bytes);

/* A finished job's `ok\tNAME\tBYTES` line. Returns 0 when it made no file. */
int rb_radio_job_file(const char *reply, char *name, uint32_t capacity,
                      uint32_t *bytes);

/* Cancel a running job, or drop what a finished one made, and forget it. */
void rb_radio_job_stop(struct rb_radio_job *job);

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
