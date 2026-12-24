/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Freestanding Bluetooth and audio-route model over hypercall 0x101.
 *
 * Uses static reply buffers so Rockbox's small plugin stack never holds
 * multi-kilobyte host replies, and avoids integer division/modulo so the
 * ARM926EJ-S plugin links freestanding with zero libgcc helpers. */

#include "bt_model.h"
#include "rb_radio.h"
#include <stddef.h>

/* Shared static hypercall reply buffers (never placed on plugin stack).
 * scan_reply stays separate so bt_model_scan() can refresh bt-state/bt-list
 * through io_reply before merging lines returned directly by bt-scan. */
static char io_reply[4096];
static char scan_reply[2048];

/* Return 1 if `s` begins with `prefix`, 0 otherwise. */
static int starts_with(const char *s, const char *prefix)
{
    uint32_t i = 0;

    if (!s || !prefix)
        return 0;
    while (prefix[i]) {
        if (s[i] != prefix[i])
            return 0;
        i++;
    }
    return 1;
}

/* Copy characters from `src` up to NUL, '\n', or '\r' into `dst` (NUL-terminated).
 * Prevents multi-line replies from leaking subsequent lines into single-line fields. */
static void copy_line_tail(char *dst, uint32_t capacity, const char *src)
{
    uint32_t i = 0;

    if (!dst || !capacity)
        return;
    while (src && src[i] && src[i] != '\n' && src[i] != '\r' && i + 1u < capacity) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

/* Return 1 when `s` starts with a Bluetooth MAC address prefix ("XX:XX:..."). */
static int looks_like_mac(const char *s)
{
    return s && s[0] && s[1] && s[2] == ':' && s[3] && s[4] && s[5] == ':';
}

/* Populate the short status caption for one device from its flags. */
static void dev_set_detail(struct bt_dev *d)
{
    if (d->connected)
        rb_str_copy(d->detail, sizeof d->detail, "Connected");
    else if (d->paired)
        rb_str_copy(d->detail, sizeof d->detail, "Paired");
    else if (d->audio)
        rb_str_copy(d->detail, sizeof d->detail, "Audio");
    else
        rb_str_copy(d->detail, sizeof d->detail, d->addr);
}

/* Insert or merge `in` into `m->devs`, deduplicating by MAC address.
 * Merging ORs capability/connection flags so a less detailed bt-scan row
 * never erases connected/audio flags already supplied by bt-list. */
static void insert_dev(struct bt_model *m, const struct bt_dev *in)
{
    uint32_t i;

    for (i = 0; i < m->dev_count; i++) {
        if (rb_str_eq(m->devs[i].addr, in->addr)) {
            struct bt_dev *cur = &m->devs[i];

            cur->connected = cur->connected || in->connected;
            cur->paired = cur->paired || in->paired;
            cur->audio = cur->audio || in->audio;
            if (in->name[0] && !rb_str_eq(in->name, in->addr) &&
                (!cur->name[0] || rb_str_eq(cur->name, cur->addr))) {
                rb_str_copy(cur->name, sizeof cur->name, in->name);
            }
            dev_set_detail(cur);
            return;
        }
    }
    if (m->dev_count < BT_MAX_DEVS)
        m->devs[m->dev_count++] = *in;
}

/* Compute sort tier for a device: Connected (4..7) > Paired (2..3) >
 * Audio (1) > Other (0), with audio prioritized within Connected/Paired. */
static int dev_rank(const struct bt_dev *d)
{
    return (d->connected ? 4 : 0) + (d->paired ? 2 : 0) + (d->audio ? 1 : 0);
}

/* Stable insertion sort placing higher-ranked devices first while preserving
 * host ordering within the same rank tier. */
static void sort_devs(struct bt_model *m)
{
    uint32_t i, j;

    for (i = 1; i < m->dev_count; i++) {
        struct bt_dev key = m->devs[i];
        int key_rank = dev_rank(&key);

        j = i;
        while (j > 0) {
            if (dev_rank(&m->devs[j - 1u]) >= key_rank)
                break;
            m->devs[j] = m->devs[j - 1u];
            j--;
        }
        m->devs[j] = key;
    }
}

/* Parse tab-separated device rows from either bt-list (ADDR\tFLAGS\tKIND\tNAME)
 * or bt-scan (ADDR\tNAME\tPAIRED\tRSSI). When `reset` is non-zero, clears
 * m->dev_count first before inserting; always ends with m->devs sorted. */
static void parse_dev_list(struct bt_model *m, const char *reply, int reset)
{
    uint32_t i, n = rb_radio_line_count(reply);

    if (reset)
        m->dev_count = 0;

    for (i = 0; i < n; i++) {
        const char *ln = rb_radio_line(reply, i);
        char f0[24], f1[64], f2[24], f3[64];
        struct bt_dev d;

        if (!rb_radio_field(ln, 0, f0, sizeof f0) || !looks_like_mac(f0))
            continue;
        rb_mem_zero(&d, (uint32_t)sizeof d);
        rb_str_copy(d.addr, sizeof d.addr, f0);
        rb_str_copy(d.name, sizeof d.name, f0);
        rb_radio_field(ln, 1, f1, sizeof f1);
        rb_radio_field(ln, 2, f2, sizeof f2);
        rb_radio_field(ln, 3, f3, sizeof f3);

        /* bt-list carries KIND ("audio"/"other") in field 2 and flags in field 1;
         * bt-scan carries NAME in field 1, PAIRED ("0"/"1") in field 2, RSSI in field 3. */
        if (rb_str_eq(f2, "audio") || rb_str_eq(f2, "other")) {
            d.paired = rb_str_has(f1, 'P');
            d.connected = rb_str_has(f1, 'C');
            d.audio = rb_str_eq(f2, "audio");
            if (f3[0])
                rb_str_copy(d.name, sizeof d.name, f3);
        } else {
            if (f1[0])
                rb_str_copy(d.name, sizeof d.name, f1);
            d.paired = rb_str_eq(f2, "1");
        }
        dev_set_detail(&d);
        insert_dev(m, &d);
    }

    sort_devs(m);
    if (m->dev_count > 0 && m->devs[0].connected)
        rb_str_copy(m->connected_name, sizeof m->connected_name, m->devs[0].name);
}

/* Copy the best available failure explanation into `m->notice`: prefer an
 * explicit host "error\t<detail>" line over generic transport status text. */
static void record_notice(struct bt_model *m, int res, const char *reply)
{
    const char *msg = rb_radio_status_text(res);

    if (rb_radio_error_detail(reply, m->notice, sizeof m->notice))
        return;
    if (msg) {
        rb_str_copy(m->notice, sizeof m->notice, msg);
        return;
    }
    rb_str_copy(m->notice, sizeof m->notice, "Radio control failed");
}

/* Parse one "connected <addr> <name>" (space-separated) or "connected\t<addr>\t<name>"
 * line from bt-state into `m->connected_name`, falling back to `<addr>` if unnamed. */
static void parse_connected_line(struct bt_model *m, const char *ln)
{
    char f1[64], f2[64];

    if (starts_with(ln, "connected ")) {
        const char *p = ln + 10;
        const char *addr_start;

        while (*p == ' ')
            p++;
        addr_start = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r')
            p++;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p && *p != '\n' && *p != '\r') {
            copy_line_tail(m->connected_name, sizeof m->connected_name, p);
        } else if (*addr_start && *addr_start != '\n' && *addr_start != '\r') {
            copy_line_tail(m->connected_name, sizeof m->connected_name, addr_start);
        }
        return;
    }

    if (rb_radio_field(ln, 2, f2, sizeof f2) && f2[0])
        rb_str_copy(m->connected_name, sizeof m->connected_name, f2);
    else if (rb_radio_field(ln, 1, f1, sizeof f1) && f1[0])
        rb_str_copy(m->connected_name, sizeof m->connected_name, f1);
}

/* Internal refresh shared by bt_model_refresh() and post-action updates.
 * When `clear_notice` is 0, preserves an already-recorded action failure in
 * m->notice unless the bt-state query itself fails. */
static int refresh_state(struct bt_model *m, int clear_notice)
{
    int res;
    uint32_t i, n;

    m->loaded = 1;
    m->status_err = 0;
    if (clear_notice)
        m->notice[0] = 0;

    res = rb_radio_call(RB_OP_BT_STATE, NULL, io_reply, sizeof io_reply);
    if (res != RB_RADIO_ANSWERED || rb_radio_error_detail(io_reply, NULL, 0)) {
        m->status_err = 1;
        m->powered = 0;
        m->connected_name[0] = 0;
        m->dev_count = 0;
        if (!m->notice[0])
            record_notice(m, res, io_reply);
        rb_str_copy(m->power_detail, sizeof m->power_detail, m->notice);
        return 0;
    }

    m->powered = 0;
    m->connected_name[0] = 0;
    n = rb_radio_line_count(io_reply);
    for (i = 0; i < n; i++) {
        const char *ln = rb_radio_line(io_reply, i);
        char f0[32], f1[64];

        if (!rb_radio_field(ln, 0, f0, sizeof f0))
            continue;
        if (rb_str_eq(f0, "power") && rb_radio_field(ln, 1, f1, sizeof f1)) {
            m->powered = rb_str_eq(f1, "on");
        } else if (rb_str_eq(f0, "power on")) {
            m->powered = 1;
        } else if (rb_str_eq(f0, "power off")) {
            m->powered = 0;
        } else if (starts_with(ln, "connected ") || rb_str_eq(f0, "connected")) {
            parse_connected_line(m, ln);
        }
    }

    res = rb_radio_call(RB_OP_BT_LIST, NULL, io_reply, sizeof io_reply);
    if (res == RB_RADIO_ANSWERED && !rb_radio_error_detail(io_reply, NULL, 0))
        parse_dev_list(m, io_reply, 1);

    if (m->connected_name[0])
        rb_str_copy(m->power_detail, sizeof m->power_detail, m->connected_name);
    else
        rb_str_copy(m->power_detail, sizeof m->power_detail, m->powered ? "On" : "Off");
    return 1;
}

/* Apply the reply of a single-shot host Bluetooth action, capture any error
 * detail, and refresh the cached model state without erasing an action error
 * notice. */
static int apply_action_result(struct bt_model *m, const char *reply, int res)
{
    int ok = 1;

    m->notice[0] = 0;
    if (res != RB_RADIO_ANSWERED || rb_radio_error_detail(reply, NULL, 0)) {
        record_notice(m, res, reply);
        ok = 0;
    } else if (!rb_radio_is_ok(reply) && reply[0]) {
        rb_str_copy(m->notice, sizeof m->notice, "Action failed");
        ok = 0;
    }
    if (!refresh_state(m, 0))
        ok = 0;
    return ok;
}

/* Execute a single-shot host Bluetooth action synchronously. */
static int run_action(struct bt_model *m, enum rb_radio_op op, const char *req)
{
    int res;

    m->notice[0] = 0;
    res = rb_radio_call(op, req, io_reply, sizeof io_reply);
    return apply_action_result(m, io_reply, res);
}

/* Poll a host job until it ends, calling `progress` for each snapshot. Returns
 * 1 when finished (reply holds the tool's own lines) and 0 when cancelled or
 * the bridge failed (reply holds an error line). */
static int wait_job(struct rb_radio_job *job, char *reply, uint32_t capacity,
                    bt_model_progress_fn progress, void *ctx)
{
    for (;;) {
        int r = rb_radio_job_look(job, reply, capacity);

        if (r == 0)
            return 1;
        if (r < 0) {
            rb_radio_job_stop(job);
            rb_str_copy(reply, capacity, "error\tRadio control failed\n");
            return 0;
        }
        if (progress && !progress(job->percent, job->text, ctx)) {
            rb_radio_job_stop(job);
            rb_str_copy(reply, capacity, "error\tStopped.\n");
            return 0;
        }
    }
}

/* Finish a discovery scan from its host reply. */
static int scan_result(struct bt_model *m, const char *reply, int res)
{
    m->notice[0] = 0;
    if (res != RB_RADIO_ANSWERED || rb_radio_error_detail(reply, NULL, 0)) {
        record_notice(m, res, reply);
        refresh_state(m, 0);
        return 0;
    }
    if (!refresh_state(m, 0))
        return 0;
    /* Merge any ADDR\tNAME\tPAIRED\tRSSI rows returned directly by bt-scan
     * on top of the bt-list results just loaded by refresh_state(). */
    parse_dev_list(m, reply, 0);
    if (m->connected_name[0])
        rb_str_copy(m->power_detail, sizeof m->power_detail, m->connected_name);
    return 1;
}

void bt_model_init(struct bt_model *m)
{
    rb_mem_zero(m, (uint32_t)sizeof *m);
    rb_str_copy(m->power_detail, sizeof m->power_detail, "Off");
}

int bt_model_refresh(struct bt_model *m)
{
    return refresh_state(m, 1);
}

int bt_model_scan(struct bt_model *m)
{
    int res;

    m->notice[0] = 0;
    res = rb_radio_call(RB_OP_BT_SCAN, "8", scan_reply, sizeof scan_reply);
    return scan_result(m, scan_reply, res);
}

int bt_model_scan_job(struct bt_model *m, bt_model_progress_fn progress, void *ctx)
{
    struct rb_radio_job job;
    int started;

    started = rb_radio_job_start(&job, RB_OP_BT_SCAN, "8", scan_reply, sizeof scan_reply);
    if (started < 0)
        return bt_model_scan(m);
    if (started)
        wait_job(&job, scan_reply, sizeof scan_reply, progress, ctx);
    return scan_result(m, scan_reply, RB_RADIO_ANSWERED);
}

int bt_model_toggle_power(struct bt_model *m)
{
    return run_action(m, RB_OP_BT_POWER, m->powered ? "off" : "on");
}

int bt_model_connect(struct bt_model *m, uint32_t idx)
{
    char addr[20];

    if (idx >= m->dev_count)
        return 0;
    rb_str_copy(addr, sizeof addr, m->devs[idx].addr);
    /* Host bt-connect handles pairing if unpaired, trusting, connecting and
     * routing A2DP audio in one bounded call. */
    return run_action(m, RB_OP_BT_CONNECT, addr);
}

int bt_model_connect_job(struct bt_model *m, uint32_t idx,
                         bt_model_progress_fn progress, void *ctx)
{
    struct rb_radio_job job;
    char addr[20];
    int started;

    if (idx >= m->dev_count)
        return 0;
    rb_str_copy(addr, sizeof addr, m->devs[idx].addr);
    started = rb_radio_job_start(&job, RB_OP_BT_CONNECT, addr, io_reply, sizeof io_reply);
    if (started < 0)
        return bt_model_connect(m, idx);
    if (started)
        wait_job(&job, io_reply, sizeof io_reply, progress, ctx);
    return apply_action_result(m, io_reply, RB_RADIO_ANSWERED);
}

int bt_model_disconnect(struct bt_model *m, uint32_t idx)
{
    char addr[20];

    if (idx >= m->dev_count)
        return 0;
    rb_str_copy(addr, sizeof addr, m->devs[idx].addr);
    return run_action(m, RB_OP_BT_DISCONNECT, addr);
}

int bt_model_forget(struct bt_model *m, uint32_t idx)
{
    char addr[20];

    if (idx >= m->dev_count)
        return 0;
    rb_str_copy(addr, sizeof addr, m->devs[idx].addr);
    return run_action(m, RB_OP_BT_FORGET, addr);
}

int bt_model_load_routes(struct bt_model *m)
{
    int res;
    uint32_t i, n;

    m->route_count = 0;
    m->notice[0] = 0;
    res = rb_radio_call(RB_OP_AUDIO_ROUTES, NULL, io_reply, sizeof io_reply);
    if (res != RB_RADIO_ANSWERED || rb_radio_error_detail(io_reply, NULL, 0)) {
        record_notice(m, res, io_reply);
        return 0;
    }

    n = rb_radio_line_count(io_reply);
    for (i = 0; i < n && m->route_count < BT_MAX_ROUTES; i++) {
        const char *ln = rb_radio_line(io_reply, i);
        char f0[64], f1[64], f2[8];
        struct bt_route r;

        if (!rb_radio_field(ln, 0, f0, sizeof f0) || !f0[0])
            continue;
        if (rb_str_eq(f0, "ok") || rb_str_eq(f0, "error"))
            continue;
        if (!rb_radio_field(ln, 1, f1, sizeof f1) || !f1[0])
            continue;
        /* Require explicit active flag ("0" or "1") to reject usage text or
         * malformed replies when the host does not implement audio-routes. */
        if (!rb_radio_field(ln, 2, f2, sizeof f2) ||
            (!rb_str_eq(f2, "0") && !rb_str_eq(f2, "1"))) {
            continue;
        }
        rb_mem_zero(&r, (uint32_t)sizeof r);
        rb_str_copy(r.id, sizeof r.id, f0);
        rb_str_copy(r.label, sizeof r.label, f1);
        r.active = rb_str_eq(f2, "1");
        m->routes[m->route_count++] = r;
    }
    return m->route_count > 0 ? 1 : 0;
}

int bt_model_set_route(struct bt_model *m, uint32_t idx)
{
    char id[64];
    int res;
    uint32_t i;

    if (idx >= m->route_count)
        return 0;
    rb_str_copy(id, sizeof id, m->routes[idx].id);
    m->notice[0] = 0;
    res = rb_radio_call(RB_OP_AUDIO_ROUTE, id, io_reply, sizeof io_reply);
    if (res != RB_RADIO_ANSWERED || rb_radio_error_detail(io_reply, NULL, 0)) {
        record_notice(m, res, io_reply);
        return 0;
    }
    if (!rb_radio_is_ok(io_reply) && io_reply[0]) {
        rb_str_copy(m->notice, sizeof m->notice, "Action failed");
        return 0;
    }
    for (i = 0; i < m->route_count; i++)
        m->routes[i].active = (i == idx);
    return 1;
}
