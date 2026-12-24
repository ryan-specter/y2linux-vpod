/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Native Rockbox 4.0 (ipod6g) Bluetooth plugin.
 *
 * Renders strictly through Rockbox's own themed UI engine (gui_synclist_*,
 * do_menu, gui_syncyesno_run, splashf) with zero direct LCD, colour, font or
 * bitmap calls, so every screen follows the owner's active Rockbox theme.
 * All host radio work runs through bt_model.{h,c} over hypercall 0x101. */

#include "bt_model.h"
#include "rb_api.h"
#include "rb_radio.h"
#include <stddef.h>

/* Fixed header rows preceding discovered/paired Bluetooth devices. */
enum bt_list_rows {
    ROW_POWER = 0,
    ROW_SCAN  = 1,
    ROW_AUDIO = 2,
    ROW_DEVS  = 3,
};

/* Static plugin state kept in .bss rather than Rockbox's small plugin stack. */
static struct bt_model model;
static struct rb_gui_synclist main_list;
static char route_labels[BT_MAX_ROUTES][80];
static const char *route_ptrs[BT_MAX_ROUTES];
static char active_name[64];
static char forget_question[96];

/* Splash an error message from `model.notice`, falling back to `fallback` if
 * no host detail was recorded. Always uses "%s" so device/error text cannot
 * be interpreted as printf format specifiers. */
static void splash_error(const char *fallback)
{
    const char *msg = model.notice[0] ? model.notice : fallback;

    rb->splashf(RB_HZ * 2, "%s", msg);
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

/* Rockbox list callback supplying the display text for each row.
 * Never invokes hypercalls; reads only cached state in `data` (`&model`). */
static const char *list_get_name(int selected_item, void *data,
                                 char *buffer, size_t buffer_len)
{
    const struct bt_model *m = (const struct bt_model *)data;

    if (selected_item == ROW_POWER) {
        rb->snprintf(buffer, buffer_len, "Bluetooth: %s", m->power_detail);
        return buffer;
    }
    if (selected_item == ROW_SCAN)
        return "Scan for Devices";
    if (selected_item == ROW_AUDIO)
        return "Audio Output";

    if (selected_item >= ROW_DEVS) {
        uint32_t idx = (uint32_t)(selected_item - ROW_DEVS);

        if (idx < m->dev_count) {
            const struct bt_dev *d = &m->devs[idx];

            if (d->connected)
                rb->snprintf(buffer, buffer_len, "%s  [Connected]", d->name);
            else if (d->paired)
                rb->snprintf(buffer, buffer_len, "%s  [Paired]", d->name);
            else if (d->audio)
                rb->snprintf(buffer, buffer_len, "%s  [Audio]", d->name);
            else
                rb->snprintf(buffer, buffer_len, "%s", d->name);
            return buffer;
        }
    }
    return "";
}

/* Rockbox list callback choosing theme-provided icons for each row. */
static enum rb_themable_icons list_get_icon(int selected_item, void *data)
{
    const struct bt_model *m = (const struct bt_model *)data;

    if (selected_item == ROW_POWER)
        return RB_ICON_CONFIG;
    if (selected_item == ROW_SCAN)
        return RB_ICON_SUBMENU;
    if (selected_item == ROW_AUDIO)
        return RB_ICON_AUDIO;
    if (selected_item >= ROW_DEVS) {
        uint32_t idx = (uint32_t)(selected_item - ROW_DEVS);

        if (idx < m->dev_count)
            return m->devs[idx].audio ? RB_ICON_AUDIO : RB_ICON_CONFIG;
    }
    return RB_ICON_NOICON;
}

/* Synchronize list item count and clamped cursor position with `model`, then
 * ask Rockbox's theme engine to redraw the list. */
static void sync_list(void)
{
    int count = ROW_DEVS + (int)model.dev_count;
    int sel = rb->gui_synclist_get_sel_pos(&main_list);

    if (sel < 0)
        sel = 0;
    if (sel >= count)
        sel = count - 1;
    rb->gui_synclist_set_nb_items(&main_list, count);
    rb->gui_synclist_select_item(&main_list, sel);
    rb->gui_synclist_draw(&main_list);
}

/* Toggle Bluetooth adapter power and announce the resulting state or error. */
static void do_toggle_power(void)
{
    int turning_on = !model.powered;

    rb->splashf(0, "%s", turning_on ? "Turning Bluetooth on..." : "Turning Bluetooth off...");
    if (!bt_model_toggle_power(&model))
        splash_error("Bluetooth failed");
    else
        rb->splashf(RB_HZ * 2, "%s", model.powered ? "Bluetooth on" : "Bluetooth off");
}

/* Run an 8-second Bluetooth scan, merge discovered devices, and report count. */
static void do_scan(void)
{
    struct ui_progress progress;

    progress.fallback = "Y2 is scanning for Bluetooth devices...";
    rb->splashf(0, "%s", progress.fallback);
    if (!bt_model_scan_job(&model, ui_job_progress, &progress)) {
        splash_error("Scan failed");
        return;
    }
    if (model.dev_count == 0)
        rb->splashf(RB_HZ * 2, "No devices found");
    else if (model.dev_count == 1)
        rb->splashf(RB_HZ * 2, "Found 1 device");
    else
        rb->splashf(RB_HZ * 2, "Found %u devices", (unsigned)model.dev_count);
}

/* Query host audio routes and open a themed selection menu when available.
 * Returns RB_PLUGIN_USB_CONNECTED if USB attached inside do_menu(), else
 * RB_PLUGIN_OK. */
static enum rb_plugin_status do_audio_output(void)
{
    struct rb_menu_item_ex menu;
    struct rb_menu_callback_with_desc desc;
    uint32_t i;
    int sel = 0;
    int choice;

    if (!bt_model_load_routes(&model) || model.route_count == 0) {
        rb->splashf(RB_HZ * 2, "No audio routes");
        return RB_PLUGIN_OK;
    }

    for (i = 0; i < model.route_count; i++) {
        if (model.routes[i].active) {
            rb->snprintf(route_labels[i], sizeof route_labels[i],
                         "* %s", model.routes[i].label);
            sel = (int)i;
        } else {
            rb->snprintf(route_labels[i], sizeof route_labels[i],
                         "  %s", model.routes[i].label);
        }
        route_ptrs[i] = route_labels[i];
    }

    rb_init_stringlist_menu(&menu, &desc, "Audio Output", route_ptrs, model.route_count);
    choice = rb->do_menu(&menu, &sel, NULL, false);
    if (choice == RB_MENU_ATTACHED_USB)
        return RB_PLUGIN_USB_CONNECTED;
    if (choice < 0 || (uint32_t)choice >= model.route_count)
        return RB_PLUGIN_OK;

    rb_str_copy(active_name, sizeof active_name, model.routes[choice].label);
    rb->splashf(0, "Switching audio...");
    if (!bt_model_set_route(&model, (uint32_t)choice))
        splash_error("Audio switch failed");
    else
        rb->splashf(RB_HZ * 2, "Audio: %s", active_name);
    return RB_PLUGIN_OK;
}

/* Ask for confirmation before removing a paired device, then execute forget.
 * Returns RB_PLUGIN_USB_CONNECTED if USB attached during the yes/no dialog. */
static enum rb_plugin_status do_forget_device(uint32_t idx, const char *name)
{
    const char *lines[2];
    struct rb_text_message msg;
    enum rb_yesno_res yn;

    rb->snprintf(forget_question, sizeof forget_question, "Forget %s?", name);
    lines[0] = forget_question;
    lines[1] = "You will need to pair it again.";
    msg.message_lines = lines;
    msg.nb_lines = 2;

    yn = rb->gui_syncyesno_run(&msg, NULL, NULL);
    if (yn == RB_YESNO_USB)
        return RB_PLUGIN_USB_CONNECTED;
    if (yn != RB_YESNO_YES)
        return RB_PLUGIN_OK;

    rb->splashf(0, "Forgetting...");
    if (!bt_model_forget(&model, idx))
        splash_error("Forget failed");
    else
        rb->splashf(RB_HZ * 2, "Forgot %s", name);
    return RB_PLUGIN_OK;
}

/* Present the device action menu for m->devs[idx] according to its current
 * connection and pairing state. Returns RB_PLUGIN_USB_CONNECTED on USB attach. */
static enum rb_plugin_status do_device_menu(uint32_t idx)
{
    static const char *connected_items[] = { "Disconnect", "Forget", "Cancel" };
    static const char *paired_items[]    = { "Connect", "Forget", "Cancel" };
    static const char *unpaired_items[]  = { "Pair & Connect", "Cancel" };
    struct rb_menu_item_ex menu;
    struct rb_menu_callback_with_desc desc;
    const char **items;
    unsigned int count;
    int is_connected, is_paired;
    int sel = 0;
    int choice;

    if (idx >= model.dev_count)
        return RB_PLUGIN_OK;

    /* Snapshot identity and state before any mutating host call reorders devs[]. */
    rb_str_copy(active_name, sizeof active_name, model.devs[idx].name);
    is_connected = model.devs[idx].connected;
    is_paired = model.devs[idx].paired;

    if (is_connected) {
        items = connected_items;
        count = 3u;
    } else if (is_paired) {
        items = paired_items;
        count = 3u;
    } else {
        items = unpaired_items;
        count = 2u;
    }

    rb_init_stringlist_menu(&menu, &desc, active_name, items, count);
    choice = rb->do_menu(&menu, &sel, NULL, false);
    if (choice == RB_MENU_ATTACHED_USB)
        return RB_PLUGIN_USB_CONNECTED;
    if (choice < 0)
        return RB_PLUGIN_OK;

    if (is_connected) {
        if (choice == 0) {
            rb->splashf(0, "Disconnecting...");
            if (!bt_model_disconnect(&model, idx))
                splash_error("Disconnect failed");
            else
                rb->splashf(RB_HZ * 2, "Disconnected");
        } else if (choice == 1) {
            return do_forget_device(idx, active_name);
        }
    } else if ((is_paired && choice == 0) ||
               (!is_paired && choice == 0)) {
        struct ui_progress progress;

        progress.fallback = "Y2 is connecting...";
        rb->splashf(0, "%s", progress.fallback);
        if (!bt_model_connect_job(&model, idx, ui_job_progress, &progress))
            splash_error("Connection failed");
        else
            rb->splashf(RB_HZ * 2, "Connected to %s", active_name);
    } else if (is_paired && choice == 1) {
        return do_forget_device(idx, active_name);
    }
    return RB_PLUGIN_OK;
}

/* Present the top-level context menu (Menu or long-Select) offering quick
 * actions: Scan, Toggle Bluetooth, Audio Output and Refresh. */
static enum rb_plugin_status do_context_menu(void)
{
    static const char *ctx_items[] = {
        "Scan for Devices",
        "Toggle Bluetooth",
        "Audio Output",
        "Refresh",
    };
    struct rb_menu_item_ex menu;
    struct rb_menu_callback_with_desc desc;
    int sel = 0;
    int choice;

    rb_init_stringlist_menu(&menu, &desc, "Bluetooth", ctx_items, 4u);
    choice = rb->do_menu(&menu, &sel, NULL, false);
    if (choice == RB_MENU_ATTACHED_USB)
        return RB_PLUGIN_USB_CONNECTED;

    switch (choice) {
    case 0:
        do_scan();
        break;
    case 1:
        do_toggle_power();
        break;
    case 2:
        return do_audio_output();
    case 3:
        rb->splashf(0, "Refreshing...");
        if (!bt_model_refresh(&model))
            splash_error("Refresh failed");
        break;
    default:
        break;
    }
    return RB_PLUGIN_OK;
}

/* Plugin entry point invoked by rb_crt0.c after .bss zeroing and dcache flush.
 * Initializes the themed synclist, loads initial Bluetooth state, and runs the
 * Rockbox action loop until Cancel, USB attach or power-off. */
enum rb_plugin_status plugin_start(const void *parameter)
{
    (void)parameter;

    bt_model_init(&model);
    rb->gui_synclist_init(&main_list, list_get_name, &model, false, 1, NULL);
    rb->gui_synclist_set_title(&main_list, "Bluetooth", RB_ICON_CONFIG);
    if (rb->gui_synclist_set_icon_callback)
        rb->gui_synclist_set_icon_callback(&main_list, list_get_icon);

    rb->splashf(0, "Loading Bluetooth...");
    bt_model_refresh(&model);
    rb->gui_synclist_set_nb_items(&main_list, ROW_DEVS + (int)model.dev_count);
    rb->gui_synclist_select_item(&main_list, 0);
    rb->gui_synclist_draw(&main_list);

    for (;;) {
        int action = rb->get_action(RB_CONTEXT_LIST, RB_TIMEOUT_BLOCK);

        if (rb->gui_synclist_do_button(&main_list, &action))
            continue;

        switch (action) {
        case RB_ACTION_STD_OK: {
            int sel = rb->gui_synclist_get_sel_pos(&main_list);
            enum rb_plugin_status st = RB_PLUGIN_OK;

            if (sel == ROW_POWER)
                do_toggle_power();
            else if (sel == ROW_SCAN)
                do_scan();
            else if (sel == ROW_AUDIO)
                st = do_audio_output();
            else if (sel >= ROW_DEVS)
                st = do_device_menu((uint32_t)(sel - ROW_DEVS));

            if (st != RB_PLUGIN_OK)
                return st;
            sync_list();
            break;
        }
        case RB_ACTION_STD_CONTEXT:
        case RB_ACTION_STD_MENU: {
            enum rb_plugin_status st = do_context_menu();

            if (st != RB_PLUGIN_OK)
                return st;
            sync_list();
            break;
        }
        case RB_ACTION_STD_CANCEL:
            return RB_PLUGIN_OK;
        case RB_ACTION_REDRAW:
            rb->gui_synclist_draw(&main_list);
            break;
        default: {
            enum rb_plugin_status st = rb_check_sys_event(action);

            if (st != RB_PLUGIN_OK)
                return st;
            break;
        }
        }
    }
}
