/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Better Keyboard for Rockbox: a keyboard tray in the theme's own colours,
 * font and selection, with the sets of characters of the RepriseOS extension
 * (abc, ABC, 123), and a "More" key that opens Rockbox's own full keyboard.
 *
 * bk_input() takes the same arguments as Rockbox's kbd_input():
 *   text   the initial text, replaced by the typed text when 0 is returned;
 *          left unchanged when Menu is pressed (-1 returned)
 *   size   bytes in text, including its terminating NUL
 *   title  the heading, or NULL for none
 *
 * Controls: wheel moves one key per click, Center types the chosen key
 * (holding it never finishes), Play/Pause changes the set, Next finishes
 * (returns 0), Previous deletes one (held, clears the text), Menu leaves
 * without a change (returns -1). Every set has its own space key. The last
 * key of "123" is More: it opens Rockbox's own keyboard with the text so far,
 * and finishes with its text when that keyboard is accepted.
 *
 * Only Rockbox's own API is used: the current theme's foreground and
 * background colours, the UI font (or the built-in fixed font if the theme's
 * font is too wide for eight keys a row), and the standard keyboard button
 * map (CONTEXT_KEYBOARD). No colour or font of our own. */

#ifndef RB_BETTER_KEYBOARD_H
#define RB_BETTER_KEYBOARD_H

int bk_input(char *text, int size, const char *title);

#endif /* RB_BETTER_KEYBOARD_H */
