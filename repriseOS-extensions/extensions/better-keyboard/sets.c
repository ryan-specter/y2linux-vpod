/* SPDX-License-Identifier: GPL-3.0-only */

#include "sets.h"

const char set_signs[] = "1234567890-/:;()$&@\".,?!'[]{}#%^*+=_\\|~<>`";

static const char small[] = "abcdefghijklmnopqrstuvwxyz";
static const char capital[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";

/* The keys behind the characters. A search needs no more than the space: Previous
 * deletes, and its results follow every letter. */
static const uint32_t after_search[] = {KEY_SPACE};
static const uint32_t after_text[] = {KEY_SPACE, KEY_DELETE, KEY_DONE};

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

const char *set_characters(enum keyboard_kind kind, uint32_t set)
{
    if (set + 1 == set_count(kind))
        return set_signs;
    return kind == KEYBOARD_TEXT && set == 0 ? small : capital;
}

static uint32_t length(const char *s)
{
    uint32_t n = 0;

    while (s[n])
        n++;
    return n;
}

uint32_t set_count(enum keyboard_kind kind)
{
    return kind == KEYBOARD_TEXT ? 3 : 2;
}

const char *set_name(enum keyboard_kind kind, uint32_t set)
{
    const char *all = set_characters(kind, set);

    return all == set_signs ? "123" : all == small ? "abc" : "ABC";
}

uint32_t set_keys(enum keyboard_kind kind, uint32_t set)
{
    return length(set_characters(kind, set)) +
           (kind == KEYBOARD_TEXT ? COUNT(after_text) : COUNT(after_search));
}

uint32_t set_key(enum keyboard_kind kind, uint32_t set, uint32_t key)
{
    const char *all = set_characters(kind, set);
    uint32_t n = length(all);
    char c;

    if (key >= n) {
        key -= n;
        if (kind == KEYBOARD_TEXT)
            return key < COUNT(after_text) ? after_text[key] : 0;
        return key < COUNT(after_search) ? after_search[key] : 0;
    }
    c = all[key];
    /* The Search page takes the iPod's own codes of letters and digits. */
    if (kind == KEYBOARD_SEARCH && c >= 'A' && c <= 'Z')
        return KEY_A + (uint32_t)(c - 'A');
    if (kind == KEYBOARD_SEARCH && c >= '0' && c <= '9')
        return KEY_0 + (uint32_t)(c - '0');
    return KEY_OWN + (uint8_t)c;
}
