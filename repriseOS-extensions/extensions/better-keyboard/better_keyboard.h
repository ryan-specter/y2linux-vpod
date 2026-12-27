/* SPDX-License-Identifier: GPL-3.0-only */

/* What the Better Keyboard extension offers to other extensions, and the codes of
 * the keys on the iPod's own keyboard.
 *
 * The iPod has one keyboard, the strip of letters in Search. Better Keyboard gives
 * every such strip more sets of characters. An extension that shows the iPod's
 * keyboard asks for this table each time it opens one:
 *
 *     const struct better_keyboard *better = rv_extension_service(BETTER_KEYBOARD);
 *
 * NULL means that Better Keyboard is not installed: the strip has the iPod's own
 * 26 letters then, and still works. */

#ifndef BETTER_KEYBOARD_H
#define BETTER_KEYBOARD_H
#include <stdint.h>

#define BETTER_KEYBOARD "better-keyboard"

/* The iPod's codes of its keys (OS 2.0.5): the letters, the digits, and three keys
 * that do something. Its Search page knows them all; its strip has only the letters. */
enum key_code {
    KEY_A = 0x6f81,      /* to Z */
    KEY_0 = 0x6f9b,      /* to 9 */
    KEY_SPACE = 0x6fa5,  /* also what Next sends */
    KEY_DELETE = 0x6fa6, /* also what Previous sends */
    KEY_DONE = 0x6fa7,
    KEY_OWN = 0x10000,   /* Better Keyboard's: this and the character */
};

/* What the text is for: it decides which sets there are. */
enum keyboard_kind {
    KEYBOARD_SEARCH, /* capitals that type small letters, and 123 */
    KEYBOARD_TEXT,   /* abc, ABC and 123, with keys to delete and to finish */
};

struct better_keyboard {
    uint32_t size; /* of this table, for one that grows */
    /* Gives the keyboard `view` the sets of `kind`, its first set and its first key. */
    void (*open)(void *view, enum keyboard_kind kind);
    /* Changes `view` to the next set. */
    void (*next)(void *view);
    /* The name of the set that next() brings, such as "123". */
    const char *(*next_name)(void);
    /* The character that a key types: one, or "" for a key that does something else. */
    const char *(*typed)(uint32_t code);
};

#endif
