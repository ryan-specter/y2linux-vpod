/* SPDX-License-Identifier: GPL-3.0-only */

/* Settings > Power Off: the iPod asks, then shows Powering Off, then asks the
 * host to stop this guest cleanly, unmount, and turn the Y2 off. The host
 * answers at once so this screen stays up until the panel goes dark. */

#include "host.h"
#include "radio.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"

static rv_extension_handle self;

static const rv_text_id going[] = {RV_TEXT(powering_off), RV_TEXT(powering_off_detail)};
static const rv_text_id confirm_btns[] = {RV_TEXT_STOCK(cancel), RV_TEXT(turn_off)};
static const rv_text_id ok_only[] = {RV_TEXT(ok)};

static void going_opened(const struct rv_context *ctx)
{
    char reply[32];

    (void)ctx;
    if (!host_here())
        return;
    radio_call(RADIO_OP_SYSTEM_POWEROFF, NULL, reply, sizeof reply);
}

static int confirm_chosen(const struct rv_context *ctx, uint32_t button)
{
    (void)ctx;
    if (!button)
        return 1;
    rv_ui_push(self, "going", 0);
    return 0;
}

static void ask(const struct rv_context *ctx)
{
    (void)ctx;
    rv_ui_push(self, host_here() ? "ask" : "only", 0);
}

static const struct rv_screen screens[] = {
    RV_SCREEN_DIALOG("ask", RV_TEXT(power_off), RV_TEXT(confirm), RV_TEXT(confirm_detail),
                     confirm_btns, confirm_chosen, .dialog.initial = 0),
    RV_SCREEN_TEXT("going", RV_TEXT(power_off), going, .opened = going_opened),
    RV_SCREEN_DIALOG("only", RV_TEXT(power_off), RV_TEXT(only_y2), 0, ok_only, NULL),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_LEGAL, RV_ROW_ACTION(RV_TEXT(power_off), ask),
                  .pane = RV_PANE(.caption = RV_TEXT(turn_off), .bitmap = RV_BITMAP("power-off"))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension, RV_SCREENS(screens), RV_ENTRIES(entries),
};

static const struct rv_descriptor extension_off = {
    .size = sizeof extension_off, RV_SCREENS(screens),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    return host_init(handle) ? &extension : &extension_off;
}
