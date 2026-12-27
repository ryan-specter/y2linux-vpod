/* SPDX-License-Identifier: GPL-2.0-or-later */

/* State parser and button words for the USB cable prompt. */

#include "rb_radio.h"
#include "usb_model.h"

static int same(const char *a, const char *b)
{
    while (a && b && *a && *b) {
        if (*a++ != *b++)
            return 0;
    }
    return a && b && *a == *b;
}

/* True when `line` is "name<TAB>value". */
static int field_is(const char *line, const char *name, const char *value)
{
    char field[24];

    return line && rb_radio_field(line, 0, field, sizeof field) && same(field, name) &&
           rb_radio_field(line, 1, field, sizeof field) && same(field, value);
}

/* True when the reply has a line "name<TAB>value". */
static int state_is(const char *reply, const char *name, const char *value)
{
    uint32_t n = reply ? rb_radio_line_count(reply) : 0;

    for (uint32_t i = 0; i < n; i++)
        if (field_is(rb_radio_line(reply, i), name, value))
            return 1;
    return 0;
}

/* True when the reply's answer line is not empty (sync or charge). */
static int has_answer(const char *reply)
{
    char name[16], value[16];
    uint32_t n = reply ? rb_radio_line_count(reply) : 0;

    for (uint32_t i = 0; i < n; i++) {
        const char *line = rb_radio_line(reply, i);

        if (line && rb_radio_field(line, 0, name, sizeof name) && same(name, "answer") &&
            rb_radio_field(line, 1, value, sizeof value) &&
            (same(value, "sync") || same(value, "charge")))
            return 1;
    }
    return 0;
}

int usb_prompt_parse(const char *reply, struct usb_prompt_state *state)
{
    if (!state)
        return 0;
    state->ask = state_is(reply, "ask", "1");
    state->alternative = state_is(reply, "pref", "linux");
    state->answered = has_answer(reply);
    return reply && (state->ask || state->alternative || state->answered);
}

int usb_prompt_wanted(const struct usb_prompt_state *state)
{
    return state && state->ask && state->alternative && !state->answered;
}

int usb_prompt_move(int selected, int forward)
{
    selected += forward ? 1 : -1;
    if (selected < USB_PROMPT_CHARGE)
        return USB_PROMPT_CHARGE;
    if (selected > USB_PROMPT_CONNECT)
        return USB_PROMPT_CONNECT;
    return selected;
}

const char *usb_prompt_answer(int selected)
{
    return selected == USB_PROMPT_CONNECT ? "sync" : "charge";
}
