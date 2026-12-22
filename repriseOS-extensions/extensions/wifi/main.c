/* SPDX-License-Identifier: GPL-3.0-only */

/* Settings > Wi-Fi: displays link status and IP, scans access points, joins
 * networks, and forgets saved ones. Secured networks use the guest's
 * click-wheel keyboard so the password never leaves RepriseOS. */

#include "keyboard.h"
#include "radio.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include "wifi_state.h"
#include <stddef.h>

static rv_extension_handle self;
static struct wifi_model model;
static uint32_t selected_idx;
static uint32_t join_idx;
static struct kb wifi_kb;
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
        join_idx = index;
        rv_ui_push(self, "wifi-password", NULL);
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

static void password_opened(const struct rv_context *ctx)
{
    (void)ctx;
    kb_reset(&wifi_kb, 1);
}

static void password_closed(const struct rv_context *ctx)
{
    (void)ctx;
    kb_wipe(&wifi_kb);
}

static void password_draw(const struct rv_context *ctx, int width, int height)
{
    (void)ctx;
    kb_draw(&wifi_kb, join_idx < model.net_count ? model.nets[join_idx].ssid : NULL,
            width, height);
}

static int password_input(const struct rv_context *ctx, const struct rv_input *input)
{
    int r = kb_input(&wifi_kb, input);

    (void)ctx;
    if (r == KB_DONE) {
        char password[KB_MAX + 1];
        int had = 0;

        radio_copy(password, sizeof password, wifi_kb.text);
        had = password[0] != 0;
        kb_wipe(&wifi_kb);
        if (had) {
            wifi_model_connect(&model, join_idx, password);
            radio_copy(dlg_message, sizeof dlg_message,
                       model.notice[0] ? "Couldn't Join" : "Connected");
            radio_copy(dlg_detail, sizeof dlg_detail,
                       model.notice[0] ? model.notice
                                       : (join_idx < model.net_count ?
                                          model.nets[join_idx].ssid : ""));
        } else {
            radio_copy(dlg_message, sizeof dlg_message, "Couldn't Join");
            radio_copy(dlg_detail, sizeof dlg_detail, "Password needed");
        }
        {
            volatile char *p = password;
            uint32_t i;
            for (i = 0; i < sizeof password; i++)
                p[i] = 0;
        }
        rv_ui_pop(self);
        if (had)
            rv_ui_push(self, "wifi-result", NULL);
        return 1;
    }
    if (r == KB_CHANGED)
        rv_ui_invalidate(self, NULL);
    return r != KB_IGNORED;
}

static int result_ok(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    (void)button;
    return 1;
}

static const rv_text_id saved_buttons[] = {RV_TEXT(connect), RV_TEXT(forget), RV_TEXT_STOCK(cancel)};
static const rv_text_id one_ok[] = {RV_TEXT(ok)};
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
    RV_SCREEN_CANVAS("wifi-password", RV_TEXT(wifi), password_draw, password_input,
                     .opened = password_opened, .closed = password_closed),
    RV_SCREEN_DIALOG("wifi-result", RV_TEXT(wifi), 0, 0,
                     one_ok, result_ok, .dialog.initial = 0,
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
    kb_reset(&wifi_kb, 1);
    return &extension;
}
