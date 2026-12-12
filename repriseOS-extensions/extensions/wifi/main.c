/* SPDX-License-Identifier: GPL-3.0-only */

/* Settings > Wi-Fi: displays link status and IP, scans access points, joins
 * networks (open, saved, or with a password typed on the click-wheel keyboard),
 * and forgets saved ones. */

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
static char dlg_message[72];
static char dlg_detail[64];
/* The password keyboard, the line above its field (the network's name, or
 * what is wrong with the entry), and whether a join is waiting to use it. */
static struct kb kb;
static char kb_prompt[96];
static int joining;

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
        kb_reset(&kb, 1);
        radio_copy(kb_prompt, sizeof kb_prompt, model.nets[index].ssid);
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

static void password_draw(const struct rv_context *ctx, int width, int height)
{
    (void)ctx;
    kb_draw(&kb, kb_prompt, width, height);
}

/* The join itself, run from a timer after the keyboard closed, so the list
 * has drawn "Joining..." before the host call holds the UI. */
static void join_later(void *arg)
{
    (void)arg;
    wifi_model_connect(&model, selected_idx, kb.text);
    kb_wipe(&kb);
    joining = 0;
    rv_ui_refresh(self, NULL);
}

static int password_input(const struct rv_context *ctx, const struct rv_input *input)
{
    int r = kb_input(&kb, input);

    (void)ctx;
    if (r == KB_DONE) {
        if (kb.len < 8) {
            /* WPA's minimum: say so here rather than after a host round trip. */
            radio_copy(kb_prompt, sizeof kb_prompt, "Passwords have at least 8 characters");
            rv_ui_invalidate(self, NULL);
            return 1;
        }
        joining = 1;
        wifi_model_note(&model, "Joining...");
        rv_ui_pop(self);
        if (!rv_timer_start(self, 30, 0, join_later, NULL))
            join_later(NULL);
        return 1;
    }
    if (r == KB_CHANGED)
        rv_ui_invalidate(self, NULL);
    return r != KB_IGNORED;
}

/* Menu left the keyboard without Done: nothing is joined, and what was typed
 * is overwritten rather than left in memory. */
static void password_closed(const struct rv_context *ctx)
{
    (void)ctx;
    if (!joining)
        kb_wipe(&kb);
}

static const char *const saved_buttons[] = {"Connect", "Forget", "Cancel"};
static const char *const join_buttons[] = {"Join", "Cancel"};

static const struct rv_context_row list_menu[] = {
    RV_CONTEXT_ROW(RV_ROW_ACTION("Scan Networks", ctx_scan)),
    RV_CONTEXT_ROW(RV_ROW_ACTION("Toggle Wi-Fi", ctx_toggle)),
};

static const struct rv_screen screens[] = {
    RV_SCREEN_DYNAMIC_LIST("wifi", "Wi-Fi", list_count, list_row,
                           .dynamic.select = list_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .layout = RV_LAYOUT_FULL,
                           RV_SCREEN_CONTEXT(list_menu),
                           .opened = screen_opened),
    RV_SCREEN_DIALOG("wifi-saved", "Wi-Fi", dlg_message, dlg_detail,
                     saved_buttons, saved_chosen, .dialog.initial = 0),
    RV_SCREEN_DIALOG("wifi-join", "Wi-Fi", dlg_message, dlg_detail,
                     join_buttons, join_chosen, .dialog.initial = 0),
    RV_SCREEN_CANVAS("wifi-password", "Password", password_draw, password_input,
                     .closed = password_closed),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_BRIGHTNESS,
                  RV_ROW_PUSH("Wi-Fi", "wifi"),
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
