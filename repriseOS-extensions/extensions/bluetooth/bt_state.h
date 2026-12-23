/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef BT_STATE_H
#define BT_STATE_H
#include <stdint.h>

#define BT_MAX_DEVS 24

/* One discovered or paired Bluetooth device returned by host radio control. */
struct bt_dev {
    char addr[20];
    char name[64];
    char detail[24];
    int paired;
    int connected;
    int audio;
};

/* Cached Bluetooth controller state displayed by the Settings screen. */
struct bt_model {
    int loaded;
    int powered;
    int status_err;
    char power_detail[48];
    char connected_name[64];
    char notice[96];
    uint32_t dev_count;
    struct bt_dev devs[BT_MAX_DEVS];
};

/* Zero-initialize `m`. Does not issue any host radio hypercalls. */
void bt_model_init(struct bt_model *m);

/* Query host radio state and known/nearby device list via hypercall 0x101.
 * Updates `m->powered`, `m->devs`, and `m->notice`. */
void bt_model_refresh(struct bt_model *m);

/* Run an 8-second host Bluetooth discovery scan and refresh `m->devs`. */
void bt_model_scan(struct bt_model *m);

/* Toggle Bluetooth adapter power via host control and refresh `m`. */
void bt_model_toggle_power(struct bt_model *m);

/* Pair/connect, disconnect, or forget device `idx` in `m->devs`. No-op if out
 * of range; stores any failure text in `m->notice`. */
void bt_model_connect(struct bt_model *m, uint32_t idx);
void bt_model_disconnect(struct bt_model *m, uint32_t idx);
void bt_model_forget(struct bt_model *m, uint32_t idx);

/* Apply a background scan job's reply (operations 29/30) and refresh. */
void bt_model_scan_reply(struct bt_model *m, const char *reply);

/* Apply a background action job's result (connect, disconnect, forget,
 * power) and refresh. `ok` is 0 with the error text in `reply`. */
void bt_model_action_reply(struct bt_model *m, int ok, const char *reply);

/* Return a short caption suitable for the Settings preview pane. */
const char *bt_model_pane_caption(const struct bt_model *m);

#endif
