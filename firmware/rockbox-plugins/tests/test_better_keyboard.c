/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Host tests for better_keyboard.c: the sets, the tray, every control and the
 * More key. Mocks the Rockbox 4.0 plugin API table (theme colours, font
 * measurement, drawing, the action queue and kbd_input). */

#include "rb_api.h"
#include "../better_keyboard.h"
#include "sets.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail_count;

#define check(c, name) do { if (!(c)) { fprintf(stderr, "FAIL: %s (line %d)\n", name, __LINE__); fail_count++; } } while (0)

/* ---------- drawn output ---------- */

static unsigned cur_fg = 0x00123456u, cur_bg = 0x00abcdefu;
static int fg_swaps;         /* selected key: text drawn in the background colour */
static int fill_calls;
static int font_calls;
static int int_font = RB_FONT_UI;
static int char_w = 6;
static int last_context = -1;
static int poll_calls;

static char frame_strings[160][80];
static int frame_string_count;
static char all_strings[2000][40];
static int all_string_count;

static void note_string(const char *s)
{
    int i;

    for (i = 0; i < all_string_count; i++)
        if (!strcmp(all_strings[i], s))
            return;
    if (all_string_count < 2000) {
        strncpy(all_strings[all_string_count], s, 39);
        all_strings[all_string_count][39] = 0;
        all_string_count++;
    }
}

static int seen_string(const char *s)
{
    int i;

    for (i = 0; i < all_string_count; i++)
        if (!strcmp(all_strings[i], s))
            return 1;
    return 0;
}

static void frame_reset(void)
{
    frame_string_count = 0;
    fg_swaps = fill_calls = 0;
}

static void mock_clear_display(void) { frame_reset(); }
static void mock_update(void) {}

static int mock_getstringsize(const unsigned char *s, int *w, int *h)
{
    *w = (int)strlen((const char *)s) * char_w;
    *h = 10;
    return 0;
}

static void mock_putsxy(int x, int y, const unsigned char *s)
{
    (void)x;
    (void)y;
    note_string((const char *)s);
    if (frame_string_count < 160) {
        strncpy(frame_strings[frame_string_count], (const char *)s, 79);
        frame_strings[frame_string_count][79] = 0;
        frame_string_count++;
    }
    if (cur_fg == cur_bg)
        fg_swaps++;
}

static void mock_fillrect(int x, int y, int w, int h)
{
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    fill_calls++;
}

static void mock_set_fg(unsigned c) { cur_fg = c; }
static unsigned mock_get_fg(void) { return cur_fg; }
static unsigned mock_get_bg(void) { return cur_bg; }
static void mock_setfont(int f) { font_calls++; int_font = f; }

/* ---------- action queue ---------- */

#define MAX_ACTIONS 512
static int actions[MAX_ACTIONS];
static int action_head, action_tail;

static void queue_reset(void) { action_head = action_tail = 0; poll_calls = 0; }
static void queue_push(int a)
{
    if (action_tail < MAX_ACTIONS)
        actions[action_tail++] = a;
}
static void queue_push_n(int a, int n)
{
    while (n-- > 0)
        queue_push(a);
}

static int mock_get_action(int context, int timeout)
{
    last_context = context;
    (void)timeout;
    poll_calls++;
    if (action_head < action_tail)
        return actions[action_head++];
    return RB_ACTION_NONE;
}

/* ---------- More: Rockbox's own keyboard ---------- */

static int more_calls;
static int more_result = 0;
static const char *more_new_text = "";

static int mock_kbd_input(char *buffer, int buflen, unsigned short *kbd)
{
    (void)buflen;
    (void)kbd;
    more_calls++;
    if (more_result == 0) {
        strncpy(buffer, more_new_text, (size_t)buflen - 1);
        buffer[buflen - 1] = 0;
    }
    return more_result;
}

/* ---------- splash ---------- */

static char last_splash[120];
static void mock_splashf(int ticks, const char *fmt, ...)
{
    va_list ap;
    (void)ticks;
    va_start(ap, fmt);
    vsnprintf(last_splash, sizeof last_splash, fmt, ap);
    va_end(ap);
}

static long mock_default_event_handler(long event) { (void)event; return 0; }

static struct rb_plugin_api api;
const struct rb_plugin_api *rb = &api;

static void setup(void)
{
    static const struct rb_plugin_api zero;
    api = zero;
    api.lcd_clear_display = mock_clear_display;
    api.lcd_update = mock_update;
    api.lcd_getstringsize = mock_getstringsize;
    api.lcd_putsxy = mock_putsxy;
    api.lcd_fillrect = mock_fillrect;
    api.lcd_set_foreground = mock_set_fg;
    api.lcd_get_foreground = mock_get_fg;
    api.lcd_get_background = mock_get_bg;
    api.lcd_setfont = mock_setfont;
    api.get_action = mock_get_action;
    api.kbd_input = mock_kbd_input;
    api.splashf = mock_splashf;
    api.default_event_handler = mock_default_event_handler;
    cur_fg = 0x00123456u;
    cur_bg = 0x00abcdefu;
    int_font = RB_FONT_UI;
    char_w = 6;
    font_calls = 0;
    all_string_count = 0;
    more_calls = 0;
    last_splash[0] = 0;
    queue_reset();
}

/* Type the character at key `index` of `set` (0 abc, 1 ABC, 2 123). */
static void type_key(int set, int index)
{
    int s;

    for (s = 0; s < set; s++)
        queue_push(RB_ACTION_KBD_DONE);       /* Play: next set */
    queue_push_n(RB_ACTION_KBD_DOWN, index);
    queue_push(RB_ACTION_KBD_SELECT);
    queue_push(RB_ACTION_KBD_MORSE_SELECT);
}

/* Finish with Next, which dismisses the keyboard without typing a space. */
static void finish_next(void)
{
    queue_push(RB_ACTION_KBD_RIGHT);
}

static void test_controls(void)
{
    char text[64];
    int rc;

    /* First draw: title, the text line, the abc keys and the wide keys. */
    setup();
    strcpy(text, "");
    queue_push(RB_ACTION_KBD_DOWN);
    queue_push(RB_ACTION_KBD_DOWN);
    queue_push(RB_ACTION_KBD_SELECT);
    queue_push(RB_ACTION_KBD_MORSE_SELECT);
    finish_next();
    rc = bk_input(text, (int)sizeof text, "Search");
    check(rc == 0, "typing a letter then Next returns 0");
    check(!strcmp(text, "c"), "two clicks of the wheel then Center types c");
    check(seen_string("Search"), "title is drawn");
    check(seen_string("space") && !seen_string("SPACE"), "the wide key reads space in small letters");
    check(seen_string("delete") && !seen_string("DELETE"), "the delete key reads delete in small letters");
    check(seen_string("Done") && !seen_string("DONE"), "the done key reads Done");
    check(seen_string("abc"), "the abc set name is shown");
    check(seen_string("Play: set  Menu: back"), "the hint is shown");
    check(fill_calls > 0, "the selected key has a filled background");
    check(fg_swaps > 0, "the selected key's label is drawn in the theme background colour");
    check(last_context == RB_CONTEXT_KEYBOARD, "actions come from the keyboard context");
    check(int_font == RB_FONT_UI, "a normal theme font is kept");

    /* Play/Pause changes the set, and each set types its first character. */
    setup();
    strcpy(text, "");
    type_key(1, 0);                 /* ABC, first key = A */
    finish_next();
    rc = bk_input(text, (int)sizeof text, "T");
    check(rc == 0 && !strcmp(text, "A"), "Play then Center types A from ABC");
    check(seen_string("ABC"), "the ABC set name is shown");
    check(!seen_string("123") && !seen_string("More"), "123 and More are not drawn before the 123 set");

    setup();
    strcpy(text, "");
    type_key(2, 0);                 /* 123, first key = 1 */
    finish_next();
    rc = bk_input(text, (int)sizeof text, "T");
    check(rc == 0 && !strcmp(text, "1"), "two Plays then Center types 1 from 123");
    check(seen_string("123") && seen_string("More"), "123 and More are drawn in the 123 set");
    check(seen_string("$") && seen_string("@") && seen_string("!") &&
          seen_string("[") && seen_string("#") && seen_string("="),
          "the 123 set shows its signs");

    /* Next finishes without adding a space; Previous deletes; held Previous clears. */
    setup();
    strcpy(text, "ab");
    queue_push(RB_ACTION_KBD_RIGHT);
    rc = bk_input(text, (int)sizeof text, "T");
    check(rc == 0 && !strcmp(text, "ab"), "Next finishes without adding a space");

    setup();
    strcpy(text, "abc");
    queue_push(RB_ACTION_KBD_LEFT);
    finish_next();
    rc = bk_input(text, (int)sizeof text, "T");
    check(rc == 0 && !strcmp(text, "ab"), "Previous deletes one character");

    setup();
    strcpy(text, "abcdef");
    queue_push(RB_ACTION_KBD_LEFT);
    queue_push(RB_ACTION_KBD_LEFT);     /* the quick repeat of a hold */
    finish_next();
    rc = bk_input(text, (int)sizeof text, "T");
    check(rc == 0 && !strcmp(text, ""), "held Previous clears the text");

    /* Menu leaves without a change. */
    setup();
    strcpy(text, "keep me");
    queue_push(RB_ACTION_KBD_DOWN);
    queue_push(RB_ACTION_KBD_SELECT);
    queue_push(RB_ACTION_KBD_MORSE_SELECT); /* types a character... */
    queue_push(RB_ACTION_KBD_ABORT);         /* ...then Menu leaves */
    rc = bk_input(text, (int)sizeof text, "T");
    check(rc == -1, "Menu returns -1");
    check(!strcmp(text, "keep me"), "Menu leaves the caller's text unchanged");

    /* Holding Center never finishes: its release types the key once. */
    setup();
    strcpy(text, "x");
    queue_push(RB_ACTION_KBD_SELECT);
    queue_push_n(RB_ACTION_NONE, 80);   /* held for many ticks */
    queue_push(RB_ACTION_KBD_MORSE_SELECT);
    finish_next();
    rc = bk_input(text, (int)sizeof text, "T");
    check(rc == 0 && !strcmp(text, "xa"),
          "held Center types once on release and does not finish");
    check(poll_calls >= 80, "held Center waited for its release");

    /* The selection stops at both ends of a set. */
    setup();
    queue_reset();
    strcpy(text, "a");
    queue_push(RB_ACTION_KBD_UP);           /* already at the first key */
    queue_push(RB_ACTION_KBD_SELECT);
    queue_push(RB_ACTION_KBD_MORSE_SELECT);
    finish_next();
    rc = bk_input(text, (int)sizeof text, "T");
    check(rc == 0 && !strcmp(text, "aa"), "Previous above the first key stays on it");

    setup();
    queue_reset();
    strcpy(text, "a");
    queue_push_n(RB_ACTION_KBD_DOWN, 40);   /* past the last key (Done) */
    queue_push(RB_ACTION_KBD_SELECT);
    queue_push(RB_ACTION_KBD_MORSE_SELECT);
    rc = bk_input(text, (int)sizeof text, "T");
    check(rc == 0 && !strcmp(text, "a"), "the selection stops at Done at the end of abc");
}

static void test_more(void)
{
    char text[64];
    int rc;

    /* More is the last key of 123: 42 signs + space, delete, Done = 45 keys. */
    check(set_keys(KEYBOARD_TEXT, 2) == 45, "123 has 42 signs and 3 wide keys");
    setup();
    strcpy(text, "ab");
    queue_push(RB_ACTION_KBD_DONE);     /* ABC */
    queue_push(RB_ACTION_KBD_DONE);     /* 123 */
    queue_push_n(RB_ACTION_KBD_DOWN, (int)set_keys(KEYBOARD_TEXT, 2)); /* to More */
    queue_push(RB_ACTION_KBD_SELECT);
    queue_push(RB_ACTION_KBD_MORSE_SELECT);
    more_result = 0;
    more_new_text = "ab!#";
    rc = bk_input(text, (int)sizeof text, "T");
    check(more_calls == 1, "More opens Rockbox's own keyboard once");
    check(rc == 0 && !strcmp(text, "ab!#"), "the text from Rockbox's keyboard is accepted");

    /* A cancelled Rockbox keyboard comes back to the tray with the text as it was. */
    setup();
    strcpy(text, "ab");
    queue_push(RB_ACTION_KBD_DONE);
    queue_push(RB_ACTION_KBD_DONE);
    queue_push_n(RB_ACTION_KBD_DOWN, (int)set_keys(KEYBOARD_TEXT, 2));
    queue_push(RB_ACTION_KBD_SELECT);
    queue_push(RB_ACTION_KBD_MORSE_SELECT);
    queue_push(RB_ACTION_KBD_ABORT);
    more_result = -1;
    rc = bk_input(text, (int)sizeof text, "T");
    check(more_calls == 1 && rc == -1 && !strcmp(text, "ab"),
          "a cancelled More screen returns to the tray, then Menu leaves text alone");
}

/* Every printable ASCII character can be typed with the sets. */
static char typed_char(int set, int key)
{
    uint32_t code = set_key(KEYBOARD_TEXT, set, (uint32_t)key);

    if (code >= KEY_OWN)
        return (char)(code - KEY_OWN);
    return code == KEY_SPACE ? ' ' : 0;
}

static void test_all_characters(void)
{
    int c;

    for (c = 32; c < 127; c++) {
        int set, key, n, found = -1, s, k;
        char out1[4], out2[4];
        int rc;

        for (s = 0; s < (int)set_count(KEYBOARD_TEXT) && found < 0; s++) {
            n = (int)set_keys(KEYBOARD_TEXT, s);
            for (k = 0; k < n; k++)
                if (typed_char(s, k) == (char)c) {
                    set = s;
                    key = k;
                    found = 1;
                    break;
                }
        }
        if (found < 0) {
            fprintf(stderr, "FAIL: character %d (%c) is not in any set\n", c, c);
            fail_count++;
            continue;
        }
        setup();
        strcpy(out1, "");
        type_key(set, key);
        finish_next();
        rc = bk_input(out1, (int)sizeof out1, "T");
        if (rc != 0 || strcmp(out1, (char[]){ (char)c, 0 })) {
            fprintf(stderr, "FAIL: typing character %d (%c) gave \"%s\" rc %d\n", c, c, out1, rc);
            fail_count++;
        }

        /* Next finishes instead of typing a space. */
        if (c == ' ') {
            setup();
            strcpy(out2, "ab");
            queue_push(RB_ACTION_KBD_RIGHT);
            rc = bk_input(out2, (int)sizeof out2, "T");
            check(rc == 0 && !strcmp(out2, "ab"),
                  "Next finishes without adding a space");
        }
    }
}

static void test_font_fallback(void)
{
    char text[16];

    /* A wide theme font (8 px per character) does not fit "delete" in a 40 px
     * cell, so the built-in fixed font is used. */
    setup();
    char_w = 8;
    strcpy(text, "");
    finish_next();
    check(bk_input(text, (int)sizeof text, "T") == 0, "wide font still accepts");
    check(font_calls > 0 && int_font == RB_FONT_SYSFIXED,
          "a wide theme font falls back to the built-in fixed font");
}

static void test_plugin(void)
{
    char text[16];

    /* The add-on opens the tray; one click then Center types b, then hold finishes. */
    setup();
    queue_reset();
    queue_push(RB_ACTION_KBD_DOWN);
    queue_push(RB_ACTION_KBD_SELECT);
    queue_push(RB_ACTION_KBD_MORSE_SELECT);
    finish_next();
    check(plugin_start(NULL) == RB_PLUGIN_OK, "plugin_start returns OK");
    check(!strcmp(last_splash, "Typed: b"), "the add-on shows what was typed");

    /* The buffer contract: a full buffer never overflows. */
    setup();
    memset(text, 'x', sizeof text);
    text[3] = 0;
    queue_push(RB_ACTION_KBD_RIGHT);
    check(bk_input(text, 4, "T") == 0 && strlen(text) == 3, "the size limit is respected");
}

int main(void)
{
    test_controls();
    test_more();
    test_all_characters();
    test_font_fallback();
    test_plugin();
    if (fail_count) {
        fprintf(stderr, "test_better_keyboard: %d failure(s)\n", fail_count);
        return 1;
    }
    puts("test_better_keyboard: ok");
    return 0;
}
