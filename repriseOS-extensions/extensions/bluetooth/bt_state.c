/* SPDX-License-Identifier: GPL-3.0-only */

/* Host-independent Bluetooth model over hypercall 0x101 (radio.{h,c}).
 * Keeps all formatting freestanding with radio.h helpers so both ARM .rvx
 * modules and host unit tests compile with zero libc/printf divergence. */

#include "bt_state.h"
#include "radio.h"
#include <stddef.h>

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

static int str_has(const char *s, char c)
{
    uint32_t i = 0;

    while (s && s[i]) {
        if (s[i] == c)
            return 1;
        i++;
    }
    return 0;
}

static int looks_like_mac(const char *s)
{
    return s && s[0] && s[1] && s[2] == ':' && s[3] && s[4] && s[5] == ':';
}

static void dev_set_detail(struct bt_dev *d)
{
    if (d->connected)
        radio_copy(d->detail, sizeof d->detail, "Connected");
    else if (d->paired)
        radio_copy(d->detail, sizeof d->detail, d->audio ? "Paired (Audio)" : "Paired");
    else if (d->audio)
        radio_copy(d->detail, sizeof d->detail, "Audio");
    else
        radio_copy(d->detail, sizeof d->detail, d->addr);
}

static void insert_dev(struct bt_model *m, const struct bt_dev *in)
{
    uint32_t i;

    for (i = 0; i < m->dev_count; i++) {
        if (str_eq(m->devs[i].addr, in->addr)) {
            m->devs[i] = *in;
            return;
        }
    }
    if (m->dev_count < BT_MAX_DEVS)
        m->devs[m->dev_count++] = *in;
}

/* Sort connected first, then paired, then audio sinks, preserving order within tiers. */
static void sort_devs(struct bt_model *m)
{
    uint32_t i, j;

    for (i = 1; i < m->dev_count; i++) {
        struct bt_dev key = m->devs[i];
        int key_rank = (key.connected ? 4 : 0) + (key.paired ? 2 : 0) + (key.audio ? 1 : 0);

        j = i;
        while (j > 0) {
            struct bt_dev *prev = &m->devs[j - 1];
            int prev_rank = (prev->connected ? 4 : 0) + (prev->paired ? 2 : 0) + (prev->audio ? 1 : 0);

            if (prev_rank >= key_rank)
                break;
            m->devs[j] = m->devs[j - 1];
            j--;
        }
        m->devs[j] = key;
    }
}

static void parse_dev_list(struct bt_model *m, const char *reply, int reset)
{
    uint32_t i, n = radio_line_count(reply);

    if (reset) {
        m->dev_count = 0;
        m->connected_name[0] = 0;
    }
    for (i = 0; i < n; i++) {
        const char *ln = radio_line(reply, i);
        char f0[24], f1[64], f2[24], f3[64];
        struct bt_dev d;

        if (!radio_field(ln, 0, f0, sizeof f0) || !looks_like_mac(f0))
            continue;
        d.paired = 0;
        d.connected = 0;
        d.audio = 0;
        radio_copy(d.addr, sizeof d.addr, f0);
        radio_copy(d.name, sizeof d.name, f0);
        radio_field(ln, 1, f1, sizeof f1);
        radio_field(ln, 2, f2, sizeof f2);
        radio_field(ln, 3, f3, sizeof f3);
        /* Disambiguate bt-list (ADDR\tFLAGS\tKIND\tNAME) vs bt-scan (ADDR\tNAME\tPAIRED\tRSSI). */
        if (str_eq(f2, "audio") || str_eq(f2, "other")) {
            d.paired = str_has(f1, 'P');
            d.connected = str_has(f1, 'C');
            d.audio = str_eq(f2, "audio");
            if (f3[0])
                radio_copy(d.name, sizeof d.name, f3);
        } else {
            if (f1[0])
                radio_copy(d.name, sizeof d.name, f1);
            d.paired = str_eq(f2, "1");
        }
        dev_set_detail(&d);
        if (d.connected && !m->connected_name[0])
            radio_copy(m->connected_name, sizeof m->connected_name, d.name);
        insert_dev(m, &d);
    }
    sort_devs(m);
}

static void record_failure(struct bt_model *m, int res, const char *reply)
{
    const char *msg = radio_status_text(res);

    m->status_err = 1;
    if (radio_error_detail(reply, m->notice, sizeof m->notice))
        return;
    if (msg) {
        radio_copy(m->notice, sizeof m->notice, msg);
        return;
    }
    radio_copy(m->notice, sizeof m->notice, "Radio control failed");
}

void bt_model_init(struct bt_model *m)
{
    uint32_t i;
    uint8_t *p = (uint8_t *)m;

    for (i = 0; i < sizeof *m; i++)
        p[i] = 0;
    radio_copy(m->power_detail, sizeof m->power_detail, "Off");
}

void bt_model_refresh(struct bt_model *m)
{
    static char reply[2048];
    static char list_reply[4096];
    int res;
    uint32_t i, n;

    m->loaded = 1;
    m->status_err = 0;
    res = radio_call(RADIO_OP_BT_STATE, NULL, reply, sizeof reply);
    if (res != RADIO_ANSWERED || radio_error_detail(reply, m->notice, sizeof m->notice)) {
        record_failure(m, res, reply);
        radio_copy(m->power_detail, sizeof m->power_detail, m->notice);
        return;
    }

    m->powered = 0;
    m->connected_name[0] = 0;
    n = radio_line_count(reply);
    for (i = 0; i < n; i++) {
        const char *ln = radio_line(reply, i);
        char f0[32], f1[64];

        if (!radio_field(ln, 0, f0, sizeof f0))
            continue;
        if (str_eq(f0, "power") && radio_field(ln, 1, f1, sizeof f1)) {
            m->powered = str_eq(f1, "on");
        } else if (ln[0] == 'c' && ln[1] == 'o' && ln[9] == ' ') {
            /* "connected <addr> <name>" */
            const char *p = ln + 10;
            while (*p && *p != ' ')
                p++;
            while (*p == ' ')
                p++;
            if (*p)
                radio_copy(m->connected_name, sizeof m->connected_name, p);
        }
    }

    res = radio_call(RADIO_OP_BT_LIST, NULL, list_reply, sizeof list_reply);
    if (res == RADIO_ANSWERED && !radio_error_detail(list_reply, NULL, 0))
        parse_dev_list(m, list_reply, 1);

    if (m->notice[0])
        radio_copy(m->power_detail, sizeof m->power_detail, m->notice);
    else if (m->connected_name[0])
        radio_copy(m->power_detail, sizeof m->power_detail, m->connected_name);
    else
        radio_copy(m->power_detail, sizeof m->power_detail, m->powered ? "On" : "Off");
}

static void run_action(struct bt_model *m, enum radio_op op, const char *req)
{
    static char reply[1024];
    int res;

    m->notice[0] = 0;
    res = radio_call(op, req, reply, sizeof reply);
    if (res != RADIO_ANSWERED || radio_error_detail(reply, m->notice, sizeof m->notice))
        record_failure(m, res, reply);
    else if (!radio_is_ok(reply) && reply[0])
        radio_copy(m->notice, sizeof m->notice, "Action failed");
    bt_model_refresh(m);
}

void bt_model_scan_reply(struct bt_model *m, const char *reply)
{
    m->notice[0] = 0;
    bt_model_refresh(m);
    if (reply && looks_like_mac(reply))
        parse_dev_list(m, reply, 0);
}

void bt_model_action_reply(struct bt_model *m, int ok, const char *reply)
{
    m->notice[0] = 0;
    if (!ok)
        radio_copy(m->notice, sizeof m->notice,
                   reply && reply[0] ? reply : "Radio control failed");
    else if (reply && reply[0] && !radio_is_ok(reply))
        radio_copy(m->notice, sizeof m->notice, "Action failed");
    bt_model_refresh(m);
}

void bt_model_scan(struct bt_model *m)
{
    static char reply[2048];
    int res;

    m->notice[0] = 0;
    res = radio_call(RADIO_OP_BT_SCAN, "8", reply, sizeof reply);
    if (res != RADIO_ANSWERED || radio_error_detail(reply, m->notice, sizeof m->notice)) {
        record_failure(m, res, reply);
        bt_model_refresh(m);
        return;
    }
    bt_model_refresh(m);
    if (looks_like_mac(reply))
        parse_dev_list(m, reply, 0);
}

void bt_model_toggle_power(struct bt_model *m)
{
    run_action(m, RADIO_OP_BT_POWER, m->powered ? "off" : "on");
}

void bt_model_connect(struct bt_model *m, uint32_t idx)
{
    if (idx < m->dev_count)
        run_action(m, RADIO_OP_BT_CONNECT, m->devs[idx].addr);
}

void bt_model_disconnect(struct bt_model *m, uint32_t idx)
{
    if (idx < m->dev_count)
        run_action(m, RADIO_OP_BT_DISCONNECT, m->devs[idx].addr);
}

void bt_model_forget(struct bt_model *m, uint32_t idx)
{
    if (idx < m->dev_count)
        run_action(m, RADIO_OP_BT_FORGET, m->devs[idx].addr);
}

const char *bt_model_pane_caption(const struct bt_model *m)
{
    if (!m->loaded)
        return "Bluetooth Audio";
    if (m->status_err)
        return "Unavailable";
    if (m->connected_name[0])
        return m->connected_name;
    return m->powered ? "On" : "Off";
}
