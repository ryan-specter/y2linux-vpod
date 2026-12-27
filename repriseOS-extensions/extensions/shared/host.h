/* SPDX-License-Identifier: GPL-3.0-only */

/* What the Innioasis Y2 host seeds, and a real iPod Classic does not.
 *
 * Extensions that call the host's radio channel (Wi-Fi, Bluetooth, YouTube
 * Music, Extras, Power Off, Update RepriseOS) read a marker file in their own
 * data folder. The Y2 tools write it when they install or sync extensions;
 * a Classic never has it. The radio trap is an undefined instruction without
 * the host, so radio.c checks this before any trap word executes. */

#ifndef HOST_H
#define HOST_H

#include "rv_api.h"

/* Read the marker once at module entry; 1 when this is a Y2 host. */
int host_init(rv_extension_handle self);

/* The value host_init() found; 0 before it is called. */
int host_here(void);

#endif
