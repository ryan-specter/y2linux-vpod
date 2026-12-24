/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host-backed Wi-Fi state model for Rockbox 4.0 (ipod6g).
 *
 * Parses both tab-separated replies from podium-radio-ctl and key/value
 * replies defined in docs/GUEST-MENUS.md. All large reply and request buffers
 * are static so Rockbox's small plugin stack stays bounded, and no integer
 * division or modulo is used so freestanding ARM links without libgcc. */

#include "wifi_model.h"
#include "rb_radio.h"
#include <stddef.h>

/* Static hypercall buffers kept in .bss rather than on the plugin stack. */
static char g_state_reply[512];
static char g_saved_reply[2048];
static char g_scan_reply[4096];
static char g_action_reply[512];
/* Holds SSID (up to 63 B) + '\t' + WPA passphrase (up to 63 B) + NUL. */
static char g_join_req[196];

/* Return 1 if `c` is an ASCII hexadecimal digit, 0 otherwise. */
static int is_hex_digit(char c)
{
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

/* Return 1 if `s` is a full 6-octet colon-separated MAC/BSSID string
 * ("aa:bb:cc:dd:ee:ff"), used to distinguish scan Format A from Format B. */
static int looks_like_mac(const char *s)
{
    uint32_t i;

    if (!s)
        return 0;
    for (i = 0u; i < 17u; i++) {
        if (!s[i])
            return 0;
        if (i == 2u || i == 5u || i == 8u || i == 11u || i == 14u) {
            if (s[i] != ':')
                return 0;
        } else if (!is_hex_digit(s[i])) {
            return 0;
        }
    }
    return s[17] == 0;
}

/* Copy characters from `src` up to the first CR, LF, or NUL into `dst`.
 * Required for key/value lines because rb_radio_line() points into a
 * multi-line reply buffer without per-line NUL terminators. */
static void copy_line_value(char *dst, uint32_t capacity, const char *src)
{
    uint32_t i = 0u;

    if (!dst || !capacity)
        return;
    while (src && src[i] && src[i] != '\n' && src[i] != '\r' && i + 1u < capacity) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

/* Return 1 if the current line (up to CR/LF/NUL) begins with `prefix`. */
static int line_starts_with(const char *line, const char *prefix)
{
    uint32_t i = 0u;

    if (!line || !prefix)
        return 0;
    while (prefix[i]) {
        if (line[i] != prefix[i] || line[i] == '\n' || line[i] == '\r')
            return 0;
        i++;
    }
    return 1;
}

/* Return 1 if the current line (up to CR/LF/NUL) contains a tab separator. */
static int line_has_tab(const char *line)
{
    uint32_t i = 0u;

    while (line && line[i] && line[i] != '\n' && line[i] != '\r') {
        if (line[i] == '\t')
            return 1;
        i++;
    }
    return 0;
}

/* Return 1 if `tok` matches a known wpa_supplicant or adapter state word. */
static int is_wpa_state_word(const char *tok)
{
    return rb_str_eq(tok, "OFF") ||
           rb_str_eq(tok, "ON") ||
           rb_str_eq(tok, "COMPLETED") ||
           rb_str_eq(tok, "DISCONNECTED") ||
           rb_str_eq(tok, "SCANNING") ||
           rb_str_eq(tok, "INACTIVE") ||
           rb_str_eq(tok, "ASSOCIATING") ||
           rb_str_eq(tok, "ASSOCIATED") ||
           rb_str_eq(tok, "AUTHENTICATING") ||
           rb_str_eq(tok, "4WAY_HANDSHAKE") ||
           rb_str_eq(tok, "GROUP_HANDSHAKE") ||
           rb_str_eq(tok, "INTERFACE_DISABLED");
}

/* Parse a signed integer signal reading (e.g. "-58", "-58 dBm", "80%")
 * without division or modulo. Sets `*valid = 1` when digits are present. */
static int parse_signal_value(const char *s, int *valid)
{
    int neg = 0;
    int val = 0;
    int digits = 0;

    *valid = 0;
    if (!s)
        return 0;
    while (*s == ' ')
        s++;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        if (digits < 5)
            val = val * 10 + (*s - '0');
        digits++;
        s++;
    }
    if (!digits)
        return 0;
    *valid = 1;
    return neg ? -val : val;
}

/* Look up an existing network by exact SSID or append a zeroed slot in `m`.
 * Returns NULL when `ssid` is empty or the table is full. */
static struct wifi_net *find_or_add_net(struct wifi_model *m, const char *ssid)
{
    uint32_t i;
    struct wifi_net *n;

    if (!ssid || !ssid[0])
        return NULL;
    for (i = 0u; i < m->net_count; i++) {
        if (rb_str_eq(m->nets[i].ssid, ssid))
            return &m->nets[i];
    }
    if (m->net_count >= WIFI_MAX_NETS)
        return NULL;
    n = &m->nets[m->net_count++];
    rb_mem_zero(n, (uint32_t)sizeof *n);
    rb_str_copy(n->ssid, (uint32_t)sizeof n->ssid, ssid);
    return n;
}

/* Return 1 if network `a` ranks ahead of `b`:
 * Connected -> Saved -> Visible (strongest signal first) -> Other.
 * Ties return 0 so insertion sort stays stable. */
static int net_precedes(const struct wifi_net *a, const struct wifi_net *b)
{
    int tier_a = a->connected ? 3 : (a->saved ? 2 : (a->signal[0] ? 1 : 0));
    int tier_b = b->connected ? 3 : (b->saved ? 2 : (b->signal[0] ? 1 : 0));

    if (tier_a != tier_b)
        return tier_a > tier_b;
    if (a->has_signal != b->has_signal)
        return a->has_signal > b->has_signal;
    if (a->has_signal && b->has_signal && a->signal_val != b->signal_val)
        return a->signal_val > b->signal_val;
    return 0;
}

/* Stable insertion sort of `m->nets` using net_precedes(). */
static void sort_nets(struct wifi_model *m)
{
    uint32_t i, j;

    for (i = 1u; i < m->net_count; i++) {
        struct wifi_net key = m->nets[i];

        j = i;
        while (j > 0u && net_precedes(&key, &m->nets[j - 1u])) {
            m->nets[j] = m->nets[j - 1u];
            j--;
        }
        m->nets[j] = key;
    }
}

/* Record a transport or host-reported error message in `m->notice`. */
static void record_failure(struct wifi_model *m, int res, const char *reply)
{
    const char *msg = rb_radio_status_text(res);

    m->last_radio_rc = res;
    if (rb_radio_error_detail(reply, m->notice, (uint32_t)sizeof m->notice))
        return;
    if (msg)
        rb_str_copy(m->notice, (uint32_t)sizeof m->notice, msg);
    else
        rb_str_copy(m->notice, (uint32_t)sizeof m->notice, "Radio control failed");
}

/* Refresh `m->status_detail` for the main status row:
 * state error text, "<ssid> (<ip>)", "<ssid>", "On", or "Off". */
static void update_status_detail(struct wifi_model *m)
{
    if (m->status_err && m->notice[0]) {
        rb_str_copy(m->status_detail, (uint32_t)sizeof m->status_detail, m->notice);
        return;
    }
    if (m->ssid[0] && m->ip_addr[0]) {
        rb_str_copy(m->status_detail, (uint32_t)sizeof m->status_detail, m->ssid);
        rb_str_add(m->status_detail, (uint32_t)sizeof m->status_detail, " (");
        rb_str_add(m->status_detail, (uint32_t)sizeof m->status_detail, m->ip_addr);
        rb_str_add(m->status_detail, (uint32_t)sizeof m->status_detail, ")");
        return;
    }
    if (m->ssid[0]) {
        rb_str_copy(m->status_detail, (uint32_t)sizeof m->status_detail, m->ssid);
        return;
    }
    rb_str_copy(m->status_detail, (uint32_t)sizeof m->status_detail,
                m->powered ? "On" : "Off");
}

/* Parse RB_OP_WIFI_STATE replies in either Format A ("STATE\tSSID\tIP")
 * or Format B ("ssid <name>" / "ip <addr>" / "power on|off"). */
static void parse_wifi_state(struct wifi_model *m, const char *reply)
{
    uint32_t i, n = rb_radio_line_count(reply);

    m->powered = 0;
    m->wpa_state[0] = 0;
    m->ssid[0] = 0;
    m->ip_addr[0] = 0;

    for (i = 0u; i < n; i++) {
        const char *ln = rb_radio_line(reply, i);
        char f0[32], f1[64], f2[24];

        if (!ln)
            continue;
        /* Format B key/value lines (space-separated, no tab). */
        if (line_starts_with(ln, "ssid ")) {
            copy_line_value(m->ssid, (uint32_t)sizeof m->ssid, ln + 5);
            if (m->ssid[0])
                m->powered = 1;
            continue;
        }
        if (line_starts_with(ln, "ip ")) {
            copy_line_value(m->ip_addr, (uint32_t)sizeof m->ip_addr, ln + 3);
            if (m->ip_addr[0])
                m->powered = 1;
            continue;
        }
        if (line_starts_with(ln, "power ")) {
            char val[16];
            copy_line_value(val, (uint32_t)sizeof val, ln + 6);
            m->powered = rb_str_eq(val, "on");
            continue;
        }

        /* Format A: "<wpa_state>\t<ssid>\t<ip>" or single-word state. */
        if (!rb_radio_field(ln, 0u, f0, (uint32_t)sizeof f0))
            continue;
        if (line_has_tab(ln) || is_wpa_state_word(f0)) {
            rb_str_copy(m->wpa_state, (uint32_t)sizeof m->wpa_state, f0);
            f1[0] = 0;
            f2[0] = 0;
            rb_radio_field(ln, 1u, f1, (uint32_t)sizeof f1);
            rb_radio_field(ln, 2u, f2, (uint32_t)sizeof f2);
            rb_str_copy(m->ssid, (uint32_t)sizeof m->ssid, f1);
            rb_str_copy(m->ip_addr, (uint32_t)sizeof m->ip_addr, f2);
            m->powered = !(rb_str_eq(f0, "OFF") ||
                           rb_str_eq(f0, "INTERFACE_DISABLED"));
        }
    }

    if (!m->wpa_state[0]) {
        if (m->ssid[0])
            rb_str_copy(m->wpa_state, (uint32_t)sizeof m->wpa_state, "COMPLETED");
        else
            rb_str_copy(m->wpa_state, (uint32_t)sizeof m->wpa_state,
                        m->powered ? "ON" : "OFF");
    }
}

/* Parse RB_OP_WIFI_SAVED replies ("ID\tSSID\tFLAGS"). */
static void parse_saved_nets(struct wifi_model *m, const char *reply)
{
    uint32_t i, n = rb_radio_line_count(reply);

    for (i = 0u; i < n; i++) {
        const char *ln = rb_radio_line(reply, i);
        char f0[16], f1[64];
        struct wifi_net *net;

        if (!rb_radio_field(ln, 0u, f0, (uint32_t)sizeof f0) ||
            !rb_radio_field(ln, 1u, f1, (uint32_t)sizeof f1))
            continue;
        if (rb_str_eq(f0, "error") || !f1[0])
            continue;
        net = find_or_add_net(m, f1);
        if (net) {
            rb_str_copy(net->saved_id, (uint32_t)sizeof net->saved_id, f0);
            net->saved = 1;
            net->connected = (m->ssid[0] != 0 && rb_str_eq(net->ssid, m->ssid));
        }
    }
}

/* Update a network's signal and security from a scan hit, keeping the
 * strongest reading when multiple access points advertise the same SSID. */
static void apply_scan_hit(struct wifi_model *m, struct wifi_net *net,
                           const char *sig, int is_secure)
{
    int valid = 0;
    int val = parse_signal_value(sig, &valid);
    int accept = 0;

    if (!net->signal[0]) {
        accept = 1;
    } else if (valid && (!net->has_signal || val > net->signal_val)) {
        accept = 1;
    }

    if (accept) {
        rb_str_copy(net->signal, (uint32_t)sizeof net->signal, sig);
        net->has_signal = valid;
        net->signal_val = val;
        net->secure = is_secure;
    }
    net->connected = (m->ssid[0] != 0 && rb_str_eq(net->ssid, m->ssid));
}

/* Parse RB_OP_WIFI_SCAN replies in either Format A
 * ("BSSID\tSIGNAL\tSECURE(0|1)\tSSID") or Format B
 * ("SSID\tSECURITY\tSIGNAL\tKNOWN(0|1)"). */
static void parse_scan_nets(struct wifi_model *m, const char *reply)
{
    uint32_t i, n = rb_radio_line_count(reply);

    for (i = 0u; i < n; i++) {
        const char *ln = rb_radio_line(reply, i);
        char f0[64], f1[24], f2[16], f3[64];
        struct wifi_net *net;

        if (!rb_radio_field(ln, 0u, f0, (uint32_t)sizeof f0))
            continue;
        f1[0] = 0;
        f2[0] = 0;
        f3[0] = 0;
        rb_radio_field(ln, 1u, f1, (uint32_t)sizeof f1);
        rb_radio_field(ln, 2u, f2, (uint32_t)sizeof f2);
        rb_radio_field(ln, 3u, f3, (uint32_t)sizeof f3);

        if (looks_like_mac(f0) && f3[0]) {
            /* Format A: BSSID\tSIGNAL\tSECURE(0|1)\tSSID */
            net = find_or_add_net(m, f3);
            if (net)
                apply_scan_hit(m, net, f1, rb_str_eq(f2, "1"));
        } else if (!looks_like_mac(f0) && f0[0] &&
                   !rb_str_eq(f0, "ok") && !rb_str_eq(f0, "error")) {
            /* Format B: SSID\tSECURITY\tSIGNAL\tKNOWN(0|1) */
            int is_open = !f1[0] ||
                          rb_str_eq(f1, "open") || rb_str_eq(f1, "OPEN") ||
                          rb_str_eq(f1, "none") || rb_str_eq(f1, "NONE") ||
                          rb_str_eq(f1, "0");
            net = find_or_add_net(m, f0);
            if (net) {
                apply_scan_hit(m, net, f2, !is_open);
                if (rb_str_eq(f3, "1"))
                    net->saved = 1;
            }
        }
    }
}

/* Fetch Wi-Fi state and saved profiles from the host into `m`.
 * Returns 1 when RB_OP_WIFI_STATE succeeds, 0 on failure. */
static int query_state_and_saved(struct wifi_model *m)
{
    int res;

    m->loaded = 1;
    m->status_err = 0;
    m->last_radio_rc = RB_RADIO_ANSWERED;
    m->net_count = 0u;
    m->notice[0] = 0;

    res = rb_radio_call(RB_OP_WIFI_STATE, NULL, g_state_reply,
                        (uint32_t)sizeof g_state_reply);
    if (res != RB_RADIO_ANSWERED ||
        rb_radio_error_detail(g_state_reply, m->notice, (uint32_t)sizeof m->notice)) {
        m->powered = 0;
        m->ssid[0] = 0;
        m->ip_addr[0] = 0;
        m->wpa_state[0] = 0;
        m->status_err = 1;
        record_failure(m, res, g_state_reply);
        update_status_detail(m);
        return 0;
    }
    parse_wifi_state(m, g_state_reply);

    res = rb_radio_call(RB_OP_WIFI_SAVED, NULL, g_saved_reply,
                        (uint32_t)sizeof g_saved_reply);
    if (res == RB_RADIO_ANSWERED && !rb_radio_error_detail(g_saved_reply, NULL, 0u))
        parse_saved_nets(m, g_saved_reply);
    return 1;
}

/* Execute a single mutating radio hypercall (`op`, `req`) and validate its
 * "ok" / "error\t<detail>" reply. Returns 1 on success, 0 on failure. */
static int run_host_action(struct wifi_model *m, enum rb_radio_op op, const char *req)
{
    int res;

    m->notice[0] = 0;
    m->last_radio_rc = RB_RADIO_ANSWERED;
    res = rb_radio_call(op, req, g_action_reply, (uint32_t)sizeof g_action_reply);
    if (res != RB_RADIO_ANSWERED ||
        rb_radio_error_detail(g_action_reply, m->notice, (uint32_t)sizeof m->notice)) {
        record_failure(m, res, g_action_reply);
        return 0;
    }
    if (!rb_radio_is_ok(g_action_reply) && g_action_reply[0]) {
        rb_str_copy(m->notice, (uint32_t)sizeof m->notice, "Action failed");
        return 0;
    }
    return 1;
}

void wifi_model_init(struct wifi_model *m)
{
    rb_mem_zero(m, (uint32_t)sizeof *m);
    rb_str_copy(m->wpa_state, (uint32_t)sizeof m->wpa_state, "OFF");
    rb_str_copy(m->status_detail, (uint32_t)sizeof m->status_detail, "Off");
}

int wifi_model_refresh(struct wifi_model *m)
{
    if (!query_state_and_saved(m))
        return 0;
    sort_nets(m);
    update_status_detail(m);
    return 1;
}

/* Poll a host job until it ends, calling `progress` for each snapshot. Returns
 * 1 when finished (reply holds the tool's own lines) and 0 when cancelled or
 * the bridge failed (reply holds an error line). */
static int wait_job(struct rb_radio_job *job, char *reply, uint32_t capacity,
                    wifi_model_progress_fn progress, void *ctx)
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

/* Parse a completed scan reply, merge networks, and sort. */
static int scan_result(struct wifi_model *m, const char *reply, int res)
{
    int ok = 1;

    if (res != RB_RADIO_ANSWERED ||
        rb_radio_error_detail(reply, m->notice, (uint32_t)sizeof m->notice)) {
        /* Preserve known adapter status even when scan fails (e.g. Wi-Fi off). */
        record_failure(m, res, reply);
        ok = 0;
    } else {
        parse_scan_nets(m, reply);
    }

    sort_nets(m);
    update_status_detail(m);
    return ok;
}

int wifi_model_scan(struct wifi_model *m)
{
    int res;

    if (!query_state_and_saved(m))
        return 0;

    res = rb_radio_call(RB_OP_WIFI_SCAN, NULL, g_scan_reply,
                        (uint32_t)sizeof g_scan_reply);
    return scan_result(m, g_scan_reply, res);
}

int wifi_model_scan_job(struct wifi_model *m, wifi_model_progress_fn progress, void *ctx)
{
    struct rb_radio_job job;
    int started;

    if (!query_state_and_saved(m))
        return 0;

    started = rb_radio_job_start(&job, RB_OP_WIFI_SCAN, NULL, g_scan_reply,
                                 (uint32_t)sizeof g_scan_reply);
    if (started < 0)
        return wifi_model_scan(m);
    if (started)
        wait_job(&job, g_scan_reply, (uint32_t)sizeof g_scan_reply, progress, ctx);
    return scan_result(m, g_scan_reply, RB_RADIO_ANSWERED);
}

int wifi_model_toggle_power(struct wifi_model *m)
{
    const char *arg = m->powered ? "off" : "on";

    if (!run_host_action(m, RB_OP_WIFI_POWER, arg)) {
        if (m->last_radio_rc == RB_RADIO_NO_CONTROL) {
            m->status_err = 1;
            update_status_detail(m);
        }
        return 0;
    }
    wifi_model_refresh(m);
    return 1;
}

int wifi_model_needs_password(const struct wifi_model *m, uint32_t idx)
{
    return idx < m->net_count && m->nets[idx].secure && !m->nets[idx].saved;
}

int wifi_model_validate_password(const char *password, char *err, uint32_t err_cap)
{
    uint32_t plen = rb_str_len(password);

    if (err && err_cap)
        err[0] = 0;
    if (plen == 0u) {
        rb_str_copy(err, err_cap, "Password needed");
        return 0;
    }
    if (rb_str_has(password, '\t') || rb_str_has(password, '\n') ||
        rb_str_has(password, '\r')) {
        rb_str_copy(err, err_cap, "Invalid characters in password");
        return 0;
    }
    if (plen < WIFI_PASS_MIN || plen > WIFI_PASS_MAX) {
        rb_str_copy(err, err_cap, "Passwords are 8 to 63 characters");
        return 0;
    }
    return 1;
}

/* Validate and build the join request in g_join_req. Returns 1 when ready. */
static int join_request(struct wifi_model *m, uint32_t idx, const char *password)
{
    if (idx >= m->net_count)
        return 0;
    if (wifi_model_needs_password(m, idx)) {
        if (!wifi_model_validate_password(password, m->notice,
                                          (uint32_t)sizeof m->notice))
            return 0;
    }

    rb_mem_zero(g_join_req, (uint32_t)sizeof g_join_req);
    rb_str_copy(g_join_req, (uint32_t)sizeof g_join_req, m->nets[idx].ssid);
    rb_str_add(g_join_req, (uint32_t)sizeof g_join_req, "\t");
    if (password && password[0])
        rb_str_add(g_join_req, (uint32_t)sizeof g_join_req, password);
    return 1;
}

/* Apply a join reply: record any failure, refresh state on success, and mark
 * adapter errors when the host has no radio control. */
static int connect_result(struct wifi_model *m, const char *reply, int res)
{
    m->notice[0] = 0;
    m->last_radio_rc = RB_RADIO_ANSWERED;
    if (res != RB_RADIO_ANSWERED ||
        rb_radio_error_detail(reply, m->notice, (uint32_t)sizeof m->notice)) {
        record_failure(m, res, reply);
        if (m->last_radio_rc == RB_RADIO_NO_CONTROL) {
            m->status_err = 1;
            update_status_detail(m);
        }
        return 0;
    }
    if (!rb_radio_is_ok(reply) && reply[0]) {
        rb_str_copy(m->notice, (uint32_t)sizeof m->notice, "Action failed");
        return 0;
    }
    wifi_model_refresh(m);
    return 1;
}

int wifi_model_connect(struct wifi_model *m, uint32_t idx, const char *password)
{
    int res;

    if (!join_request(m, idx, password))
        return 0;
    res = rb_radio_call(RB_OP_WIFI_JOIN, g_join_req, g_action_reply,
                        (uint32_t)sizeof g_action_reply);
    /* Always wipe the join request buffer immediately so passphrases do not
     * remain in plugin memory after the hypercall returns. */
    rb_mem_zero(g_join_req, (uint32_t)sizeof g_join_req);
    return connect_result(m, g_action_reply, res);
}

int wifi_model_connect_job(struct wifi_model *m, uint32_t idx, const char *password,
                           wifi_model_progress_fn progress, void *ctx)
{
    struct rb_radio_job job;
    int started;

    if (!join_request(m, idx, password))
        return 0;
    started = rb_radio_job_start(&job, RB_OP_WIFI_JOIN, g_join_req,
                                 g_action_reply, (uint32_t)sizeof g_action_reply);
    /* Wipe the passphrase before any polling starts. */
    rb_mem_zero(g_join_req, (uint32_t)sizeof g_join_req);
    if (started < 0)
        return wifi_model_connect(m, idx, password);
    if (started)
        wait_job(&job, g_action_reply, (uint32_t)sizeof g_action_reply, progress, ctx);
    return connect_result(m, g_action_reply, RB_RADIO_ANSWERED);
}

int wifi_model_forget(struct wifi_model *m, uint32_t idx)
{
    const char *id;

    if (idx >= m->net_count)
        return 0;
    id = m->nets[idx].saved_id[0] ? m->nets[idx].saved_id : m->nets[idx].ssid;
    if (!run_host_action(m, RB_OP_WIFI_FORGET, id)) {
        if (m->last_radio_rc == RB_RADIO_NO_CONTROL) {
            m->status_err = 1;
            update_status_detail(m);
        }
        return 0;
    }
    wifi_model_refresh(m);
    return 1;
}
