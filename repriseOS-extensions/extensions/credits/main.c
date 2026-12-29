/* SPDX-License-Identifier: GPL-3.0-only */

/* Credits: Settings > Legal > Credits shows the donors (the cached copy of
 * innioasis.app/donors.csv, generated into data.h), the open source projects
 * Iridium and vPod have donated to, the project attributions and the ko-fi
 * link. The text screen scrolls with the wheel; Menu goes back. */

#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"
#include "data.h"

static const struct rv_screen screens[] = {
    RV_SCREEN_TEXT("credits", RV_TEXT(credits), credits_paragraphs),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(
        RV_MENU_SETTINGS, RV_SETTINGS_LEGAL, RV_ROW_PUSH(RV_TEXT(credits), "credits"),
        .pane = RV_PANE(.caption = RV_TEXT(supporters), .bitmap = RV_BITMAP("credits"))),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_SCREENS(screens),
    RV_ENTRIES(entries),
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    (void)handle;
    return &extension;
}
