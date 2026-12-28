/* SPDX-License-Identifier: GPL-3.0-only */

/* Settings > Wi-Fi: displays link status and IP, scans access points, joins
 * networks, and forgets saved ones. Secured networks use the guest's
 * click-wheel keyboard so the password never leaves RepriseOS. */

#include "host.h"
#include "ipod_page.h"
#include "keyboard.h"
#include "online.h"
#include "radio.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include "wifi_state.h"
#include "working.h"
#include <stddef.h>

#define T(key) rv_text(self, RV_TEXT(key))

int raise(int sig)
{
    (void)sig;
    return 0;
}

static rv_extension_handle self;
static struct wifi_model model;
static uint32_t selected_idx;
static uint32_t join_idx;
static struct kb wifi_kb;
static char dlg_message[72];
static char dlg_detail[64];
static char job_ssid[64];
static uint8_t pending_connect, pending_forget;
static uint8_t password_to_confirm, password_reopen, password_choice, password_next;
static void (*go_on)(void); /* what another extension waits for a network with */

static void show_result(const char *message, const char *detail)
{
    radio_copy(dlg_message, sizeof dlg_message, message);
    radio_copy(dlg_detail, sizeof dlg_detail, detail ? detail : "");
}

static const char *pane_caption(const struct rv_context *ctx)
{
    (void)ctx;
    return host_here() ? wifi_model_pane_caption(&model) : T(only_y2);
}

/* A network is joined: leave the list, and let the extension that sent the
 * owner here go on. */
static int hand_back(void)
{
    void (*then)(void) = go_on;

    if (!then || !online())
        return 0;
    go_on = NULL;
    rv_ui_pop(self);
    then();
    return 1;
}

static void scan_done(int ok, char *text)
{
    working_close();
    if (!ok) {
        wifi_model_note(&model, text);
        wifi_model_refresh(&model);
        rv_ui_refresh(self, "wifi");
        show_result(T(couldnt_scan), text);
        rv_ui_push(self, "wifi-result", NULL);
        return;
    }
    if (hand_back()) /* one it knows came into reach meanwhile */
        return;
    wifi_model_scan_reply(&model, text);
    rv_ui_refresh(self, "wifi");
}

static void start_scan(void)
{
    if (!host_here())
        return;
    working_start(self, "wifi-working", T(wifi), T(scanning), RADIO_OP_WIFI_SCAN, "",
                  scan_done);
}

static void power_done(int ok, char *text)
{
    if (ok) {
        start_scan(); /* on the same page */
        return;
    }
    working_close();
    wifi_model_refresh(&model);
    rv_ui_refresh(self, "wifi");
    show_result(T(couldnt_turn_on), text);
    rv_ui_push(self, "wifi-result", NULL);
}

/* Off is done at once. On takes the radio seconds, so the iPod runs on, and the
 * networks follow. */
static void toggle_power(void)
{
    if (!host_here())
        return;
    if (model.powered) {
        wifi_model_toggle_power(&model);
        rv_ui_refresh(self, NULL);
    } else {
        working_start(self, "wifi-working", T(wifi), T(turning_on), RADIO_OP_WIFI_POWER, "on",
                      power_done);
    }
}

/* Opened from Settings, or by connect() with its own `arg`. */
static void screen_opened(const struct rv_context *ctx)
{
    if (!ctx->arg)
        go_on = NULL;
    model.notice[0] = 0;
    if (!host_here()) {
        rv_ui_refresh(self, "wifi");
        return;
    }
    wifi_model_refresh(&model);
    if (go_on && !model.powered)
        toggle_power(); /* the owner asked for a network */
    else
        start_scan();
}

/* ---- For the other extensions (online.h) ---------------------------------- */

static void known_done(int ok, char *text)
{
    void (*then)(void) = go_on;

    (void)text;
    working_close();
    if (ok) {
        go_on = NULL;
        then();
    } else {
        rv_ui_push(self, "wifi", &go_on);
    }
}

static void connect(void (*then)(void), int choose)
{
    if (!host_here()) {
        if (choose)
            rv_ui_push(self, "wifi", NULL);
        return;
    }
    go_on = then;
    if (choose)
        rv_ui_push(self, "wifi", &go_on);
    else
        working_start(self, "wifi-working", T(wifi), T(connecting), RADIO_OP_WIFI_ONLINE, "",
                      known_done);
}

static const struct wifi_service service = {connect};

static uint32_t list_count(const struct rv_context *ctx)
{
    (void)ctx;
    return host_here() ? 2u + model.net_count : 0;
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
        *detail = model.status_detail;
        return T(wifi);
    }
    if (index == 1) {
        *detail = model.powered ? "Refresh" : "Adapter Off";
        return T(scan_networks);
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
    if (index >= model.net_count)
        return 1;
    selected_idx = index;
    if (wifi_model_needs_password(&model, index)) {
        join_idx = index;
        page_push(self, "wifi-password");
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
    start_scan();
}

static void ctx_toggle(const struct rv_context *ctx)
{
    (void)ctx;
    toggle_power();
}

static void join_done(int ok, char *text)
{
    char ssid[64];

    radio_copy(ssid, sizeof ssid, job_ssid);
    working_close();
    if (!ok) {
        wifi_model_note(&model, text);
        wifi_model_refresh(&model);
        rv_ui_refresh(self, "wifi");
        show_result(T(couldnt_join), text);
        rv_ui_push(self, "wifi-result", NULL);
        return;
    }
    if (hand_back())
        return;
    wifi_model_refresh(&model);
    rv_ui_refresh(self, "wifi");
    show_result(T(connected), ssid);
    rv_ui_push(self, "wifi-result", NULL);
}

static void start_join(uint32_t idx, const char *password)
{
    char req[196];

    if (idx >= model.net_count)
        return;
    radio_copy(job_ssid, sizeof job_ssid, model.nets[idx].ssid);
    if (!wifi_model_join_request(&model, idx, password, req, sizeof req)) {
        show_result(T(couldnt_join), model.notice);
        rv_ui_push(self, "wifi-result", NULL);
        return;
    }
    working_start(self, "wifi-working", T(wifi), T(joining), RADIO_OP_WIFI_JOIN, req,
                  join_done);
    {
        volatile char *p = req;
        uint32_t i;
        for (i = 0; i < sizeof req; i++)
            p[i] = 0;
    }
}

static void forget_done(int ok, char *text)
{
    working_close();
    if (!ok) {
        wifi_model_note(&model, text);
        wifi_model_refresh(&model);
        rv_ui_refresh(self, "wifi");
        show_result(T(couldnt_forget), text);
        rv_ui_push(self, "wifi-result", NULL);
        return;
    }
    wifi_model_refresh(&model);
    rv_ui_refresh(self, "wifi");
}

static void start_forget(uint32_t idx)
{
    const char *id;

    if (idx >= model.net_count)
        return;
    id = model.nets[idx].saved_id[0] ? model.nets[idx].saved_id : model.nets[idx].ssid;
    working_start(self, "wifi-working", T(wifi), T(forgetting), RADIO_OP_WIFI_FORGET, id,
                  forget_done);
}

static int saved_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    pending_connect = button == 0;
    pending_forget = button == 1;
    return 1;
}

static void saved_closed(const struct rv_context *ctx)
{
    (void)ctx;
    if (pending_connect)
        start_join(selected_idx, NULL);
    else if (pending_forget)
        start_forget(selected_idx);
    pending_connect = pending_forget = 0;
}

static int join_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    pending_connect = button == 0;
    return 1;
}

static void join_closed(const struct rv_context *ctx)
{
    (void)ctx;
    if (pending_connect)
        start_join(selected_idx, NULL);
    pending_connect = pending_forget = 0;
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
    if (!password_reopen)
        kb_reset(&wifi_kb, KB_SECRET);
    else
        kb_appear(&wifi_kb);         /* the tray rises again after Change Password */
    password_reopen = 0;
    password_to_confirm = 0;
    password_next = 0;
    kb_show(&wifi_kb, self);
}

static void password_closed(const struct rv_context *ctx)
{
    (void)ctx;
    kb_hide(&wifi_kb);
    if (!password_to_confirm)
        kb_wipe(&wifi_kb);
}

static void password_draw(const struct rv_context *ctx, int width, int height)
{
    (void)ctx;
    kb_head(join_idx < model.net_count ? model.nets[join_idx].ssid : "", T(password_prompt),
            width);
    kb_draw(&wifi_kb, width, height);
}

/* The tray has finished sliding away: show the Connect / Change Password /
 * Back to List toolbar for a typed password, or go back to the list. */
static void password_left(void *unused)
{
    (void)unused;
    if (password_next) {
        rv_ui_pop(self);
        rv_ui_push(self, "wifi-password-confirm", NULL);
    } else {
        rv_ui_pop(self);
    }
    password_next = 0;
}

static int password_input(const struct rv_context *ctx, const struct rv_input *input)
{
    int r = kb_input(&wifi_kb, input);

    (void)ctx;
    if (r == KB_DONE || r == KB_MENU) {
        password_next = wifi_kb.text[0] != 0;
        if (password_next) {
            password_to_confirm = 1;
            password_choice = 0xff;
            radio_copy(dlg_message, sizeof dlg_message, T(password_connect));
            radio_copy(dlg_detail, sizeof dlg_detail,
                       join_idx < model.net_count ? model.nets[join_idx].ssid : "");
        }
        rv_ui_invalidate(self, NULL);
        kb_leave(&wifi_kb, password_left, NULL);
        return 1;
    }
    if (r == KB_CHANGED)
        rv_ui_invalidate(self, NULL);
    return r != KB_IGNORED;
}

static int password_confirm_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    password_choice = (uint8_t)button;
    return 1;
}

static void password_confirm_closed(const struct rv_context *ctx)
{
    uint8_t choice = password_choice;

    (void)ctx;
    password_to_confirm = 0;
    password_choice = 0xff;
    if (choice == 0) {
        char password[KB_MAX + 1];
        int had = 0;

        radio_copy(password, sizeof password, wifi_kb.text);
        had = password[0] != 0;
        kb_wipe(&wifi_kb);
        if (had) {
            start_join(join_idx, password);
        } else {
            show_result(T(couldnt_join), T(password_needed));
            rv_ui_push(self, "wifi-result", NULL);
        }
        {
            volatile char *p = password;
            uint32_t i;
            for (i = 0; i < sizeof password; i++)
                p[i] = 0;
        }
    } else if (choice == 1) {
        password_reopen = 1;
        page_push(self, "wifi-password");
    } else {
        kb_wipe(&wifi_kb);
    }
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
static const rv_text_id password_buttons[] = {RV_TEXT(connect), RV_TEXT(change_password),
                                               RV_TEXT(back_to_list)};

static const struct rv_context_row list_menu[] = {
    RV_CONTEXT_ROW(RV_ROW_ACTION(RV_TEXT(scan_networks), ctx_scan)),
    RV_CONTEXT_ROW(RV_ROW_ACTION(RV_TEXT(toggle_wifi), ctx_toggle)),
};

static const struct rv_screen screens[] = {
    RV_SCREEN_DYNAMIC_LIST("wifi", RV_TEXT(wifi), list_count, list_row,
                           .dynamic.select = list_select,
                           .dynamic.detail = RV_DETAIL_BESIDE,
                           .dynamic.empty = RV_TEXT(only_y2),
                           .layout = RV_LAYOUT_FULL,
                           RV_SCREEN_CONTEXT(list_menu),
                           .opened = screen_opened),
    RV_SCREEN_DIALOG("wifi-saved", RV_TEXT(wifi), 0, 0,
                     saved_buttons, saved_chosen, .dialog.initial = 0,
                     .dialog.message_text = dlg_message_text,
                     .dialog.detail_text = dlg_detail_text, .closed = saved_closed),
    RV_SCREEN_DIALOG("wifi-join", RV_TEXT(wifi), 0, 0,
                     join_buttons, join_chosen, .dialog.initial = 0,
                     .dialog.message_text = dlg_message_text,
                     .dialog.detail_text = dlg_detail_text, .closed = join_closed),
    WORKING_PAGE("wifi-working", RV_TEXT(menu_cancels)),
    RV_SCREEN_CANVAS("wifi-password", RV_TEXT(wifi), password_draw, password_input,
                     .opened = password_opened, .closed = password_closed),
    RV_SCREEN_DIALOG("wifi-password-confirm", RV_TEXT(wifi), 0, 0,
                     password_buttons, password_confirm_chosen, .dialog.initial = 0,
                     .dialog.message_text = dlg_message_text,
                     .dialog.detail_text = dlg_detail_text,
                     .closed = password_confirm_closed),
    RV_SCREEN_DIALOG("wifi-result", RV_TEXT(wifi), 0, 0,
                     one_ok, result_ok, .dialog.initial = 0,
                     .dialog.message_text = dlg_message_text,
                     .dialog.detail_text = dlg_detail_text),
};

/* After About, the first stock Settings row, so Bluetooth and Wi-Fi sit at
 * the top of Settings and the stock rows keep their order. */
static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_ABOUT,
                  RV_ROW_PUSH(RV_TEXT(wifi), "wifi"),
                  .pane = RV_PANE(.caption_text = pane_caption,
                                  .bitmap = RV_BITMAP("settings-wifi"))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
    .service = &service,
};

/* No Settings row on a real iPod Classic: the radio there is not the Y2's. */
static const struct rv_descriptor extension_off = {
    .size = sizeof extension_off,
    RV_SCREENS(screens),
    .service = &service,
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    wifi_model_init(&model);
    kb_reset(&wifi_kb, KB_SECRET);
    return host_init(handle) ? &extension : &extension_off;
}
