/* SPDX-License-Identifier: GPL-3.0-only */

/* Help / Credits: a Settings row directly below CFW Info, with CFW Info's own
 * icon and pane shape, opening a text page like CFW Info's: the firmware
 * version, two short help lines, then the credits for RepriseOS and vPod.
 * The row anchors on the stock Legal row, which CFW Info also follows; the
 * runtime installs its own rows first, so this row is the first package row
 * after CFW Info (its file name sorts before the other Legal followers).
 * The credits paragraphs are generated into data.h by tools/gen-credits-data.
 * Nothing is sent from the player and no Y2 call is made, so it works on a
 * real iPod Classic. */

#include "data.h"
#include "rv_api.h"
#include "rv_menus.h"
#include "rv_ui.h"

static const struct rv_screen screens[] = {
    RV_SCREEN_TEXT("help-credits", RV_TEXT(help_credits), help_paragraphs),
};

static const struct rv_menu_entry entries[] = {
    RV_MENU_ENTRY(RV_MENU_SETTINGS, RV_SETTINGS_LEGAL,
                  RV_ROW_PUSH(RV_TEXT(help_credits), "help-credits"),
                  .pane = RV_PANE(.caption = RV_TEXT(pane_caption),
                                  .bitmap = RV_BITMAP("settings-info"))),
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
