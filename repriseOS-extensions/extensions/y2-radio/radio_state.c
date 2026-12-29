/* SPDX-License-Identifier: GPL-3.0-only */

#include "radio_state.h"
#include <stddef.h>

static int same(const char *a, const char *b)
{
    if (!a || !b)
        return 0;
    while (*a && *b && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int prefix(const char *s, const char *p)
{
    while (*p)
        if (*s++ != *p++)
            return 0;
    return 1;
}

static int number(const char *s, int *out)
{
    int sign = 1, value = 0, digits = 0;

    if (s && (*s == '-' || *s == '+')) {
        if (*s == '-')
            sign = -1;
        s++;
    }
    while (s && *s >= '0' && *s <= '9') {
        value = value * 10 + (*s - '0');
        s++;
        digits++;
    }
    if (!digits)
        return 0;
    *out = sign * value;
    return 1;
}

static void copy(char *dst, unsigned cap, const char *src, unsigned n)
{
    unsigned i = 0;

    if (!dst || !cap)
        return;
    while (i < n && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

void y2_radio_parse(const char *reply, struct y2_radio_state *state)
{
    const char *at = reply;

    if (!state)
        return;
    state->available = 0;
    state->jack = 0;
    state->powered = 0;
    state->khz = 0;
    state->signal = 0;
    state->stereo = 0;
    state->mode[0] = 0;
    if (!reply)
        return;
    while (at && *at) {
        const char *end = at, *tab;
        unsigned key_len;
        int value;

        while (*end && *end != '\n')
            end++;
        tab = at;
        while (tab < end && *tab != '\t')
            tab++;
        key_len = (unsigned)(tab - at);
        if (tab < end) {
            const char *v = tab + 1;
            if (key_len == 9 && prefix(at, "available") &&
                number(v, &value))
                state->available = value == 1;
            else if (key_len == 4 && prefix(at, "jack") &&
                     number(v, &value))
                state->jack = value == 1;
            else if (key_len == 4 && prefix(at, "mode") &&
                     v < end) {
                unsigned n = (unsigned)(end - v);
                copy(state->mode, sizeof state->mode, v, n);
            } else if (key_len == 7 && prefix(at, "powered") &&
                       number(v, &value))
                state->powered = value == 1;
            else if (key_len == 3 && prefix(at, "khz") &&
                     number(v, &value))
                state->khz = value;
            else if (key_len == 6 && prefix(at, "signal") &&
                     number(v, &value))
                state->signal = value;
            else if (key_len == 6 && prefix(at, "stereo") &&
                     number(v, &value))
                state->stereo = value != 0;
        }
        at = *end ? end + 1 : end;
    }
}

int y2_radio_active(const struct y2_radio_state *state)
{
    return state && state->available && state->jack &&
           (same(state->mode, "on") || same(state->mode, "alt"));
}

/* The Main Menu pane caption: the tuned frequency only in FM mode On (Alt
 * runs the tuner with the guest stopped, so it has no frequency to show).
 * Returns 1 and copies `plain` when the caption is shown. */
int y2_radio_pane_caption(const struct y2_radio_state *state, const char *plain,
                          char *out, unsigned capacity)
{
    unsigned i = 0;

    if (!out || !capacity)
        return 0;
    out[0] = 0;
    if (!state || !y2_radio_active(state) || !same(state->mode, "on"))
        return 0;
    if (state->khz < 87500 || state->khz > 108000)
        return 0;
    if (plain)
        while (plain[i] && i + 1 < capacity) {
            out[i] = plain[i];
            i++;
        }
    out[i] = 0;
    return i > 0;
}

void y2_radio_format_khz(int khz, int unit, char *out, unsigned capacity)
{
    char digits[16];
    unsigned n = 0, i;
    unsigned k = khz < 0 ? 0u : (unsigned)khz;
    unsigned whole, tenth;

    if (!out || !capacity)
        return;
    whole = 0;
    tenth = 0;
    while (k >= 1000u) {
        k -= 1000u;
        whole++;
    }
    while (k >= 100u) {
        k -= 100u;
        tenth++;
    }
    if (whole == 0) {
        digits[n++] = '0';
    } else {
        char reverse[12];
        unsigned r = 0;
        while (whole > 0 && r < sizeof reverse) {
            unsigned quotient = 0;
            while (whole >= 10u) {
                whole -= 10u;
                quotient++;
            }
            reverse[r++] = (char)('0' + whole);
            whole = quotient;
        }
        while (r > 0 && n < sizeof digits)
            digits[n++] = reverse[--r];
    }
    digits[n++] = '.';
    digits[n++] = (char)('0' + tenth);
    if (unit) {
        const char *u = " MHz";
        for (i = 0; u[i] && n < sizeof digits; i++)
            digits[n++] = u[i];
    }
    copy(out, capacity, digits, n);
}

int y2_radio_line_field(const char *reply, const char *key, char *out,
                        unsigned capacity)
{
    const char *at = reply;
    unsigned key_len = 0;

    if (!key || !out || !capacity)
        return 0;
    out[0] = 0;
    while (key[key_len])
        key_len++;
    while (at && *at) {
        const char *end = at, *tab;
        while (*end && *end != '\n')
            end++;
        tab = at;
        while (tab < end && *tab != '\t')
            tab++;
        if ((unsigned)(tab - at) == key_len && tab < end) {
            unsigned i;
            for (i = 0; i < key_len; i++)
                if (at[i] != key[i])
                    break;
            if (i == key_len) {
                unsigned n = (unsigned)(end - tab - 1);
                copy(out, capacity, tab + 1, n);
                return 1;
            }
        }
        at = *end ? end + 1 : end;
    }
    return 0;
}

int y2_radio_line_int(const char *reply, const char *key, int *out)
{
    char value[24];

    if (!out || !y2_radio_line_field(reply, key, value, sizeof value))
        return 0;
    return number(value, out);
}
