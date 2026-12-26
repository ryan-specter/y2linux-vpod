/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Better Keyboard for Rockbox: the tray, the sets and the input loop.
 * See better_keyboard.h. The sets (abc, ABC, 123) are the RepriseOS
 * extension's own sets.c, compiled in unchanged. */

#include "rb_api.h"
#include "better_keyboard.h"
#include "sets.h"

#define BK_SCREEN_W   320
#define BK_SCREEN_H   240
#define BK_COLS       8            /* a power of two: row = i >> 3, col = i & 7 */
#define BK_CELL_W     (BK_SCREEN_W >> 3)
#define BK_TEXT_MAX   512          /* working buffer in .bss */
#define BK_HOLD_TICKS 60           /* Center held 0.6 s means Done */
#define BK_POLL_TICKS 10
#define BK_REPEAT_TICKS 30         /* a second Previous this soon is a hold */

/* One working copy of the text, so Menu leaves the caller's buffer alone. */
static char bk_work[BK_TEXT_MAX];

static unsigned int bk_len(const char *s)
{
    unsigned int n = 0;

    while (s && s[n])
        n++;
    return n;
}

static void bk_copy(char *dst, unsigned int cap, const char *src)
{
    unsigned int i = 0;

    while (src && src[i] && i + 1u < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static void bk_append(char *dst, unsigned int *len, unsigned int cap, char c)
{
    if (*len + 1u < cap) {
        dst[*len] = c;
        dst[*len + 1u] = 0;
        (*len)++;
    }
}

static void bk_backspace(char *dst, unsigned int *len)
{
    if (*len > 0) {
        (*len)--;
        dst[*len] = 0;
    }
}

/* The number of keys in a set: the set's characters and its actions, plus
 * More at the end of the "123" set. */
static unsigned int bk_keys(unsigned int set)
{
    unsigned int n = set_keys(KEYBOARD_TEXT, set);

    if (set + 1u == set_count(KEYBOARD_TEXT))
        n++;                        /* More */
    return n;
}

static int bk_is_more(unsigned int set, unsigned int sel)
{
    return set + 1u == set_count(KEYBOARD_TEXT) &&
           sel == set_keys(KEYBOARD_TEXT, set);
}

/* What a key shows: one character, or the wide keys' lowercase words. */
static void bk_label(unsigned int set, unsigned int key, char *out,
                     unsigned int cap)
{
    unsigned int code;

    if (bk_is_more(set, key)) {
        bk_copy(out, cap, "More");
        return;
    }
    code = set_key(KEYBOARD_TEXT, set, key);
    if (code >= KEY_OWN) {
        out[0] = (char)(code - KEY_OWN);
        out[1] = 0;
        return;
    }
    if (code == KEY_SPACE)
        bk_copy(out, cap, "space");
    else if (code == KEY_DELETE)
        bk_copy(out, cap, "delete");
    else if (code == KEY_DONE)
        bk_copy(out, cap, "Done");
    else
        out[0] = 0;
}

/* Pick a font that fits eight keys a row and six rows on the 320x240 panel.
 * The theme's UI font is used whenever it fits; a very large theme font falls
 * back to Rockbox's built-in fixed font so no label is cut off. */
static void bk_fit_font(unsigned int keys)
{
    int w = 0, h = 0;
    unsigned int rows = (keys + BK_COLS - 1u) >> 3;
    int max_w = 0;
    char label[16];
    unsigned int i;

    rb->lcd_getstringsize((const unsigned char *)"delete", &w, &h);
    max_w = w;
    for (i = 0; i < keys; i++) {
        bk_label(set_count(KEYBOARD_TEXT) - 1u, i, label, sizeof label);
        rb->lcd_getstringsize((const unsigned char *)label, &w, &h);
        if (w > max_w)
            max_w = w;
    }
    if (max_w > BK_CELL_W - 2 || (h + 4) * (int)rows + 40 > BK_SCREEN_H)
        rb->lcd_setfont(RB_FONT_SYSFIXED);
}

static void bk_draw(const char *title, const char *text, unsigned int set,
                    unsigned int sel, unsigned int keys)
{
    unsigned fg = rb->lcd_get_foreground();
    unsigned bg = rb->lcd_get_background();
    int w = 0, h = 0, fh, top, row_h, x, y;
    unsigned int i;

    rb->lcd_clear_display();

    rb->lcd_getstringsize((const unsigned char *)"M", &w, &h);
    fh = h > 0 ? h : 8;

    /* Heading. */
    rb->lcd_getstringsize((const unsigned char *)title, &w, &h);
    x = (BK_SCREEN_W - w) >> 1;
    if (x < 0)
        x = 0;
    rb->lcd_putsxy(x, 2, (const unsigned char *)title);

    /* The text so far, ending in a cursor. Show its tail if it is too wide. */
    y = 2 + fh + 2;
    {
        unsigned int len = bk_len(text), start = 0;

        rb->lcd_getstringsize((const unsigned char *)text, &w, &h);
        while (w + 6 > BK_SCREEN_W - 12 && start < len) {
            start++;
            rb->lcd_getstringsize((const unsigned char *)(text + start), &w, &h);
        }
        rb->lcd_putsxy(6, y, (const unsigned char *)(text + start));
        x = 6 + w + 1;
        if (x < BK_SCREEN_W - 4)
            rb->lcd_putsxy(x, y, (const unsigned char *)"_");
    }

    top = y + fh + 6;
    row_h = fh + 4;

    for (i = 0; i < keys; i++) {
        char label[16];
        unsigned int row = i >> 3, col = i & 7u;

        bk_label(set, i, label, sizeof label);
        rb->lcd_getstringsize((const unsigned char *)label, &w, &h);
        x = (int)col * BK_CELL_W + ((BK_CELL_W - w) >> 1);
        y = top + (int)row * row_h + 1;
        if (i == sel) {
            /* The theme's own selection: its ink as the bar, its ground for
             * the letter. */
            rb->lcd_set_foreground(fg);
            rb->lcd_fillrect((int)col * BK_CELL_W + 1, top + (int)row * row_h,
                             BK_CELL_W - 2, row_h - 2);
            rb->lcd_set_foreground(bg);
            rb->lcd_putsxy(x, y, (const unsigned char *)label);
            rb->lcd_set_foreground(fg);
        } else {
            rb->lcd_putsxy(x, y, (const unsigned char *)label);
        }
    }

    /* Bottom line: the set's name and what Play and Menu do. */
    {
        const char *name = set_name(KEYBOARD_TEXT, set);
        char hint[48];

        rb->lcd_putsxy(6, BK_SCREEN_H - fh - 2, (const unsigned char *)name);
        bk_copy(hint, sizeof hint, "Play: set  Menu: back");
        rb->lcd_getstringsize((const unsigned char *)hint, &w, &h);
        x = BK_SCREEN_W - 6 - w;
        if (x < 0)
            x = 0;
        rb->lcd_putsxy(x, BK_SCREEN_H - fh - 2, (const unsigned char *)hint);
    }

    rb->lcd_update();
}

int bk_input(char *text, int size, const char *title)
{
    unsigned int cap, len, set = 0, sel = 0, keys;
    int done = 0, ret = -1, pending = 0;

    if (!text || size <= 0)
        return -1;
    cap = (unsigned int)size - 1u;
    if (cap > BK_TEXT_MAX - 1u)
        cap = BK_TEXT_MAX - 1u;
    bk_copy(bk_work, cap + 1u, text);
    len = bk_len(bk_work);
    if (!title)
        title = "Better Keyboard";

    while (!done) {
        int action;

        keys = bk_keys(set);
        if (sel >= keys)
            sel = keys - 1u;
        bk_fit_font(keys);
        bk_draw(title, bk_work, set, sel, keys);

        action = pending;
        pending = 0;
        if (!action)
            action = rb->get_action(RB_CONTEXT_KEYBOARD, RB_HZ / 2);

        switch (action) {
        case RB_ACTION_KBD_UP:
            if (sel > 0)
                sel--;
            break;
        case RB_ACTION_KBD_DOWN:
            if (sel + 1u < keys)
                sel++;
            break;
        case RB_ACTION_KBD_RIGHT:
            bk_append(bk_work, &len, cap + 1u, ' ');
            break;
        case RB_ACTION_KBD_LEFT: {
            /* One press deletes one character. Held, the next repeat comes
             * quickly and clears the whole text. */
            int next;

            bk_backspace(bk_work, &len);
            next = rb->get_action(RB_CONTEXT_KEYBOARD, BK_REPEAT_TICKS);
            if (next == RB_ACTION_KBD_LEFT)
                len = 0, bk_work[0] = 0;
            else if (next)
                pending = next;
            break;
        }
        case RB_ACTION_KBD_DONE:
            /* Play/Pause: next set, starting at its first key. */
            set++;
            if (set >= set_count(KEYBOARD_TEXT))
                set = 0;
            sel = 0;
            break;
        case RB_ACTION_KBD_ABORT:
            /* Menu: leave without a change. */
            done = 1;
            ret = -1;
            break;
        case RB_ACTION_KBD_SELECT: {
            /* Center: wait for its release to tell a short press from a hold.
             * The release is ACTION_KBD_MORSE_SELECT (Select|Release in
             * Rockbox's keyboard map), whatever the Morse setting is. */
            int waited = 0, released = 0;

            while (waited < BK_HOLD_TICKS) {
                int a = rb->get_action(RB_CONTEXT_KEYBOARD, BK_POLL_TICKS);
                if (a == RB_ACTION_KBD_MORSE_SELECT || a == RB_ACTION_KBD_SELECT) {
                    released = 1;
                    break;
                }
                if (a == 0) {
                    waited += BK_POLL_TICKS;
                    continue;
                }
                /* Another button while Select is down: keep it for later. */
                if (a != RB_ACTION_NONE)
                    pending = a;
            }
            if (!released) {
                /* Held Center means Done. Consume the release so it does not
                 * look like a new press on the next loop. */
                int i;

                for (i = 0; i < 10; i++) {
                    int a = rb->get_action(RB_CONTEXT_KEYBOARD, BK_POLL_TICKS);
                    if (a == RB_ACTION_KBD_MORSE_SELECT || a == RB_ACTION_KBD_SELECT)
                        break;
                }
                done = 1;
                ret = 0;
                break;
            }
            if (bk_is_more(set, sel)) {
                /* The whole of Rockbox's own keyboard, with the text so far. */
                if (rb->kbd_input(bk_work, (int)(cap + 1u), NULL) == 0) {
                    done = 1;
                    ret = 0;
                }
                break;
            }
            {
                unsigned int code = set_key(KEYBOARD_TEXT, set, sel);
                if (code >= KEY_OWN)
                    bk_append(bk_work, &len, cap + 1u,
                              (char)(code - KEY_OWN));
                else if (code == KEY_SPACE)
                    bk_append(bk_work, &len, cap + 1u, ' ');
                else if (code == KEY_DELETE)
                    bk_backspace(bk_work, &len);
                else if (code == KEY_DONE) {
                    done = 1;
                    ret = 0;
                }
            }
            break;
        }
        default:
            break;
        }
    }

    if (ret == 0)
        bk_copy(text, cap + 1u, bk_work);
    return ret;
}

/* The add-on: try the keyboard on a small text and show what was typed.
 * Other plugins link this file with RB_BETTER_KEYBOARD_LIBRARY so bk_input()
 * is their only entry point and this plugin_start is not duplicated. */
#ifndef RB_BETTER_KEYBOARD_LIBRARY
enum rb_plugin_status plugin_start(const void *parameter)
{
    char text[64];

    (void)parameter;
    text[0] = 0;
    if (bk_input(text, (int)sizeof text, "Better Keyboard") == 0)
        rb->splashf(RB_HZ * 3, "Typed: %s", text);
    return RB_PLUGIN_OK;
}
#endif
