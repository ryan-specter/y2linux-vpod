/* SPDX-License-Identifier: GPL-3.0-only */

/* Settings > Bluetooth: powers the Y2's Bluetooth adapter, runs scans, and
 * pairs, connects, disconnects or forgets audio devices via hypercall 0x101. */

#include "bt_state.h"
#include "host.h"
#include "working.h"
#include "radio.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include <stddef.h>

#define T(key) rv_text(self, RV_TEXT(key))

int raise(int sig)
{
    (void)sig;
    return 0;
}

static rv_extension_handle self;
static struct bt_model model;
static uint32_t selected_idx;
static char dlg_message[72];
static char dlg_detail[64];
static char job_name[64];
enum { ACT_NONE, ACT_CONNECT, ACT_DISCONNECT, ACT_FORGET };
static uint8_t pending_action;

static const char *pane_caption(const struct rv_context *ctx)
{
    (void)ctx;
    return host_here() ? bt_model_pane_caption(&model) : T(only_y2);
}

static void start_scan(void);

static void bt_power_done(int ok, char *text)
{
    (void)text;
    working_close();
    bt_model_refresh(&model);
    if (ok && model.powered)
        start_scan();
    else
        rv_ui_refresh(self, "bluetooth");
}

static void toggle_power(void)
{
    if (!host_here())
        return;
    if (model.powered) {
        bt_model_toggle_power(&model);
        rv_ui_refresh(self, NULL);
    } else {
        working_start(self, "bt-working", T(bluetooth), "Turning On",
                      RADIO_OP_BT_POWER, "on", bt_power_done);
    }
}

static void screen_opened(const struct rv_context *ctx)
{
    (void)ctx;
    model.notice[0] = 0;
    if (!host_here()) {
        rv_ui_refresh(self, "bluetooth");
        return;
    }
    bt_model_refresh(&model);
    if (model.powered)
        start_scan();
    else
        rv_ui_refresh(self, "bluetooth");
}

static uint32_t list_count(const struct rv_context *ctx)
{
    (void)ctx;
    return host_here() ? 2u + model.dev_count : 0;
}

static const char *list_row(const struct rv_context *ctx, uint32_t index,
                            const char **detail)
{
    (void)ctx;
    if (!host_here()) {
        *detail = NULL;
        return "";
    }
    if (index == 0) {
        *detail = model.power_detail;
        return T(bluetooth);
    }
    if (index == 1) {
        *detail = "8s";
        return T(scan_devices);
    }
    index -= 2;
    if (index < model.dev_count) {
        *detail = model.devs[index].detail;
        return model.devs[index].name;
    }
    *detail = NULL;
    return "";
}

static int list_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (!host_here())
        return 1;
    if (index == 0) {
        toggle_power();
        return 0;
    }
    if (index == 1) {
        start_scan();
        return 0;
    }
    index -= 2;
    if (index >= model.dev_count)
        return 1;
    selected_idx = index;
    radio_copy(dlg_message, sizeof dlg_message, model.devs[index].name);
    radio_copy(dlg_detail, sizeof dlg_detail, model.devs[index].addr);
    rv_ui_push(self, model.devs[index].connected ? "bt-connected" : "bt-device", NULL);
    return 1;
}

static void scan_done(int ok, char *text)
{
    working_close();
    if (!ok) {
        bt_model_action_reply(&model, 0, text);
        rv_ui_refresh(self, "bluetooth");
        radio_copy(dlg_message, sizeof dlg_message, T(couldnt_scan));
        radio_copy(dlg_detail, sizeof dlg_detail, text);
        rv_ui_push(self, "bt-result", NULL);
        return;
    }
    bt_model_scan_reply(&model, text);
    rv_ui_refresh(self, "bluetooth");
}

static void start_scan(void)
{
    if (!host_here())
        return;
    working_start(self, "bt-working", T(bluetooth), T(scanning), RADIO_OP_BT_SCAN, "8",
                  scan_done);
}

static void ctx_scan(const struct rv_context *ctx)
{
    (void)ctx;
    start_scan();
}

static void ctx_toggle(const struct rv_context *ctx)
{
    (void)ctx;
    toggle_power();
}

static void action_done(int ok, char *text)
{
    char name[64];

    radio_copy(name, sizeof name, job_name);
    working_close();
    bt_model_action_reply(&model, ok, text);
    rv_ui_refresh(self, "bluetooth");
    if (!ok) {
        const char *title = T(action_failed);
        if (pending_action == ACT_CONNECT)
            title = T(couldnt_connect);
        else if (pending_action == ACT_DISCONNECT)
            title = T(couldnt_disconnect);
        else if (pending_action == ACT_FORGET)
            title = T(couldnt_forget);
        radio_copy(dlg_message, sizeof dlg_message, title);
        radio_copy(dlg_detail, sizeof dlg_detail, text);
        rv_ui_push(self, "bt-result", NULL);
        return;
    }
    if (pending_action == ACT_CONNECT) {
        radio_copy(dlg_message, sizeof dlg_message, T(connected));
        radio_copy(dlg_detail, sizeof dlg_detail, name);
        rv_ui_push(self, "bt-result", NULL);
    } else if (pending_action == ACT_DISCONNECT) {
        radio_copy(dlg_message, sizeof dlg_message, T(disconnected));
        radio_copy(dlg_detail, sizeof dlg_detail, name);
        rv_ui_push(self, "bt-result", NULL);
    }
}

static void start_action(void)
{
    const char *msg = T(connecting);
    enum radio_op op = RADIO_OP_BT_CONNECT;

    if (selected_idx >= model.dev_count) {
        pending_action = ACT_NONE;
        return;
    }
    if (pending_action == ACT_DISCONNECT) {
        op = RADIO_OP_BT_DISCONNECT;
        msg = T(disconnecting);
    } else if (pending_action == ACT_FORGET) {
        op = RADIO_OP_BT_FORGET;
        msg = T(forgetting);
    }
    radio_copy(job_name, sizeof job_name, model.devs[selected_idx].name);
    working_start(self, "bt-working", T(bluetooth), msg, op, model.devs[selected_idx].addr,
                  action_done);
}

static void action_closed(const struct rv_context *ctx)
{
    (void)ctx;
    if (pending_action != ACT_NONE)
        start_action();
    /* action_done reads pending_action to name the dialog, so clear it only
     * when no job was started. */
    if (!working_open())
        pending_action = ACT_NONE;
}

static int connected_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    pending_action = button == 0 ? ACT_DISCONNECT : button == 1 ? ACT_FORGET : ACT_NONE;
    return 1;
}

static int device_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    pending_action = button == 0 ? ACT_CONNECT : button == 1 ? ACT_FORGET : ACT_NONE;
    return 1;
}

static const char *dlg_message_text(const struct rv_context *ctx)
{
    (void)ctx;
    return dlg_message;
}

static int result_ok(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    (void)button;
    pending_action = ACT_NONE;
    return 1;
}

static const char *dlg_detail_text(const struct rv_context *ctx)
{
    (void)ctx;
    return dlg_detail;
}

static const rv_text_id connected_buttons[] = {RV_TEXT(disconnect), RV_TEXT(forget),
                                              RV_TEXT_STOCK(cancel)};
static const rv_text_id one_ok[] = {RV_TEXT(ok)};
static const rv_text_id device_buttons[] = {RV_TEXT(connect), RV_TEXT(forget), RV_TEXT_STOCK(cancel)};

static const struct rv_context_row list_menu[] = {
    RV_CONTEXT_ROW(RV_ROW_ACTION(RV_TEXT(scan_devices), ctx_scan)),
    RV_CONTEXT_ROW(RV_ROW_ACTION(RV_TEXT(toggle_bluetooth), ctx_toggle)),
};

static const struct rv_screen screens[] = {
    RV_SCREEN_DYNAMIC_LIST("bluetooth", RV_TEXT(bluetooth), list_count, list_row,
                           .dynamic.select = list_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .dynamic.empty = RV_TEXT(only_y2),
                           .layout = RV_LAYOUT_FULL,
                           RV_SCREEN_CONTEXT(list_menu),
                           .opened = screen_opened),
    RV_SCREEN_DIALOG("bt-connected", RV_TEXT(bluetooth), 0, 0,
                     connected_buttons, connected_chosen, .dialog.initial = 0,
                     .dialog.message_text = dlg_message_text,
                     .dialog.detail_text = dlg_detail_text, .closed = action_closed),
    RV_SCREEN_DIALOG("bt-device", RV_TEXT(bluetooth), 0, 0,
                     device_buttons, device_chosen, .dialog.initial = 0,
                     .dialog.message_text = dlg_message_text,
                     .dialog.detail_text = dlg_detail_text, .closed = action_closed),
    RV_SCREEN_DIALOG("bt-result", RV_TEXT(bluetooth), 0, 0,
                     one_ok, result_ok, .dialog.initial = 0,
                     .dialog.message_text = dlg_message_text,
                     .dialog.detail_text = dlg_detail_text),
    WORKING_PAGE("bt-working", RV_TEXT(menu_cancels)),
};

/* After About, the first stock Settings row, so Bluetooth and Wi-Fi sit at
 * the top of Settings and the stock rows keep their order. */
static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_ABOUT,
                  RV_ROW_PUSH(RV_TEXT(bluetooth), "bluetooth"),
                  .pane = RV_PANE(.caption_text = pane_caption,
                                  .bitmap = RV_BITMAP("settings-bluetooth"))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
};

/* No Settings row on a real iPod Classic: the radio there is not the Y2's. */
static const struct rv_descriptor extension_off = {
    .size = sizeof extension_off,
    RV_SCREENS(screens),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    bt_model_init(&model);
    return host_init(handle) ? &extension : &extension_off;
}
