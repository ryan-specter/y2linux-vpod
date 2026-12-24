/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host-backed Wi-Fi state model for the native Rockbox 4.0 Wi-Fi plugin.
 *
 * Talks to the Linux host radio bridge through hypercall 0x101 (rb_radio.h)
 * and maintains the merged, sorted list of visible and saved networks without
 * any UI or libc dependencies. */

#ifndef WIFI_MODEL_H
#define WIFI_MODEL_H

#include <stdint.h>

/* Maximum number of merged saved and scanned networks held in memory. */
#define WIFI_MAX_NETS 24u

/* IEEE 802.11i WPA/WPA2-Personal ASCII passphrase length limits (bytes). */
#define WIFI_PASS_MIN 8u
#define WIFI_PASS_MAX 63u

/* One visible, saved, or connected Wi-Fi network entry. */
struct wifi_net {
    char ssid[64];
    char signal[16];
    char saved_id[12];
    int signal_val;
    int has_signal;
    int secure;
    int saved;
    int connected;
};

/* Snapshot of host Wi-Fi adapter state and merged network list.
 *
 * `status_detail` holds the concise Row 0 summary ("<ssid> (<ip>)", "On",
 * "Off", or the state-query error text such as "No radio control").
 * `notice` holds the latest error or failure detail from a scan or action. */
struct wifi_model {
    int loaded;
    int powered;
    int status_err;
    int last_radio_rc;
    char wpa_state[24];
    char ssid[64];
    char ip_addr[24];
    char status_detail[96];
    char notice[96];
    uint32_t net_count;
    struct wifi_net nets[WIFI_MAX_NETS];
};

/* Zero-initialise `m` to an unloaded, powered-off snapshot.
 * Does not issue any hypercalls. */
void wifi_model_init(struct wifi_model *m);

/* Query host Wi-Fi adapter state (RB_OP_WIFI_STATE) and saved networks
 * (RB_OP_WIFI_SAVED), sorting merged entries Connected -> Saved -> Other.
 * Returns 1 if the state query succeeded, 0 on transport or host error. */
int wifi_model_refresh(struct wifi_model *m);

/* Progress callback for a host job. Return 1 to keep waiting, 0 to cancel. */
typedef int (*wifi_model_progress_fn)(int percent, const char *text, void *ctx);

/* Refresh Wi-Fi state and saved networks, then run an access-point scan
 * (RB_OP_WIFI_SCAN) and merge visible networks sorted Connected -> Saved ->
 * Strongest -> Other.
 * Returns 1 if both state and scan succeeded, 0 otherwise (with `m->notice`
 * explaining the failure while keeping known adapter state intact). */
int wifi_model_scan(struct wifi_model *m);

/* Same as wifi_model_scan(), but runs the scan as a host job (op 29) so the
 * guest stays responsive while `progress` updates the plugin's splash. Falls
 * back to the synchronous call when the host has no job support. */
int wifi_model_scan_job(struct wifi_model *m, wifi_model_progress_fn progress, void *ctx);

/* Toggle Wi-Fi adapter power via RB_OP_WIFI_POWER ("off" when currently
 * powered, "on" otherwise) and refresh adapter state on success.
 * Returns 1 on success, 0 on failure (with `m->notice` set). */
int wifi_model_toggle_power(struct wifi_model *m);

/* Return 1 if joining `m->nets[idx]` requires a WPA passphrase (secured and
 * not already saved on the host), 0 otherwise. */
int wifi_model_needs_password(const struct wifi_model *m, uint32_t idx);

/* Validate a WPA passphrase against IEEE 802.11i bounds (8..63 bytes) and
 * wire-framing rules (no tab or newline characters).
 * Returns 1 when valid; returns 0 and writes a short explanation into `err`
 * (when non-NULL) when invalid. */
int wifi_model_validate_password(const char *password, char *err, uint32_t err_cap);

/* Join `m->nets[idx]` via RB_OP_WIFI_JOIN using request format "ssid\tpassword"
 * (or "ssid\t" for open or saved networks). Refuses invalid passwords for
 * secured unsaved networks without calling the host, immediately zeroes the
 * request buffer after the hypercall, and refreshes state on success.
 * Returns 1 on success, 0 on refusal or host error (with `m->notice` set). */
int wifi_model_connect(struct wifi_model *m, uint32_t idx, const char *password);

/* Same as wifi_model_connect(), but runs the join as a host job (op 29) so the
 * guest stays responsive while `progress` updates the plugin's splash. Falls
 * back to the synchronous call when the host has no job support. */
int wifi_model_connect_job(struct wifi_model *m, uint32_t idx, const char *password,
                           wifi_model_progress_fn progress, void *ctx);

/* Remove the saved host profile for `m->nets[idx]` via RB_OP_WIFI_FORGET
 * (sending `saved_id` when present, else `ssid`) and refresh on success.
 * Returns 1 on success, 0 on failure (with `m->notice` set). */
int wifi_model_forget(struct wifi_model *m, uint32_t idx);

#endif /* WIFI_MODEL_H */
