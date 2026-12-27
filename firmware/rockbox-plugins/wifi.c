/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Native Rockbox 4.0 (ipod6g) Wi-Fi settings plugin.
 *
 * Uses Rockbox's themed UI primitives (gui_synclist, do_menu,
 * gui_syncyesno_run, splashf) and the theme-decorated Better Keyboard tray
 * for passphrases, so the plugin inherits the owner's active Rockbox theme.
 * All host radio operations run through wifi_model.h (hypercall 0x101). */

#include "rb_api.h"
#include "rb_radio.h"
#include "better_keyboard.h"
#include "wifi_model.h"
#include <stddef.h>

/* Fixed rows at the top of the main Wi-Fi list ahead of network entries. */
enum wifi_row {
    ROW_STATUS    = 0,
    ROW_SCAN      = 1,
    ROW_NET_FIRST = 2,
};

/* Static plugin state kept in .bss rather than on Rockbox's small plugin stack. */
static struct wifi_model g_model;
static struct rb_gui_synclist g_list;
/* Oversized beyond WIFI_PASS_MAX (63) so over-length input is caught and
 * reported instead of silently truncated by the keyboard. */
static char g_pass[80];

/* Return total rows in the main list: Status, Scan Networks, and every
 * merged saved or discovered network. */
static int list_row_count(const struct wifi_model *m)
{
    return ROW_NET_FIRST + (int)m->net_count;
}

/* Return 1 if `s` is a bare negative integer dBm reading such as "-58" that
 * needs a " dBm" suffix when displayed. */
static int signal_is_plain_dbm(const char *s)
{
    uint32_t i = 1u;

    if (!s || s[0] != '-' || !s[1])
        return 0;
    while (s[i]) {
        if (s[i] < '0' || s[i] > '9')
            return 0;
        i++;
    }
    return 1;
}

/* Rockbox gui_synclist row-label callback.
 * Formats Row 0 (adapter status), Row 1 ("Scan Networks"), and Rows 2..N
 * (network SSID plus compact state/signal tag) using rb->snprintf.
 * Never issues host hypercalls. */
static const char *wifi_list_get_name(int selected_item, void *data,
                                      char *buffer, size_t buffer_len)
{
    const struct wifi_model *m = (const struct wifi_model *)data;

    if (!m || !buffer || !buffer_len)
        return "";
    if (selected_item == ROW_STATUS) {
        rb->snprintf(buffer, buffer_len, "Wi-Fi: %s", m->status_detail);
        return buffer;
    }
    if (selected_item == ROW_SCAN)
        return "Scan Networks";
    if (selected_item >= ROW_NET_FIRST) {
        uint32_t idx = (uint32_t)(selected_item - ROW_NET_FIRST);

        if (idx < m->net_count) {
            const struct wifi_net *net = &m->nets[idx];
            const char *tag = net->saved ? "Saved" : (net->secure ? "Lock" : "Open");

            if (net->connected) {
                rb->snprintf(buffer, buffer_len, "%s  [Connected]", net->ssid);
            } else if (net->signal[0]) {
                if (signal_is_plain_dbm(net->signal)) {
                    rb->snprintf(buffer, buffer_len, "%s  [%s %s dBm]",
                                 net->ssid, tag, net->signal);
                } else {
                    rb->snprintf(buffer, buffer_len, "%s  [%s %s]",
                                 net->ssid, tag, net->signal);
                }
            } else {
                rb->snprintf(buffer, buffer_len, "%s  [%s]", net->ssid, tag);
            }
            return buffer;
        }
    }
    return "";
}

/* Synchronise list title, item count, clamped selection index, and redraw.
 * Called after every modal dialog (do_menu, kbd_input, gui_syncyesno_run) or
 * host refresh so the statusbar title and selection remain consistent. */
static void sync_list_view(struct rb_gui_synclist *list,
                           const struct wifi_model *m, int wanted_sel)
{
    int count = list_row_count(m);
    int sel = wanted_sel;

    if (sel >= count)
        sel = count - 1;
    if (sel < 0)
        sel = 0;
    rb->gui_synclist_set_title(list, "Wi-Fi", RB_ICON_CONFIG);
    rb->gui_synclist_set_nb_items(list, count);
    rb->gui_synclist_select_item(list, sel);
    rb->gui_synclist_draw(list);
}

/* Draw a host job's progress through Rockbox's own splash, keep the guest
 * responsive, and allow Menu/Back to cancel. Returns 1 to keep waiting. */
struct ui_progress {
    const char *fallback;
};

static int ui_job_progress(int percent, const char *text, void *ctx)
{
    const struct ui_progress *p = (const struct ui_progress *)ctx;
    const char *msg = (text && text[0]) ? text : p->fallback;
    int action;

    if (percent < 0)
        percent = 0;
    if (rb->splash_progress)
        rb->splash_progress(percent, 100, "%s", msg);
    else
        rb->splashf(0, "%s", msg);
    if (rb->get_action) {
        action = rb->get_action(RB_CONTEXT_STD, RB_TIMEOUT_NOBLOCK);
        if (action == RB_ACTION_STD_CANCEL)
            return 0;
    }
    if (rb->sleep)
        rb->sleep(RB_HZ / 5);
    else if (rb->yield)
        rb->yield();
    return 1;
}

/* Toggle host Wi-Fi power with immediate progress splash and result notice. */
static void do_power_toggle(void)
{
    int turning_on = !g_model.powered;

    rb->splashf(0, "%s",
                turning_on ? "Turning Wi-Fi on..." : "Turning Wi-Fi off...");
    if (wifi_model_toggle_power(&g_model)) {
        rb->splashf(RB_HZ * 2, "%s",
                    turning_on ? "Wi-Fi turned on" : "Wi-Fi turned off");
    } else {
        rb->splashf(RB_HZ * 2, "%s",
                    g_model.notice[0] ? g_model.notice : "Radio control failed");
    }
}

/* Run an access-point scan as a host job, drawing progress in Rockbox's
 * splash. Displays an error notice on failure or "No networks found". */
static void do_scan_action(void)
{
    struct ui_progress progress;

    progress.fallback = "Y2 is scanning for Wi-Fi networks...";
    rb->splashf(0, "%s", progress.fallback);
    if (!wifi_model_scan_job(&g_model, ui_job_progress, &progress)) {
        rb->splashf(RB_HZ * 2, "%s",
                    g_model.notice[0] ? g_model.notice : "Scan failed");
    } else if (g_model.net_count == 0u) {
        rb->splashf(RB_HZ * 2, "No networks found");
    }
}

/* Join `g_model.nets[net_idx]` (named `ssid`) with optional `password` and
 * announce the outcome via splashf. */
static void do_connect_network(uint32_t net_idx, const char *ssid,
                               const char *password)
{
    struct ui_progress progress;
    char start[96];

    rb->snprintf(start, sizeof start, "Y2 is connecting to %s...", ssid);
    progress.fallback = start;
    rb->splashf(0, "%s", start);
    if (wifi_model_connect_job(&g_model, net_idx, password, ui_job_progress, &progress)) {
        rb->splashf(RB_HZ * 2, "Connected to %s", ssid);
    } else {
        rb->splashf(RB_HZ * 2, "%s",
                    g_model.notice[0] ? g_model.notice : "Could not connect");
    }
}

/* Present the Connect / Forget / Cancel submenu for a saved network.
 * Returns RB_PLUGIN_USB_CONNECTED if USB is attached inside a modal, else
 * RB_PLUGIN_OK. */
static enum rb_plugin_status handle_saved_network(uint32_t net_idx,
                                                  const char *ssid)
{
    const char *items[3];
    struct rb_menu_item_ex menu;
    struct rb_menu_callback_with_desc desc;
    int menu_sel = 0;
    int choice;

    items[0] = "Connect";
    items[1] = "Forget";
    items[2] = "Cancel";
    rb_init_stringlist_menu(&menu, &desc, ssid, items, 3u);

    choice = rb->do_menu(&menu, &menu_sel, NULL, false);
    if (choice == RB_MENU_ATTACHED_USB)
        return RB_PLUGIN_USB_CONNECTED;
    if (choice == 0) {
        do_connect_network(net_idx, ssid, NULL);
    } else if (choice == 1) {
        char prompt[80];
        const char *lines[2];
        struct rb_text_message msg;
        enum rb_yesno_res yn;

        rb->snprintf(prompt, sizeof prompt, "Forget %s?", ssid);
        lines[0] = prompt;
        lines[1] = "You will need the password to join again.";
        msg.message_lines = lines;
        msg.nb_lines = 2;

        yn = rb->gui_syncyesno_run(&msg, NULL, NULL);
        if (yn == RB_YESNO_USB)
            return RB_PLUGIN_USB_CONNECTED;
        if (yn == RB_YESNO_YES) {
            rb->splashf(0, "Forgetting %s...", ssid);
            if (wifi_model_forget(&g_model, net_idx)) {
                rb->splashf(RB_HZ * 2, "Forgot %s", ssid);
            } else {
                rb->splashf(RB_HZ * 2, "%s",
                            g_model.notice[0] ? g_model.notice
                                              : "Could not forget network");
            }
        }
    }
    return RB_PLUGIN_OK;
}

/* Prompt for a WPA passphrase via Better Keyboard. An empty entry goes back
 * to the network list. Otherwise the tray asks Connect, Change Password (keeps
 * the text and reopens the keyboard) or Back to List. Connect validates the
 * length (8..63 bytes) and joins; the passphrase is then wiped immediately. */
static enum rb_plugin_status handle_secured_network(uint32_t net_idx,
                                                    const char *ssid)
{
    const char *items[3] = { "Connect", "Change Password", "Back to List" };
    char err[96], prompt[80];
    int enter = 1, ok;

    rb_mem_zero(g_pass, (uint32_t)sizeof g_pass);
    for (;;) {
        if (enter) {
            if (bk_input(g_pass, (int)sizeof g_pass, NULL) != 0 || !g_pass[0]) {
                rb_mem_zero(g_pass, (uint32_t)sizeof g_pass);
                return RB_PLUGIN_OK;
            }
        }
        enter = 0;

        {
            struct rb_menu_item_ex menu;
            struct rb_menu_callback_with_desc desc;
            int menu_sel = 0;
            int choice;

            rb->snprintf(prompt, sizeof prompt, "Connect to %.60s?", ssid);
            rb_init_stringlist_menu(&menu, &desc, prompt, items, 3u);
            choice = rb->do_menu(&menu, &menu_sel, NULL, false);
            if (choice == RB_MENU_ATTACHED_USB) {
                rb_mem_zero(g_pass, (uint32_t)sizeof g_pass);
                return RB_PLUGIN_USB_CONNECTED;
            }
            if (choice == 1) {
                enter = 1; /* Change Password: reopen with the text kept */
                continue;
            }
            if (choice != 0) { /* Back to List or Menu */
                rb_mem_zero(g_pass, (uint32_t)sizeof g_pass);
                return RB_PLUGIN_OK;
            }
        }

        if (!wifi_model_validate_password(g_pass, err, (uint32_t)sizeof err)) {
            rb_mem_zero(g_pass, (uint32_t)sizeof g_pass);
            rb->splashf(RB_HZ * 2, "%s", err);
            return RB_PLUGIN_OK;
        }

        {
            struct ui_progress progress;
            char start[96];

            rb->snprintf(start, sizeof start, "Y2 is connecting to %s...", ssid);
            progress.fallback = start;
            rb->splashf(0, "%s", start);
            ok = wifi_model_connect_job(&g_model, net_idx, g_pass, ui_job_progress, &progress);
        }
        /* Wipe the passphrase before waiting on the 2-second result splash. */
        rb_mem_zero(g_pass, (uint32_t)sizeof g_pass);

        if (ok) {
            rb->splashf(RB_HZ * 2, "Connected to %s", ssid);
        } else {
            rb->splashf(RB_HZ * 2, "%s",
                        g_model.notice[0] ? g_model.notice : "Could not connect");
        }
        return RB_PLUGIN_OK;
    }
}

/* Ask confirmation before joining an open unsaved network.
 * Returns RB_PLUGIN_USB_CONNECTED if USB attaches while the prompt is open. */
static enum rb_plugin_status handle_open_network(uint32_t net_idx,
                                                 const char *ssid)
{
    char prompt[80];
    const char *lines[2];
    struct rb_text_message msg;
    enum rb_yesno_res yn;

    rb->snprintf(prompt, sizeof prompt, "Join %s?", ssid);
    lines[0] = prompt;
    lines[1] = "Open network (no password).";
    msg.message_lines = lines;
    msg.nb_lines = 2;

    yn = rb->gui_syncyesno_run(&msg, NULL, NULL);
    if (yn == RB_YESNO_USB)
        return RB_PLUGIN_USB_CONNECTED;
    if (yn == RB_YESNO_YES)
        do_connect_network(net_idx, ssid, NULL);
    return RB_PLUGIN_OK;
}

/* Dispatch selection (RB_ACTION_STD_OK) on list row `sel`. */
static enum rb_plugin_status handle_select(int sel)
{
    if (sel == ROW_STATUS) {
        do_power_toggle();
        return RB_PLUGIN_OK;
    }
    if (sel == ROW_SCAN) {
        do_scan_action();
        return RB_PLUGIN_OK;
    }
    if (sel >= ROW_NET_FIRST) {
        uint32_t net_idx = (uint32_t)(sel - ROW_NET_FIRST);
        char ssid[64];

        if (net_idx >= g_model.net_count)
            return RB_PLUGIN_OK;
        /* Copy SSID before actions that refresh and reorder `g_model.nets`. */
        rb_str_copy(ssid, (uint32_t)sizeof ssid, g_model.nets[net_idx].ssid);

        if (g_model.nets[net_idx].saved)
            return handle_saved_network(net_idx, ssid);
        if (wifi_model_needs_password(&g_model, net_idx))
            return handle_secured_network(net_idx, ssid);
        return handle_open_network(net_idx, ssid);
    }
    return RB_PLUGIN_OK;
}

/* Open the context menu (Scan Networks, Turn Wi-Fi On/Off, Refresh).
 * Returns RB_PLUGIN_USB_CONNECTED if USB attaches inside the menu. */
static enum rb_plugin_status handle_context_menu(void)
{
    const char *items[3];
    struct rb_menu_item_ex menu;
    struct rb_menu_callback_with_desc desc;
    int menu_sel = 0;
    int choice;

    items[0] = "Scan Networks";
    items[1] = g_model.powered ? "Turn Wi-Fi Off" : "Turn Wi-Fi On";
    items[2] = "Refresh";
    rb_init_stringlist_menu(&menu, &desc, "Wi-Fi", items, 3u);

    choice = rb->do_menu(&menu, &menu_sel, NULL, false);
    if (choice == RB_MENU_ATTACHED_USB)
        return RB_PLUGIN_USB_CONNECTED;
    if (choice == 0) {
        do_scan_action();
    } else if (choice == 1) {
        do_power_toggle();
    } else if (choice == 2) {
        rb->splashf(0, "Refreshing...");
        if (!wifi_model_refresh(&g_model)) {
            rb->splashf(RB_HZ * 2, "%s",
                        g_model.notice[0] ? g_model.notice : "Refresh failed");
        }
    }
    return RB_PLUGIN_OK;
}

/* Rockbox plugin entry point.
 * Loads initial Wi-Fi state and saved profiles, opens the themed list UI, and
 * loops until the user cancels or a system event (USB attach / power off)
 * requires an immediate exit. */
enum rb_plugin_status plugin_start(const void *parameter)
{
    (void)parameter;

    wifi_model_init(&g_model);
    wifi_model_refresh(&g_model);

    rb->gui_synclist_init(&g_list, wifi_list_get_name, &g_model, false, 1, NULL);
    sync_list_view(&g_list, &g_model, 0);

    for (;;) {
        int action = rb->get_action(RB_CONTEXT_LIST, RB_TIMEOUT_BLOCK);
        enum rb_plugin_status status;

        if (rb->gui_synclist_do_button(&g_list, &action))
            continue;

        if (action == RB_ACTION_STD_CANCEL)
            return RB_PLUGIN_OK;

        if (action == RB_ACTION_STD_OK) {
            int sel = rb->gui_synclist_get_sel_pos(&g_list);

            status = handle_select(sel);
            if (status != RB_PLUGIN_OK)
                return status;
            sync_list_view(&g_list, &g_model, sel);
            continue;
        }

        if (action == RB_ACTION_STD_CONTEXT || action == RB_ACTION_STD_MENU) {
            int sel = rb->gui_synclist_get_sel_pos(&g_list);

            status = handle_context_menu();
            if (status != RB_PLUGIN_OK)
                return status;
            sync_list_view(&g_list, &g_model, sel);
            continue;
        }

        if (action == RB_ACTION_REDRAW) {
            rb->gui_synclist_draw(&g_list);
            continue;
        }

        status = rb_check_sys_event(action);
        if (status != RB_PLUGIN_OK)
            return status;
    }
}
