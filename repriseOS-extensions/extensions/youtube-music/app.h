/* SPDX-License-Identifier: GPL-3.0-only */

/* YouTube Music as an app: its row, with an icon, in Extras > Apps.
 *
 * That list is the Homebrew extension's. It shows the packages in /Reprise/Apps, and
 * choosing a row starts the program in the package. This package is only the row (its
 * program is a line of text): choosing it opens the extension's own page. */

#ifndef APP_H
#define APP_H
#include "rv_api.h"

/* 1 when the iPod has the Apps list. Without it the extension keeps a row in Extras. */
int app_list_there(void);

/* Put the package on the drive when it is missing, as soon as the drive is free. */
void app_start(rv_extension_handle self);

/* Install the Games/Apps list event vtable hook at 0x0899c8a8 without consuming
 * a RepriseOS raw hook slot: when the chosen row is this app, open "youtube-music"
 * and count that as one opening; when it is Get More, open extension-manager's
 * page through its service. All other rows chain to the previous handler. */
void app_install_list_hook(rv_extension_handle self);

/* Restore the Games/Apps list vtable slot when this extension unloads. */
void app_remove_list_hook(void);

#endif
