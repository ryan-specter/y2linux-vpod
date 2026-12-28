/* SPDX-License-Identifier: GPL-3.0-only */

/* The Get More row in RepriseOS's own Apps and Games lists. The extension
 * writes a small package into /Reprise/Apps/get-more and /Reprise/Games/get-more
 * so both stock lists show the item. The YouTube Music extension owns the
 * exclusive Games/Apps list hook and calls extension-manager's main service
 * to open the Get More confirmation page instead of Apple's app launcher. */

#ifndef EXTRAS_APP_H
#define EXTRAS_APP_H

#include "rv_api.h"

/* 1 when the Homebrew extension that provides the Apps list is running. */
int extras_app_list_there(void);

/* Put the Get More package on the drive, retrying until the drive is ready. */
void extras_app_start(rv_extension_handle self);

#endif
