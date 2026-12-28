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

/* The handler for raw site 0, an event of the Games and Apps lists: when the chosen row
 * is this app, open the list screen "youtube-music" and count that as one opening;
 * when it is the Get More row, open the extension-manager page through its service. */
uint32_t app_on_list_event(void *controller, void *event, const void *next);

#endif
