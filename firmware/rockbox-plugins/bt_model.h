/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Freestanding Bluetooth and audio-route state model for the Rockbox 4.0
 * Bluetooth plugin. Talks to the Linux host solely through hypercall 0x101
 * (rb_radio.h) and uses zero libc or LCD calls so it builds identically for
 * ARM926EJ-S .rock binaries and 64-bit host unit tests. */

#ifndef BT_MODEL_H
#define BT_MODEL_H

#include <stdint.h>

/* Bounded static capacities to fit comfortably inside Rockbox's plugin buffer. */
#define BT_MAX_DEVS   24u
#define BT_MAX_ROUTES 12u

/* One known or discovered Bluetooth device returned by host radio control. */
struct bt_dev {
    char addr[20];    /* Colon-separated MAC address ("AA:BB:CC:DD:EE:FF") */
    char name[64];    /* Friendly name/alias, or MAC fallback if unnamed */
    char detail[24];  /* Short status text ("Connected", "Paired", "Audio", ...) */
    int paired;       /* Non-zero when paired (P flag or scan paired=1) */
    int connected;    /* Non-zero when actively connected (C flag) */
    int audio;        /* Non-zero when device exposes an audio sink profile */
};

/* One selectable host audio output route returned by RB_OP_AUDIO_ROUTES. */
struct bt_route {
    char id[64];      /* Opaque route id passed back to RB_OP_AUDIO_ROUTE */
    char label[64];   /* Human-readable output label for the route menu */
    int active;       /* Non-zero when this route is currently active */
};

/* Cached Bluetooth controller, device list and audio route state.
 * Callers on Rockbox must allocate this statically (never on the small plugin
 * stack). */
struct bt_model {
    int loaded;               /* Non-zero after the first refresh attempt */
    int powered;              /* Non-zero when adapter reports power on */
    int status_err;           /* Non-zero when last bt-state query failed */
    char power_detail[64];    /* Row 0 summary: connected name, On/Off, or error */
    char connected_name[64];  /* Connected device name from bt-state or bt-list */
    char notice[96];          /* Last host error detail or transport status text */
    uint32_t dev_count;       /* Valid entries in devs[] (0..BT_MAX_DEVS) */
    struct bt_dev devs[BT_MAX_DEVS];
    uint32_t route_count;     /* Valid entries in routes[] (0..BT_MAX_ROUTES) */
    struct bt_route routes[BT_MAX_ROUTES];
};

/* Zero-initialize `m` and set default display strings.
 * Does not issue any host radio hypercalls. */
void bt_model_init(struct bt_model *m);

/* Query RB_OP_BT_STATE and RB_OP_BT_LIST via hypercall 0x101.
 * Updates powered state, connected name, sorted device list and power_detail.
 * Returns 1 when bt-state answered cleanly, 0 on error (with m->notice and
 * m->status_err set). */
int bt_model_refresh(struct bt_model *m);

/* Progress callback for a host job. Return 1 to keep waiting, 0 to cancel. */
typedef int (*bt_model_progress_fn)(int percent, const char *text, void *ctx);

/* Run an 8-second discovery scan (RB_OP_BT_SCAN "8"), refresh controller and
 * known devices, and merge any scan rows into m->devs (deduplicated & sorted).
 * Returns 1 on success, 0 on failure (with m->notice set). */
int bt_model_scan(struct bt_model *m);

/* Same as bt_model_scan(), but runs the scan as a host job (op 29) so the
 * guest stays responsive while `progress` updates the plugin's splash. Falls
 * back to the synchronous call when the host has no job support. */
int bt_model_scan_job(struct bt_model *m, bt_model_progress_fn progress, void *ctx);

/* Toggle adapter power (RB_OP_BT_POWER "on"/"off") and refresh state.
 * Returns 1 on success, 0 on failure (with m->notice set). */
int bt_model_toggle_power(struct bt_model *m);

/* Pair if needed and connect device `idx` via RB_OP_BT_CONNECT, then refresh.
 * No-op returning 0 if `idx` is out of range; stores failure text in m->notice. */
int bt_model_connect(struct bt_model *m, uint32_t idx);

/* Same as bt_model_connect(), but runs the connect as a host job (op 29) so
 * the guest stays responsive while `progress` updates the plugin's splash.
 * Falls back to the synchronous call when the host has no job support. */
int bt_model_connect_job(struct bt_model *m, uint32_t idx,
                         bt_model_progress_fn progress, void *ctx);

/* Disconnect device `idx` via RB_OP_BT_DISCONNECT, then refresh.
 * No-op returning 0 if `idx` is out of range; stores failure text in m->notice. */
int bt_model_disconnect(struct bt_model *m, uint32_t idx);

/* Remove pairing for device `idx` via RB_OP_BT_FORGET, then refresh.
 * No-op returning 0 if `idx` is out of range; stores failure text in m->notice. */
int bt_model_forget(struct bt_model *m, uint32_t idx);

/* Query selectable audio outputs via RB_OP_AUDIO_ROUTES (<id>\t<label>\t<0|1>).
 * Populates m->routes without clobbering Bluetooth adapter status_err.
 * Returns 1 when at least one valid route was parsed, 0 when unsupported/empty. */
int bt_model_load_routes(struct bt_model *m);

/* Switch active audio output to m->routes[idx] via RB_OP_AUDIO_ROUTE.
 * Updates m->routes[*].active on success; stores failure text in m->notice on
 * error. Returns 1 on success, 0 on failure or out-of-range index. */
int bt_model_set_route(struct bt_model *m, uint32_t idx);

#endif /* BT_MODEL_H */
