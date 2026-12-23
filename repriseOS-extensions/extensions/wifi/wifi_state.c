/* SPDX-License-Identifier: GPL-3.0-only */

/* Host-independent Wi-Fi state model backed by hypercall 0x101 (radio.{h,c}).
 * Accepts both podium-radio-ctl's tab-separated outputs and key/value test replies. */

#include "wifi_state.h"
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

static int looks_like_mac(const char *s)
{
    return s && s[0] && s[1] && s[2] == ':' && s[3] && s[4] && s[5] == ':';
}

static void net_update_detail(struct wifi_net *n)
{
    if (n->connected) {
        radio_copy(n->detail, sizeof n->detail, "Connected");
        return;
    }
    n->detail[0] = 0;
    if (n->secure)
        radio_copy(n->detail, sizeof n->detail, "Lock");
    else
        radio_copy(n->detail, sizeof n->detail, "Open");
    if (n->signal[0]) {
        radio_add(n->detail, sizeof n->detail, " ");
        radio_add(n->detail, sizeof n->detail, n->signal);
    } else if (n->saved) {
        radio_copy(n->detail, sizeof n->detail, "Saved");
    }
}

static struct wifi_net *find_or_add_net(struct wifi_model *m, const char *ssid)
{
    uint32_t i;

    if (!ssid || !ssid[0])
        return NULL;
    for (i = 0; i < m->net_count; i++) {
        if (str_eq(m->nets[i].ssid, ssid))
            return &m->nets[i];
    }
    if (m->net_count >= WIFI_MAX_NETS)
        return NULL;
    {
        struct wifi_net *n = &m->nets[m->net_count++];
        uint32_t b;
        uint8_t *p = (uint8_t *)n;

        for (b = 0; b < sizeof *n; b++)
            p[b] = 0;
        radio_copy(n->ssid, sizeof n->ssid, ssid);
        return n;
    }
}

static void sort_nets(struct wifi_model *m)
{
    uint32_t i, j;

    for (i = 1; i < m->net_count; i++) {
        struct wifi_net key = m->nets[i];
        int key_rank = (key.connected ? 4 : 0) + (key.saved ? 2 : 0) + (key.signal[0] ? 1 : 0);

        j = i;
        while (j > 0) {
            struct wifi_net *prev = &m->nets[j - 1];
            int prev_rank = (prev->connected ? 4 : 0) + (prev->saved ? 2 : 0) + (prev->signal[0] ? 1 : 0);

            if (prev_rank >= key_rank)
                break;
            m->nets[j] = m->nets[j - 1];
            j--;
        }
        m->nets[j] = key;
    }
}

static void record_failure(struct wifi_model *m, int res, const char *reply)
{
    const char *msg = radio_status_text(res);

    m->status_err = 1;
    if (radio_error_detail(reply, m->notice, sizeof m->notice))
        return;
    if (msg)
        radio_copy(m->notice, sizeof m->notice, msg);
    else
        radio_copy(m->notice, sizeof m->notice, "Radio control failed");
}

static void parse_wifi_state(struct wifi_model *m, const char *reply)
{
    uint32_t i, n = radio_line_count(reply);

    m->wpa_state[0] = 0;
    m->ssid[0] = 0;
    m->ip_addr[0] = 0;
    for (i = 0; i < n; i++) {
        const char *ln = radio_line(reply, i);
        char f0[32], f1[64], f2[24];

        if (!radio_field(ln, 0, f0, sizeof f0))
            continue;
        /* Format A: "<wpa_state>\t<ssid>\t<ip>" from podium-radio-ctl */
        if (radio_field(ln, 1, f1, sizeof f1) &&
            (radio_field(ln, 2, f2, sizeof f2) || str_eq(f0, "OFF") ||
             str_eq(f0, "COMPLETED") || str_eq(f0, "DISCONNECTED") ||
             str_eq(f0, "SCANNING") || str_eq(f0, "INACTIVE"))) {
            radio_copy(m->wpa_state, sizeof m->wpa_state, f0);
            radio_copy(m->ssid, sizeof m->ssid, f1);
            if (radio_field(ln, 2, f2, sizeof f2))
                radio_copy(m->ip_addr, sizeof m->ip_addr, f2);
            m->powered = !str_eq(f0, "OFF");
            continue;
        }
        /* Format B: "ssid <name>" / "ip <addr>" lines */
        if (ln[0] == 's' && ln[1] == 's' && ln[4] == ' ') {
            radio_copy(m->ssid, sizeof m->ssid, ln + 5);
            m->powered = 1;
        } else if (ln[0] == 'i' && ln[1] == 'p' && ln[2] == ' ') {
            radio_copy(m->ip_addr, sizeof m->ip_addr, ln + 3);
            m->powered = 1;
        }
    }
    if (!m->wpa_state[0])
        radio_copy(m->wpa_state, sizeof m->wpa_state, m->powered ? "ON" : "OFF");
}

static void parse_saved_nets(struct wifi_model *m, const char *reply)
{
    uint32_t i, n = radio_line_count(reply);

    for (i = 0; i < n; i++) {
        const char *ln = radio_line(reply, i);
        char f0[16], f1[64];
        struct wifi_net *net;

        if (!radio_field(ln, 0, f0, sizeof f0) || !radio_field(ln, 1, f1, sizeof f1))
            continue;
        net = find_or_add_net(m, f1);
        if (net) {
            radio_copy(net->saved_id, sizeof net->saved_id, f0);
            net->saved = 1;
            net->connected = str_eq(net->ssid, m->ssid);
            net_update_detail(net);
        }
    }
}

static void parse_scan_nets(struct wifi_model *m, const char *reply)
{
    uint32_t i, n = radio_line_count(reply);

    for (i = 0; i < n; i++) {
        const char *ln = radio_line(reply, i);
        char f0[64], f1[24], f2[16], f3[64];
        const char *ssid = NULL;
        struct wifi_net *net;

        if (!radio_field(ln, 0, f0, sizeof f0))
            continue;
        radio_field(ln, 1, f1, sizeof f1);
        radio_field(ln, 2, f2, sizeof f2);
        radio_field(ln, 3, f3, sizeof f3);

        /* Format A (podium-radio-ctl): BSSID\tSIGNAL\tSECURE(0|1)\tSSID */
        if (looks_like_mac(f0) && f3[0]) {
            ssid = f3;
            net = find_or_add_net(m, ssid);
            if (net) {
                radio_copy(net->signal, sizeof net->signal, f1);
                net->secure = str_eq(f2, "1");
                net->connected = str_eq(net->ssid, m->ssid);
                net_update_detail(net);
            }
        } else if (!looks_like_mac(f0) && f0[0]) {
            /* Format B: SSID\tSECURITY\tSIGNAL\tKNOWN(0|1) */
            net = find_or_add_net(m, f0);
            if (net) {
                net->secure = !(str_eq(f1, "open") || str_eq(f1, "none") || str_eq(f1, "0"));
                radio_copy(net->signal, sizeof net->signal, f2);
                if (str_eq(f3, "1"))
                    net->saved = 1;
                net->connected = str_eq(net->ssid, m->ssid);
                net_update_detail(net);
            }
        }
    }
}

static void update_status_detail(struct wifi_model *m)
{
    if (m->notice[0]) {
        radio_copy(m->status_detail, sizeof m->status_detail, m->notice);
        return;
    }
    if (m->ssid[0] && m->ip_addr[0]) {
        radio_copy(m->status_detail, sizeof m->status_detail, m->ssid);
        radio_add(m->status_detail, sizeof m->status_detail, " (");
        radio_add(m->status_detail, sizeof m->status_detail, m->ip_addr);
        radio_add(m->status_detail, sizeof m->status_detail, ")");
        return;
    }
    if (m->ssid[0]) {
        radio_copy(m->status_detail, sizeof m->status_detail, m->ssid);
        return;
    }
    radio_copy(m->status_detail, sizeof m->status_detail, m->powered ? m->wpa_state : "Off");
}

void wifi_model_init(struct wifi_model *m)
{
    uint32_t i;
    uint8_t *p = (uint8_t *)m;

    for (i = 0; i < sizeof *m; i++)
        p[i] = 0;
    radio_copy(m->wpa_state, sizeof m->wpa_state, "OFF");
    radio_copy(m->status_detail, sizeof m->status_detail, "Off");
}

static void query_state_and_saved(struct wifi_model *m)
{
    static char state_reply[512];
    static char saved_reply[2048];
    int res;

    m->loaded = 1;
    m->status_err = 0;
    m->net_count = 0;

    res = radio_call(RADIO_OP_WIFI_STATE, NULL, state_reply, sizeof state_reply);
    if (res != RADIO_ANSWERED || radio_error_detail(state_reply, m->notice, sizeof m->notice)) {
        record_failure(m, res, state_reply);
        update_status_detail(m);
        return;
    }
    parse_wifi_state(m, state_reply);

    res = radio_call(RADIO_OP_WIFI_SAVED, NULL, saved_reply, sizeof saved_reply);
    if (res == RADIO_ANSWERED && !radio_error_detail(saved_reply, NULL, 0))
        parse_saved_nets(m, saved_reply);
}

void wifi_model_refresh(struct wifi_model *m)
{
    query_state_and_saved(m);
    if (!m->status_err)
        sort_nets(m);
    update_status_detail(m);
}

void wifi_model_scan(struct wifi_model *m)
{
    static char scan_reply[4096];
    int res;

    m->notice[0] = 0;
    query_state_and_saved(m);
    if (m->status_err)
        return;

    res = radio_call(RADIO_OP_WIFI_SCAN, NULL, scan_reply, sizeof scan_reply);
    if (res != RADIO_ANSWERED || radio_error_detail(scan_reply, m->notice, sizeof m->notice)) {
        /* Keep Wi-Fi status visible even if scan fails (e.g., radio off). */
        record_failure(m, res, scan_reply);
        m->status_err = 0;
    } else {
        parse_scan_nets(m, scan_reply);
    }
    sort_nets(m);
    update_status_detail(m);
}

static void run_action(struct wifi_model *m, enum radio_op op, const char *req)
{
    char reply[512];
    char said[sizeof m->notice];
    int res;

    m->notice[0] = 0;
    res = radio_call(op, req, reply, sizeof reply);
    if (res != RADIO_ANSWERED || radio_error_detail(reply, m->notice, sizeof m->notice))
        record_failure(m, res, reply);
    else if (!radio_is_ok(reply) && reply[0])
        radio_copy(m->notice, sizeof m->notice, "Action failed");
    /* The rescan clears the notice, so keep the action's own answer ("could
     * not join: check the password") unless the rescan has a newer one. */
    radio_copy(said, sizeof said, m->notice);
    wifi_model_scan(m);
    if (said[0] && !m->notice[0])
        wifi_model_note(m, said);
}

void wifi_model_toggle_power(struct wifi_model *m)
{
    run_action(m, RADIO_OP_WIFI_POWER, m->powered ? "off" : "on");
}

int wifi_model_needs_password(const struct wifi_model *m, uint32_t idx)
{
    return idx < m->net_count && m->nets[idx].secure && !m->nets[idx].saved;
}

void wifi_model_note(struct wifi_model *m, const char *text)
{
    radio_copy(m->notice, sizeof m->notice, text);
    update_status_detail(m);
}

void wifi_model_scan_reply(struct wifi_model *m, const char *reply)
{
    m->notice[0] = 0;
    query_state_and_saved(m);
    if (m->status_err) {
        update_status_detail(m);
        return;
    }
    if (reply && *reply)
        parse_scan_nets(m, reply);
    sort_nets(m);
    update_status_detail(m);
}

int wifi_model_join_request(struct wifi_model *m, uint32_t idx, const char *password,
                            char *out, uint32_t capacity)
{
    uint32_t plen = radio_strlen(password);

    if (idx >= m->net_count)
        return 0;
    if (wifi_model_needs_password(m, idx)) {
        if (plen == 0) {
            wifi_model_note(m, "Password needed");
            return 0;
        }
        if (plen < 8 || plen > 63) {
            wifi_model_note(m, "Passwords are 8 to 63 characters");
            return 0;
        }
    }
    radio_copy(out, capacity, m->nets[idx].ssid);
    radio_add(out, capacity, "\t");
    if (plen)
        radio_add(out, capacity, password);
    return 1;
}

void wifi_model_connect(struct wifi_model *m, uint32_t idx, const char *password)
{
    /* SSID (32 bytes), a tab and a passphrase (63) fit with room to spare. */
    char req[196];
    uint32_t plen = radio_strlen(password);

    if (idx >= m->net_count)
        return;
    if (wifi_model_needs_password(m, idx)) {
        /* WPA's own bounds, checked before a join that takes the host up to
         * twenty seconds to refuse. */
        if (plen == 0) {
            wifi_model_note(m, "Password needed");
            return;
        }
        if (plen < 8 || plen > 63) {
            wifi_model_note(m, "Passwords are 8 to 63 characters");
            return;
        }
    }
    radio_copy(req, sizeof req, m->nets[idx].ssid);
    radio_add(req, sizeof req, "\t");
    if (plen)
        radio_add(req, sizeof req, password);
    run_action(m, RADIO_OP_WIFI_JOIN, req);
    /* The request held the password; it is not needed any more. */
    {
        volatile char *p = req;
        uint32_t i;

        for (i = 0; i < sizeof req; i++)
            p[i] = 0;
    }
}

void wifi_model_forget(struct wifi_model *m, uint32_t idx)
{
    const char *id;

    if (idx >= m->net_count)
        return;
    id = m->nets[idx].saved_id[0] ? m->nets[idx].saved_id : m->nets[idx].ssid;
    run_action(m, RADIO_OP_WIFI_FORGET, id);
}

const char *wifi_model_pane_caption(const struct wifi_model *m)
{
    if (!m->loaded)
        return "Wi-Fi Networks";
    if (m->status_err)
        return "Unavailable";
    if (m->ssid[0])
        return m->ssid;
    return m->powered ? "Not Connected" : "Off";
}
