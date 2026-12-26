/* SPDX-License-Identifier: GPL-3.0-only */

/* cc -I../shared test.c sets.c && ./a.out : every character of a Wi-Fi password can
 * be typed, the digits stand with the signs, and every set has its space. */

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "sets.h"

/* What a key types, as main.c has it. */
static int typed(uint32_t code)
{
    if (code >= KEY_OWN) return (int)(code - KEY_OWN);
    if (code >= KEY_A && code < KEY_A + 26) return 'a' + (int)(code - KEY_A);
    if (code >= KEY_0 && code < KEY_0 + 10) return '0' + (int)(code - KEY_0);
    return code == KEY_SPACE ? ' ' : 0;
}

int main(void)
{
    static const enum keyboard_kind kinds[] = {KEYBOARD_SEARCH, KEYBOARD_TEXT};

    for (unsigned i = 0; i < 2; i++) {
        enum keyboard_kind kind = kinds[i];
        int seen[128] = {0};

        for (uint32_t set = 0; set < set_count(kind); set++) {
            uint32_t n = set_keys(kind, set), digits = 0, spaces = 0;

            for (uint32_t k = 0; k < n; k++) {
                uint32_t code = set_key(kind, set, k);
                int c = typed(code);
                assert(code);
                assert(c >= 0 && c < 127);
                seen[c]++;
                digits += c >= '0' && c <= '9';
                spaces += c == ' ';
            }
            assert(set_key(kind, set, n) == 0);
            assert(spaces == 1);
            assert(digits == (strcmp(set_name(kind, set), "123") ? 0 : 10));
            if (kind == KEYBOARD_TEXT)
                assert(set_key(kind, set, n - 1) == KEY_DONE &&
                       set_key(kind, set, n - 2) == KEY_DELETE);
        }
        for (int c = 33; c < 127; c++)
            assert(seen[c] == (kind == KEYBOARD_SEARCH && c >= 'A' && c <= 'Z' ? 0 : 1));
    }
    assert(!strcmp(set_name(KEYBOARD_SEARCH, 0), "ABC"));
    assert(!strcmp(set_name(KEYBOARD_TEXT, 0), "abc"));
    assert(set_key(KEYBOARD_SEARCH, 0, 0) == KEY_A);
    puts("better-keyboard sets: ok");
    return 0;
}
