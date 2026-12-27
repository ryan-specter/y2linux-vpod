/* SPDX-License-Identifier: GPL-3.0-only */

/* Reads the `fm-state` answer of podium-radio-ctl: the Radio row and the Now
 * Playing indicator show only when the tuner is available, a plug is in the
 * 3.5 mm jack and the chosen FM mode is alt (Iridium's Classic Radio screen).
 * Fields are matched by name, never by line number. Kept free of SDK calls so
 * it can be tested on the host. */

#ifndef FM_RADIO_STATE_H
#define FM_RADIO_STATE_H

int fm_state_is_alt(const char *reply);

#endif
