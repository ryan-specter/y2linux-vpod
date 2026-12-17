/* SPDX-License-Identifier: GPL-3.0-only */

/* Settings > Bluetooth: powers the Y2's Bluetooth adapter, runs scans, and
 * pairs, connects, disconnects or forgets audio devices via hypercall 0x101. */

#include "bt_state.h"
#include "radio.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include <stddef.h>

static rv_extension_handle self;
static struct bt_model model;
static uint32_t selected_idx;
static char dlg_message[72];
static char dlg_detail[64];

static const char *pane_caption(const struct rv_context *ctx)
{
    (void)ctx;
    return bt_model_pane_caption(&model);
}

static void screen_opened(const struct rv_context *ctx)
{
    (void)ctx;
    model.notice[0] = 0;
    bt_model_refresh(&model);
    rv_ui_refresh(self, "bluetooth");
}

static uint32_t list_count(const struct rv_context *ctx)
{
    (void)ctx;
    return 2u + model.dev_count;
}

static const char *list_row(const struct rv_context *ctx, uint32_t index,
                            const char **detail)
{
    (void)ctx;
    if (index == 0) {
        *detail = model.power_detail;
        return "Bluetooth";
    }
    if (index == 1) {
        *detail = "8s";
        return "Scan for Devices";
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
    if (index == 0) {
        bt_model_toggle_power(&model);
        rv_ui_refresh(self, NULL);
        return 1;
    }
    if (index == 1) {
        bt_model_scan(&model);
        rv_ui_refresh(self, NULL);
        return 1;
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

static void ctx_scan(const struct rv_context *ctx)
{
    (void)ctx;
    bt_model_scan(&model);
    rv_ui_refresh(self, NULL);
}

static void ctx_toggle(const struct rv_context *ctx)
{
    (void)ctx;
    bt_model_toggle_power(&model);
    rv_ui_refresh(self, NULL);
}

static int connected_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    if (button == 0)
        bt_model_disconnect(&model, selected_idx);
    else if (button == 1)
        bt_model_forget(&model, selected_idx);
    rv_ui_refresh(self, NULL);
    return 1;
}

static int device_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    if (button == 0)
        bt_model_connect(&model, selected_idx);
    else if (button == 1)
        bt_model_forget(&model, selected_idx);
    rv_ui_refresh(self, NULL);
    return 1;
}

static const char *dlg_message_text(const struct rv_context *ctx)
{
    (void)ctx;
    return dlg_message;
}

static const char *dlg_detail_text(const struct rv_context *ctx)
{
    (void)ctx;
    return dlg_detail;
}

static const rv_text_id connected_buttons[] = {RV_TEXT(disconnect), RV_TEXT(forget),
                                              RV_TEXT_STOCK(cancel)};
static const rv_text_id device_buttons[] = {RV_TEXT(connect), RV_TEXT(forget), RV_TEXT_STOCK(cancel)};

static const struct rv_context_row list_menu[] = {
    RV_CONTEXT_ROW(RV_ROW_ACTION(RV_TEXT(scan_devices), ctx_scan)),
    RV_CONTEXT_ROW(RV_ROW_ACTION(RV_TEXT(toggle_bluetooth), ctx_toggle)),
};

static const struct rv_screen screens[] = {
    RV_SCREEN_DYNAMIC_LIST("bluetooth", RV_TEXT(bluetooth), list_count, list_row,
                           .dynamic.select = list_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .layout = RV_LAYOUT_FULL,
                           RV_SCREEN_CONTEXT(list_menu),
                           .opened = screen_opened),
    RV_SCREEN_DIALOG("bt-connected", RV_TEXT(bluetooth), 0, 0,
                     connected_buttons, connected_chosen, .dialog.initial = 0,
                     .dialog.message_text = dlg_message_text,
                     .dialog.detail_text = dlg_detail_text),
    RV_SCREEN_DIALOG("bt-device", RV_TEXT(bluetooth), 0, 0,
                     device_buttons, device_chosen, .dialog.initial = 0,
                     .dialog.message_text = dlg_message_text,
                     .dialog.detail_text = dlg_detail_text),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_BRIGHTNESS,
                  RV_ROW_PUSH(RV_TEXT(bluetooth), "bluetooth"),
                  .pane = RV_PANE(.caption_text = pane_caption,
                                  .bitmap = RV_BITMAP("settings-bluetooth"))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    bt_model_init(&model);
    return &extension;
}
