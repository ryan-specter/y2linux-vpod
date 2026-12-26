/* SPDX-License-Identifier: GPL-3.0-only */

/* The sets of characters: which there are, in which order the wheel visits their
 * keys, and the code of each key. Nothing here needs the iPod, so that a test on a
 * computer can check it (test.c). */

#ifndef SETS_H
#define SETS_H
#include "better_keyboard.h"

/* The digits and signs, in the order of a phone's keyboard. Together with the
 * letters and the space they are all 95 printable characters of ASCII, which is what
 * a Wi-Fi password may have. */
extern const char set_signs[];

/* How many sets `kind` has. */
uint32_t set_count(enum keyboard_kind kind);

/* The characters of a set, in wheel order.  The same strings drive the
 * RepriseOS extension, the shared canvas keyboard (Wi-Fi, YouTube Music),
 * Iridium's entry tray and Rockbox's Better Keyboard. */
const char *set_characters(enum keyboard_kind kind, uint32_t set);

/* The name of a set, as short as a key: "abc", "ABC" or "123". */
const char *set_name(enum keyboard_kind kind, uint32_t set);

/* How many keys a set has, and the code of one of them; 0 past the last. */
uint32_t set_keys(enum keyboard_kind kind, uint32_t set);
uint32_t set_key(enum keyboard_kind kind, uint32_t set, uint32_t key);

#endif
