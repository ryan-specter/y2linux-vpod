/* SPDX-License-Identifier: GPL-3.0-only */

/* The Get More row in RepriseOS's own Apps and Games lists. The extension
 * writes a small package into /Reprise/Apps/get-more and /Reprise/Games/get-more
 * so both stock lists show the item, and a hook on the lists' chosen event
 * opens the Get More confirmation page instead of Apple's app launcher. */

#ifndef EXTRAS_APP_H
#define EXTRAS_APP_H

#include "rv_api.h"

/* 1 when the Homebrew extension that provides the Apps list is running. */
int extras_app_list_there(void);

/* Put the Get More package on the drive, retrying until the drive is ready. */
void extras_app_start(rv_extension_handle self);

/* The chosen-event handler for the Games and Apps lists. */
uint32_t extras_app_list_event(void *controller, void *event, const void *next);

#endif
