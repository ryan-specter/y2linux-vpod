/* SPDX-License-Identifier: GPL-3.0-only */

#include "fm_state.h"
#include <stddef.h>

static int same(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b)
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

/* Copy tab field `index` of a NUL-terminated line, bounded. 1 when present. */
static int field(const char *line, int index, char *out, unsigned capacity)
{
    unsigned n = 0;
    const char *at = line;

    if (!out || !capacity)
        return 0;
    out[0] = 0;
    while (*at && *at != '\n' && index > 0) {
        if (*at == '\t')
            index--;
        at++;
    }
    if (!*at || *at == '\n' || index > 0)
        return 0;
    while (*at && *at != '\t' && *at != '\n' && n + 1 < capacity)
        out[n++] = *at++;
    out[n] = 0;
    return 1;
}

static int value_is(const char *reply, const char *name, const char *want)
{
    const char *at = reply;

    while (at && *at) {
        const char *end = at;
        char key[16], value[16];

        while (*end && *end != '\n')
            end++;
        {
            /* field() reads to NUL or newline; copy the line bounded. */
            char line[64];
            unsigned n = (unsigned)(end - at), i;

            if (n >= sizeof line)
                n = sizeof line - 1;
            for (i = 0; i < n; i++)
                line[i] = at[i];
            line[n] = 0;
            if (field(line, 0, key, sizeof key) && same(key, name) &&
                field(line, 1, value, sizeof value) && same(value, want))
                return 1;
        }
        at = *end ? end + 1 : end;
    }
    return 0;
}

int fm_state_is_active(const char *reply)
{
    if (!reply)
        return 0;
    return value_is(reply, "available", "1") && value_is(reply, "jack", "1") &&
           (value_is(reply, "mode", "on") || value_is(reply, "mode", "alt"));
}
