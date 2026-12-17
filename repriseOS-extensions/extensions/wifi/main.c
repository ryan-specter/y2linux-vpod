/* SPDX-License-Identifier: GPL-3.0-only */

/* Settings > Wi-Fi: displays link status and IP, scans access points, joins
 * networks, and forgets saved ones. A secured network hands the wheel to
 * Iridium's own Wi-Fi page, whose password screen types the key and joins;
 * this menu never draws a second keyboard. */

#include "radio.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include "wifi_state.h"
#include <stddef.h>

static rv_extension_handle self;
static struct wifi_model model;
static uint32_t selected_idx;
static char dlg_message[72];
static char dlg_detail[64];

static const char *pane_caption(const struct rv_context *ctx)
{
    (void)ctx;
    return wifi_model_pane_caption(&model);
}

static void screen_opened(const struct rv_context *ctx)
{
    (void)ctx;
    model.notice[0] = 0;
    wifi_model_scan(&model);
    rv_ui_refresh(self, "wifi");
}

static uint32_t list_count(const struct rv_context *ctx)
{
    (void)ctx;
    return 2u + model.net_count;
}

static const char *list_row(const struct rv_context *ctx, uint32_t index,
                            const char **detail)
{
    (void)ctx;
    if (index == 0) {
        *detail = model.status_detail;
        return "Wi-Fi";
    }
    if (index == 1) {
        *detail = model.powered ? "Refresh" : "Adapter Off";
        return "Scan Networks";
    }
    index -= 2;
    if (index < model.net_count) {
        *detail = model.nets[index].detail;
        return model.nets[index].ssid;
    }
    *detail = NULL;
    return "";
}

static int list_select(const struct rv_context *ctx, uint32_t index)
{
    (void)ctx;
    if (index == 0) {
        wifi_model_toggle_power(&model);
        rv_ui_refresh(self, NULL);
        return 1;
    }
    if (index == 1) {
        wifi_model_scan(&model);
        rv_ui_refresh(self, NULL);
        return 1;
    }
    index -= 2;
    if (index >= model.net_count)
        return 1;
    selected_idx = index;
    if (wifi_model_needs_password(&model, index)) {
        /* Iridium's Wi-Fi page asks for the key with the wheel and joins the
         * network there. The guest keeps running while the menu is up. */
        radio_menu(2);
        wifi_model_note(&model, "Enter the password in the Iridium Wi-Fi menu");
        rv_ui_refresh(self, NULL);
        return 1;
    }
    radio_copy(dlg_message, sizeof dlg_message, model.nets[index].ssid);
    radio_copy(dlg_detail, sizeof dlg_detail,
               model.nets[index].connected && model.ip_addr[0]
                   ? model.ip_addr
                   : model.nets[index].detail);
    rv_ui_push(self, model.nets[index].saved ? "wifi-saved" : "wifi-join", NULL);
    return 1;
}

static void ctx_scan(const struct rv_context *ctx)
{
    (void)ctx;
    wifi_model_scan(&model);
    rv_ui_refresh(self, NULL);
}

static void ctx_toggle(const struct rv_context *ctx)
{
    (void)ctx;
    wifi_model_toggle_power(&model);
    rv_ui_refresh(self, NULL);
}

static int saved_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    if (button == 0)
        wifi_model_connect(&model, selected_idx, NULL);
    else if (button == 1)
        wifi_model_forget(&model, selected_idx);
    rv_ui_refresh(self, NULL);
    return 1;
}

static int join_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    if (button == 0)
        wifi_model_connect(&model, selected_idx, NULL);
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

static const rv_text_id saved_buttons[] = {RV_TEXT(connect), RV_TEXT(forget), RV_TEXT_STOCK(cancel)};
static const rv_text_id join_buttons[] = {RV_TEXT(join), RV_TEXT_STOCK(cancel)};

static const struct rv_context_row list_menu[] = {
    RV_CONTEXT_ROW(RV_ROW_ACTION(RV_TEXT(scan_networks), ctx_scan)),
    RV_CONTEXT_ROW(RV_ROW_ACTION(RV_TEXT(toggle_wifi), ctx_toggle)),
};

static const struct rv_screen screens[] = {
    RV_SCREEN_DYNAMIC_LIST("wifi", RV_TEXT(wifi), list_count, list_row,
                           .dynamic.select = list_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .layout = RV_LAYOUT_FULL,
                           RV_SCREEN_CONTEXT(list_menu),
                           .opened = screen_opened),
    RV_SCREEN_DIALOG("wifi-saved", RV_TEXT(wifi), 0, 0,
                     saved_buttons, saved_chosen, .dialog.initial = 0,
                     .dialog.message_text = dlg_message_text,
                     .dialog.detail_text = dlg_detail_text),
    RV_SCREEN_DIALOG("wifi-join", RV_TEXT(wifi), 0, 0,
                     join_buttons, join_chosen, .dialog.initial = 0,
                     .dialog.message_text = dlg_message_text,
                     .dialog.detail_text = dlg_detail_text),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_BRIGHTNESS,
                  RV_ROW_PUSH(RV_TEXT(wifi), "wifi"),
                  .pane = RV_PANE(.caption_text = pane_caption,
                                  .bitmap = RV_BITMAP("settings-wifi"))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    wifi_model_init(&model);
    return &extension;
}
