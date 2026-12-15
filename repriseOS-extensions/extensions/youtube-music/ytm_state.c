/* SPDX-License-Identifier: GPL-3.0-only */

/* YouTube Music model over hypercall 0x101. The host owns OAuth, search,
 * playlist discovery and downloading; this module only reads the same
 * tab-separated lines the Linux YouTube screen reads. */

#include "ytm_state.h"
#include "radio.h"
#include <stddef.h>

/* The host's answer, as one buffer instead of one per call: a reply is 8 KiB
 * for a track list, and the guest's extension stack is small. */
static char reply[8192];

static int str_eq(const char *a, const char *b)
{
    uint32_t i = 0;

    while (a && b && a[i] && b[i]) {
        if (a[i] != b[i])
            return 0;
        i++;
    }
    return a && b && a[i] == b[i];
}

static void clear_items(struct ytm_model *m)
{
    m->count = 0;
}

static void set_notice(struct ytm_model *m, const char *text)
{
    radio_copy(m->notice, sizeof m->notice, text ? text : "");
}

static void note_error(struct ytm_model *m, int result, const char *reply)
{
    const char *msg = radio_status_text(result);

    if (radio_error_detail(reply, m->notice, sizeof m->notice))
        return;
    set_notice(m, msg ? msg : "YouTube Music failed");
}

static int reply_ok(const char *reply)
{
    return radio_is_ok(reply);
}

void ytm_init(struct ytm_model *m)
{
    uint32_t i;
    uint8_t *p = (uint8_t *)m;

    for (i = 0; i < sizeof *m; i++)
        p[i] = 0;
}

void ytm_refresh_account(struct ytm_model *m)
{
    char f0[24], f1[8], f2[64];

    int res = radio_call(RADIO_OP_YTM_STATE, NULL, reply, sizeof reply);

    m->signed_in = 0;
    m->who[0] = 0;
    if (res < 0) {
        note_error(m, res, reply);
        return;
    }
    const char *ln = radio_line(reply, 0);

    if (radio_field(ln, 0, f0, sizeof f0) && str_eq(f0, "signed_in") &&
        radio_field(ln, 1, f1, sizeof f1) && str_eq(f1, "1")) {
        m->signed_in = 1;
        radio_field(ln, 2, f2, sizeof f2);
        radio_copy(m->who, sizeof m->who, f2[0] ? f2 : "YouTube Music");
        set_notice(m, "");
        return;
    }
    set_notice(m, "");
}

void ytm_auth_begin(struct ytm_model *m)
{
    char f0[24], f1[24], f2[96];

    m->code[0] = 0;
    radio_copy(m->verify_url, sizeof m->verify_url, "google.com/device");
    int res = radio_call(RADIO_OP_YTM_AUTH_BEGIN, NULL, reply, sizeof reply);

    if (res < 0) {
        note_error(m, res, reply);
        return;
    }
    const char *ln = radio_line(reply, 0);

    if (radio_field(ln, 0, f0, sizeof f0) && str_eq(f0, "code")) {
        radio_field(ln, 1, f1, sizeof f1);
        radio_field(ln, 2, f2, sizeof f2);
        radio_copy(m->code, sizeof m->code, f1);
        if (f2[0])
            radio_copy(m->verify_url, sizeof m->verify_url, f2);
        set_notice(m, "");
        return;
    }
    if (!radio_error_detail(reply, m->notice, sizeof m->notice))
        set_notice(m, "Could not start sign-in");
}

void ytm_auth_poll(struct ytm_model *m)
{
    char f0[24], f1[64], f2[32];

    int res = radio_call(RADIO_OP_YTM_AUTH_POLL, NULL, reply, sizeof reply);

    if (res < 0) {
        note_error(m, res, reply);
        return;
    }
    const char *ln = radio_line(reply, 0);

    if (radio_field(ln, 0, f0, sizeof f0) && str_eq(f0, "pending")) {
        set_notice(m, "Waiting for sign-in");
        return;
    }
    if (radio_field(ln, 0, f0, sizeof f0) && str_eq(f0, "ok")) {
        m->signed_in = 1;
        radio_field(ln, 1, f1, sizeof f1);
        radio_field(ln, 2, f2, sizeof f2);
        radio_copy(m->who, sizeof m->who, f1[0] ? f1 : "Signed in");
        set_notice(m, "");
        return;
    }
    if (!radio_error_detail(reply, m->notice, sizeof m->notice))
        set_notice(m, "Sign-in failed");
}

void ytm_logout(struct ytm_model *m)
{
    int res = radio_call(RADIO_OP_YTM_LOGOUT, NULL, reply, sizeof reply);

    if (res < 0) {
        note_error(m, res, reply);
        return;
    }
    m->signed_in = 0;
    m->who[0] = 0;
    set_notice(m, reply_ok(reply) ? "" : "Sign-out failed");
}

static void read_tracks(struct ytm_model *m, const char *reply);

static void read_tracks(struct ytm_model *m, const char *reply)
{
    uint32_t i, n = radio_line_count(reply);

    clear_items(m);
    for (i = 0; i < n && m->count < YTM_MAX_ITEMS; i++) {
        const char *ln = radio_line(reply, i);
        char id[48], title[160], artist[64], f[24];
        struct ytm_item *it;

        if (!radio_field(ln, 0, id, sizeof id) || !id[0] || str_eq(id, "ok"))
            continue;
        if (!radio_field(ln, 2, title, sizeof title) || !title[0])
            continue;
        it = &m->items[m->count++];
        radio_copy(it->id, sizeof it->id, id);
        radio_copy(it->title, sizeof it->title, title);
        if (radio_field(ln, 3, artist, sizeof artist) && artist[0])
            radio_copy(it->detail, sizeof it->detail, artist);
        else if (radio_field(ln, 1, f, sizeof f))
            radio_copy(it->detail, sizeof it->detail, f);
    }
}

void ytm_search(struct ytm_model *m, const char *query)
{
    int res = radio_call(RADIO_OP_YTM_SEARCH, query, reply, sizeof reply);

    if (res < 0) {
        note_error(m, res, reply);
        clear_items(m);
        return;
    }
    if (radio_error_detail(reply, m->notice, sizeof m->notice)) {
        clear_items(m);
        return;
    }
    read_tracks(m, reply);
    if (!m->count)
        set_notice(m, "No results");
    else
        set_notice(m, "");
}

void ytm_load_liked(struct ytm_model *m)
{
    int res = radio_call(RADIO_OP_YTM_LIKED, NULL, reply, sizeof reply);

    if (res < 0) {
        note_error(m, res, reply);
        clear_items(m);
        return;
    }
    if (radio_error_detail(reply, m->notice, sizeof m->notice)) {
        clear_items(m);
        return;
    }
    read_tracks(m, reply);
    if (!m->count)
        set_notice(m, "Liked Music is empty");
    else
        set_notice(m, "");
}

void ytm_load_playlists(struct ytm_model *m)
{
    uint32_t i, n;

    int res = radio_call(RADIO_OP_YTM_PLAYLISTS, NULL, reply, sizeof reply);

    if (res < 0) {
        note_error(m, res, reply);
        clear_items(m);
        return;
    }
    if (radio_error_detail(reply, m->notice, sizeof m->notice)) {
        clear_items(m);
        return;
    }
    clear_items(m);
    n = radio_line_count(reply);
    for (i = 0; i < n && m->count < YTM_MAX_ITEMS; i++) {
        const char *ln = radio_line(reply, i);
        char id[48], title[160], count[64];
        struct ytm_item *it;

        if (!radio_field(ln, 0, id, sizeof id) || !id[0] || str_eq(id, "ok"))
            continue;
        if (!radio_field(ln, 2, title, sizeof title) || !title[0])
            continue;
        it = &m->items[m->count++];
        radio_copy(it->id, sizeof it->id, id);
        radio_copy(it->title, sizeof it->title, title);
        if (radio_field(ln, 1, count, sizeof count))
            radio_copy(it->detail, sizeof it->detail, count);
    }
    if (!m->count)
        set_notice(m, m->signed_in ? "No playlists" : "Sign in first");
    else
        set_notice(m, "");
}

void ytm_load_playlist(struct ytm_model *m, const char *id)
{
    int res = radio_call(RADIO_OP_YTM_PLAYLIST, id, reply, sizeof reply);

    if (res < 0) {
        note_error(m, res, reply);
        clear_items(m);
        return;
    }
    if (radio_error_detail(reply, m->notice, sizeof m->notice)) {
        clear_items(m);
        return;
    }
    read_tracks(m, reply);
    if (!m->count)
        set_notice(m, "Playlist is empty");
    else
        set_notice(m, "");
}

int ytm_download(struct ytm_model *m, const struct ytm_item *item)
{
    char req[280];

    /* The host needs the title and artist for the file name and tags; an id
     * alone would name every download after the video id. */
    req[0] = 0;
    radio_add(req, sizeof req, item->id);
    radio_add(req, sizeof req, "\t");
    radio_add(req, sizeof req, item->title);
    radio_add(req, sizeof req, "\t");
    radio_add(req, sizeof req, item->detail);
    int res = radio_call(RADIO_OP_YTM_DOWNLOAD, req, reply, sizeof reply);

    if (res < 0) {
        note_error(m, res, reply);
        return 0;
    }
    if (radio_error_detail(reply, m->notice, sizeof m->notice))
        return 0;
    if (!reply_ok(reply)) {
        set_notice(m, "Download failed");
        return 0;
    }
    set_notice(m, "Download queued");
    return 1;
}
