/* SPDX-License-Identifier: GPL-3.0-only */

#include "../radio_state.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    struct y2_radio_state state;
    char text[64];

    y2_radio_parse("available\t1\njack\t1\nmode\talt\npowered\t1\nkhz\t106500\n"
                   "signal\t-47\nstereo\t1\ncapture\tplughw:0,2\n", &state);
    assert(state.available == 1 && state.jack == 1 && state.powered == 1);
    assert(strcmp(state.mode, "alt") == 0);
    assert(state.khz == 106500 && state.signal == -47 && state.stereo == 1);
    assert(y2_radio_active(&state));

    y2_radio_format_khz(106500, 1, text, sizeof text);
    assert(strcmp(text, "106.5 MHz") == 0);
    y2_radio_format_khz(98500, 0, text, sizeof text);
    assert(strcmp(text, "98.5") == 0);
    y2_radio_format_khz(87500, 1, text, sizeof text);
    assert(strcmp(text, "87.5 MHz") == 0);
    /* The Main Menu pane caption uses the plain "%u.%u" form. */
    y2_radio_format_khz(102400, 0, text, sizeof text);
    assert(strcmp(text, "102.4") == 0);
    y2_radio_format_khz(100000, 0, text, sizeof text);
    assert(strcmp(text, "100.0") == 0);
    y2_radio_format_khz(108000, 0, text, sizeof text);
    assert(strcmp(text, "108.0") == 0);
    y2_radio_format_khz(102450, 0, text, sizeof text);
    assert(strcmp(text, "102.4") == 0);
    y2_radio_format_khz(87500, 0, text, sizeof text);
    assert(strcmp(text, "87.5") == 0);
    y2_radio_format_khz(106500, 1, text, 8);
    assert(strcmp(text, "106.5 M") == 0);

    y2_radio_parse("mode\ton\navailable\t1\njack\t1\n", &state);
    assert(y2_radio_active(&state));
    /* The pane caption shows the frequency only while FM mode is On. */
    y2_radio_parse("available\t1\njack\t1\nmode\ton\nkhz\t102400\n", &state);
    assert(y2_radio_pane_caption(&state, "102.4", text, sizeof text));
    assert(strcmp(text, "102.4") == 0);
    y2_radio_parse("available\t1\njack\t1\nmode\talt\nkhz\t102400\n", &state);
    assert(!y2_radio_pane_caption(&state, "102.4", text, sizeof text));
    assert(text[0] == 0);
    y2_radio_parse("available\t1\njack\t1\nmode\toff\nkhz\t102400\n", &state);
    assert(!y2_radio_pane_caption(&state, "102.4", text, sizeof text));
    y2_radio_parse("available\t1\njack\t0\nmode\ton\nkhz\t102400\n", &state);
    assert(!y2_radio_pane_caption(&state, "102.4", text, sizeof text));
    y2_radio_parse("available\t1\njack\t1\nmode\ton\nkhz\t0\n", &state);
    assert(!y2_radio_pane_caption(&state, "102.4", text, sizeof text));
    y2_radio_pane_caption(&state, "102.4", text, sizeof text);
    assert(text[0] == 0);
    /* A clipped buffer still NUL-terminates. */
    y2_radio_parse("available\t1\njack\t1\nmode\ton\nkhz\t102400\n", &state);
    assert(y2_radio_pane_caption(&state, "102.4", text, 4));
    assert(strcmp(text, "102") == 0);

    y2_radio_parse("mode\ton\njack\t0\navailable\t1\n", &state);
    assert(!y2_radio_active(&state));
    y2_radio_parse("mode\toff\navailable\t1\njack\t1\n", &state);
    assert(!y2_radio_active(&state));
    y2_radio_parse("available\t1\njack\t0\nmode\talt\n", &state);
    assert(!y2_radio_active(&state));
    y2_radio_parse("error\tthe FM tuner is missing\n", &state);
    assert(!y2_radio_active(&state));
    y2_radio_parse("available\t10\njack\t1\nmode\talt\n", &state);
    assert(!y2_radio_active(&state));
    y2_radio_parse("available\t1\njack\t1\nmode\taltmore\n", &state);
    assert(!y2_radio_active(&state));
    y2_radio_parse(NULL, &state);
    assert(!y2_radio_active(&state));

    assert(y2_radio_line_field("psn\tKQED\nrt\tMorning news\n", "psn", text,
                               sizeof text));
    assert(strcmp(text, "KQED") == 0);
    assert(y2_radio_line_field("psn\tKQED\nrt\tMorning news\n", "rt", text,
                               sizeof text));
    assert(strcmp(text, "Morning news") == 0);
    assert(!y2_radio_line_field("psn\tKQED\n", "missing", text, sizeof text));

    puts("test_radio_state: ok");
    return 0;
}
