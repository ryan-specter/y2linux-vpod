/* SPDX-License-Identifier: GPL-3.0-only */

/* Extras > Update RepriseOS: one row that asks Iridium to install the latest
 * release. It lives in Extras beside Get More... so Settings keeps the stock
 * layout. The guest cannot reach the network, and Linux cannot run RepriseOS
 * code, so the two sides talk through the guest's own volume: this writes a
 * request file into the extension's data folder, and the Iridium updater
 * (`iridium-reprise-update`) reads it, downloads, verifies and installs, then
 * removes it. Nothing here guesses a version; "latest" is the updater's
 * decision, made against the release manifest. */

#include "host.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"

static const rv_text_id asked[] = {RV_TEXT(requested), RV_TEXT(requested_detail)};
static const rv_text_id ok_only[] = {RV_TEXT(ok)};

static const struct rv_screen screens[] = {
    RV_SCREEN_TEXT("asked", RV_TEXT(update_repriseos), asked),
    RV_SCREEN_DIALOG("only", RV_TEXT(update_repriseos), RV_TEXT(only_y2), 0, ok_only, NULL),
};

/* Write "latest" to <data folder>/request, then confirm on screen.
 * A stale request would make the updater run twice, so any old one goes
 * first; rv_file_open cannot replace a file that exists. */
static void request(const struct rv_context *ctx)
{
    struct rv_file *file = 0;

    if (!host_here()) {
        rv_ui_push(ctx->self, "only", 0);
        return;
    }
    rv_file_delete(ctx->self, "request");
    if (rv_file_open(ctx->self, "request", RV_FILE_WRITE, &file) != RV_OK)
        return;
    rv_file_write(ctx->self, file, "latest\n", 7);
    rv_file_close(ctx->self, file);
    rv_ui_push(ctx->self, "asked", 0);
}

/* In Extras after Games, where Get More... and the Apps list also sit, so
 * Settings keeps the stock layout plus Bluetooth and Wi-Fi at the top. */
static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_EXTRAS, RV_EXTRAS_GAMES, RV_ROW_ACTION(RV_TEXT(update_repriseos), request),
                  .pane = RV_PANE(.caption = RV_TEXT(install_latest), .bitmap = RV_BITMAP("reprise-update"))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension, RV_SCREENS(screens), RV_ENTRIES(entries),
};

static const struct rv_descriptor extension_off = {
    .size = sizeof extension_off, RV_SCREENS(screens),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    return host_init(handle) ? &extension : &extension_off;
}
