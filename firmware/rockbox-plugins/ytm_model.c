/* SPDX-License-Identifier: GPL-2.0-or-later */

/* YouTube Music hypercall 0x101 client and TSV reply parser.
 *
 * Uses one static 8 KiB reply buffer in .bss so 50+ track replies fit cleanly
 * without consuming Rockbox's limited plugin thread stack. Compiled without
 * libc or libgcc division helpers. */

#include "ytm_model.h"
#include "rb_radio.h"
#include <stddef.h>

/* Default device-code verification URL shown when the host omits field 2. */
#define YTM_DEFAULT_VERIFY_URL "google.com/device"

/* Shared hypercall reply buffer in .bss (8 KiB holds ~50 full track lines). */
static char reply[8192];

/* Shared download request buffer in .bss: id + '\t' + title + '\t' + artist. */
static char download_req[YTM_ID_LEN + YTM_TITLE_LEN + YTM_DETAIL_LEN + 4u];

/* Copy `text` (or empty string if NULL) into `m->notice`. */
static void set_notice(struct ytm_model *m, const char *text)
{
    rb_str_copy(m->notice, sizeof m->notice, text ? text : "");
}

/* Record the most specific error message from a failed hypercall: prefer a
 * host-supplied `error\t<detail>` line, then the transport status text. */
static void note_error(struct ytm_model *m, int status, const char *buf)
{
    const char *msg;

    if (rb_radio_error_detail(buf, m->notice, sizeof m->notice))
        return;
    msg = rb_radio_status_text(status);
    set_notice(m, msg ? msg : "YouTube Music failed");
}

/* Advance `*cursor` to the next non-empty line in a NUL-terminated reply
 * buffer and return its start pointer, or NULL when no lines remain.
 * Single-pass linear scan avoids O(N^2) line indexing on 50+ track replies. */
static const char *next_line(const char **cursor)
{
    const char *p = *cursor;

    while (p && *p) {
        const char *line;

        while (*p == '\n' || *p == '\r')
            p++;
        if (!*p)
            break;
        line = p;
        while (*p && *p != '\n')
            p++;
        if (*p == '\n')
            p++;
        *cursor = p;
        return line;
    }
    *cursor = p;
    return NULL;
}

/* Decode track lines (`id\tduration\ttitle\tartist\talbum\tthumb`) from
 * `buf` into `m->items[0..YTM_MAX_ITEMS-1]`. Stores only the real artist in
 * `detail` (left empty if field 3 is absent/empty) so download requests never
 * pass a duration string as an artist tag. */
static void parse_tracks(struct ytm_model *m, const char *buf)
{
    const char *cursor = buf;
    const char *ln;

    m->count = 0;
    while (m->count < YTM_MAX_ITEMS && (ln = next_line(&cursor)) != NULL) {
        struct ytm_item *it = &m->items[m->count];

        if (!rb_radio_field(ln, 0, it->id, sizeof it->id) || !it->id[0])
            continue;
        if (rb_str_eq(it->id, "ok") || rb_str_eq(it->id, "error"))
            continue;
        if (!rb_radio_field(ln, 2, it->title, sizeof it->title) || !it->title[0])
            continue;
        it->detail[0] = 0;
        rb_radio_field(ln, 3, it->detail, sizeof it->detail);
        m->count++;
    }
}

/* Decode playlist lines (`id\tcount\ttitle`) from `buf` into
 * `m->items[0..YTM_MAX_ITEMS-1]`. Field 1 (`count`) may be empty (for example
 * on synthetic Liked Music / Liked Videos shortcuts). */
static void parse_playlists(struct ytm_model *m, const char *buf)
{
    const char *cursor = buf;
    const char *ln;

    m->count = 0;
    while (m->count < YTM_MAX_ITEMS && (ln = next_line(&cursor)) != NULL) {
        struct ytm_item *it = &m->items[m->count];

        if (!rb_radio_field(ln, 0, it->id, sizeof it->id) || !it->id[0])
            continue;
        if (rb_str_eq(it->id, "ok") || rb_str_eq(it->id, "error"))
            continue;
        if (!rb_radio_field(ln, 2, it->title, sizeof it->title) || !it->title[0])
            continue;
        it->detail[0] = 0;
        rb_radio_field(ln, 1, it->detail, sizeof it->detail);
        m->count++;
    }
}

void ytm_init(struct ytm_model *m)
{
    if (!m)
        return;
    rb_mem_zero(m, (uint32_t)sizeof *m);
    rb_str_copy(m->verify_url, sizeof m->verify_url, YTM_DEFAULT_VERIFY_URL);
}

int ytm_refresh_account(struct ytm_model *m)
{
    char f0[24];
    char f1[8];
    char f2[YTM_WHO_LEN];
    const char *ln;
    int res;

    if (!m)
        return 0;
    m->signed_in = 0;
    m->who[0] = 0;
    res = rb_radio_call(RB_OP_YTM_STATE, NULL, reply, (uint32_t)sizeof reply);
    if (res < 0) {
        note_error(m, res, reply);
        return 0;
    }
    if (rb_radio_error_detail(reply, m->notice, sizeof m->notice))
        return 0;

    ln = rb_radio_line(reply, 0);
    if (rb_radio_field(ln, 0, f0, sizeof f0) && rb_str_eq(f0, "signed_in") &&
        rb_radio_field(ln, 1, f1, sizeof f1) && rb_str_eq(f1, "1")) {
        m->signed_in = 1;
        f2[0] = 0;
        rb_radio_field(ln, 2, f2, sizeof f2);
        rb_str_copy(m->who, sizeof m->who, f2[0] ? f2 : "YouTube Music");
    }
    set_notice(m, "");
    return 1;
}

int ytm_auth_begin(struct ytm_model *m)
{
    char f0[24];
    char f1[YTM_CODE_LEN];
    char f2[YTM_URL_LEN];
    const char *ln;
    int res;

    if (!m)
        return 0;
    m->code[0] = 0;
    rb_str_copy(m->verify_url, sizeof m->verify_url, YTM_DEFAULT_VERIFY_URL);
    res = rb_radio_call(RB_OP_YTM_AUTH_BEGIN, NULL, reply, (uint32_t)sizeof reply);
    if (res < 0) {
        note_error(m, res, reply);
        return 0;
    }

    ln = rb_radio_line(reply, 0);
    if (rb_radio_field(ln, 0, f0, sizeof f0) && rb_str_eq(f0, "code") &&
        rb_radio_field(ln, 1, f1, sizeof f1) && f1[0]) {
        rb_str_copy(m->code, sizeof m->code, f1);
        f2[0] = 0;
        if (rb_radio_field(ln, 2, f2, sizeof f2) && f2[0])
            rb_str_copy(m->verify_url, sizeof m->verify_url, f2);
        set_notice(m, "");
        return 1;
    }
    if (!rb_radio_error_detail(reply, m->notice, sizeof m->notice))
        set_notice(m, "Could not start sign-in");
    return 0;
}

int ytm_auth_poll(struct ytm_model *m)
{
    char f0[24];
    char f1[YTM_WHO_LEN];
    const char *ln;
    int res;

    if (!m)
        return 0;
    res = rb_radio_call(RB_OP_YTM_AUTH_POLL, NULL, reply, (uint32_t)sizeof reply);
    if (res < 0) {
        note_error(m, res, reply);
        return 0;
    }

    ln = rb_radio_line(reply, 0);
    if (rb_radio_field(ln, 0, f0, sizeof f0)) {
        if (rb_str_eq(f0, "pending")) {
            set_notice(m, "Waiting for sign-in");
            return 0;
        }
        if (rb_str_eq(f0, "slow_down")) {
            set_notice(m, "Wait a moment, try again");
            return 0;
        }
        if (rb_str_eq(f0, "ok")) {
            m->signed_in = 1;
            f1[0] = 0;
            rb_radio_field(ln, 1, f1, sizeof f1);
            rb_str_copy(m->who, sizeof m->who, f1[0] ? f1 : "Signed in");
            m->code[0] = 0;
            set_notice(m, "");
            return 1;
        }
    }
    if (!rb_radio_error_detail(reply, m->notice, sizeof m->notice))
        set_notice(m, "Sign-in failed");
    return 0;
}

int ytm_logout(struct ytm_model *m)
{
    int res;

    if (!m)
        return 0;
    res = rb_radio_call(RB_OP_YTM_LOGOUT, NULL, reply, (uint32_t)sizeof reply);
    if (res < 0) {
        note_error(m, res, reply);
        return 0;
    }
    if (rb_radio_error_detail(reply, m->notice, sizeof m->notice))
        return 0;
    if (!rb_radio_is_ok(reply)) {
        set_notice(m, "Sign-out failed");
        return 0;
    }
    m->signed_in = 0;
    m->who[0] = 0;
    m->code[0] = 0;
    set_notice(m, "");
    return 1;
}

int ytm_load_liked(struct ytm_model *m)
{
    int res;

    if (!m)
        return 0;
    m->count = 0;
    res = rb_radio_call(RB_OP_YTM_LIKED, NULL, reply, (uint32_t)sizeof reply);
    if (res < 0) {
        note_error(m, res, reply);
        return 0;
    }
    if (rb_radio_error_detail(reply, m->notice, sizeof m->notice))
        return 0;
    parse_tracks(m, reply);
    if (!m->count)
        set_notice(m, m->signed_in ? "Liked Music is empty" : "Sign in first");
    else
        set_notice(m, "");
    return 1;
}

int ytm_load_playlists(struct ytm_model *m)
{
    int res;

    if (!m)
        return 0;
    m->count = 0;
    res = rb_radio_call(RB_OP_YTM_PLAYLISTS, NULL, reply, (uint32_t)sizeof reply);
    if (res < 0) {
        note_error(m, res, reply);
        return 0;
    }
    if (rb_radio_error_detail(reply, m->notice, sizeof m->notice))
        return 0;
    parse_playlists(m, reply);
    if (!m->count)
        set_notice(m, m->signed_in ? "No playlists" : "Sign in first");
    else
        set_notice(m, "");
    return 1;
}

int ytm_load_playlist(struct ytm_model *m, const char *id)
{
    int res;

    if (!m)
        return 0;
    m->count = 0;
    if (!id || !id[0]) {
        set_notice(m, "Missing playlist id");
        return 0;
    }
    res = rb_radio_call(RB_OP_YTM_PLAYLIST, id, reply, (uint32_t)sizeof reply);
    if (res < 0) {
        note_error(m, res, reply);
        return 0;
    }
    if (rb_radio_error_detail(reply, m->notice, sizeof m->notice))
        return 0;
    parse_tracks(m, reply);
    if (!m->count)
        set_notice(m, "Playlist is empty");
    else
        set_notice(m, "");
    return 1;
}

int ytm_search(struct ytm_model *m, const char *query)
{
    int res;

    if (!m)
        return 0;
    m->count = 0;
    if (!query || !query[0]) {
        set_notice(m, "Empty query");
        return 0;
    }
    res = rb_radio_call(RB_OP_YTM_SEARCH, query, reply, (uint32_t)sizeof reply);
    if (res < 0) {
        note_error(m, res, reply);
        return 0;
    }
    if (rb_radio_error_detail(reply, m->notice, sizeof m->notice))
        return 0;
    parse_tracks(m, reply);
    if (!m->count)
        set_notice(m, "No results");
    else
        set_notice(m, "");
    return 1;
}

int ytm_download(struct ytm_model *m, const struct ytm_item *item,
                 struct ytm_song *song,
                 int (*progress)(const struct rb_radio_job *job, void *ctx),
                 void *ctx)
{
    int state;

    if (!m || !song)
        return 0;
    if (!item || !item->id[0]) {
        set_notice(m, "Invalid track");
        return 0;
    }
    /* Wire format is `id\ttitle\tartist` so the host downloader names and tags
     * the resulting file properly instead of naming it after the video id. */
    download_req[0] = 0;
    rb_str_add(download_req, (uint32_t)sizeof download_req, item->id);
    rb_str_add(download_req, (uint32_t)sizeof download_req, "\t");
    rb_str_add(download_req, (uint32_t)sizeof download_req, item->title);
    rb_str_add(download_req, (uint32_t)sizeof download_req, "\t");
    rb_str_add(download_req, (uint32_t)sizeof download_req, item->detail);

    state = rb_radio_job_start(&song->job, RB_OP_YTM_DOWNLOAD, download_req,
                               reply, (uint32_t)sizeof reply);
    if (state < 0) {
        set_notice(m, "Update Iridium on your Y2, then try again.");
        return 0;
    }
    while (state > 0) {
        state = rb_radio_job_look(&song->job, reply, (uint32_t)sizeof reply);
        if (state > 0 && !progress(&song->job, ctx)) {
            rb_radio_job_stop(&song->job);
            set_notice(m, "");
            return 0;
        }
    }
    if (state < 0) {
        note_error(m, RB_RADIO_FAILED, reply);
    } else if (rb_radio_job_file(reply, song->name, (uint32_t)sizeof song->name,
                                 &song->bytes)) {
        set_notice(m, "");
        return 1;
    } else if (!rb_radio_error_detail(reply, m->notice, sizeof m->notice)) {
        set_notice(m, "Download failed");
    }
    rb_radio_job_stop(&song->job);
    return 0;
}

void ytm_format_track(const struct ytm_item *item, char *out, uint32_t capacity)
{
    if (!out || !capacity)
        return;
    if (!item) {
        out[0] = 0;
        return;
    }
    rb_str_copy(out, capacity, item->title);
    if (item->detail[0]) {
        rb_str_add(out, capacity, " - ");
        rb_str_add(out, capacity, item->detail);
    }
}

void ytm_format_playlist(const struct ytm_item *item, char *out, uint32_t capacity)
{
    if (!out || !capacity)
        return;
    if (!item) {
        out[0] = 0;
        return;
    }
    rb_str_copy(out, capacity, item->title);
    if (item->detail[0]) {
        rb_str_add(out, capacity, " (");
        rb_str_add(out, capacity, item->detail);
        rb_str_add(out, capacity, ")");
    }
}
