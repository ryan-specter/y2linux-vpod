/* SPDX-License-Identifier: GPL-3.0-only */

/* Host FM state and formatting helpers, kept free of SDK calls so the host
 * test can compile them with the system C compiler. */

#ifndef Y2_RADIO_STATE_H
#define Y2_RADIO_STATE_H

#include <stdint.h>

struct y2_radio_state {
    int available;
    int jack;
    int powered;
    int khz;
    int signal;
    int stereo;
    char mode[8];
};

/* Parse the lines of `podium-radio-ctl fm-state`. Fields are matched by name,
 * never by line number. */
void y2_radio_parse(const char *reply, struct y2_radio_state *state);

/* True only when the host has the tuner, a plug in the 3.5 mm jack and FM
 * mode Alt. */
int y2_radio_active(const struct y2_radio_state *state);

/* "106.4 MHz" with `unit` true, or "106.4" without. `khz` is 87500..108000. */
void y2_radio_format_khz(int khz, int unit, char *out, unsigned capacity);

/* Copy field `key` of the tab-separated reply `reply` (e.g. psn or rt from
 * op 57). Returns 1 and NUL-terminates `out` when present. */
int y2_radio_line_field(const char *reply, const char *key, char *out,
                        unsigned capacity);

/* Parse integer field `key` of a tab-separated reply. */
int y2_radio_line_int(const char *reply, const char *key, int *out);

#endif
