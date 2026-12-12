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

/* Join or forget network `idx` in `m->nets`. When `ask_password` is nonzero for
 * a secured unknown network, requests a passphrase via RADIO_OP_ASK_TEXT first. */
void wifi_model_connect(struct wifi_model *m, uint32_t idx);
void wifi_model_forget(struct wifi_model *m, uint32_t idx);

/* Short caption for the Settings preview pane. */
const char *wifi_model_pane_caption(const struct wifi_model *m);

#endif
