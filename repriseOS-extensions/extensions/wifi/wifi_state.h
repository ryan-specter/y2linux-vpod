/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef WIFI_STATE_H
#define WIFI_STATE_H
#include <stdint.h>

#define WIFI_MAX_NETS 24

/* One visible or saved Wi-Fi network entry for the Settings > Wi-Fi list. */
struct wifi_net {
    char ssid[64];
    char signal[16];
    char saved_id[12];
    char detail[28];
    int secure;
    int saved;
    int connected;
};

/* Cached Wi-Fi adapter state and scanned/saved networks. */
struct wifi_model {
    int loaded;
    int powered;
    int status_err;
    char wpa_state[24];
    char ssid[64];
    char ip_addr[24];
    char status_detail[64];
    char notice[96];
    uint32_t net_count;
    struct wifi_net nets[WIFI_MAX_NETS];
};

/* Zero-initialize `m`. Does not issue any host radio hypercalls. */
void wifi_model_init(struct wifi_model *m);

/* Query host Wi-Fi state and saved networks via hypercall 0x101. */
void wifi_model_refresh(struct wifi_model *m);

/* Query Wi-Fi state, saved networks, and trigger a fresh access-point scan. */
void wifi_model_scan(struct wifi_model *m);

/* Toggle Wi-Fi adapter power via host radio control and refresh `m`. */
void wifi_model_toggle_power(struct wifi_model *m);

/* Whether joining network `idx` needs a password first: it is secured and has
 * no saved entry the host can join it with. */
int wifi_model_needs_password(const struct wifi_model *m, uint32_t idx);

/* Join network `idx` in `m->nets`, with `password` (NULL or "" for an open or
 * saved network), or forget its saved entry. A secured unknown network without
 * a password, or with one outside WPA's 8-63 characters, is refused here with
 * a notice and no host call. The password goes to the host as the second
 * field of the join request; nothing here keeps a copy. */
void wifi_model_connect(struct wifi_model *m, uint32_t idx, const char *password);
void wifi_model_forget(struct wifi_model *m, uint32_t idx);

/* Show `text` as the status line until the next refresh, for a step the
 * screen announces before it blocks on the host (such as joining). */
void wifi_model_note(struct wifi_model *m, const char *text);

/* Apply the reply of a background scan job (operations 29/30), then refresh
 * the adapter state and saved list. */
void wifi_model_scan_reply(struct wifi_model *m, const char *reply);

/* Build a join request for a background job. Returns 0 after putting the
 * validation message in `m->notice` when a password is needed or invalid. */
int wifi_model_join_request(struct wifi_model *m, uint32_t idx, const char *password,
                            char *out, uint32_t capacity);

/* Short caption for the Settings preview pane. */
const char *wifi_model_pane_caption(const struct wifi_model *m);

#endif
