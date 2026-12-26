/* SPDX-License-Identifier: GPL-2.0-or-later */

/* YouTube Music state model for the native Rockbox 4.0 (ipod6g) plugin.
 *
 * Wraps hypercall 0x101 operations 19..27 (account state, OAuth device code
 * sign-in, logout, liked music, playlists, playlist tracks, search and
 * downloads as a host job). All network I/O, OAuth token storage
 * (/data/iridium/youtube-auth.json) and downloading run on the Linux host;
 * this module parses the tab-separated replies into bounded
 * freestanding structs with no libc or heap dependencies. */

#ifndef YTM_MODEL_H
#define YTM_MODEL_H

#include <stdint.h>

#include "rb_radio.h"

/* Maximum tracks or playlists retained from a single host reply.
 * Sized to hold full 50-track playlist replies with headroom. */
#define YTM_MAX_ITEMS  64u

/* Fixed field capacities matching host wire limits and preventing overflow. */
#define YTM_ID_LEN     96u
#define YTM_TITLE_LEN  160u
#define YTM_DETAIL_LEN 64u
#define YTM_WHO_LEN    64u
#define YTM_NOTICE_LEN 96u
#define YTM_CODE_LEN   24u
#define YTM_URL_LEN    96u

/* One playlist or track entry decoded from a host tab-separated reply.
 * For playlists, `detail` holds the optional track count text; for tracks,
 * `detail` holds the artist name (empty when the host supplies no artist). */
struct ytm_item {
    char id[YTM_ID_LEN];
    char title[YTM_TITLE_LEN];
    char detail[YTM_DETAIL_LEN];
};

/* Complete YouTube Music state cached by the plugin.
 * Callers keep instances in static (.bss) storage rather than on the small
 * Rockbox plugin stack. */
struct ytm_model {
    int signed_in;
    char who[YTM_WHO_LEN];
    char notice[YTM_NOTICE_LEN];
    char code[YTM_CODE_LEN];
    char verify_url[YTM_URL_LEN];
    uint32_t count;
    struct ytm_item items[YTM_MAX_ITEMS];
};

/* Zero all fields in `m` and set the default verification URL.
 * Side effects: overwrites `*m`. Does not issue any hypercall. */
void ytm_init(struct ytm_model *m);

/* Query RB_OP_YTM_STATE and update `m->signed_in`, `m->who` and `m->notice`.
 * Returns 1 when the host answered without error, 0 on transport or host error. */
int ytm_refresh_account(struct ytm_model *m);

/* Request a new Google device-flow user code via RB_OP_YTM_AUTH_BEGIN.
 * Populates `m->code` and `m->verify_url` (defaulting to "google.com/device").
 * Returns 1 when a non-empty user code was received, 0 otherwise. */
int ytm_auth_begin(struct ytm_model *m);

/* Poll the pending device sign-in once via RB_OP_YTM_AUTH_POLL.
 * On completion sets `m->signed_in = 1`, `m->who`, clears `m->code` and
 * returns 1. While pending, slowed down, or on error sets `m->notice` and
 * returns 0. */
int ytm_auth_poll(struct ytm_model *m);

/* Sign out via RB_OP_YTM_LOGOUT, clearing the shared host auth file.
 * On success clears `m->signed_in`, `m->who`, `m->code` and returns 1.
 * On error populates `m->notice` and returns 0. */
int ytm_logout(struct ytm_model *m);

/* Load Liked Music tracks via RB_OP_YTM_LIKED into `m->items[0..m->count-1]`.
 * Returns 1 on a valid host response (even if empty), 0 on error. */
int ytm_load_liked(struct ytm_model *m);

/* Load the signed-in account's playlists via RB_OP_YTM_PLAYLISTS into
 * `m->items[0..m->count-1]`. Returns 1 on valid response, 0 on error. */
int ytm_load_playlists(struct ytm_model *m);

/* Load tracks for playlist `id` via RB_OP_YTM_PLAYLIST into
 * `m->items[0..m->count-1]`. Returns 1 on valid response, 0 on error. */
int ytm_load_playlist(struct ytm_model *m, const char *id);

/* Search YouTube Music for `query` via RB_OP_YTM_SEARCH and populate
 * `m->items[0..m->count-1]`. Returns 1 on valid response, 0 on error. */
int ytm_search(struct ytm_model *m, const char *query);

/* A song the host has fetched, to be read with rb_radio_job_read(). The caller
 * ends the job with rb_radio_job_stop(). */
struct ytm_song {
    struct rb_radio_job job;
    char name[160];
    uint32_t bytes;
};

/* Fetch `item` on the host as a job of RB_OP_YTM_DOWNLOAD (wire request
 * `id\ttitle\tartist`) and call `progress` until it ends; its 0 stops the
 * download. Returns 1 with `song` filled in, or 0 with the reason in
 * `m->notice`, which is empty when `progress` stopped it. */
int ytm_download(struct ytm_model *m, const struct ytm_item *item,
                 struct ytm_song *song,
                 int (*progress)(const struct rb_radio_job *job, void *ctx),
                 void *ctx);

/* Format a track item as "<title> - <artist>" when artist (`detail`) is
 * non-empty, or "<title>" otherwise. Always NUL-terminates `out` when
 * `capacity > 0`. */
void ytm_format_track(const struct ytm_item *item, char *out, uint32_t capacity);

/* Format a playlist item as "<title> (<count>)" when count (`detail`) is
 * non-empty, or "<title>" otherwise. Always NUL-terminates `out` when
 * `capacity > 0`. */
void ytm_format_playlist(const struct ytm_item *item, char *out, uint32_t capacity);

#endif /* YTM_MODEL_H */
