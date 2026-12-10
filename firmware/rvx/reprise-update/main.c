/* SPDX-License-Identifier: GPL-3.0-only */

/* Settings > Update RepriseOS: one row that asks Iridium to install the latest
 * release. The guest cannot reach the network, and Linux cannot run RepriseOS
 * code, so the two sides talk through the guest's own volume: this writes a
 * request file into the extension's data folder, and the Iridium updater
 * (`iridium-reprise-update`) reads it, downloads, verifies and installs, then
 * removes it. Nothing here guesses a version; "latest" is the updater's
 * decision, made against the release manifest. */

#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"

static const char *const asked[] = {
    "Update requested.",
    "Iridium installs it the next time the menu starts. Music and settings stay.",
};

static const struct rv_screen screens[] = {
    RV_SCREEN_TEXT("asked", "Update RepriseOS", asked),
};

/* Write "latest" to <data folder>/request, then confirm on screen.
 * A stale request would make the updater run twice, so any old one goes
 * first; rv_file_open cannot replace a file that exists. */
static void request(const struct rv_context *ctx)
{
    struct rv_file *file = 0;

    rv_file_delete(ctx->self, "request");
    if (rv_file_open(ctx->self, "request", RV_FILE_WRITE, &file) != RV_OK)
        return;
    rv_file_write(ctx->self, file, "latest\n", 7);
    rv_file_close(ctx->self, file);
    rv_ui_push(ctx->self, "asked", 0);
}

/* After Legal, which is the last stock Settings row, so the entry stays in the
 * same place on every RepriseOS version. */
static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_LEGAL, RV_ROW_ACTION("Update RepriseOS", request),
                  .pane = RV_PANE(.caption = "Install the latest release")),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension, RV_SCREENS(screens), RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    (void)handle;
    return &extension;
}
