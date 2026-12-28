/* SPDX-License-Identifier: GPL-3.0-only */

/* The iPod's Search tray for a canvas screen: a field and a strip of letters, the
 * wheel moves a lens along the strip one key per step, Select types.
 *
 * A search page (KB_FIND) gets the tray exactly as the iPod's own Search has it:
 * capitals on the strip, small letters in the field, Next types a space, Previous
 * deletes, Menu puts the tray away. Play/Pause changes ABC to 123 (digits then
 * every sign) and back, and the space key follows the characters in both sets.
 *
 * The OS has no text-entry screen an extension can open, and a password must
 * not have to travel through a host-drawn screen, so an extension that needs
 * text (a Wi-Fi password, a search) puts one of these on a canvas:
 *
 *     static struct kb kb;
 *     draw:   kb_draw(&kb, width, height);
 *     input:  r = kb_input(&kb, input);  KB_DONE -> use kb.text, then kb_wipe
 *
 * Elsewhere, the buttons match the iPod's own keyboard and Better Keyboard:
 * the wheel moves the lens, Select types the highlighted key, Play/Pause
 * switches the character set (abc, ABC, 123), Previous deletes (a long
 * Previous clears the field), Next types a space, Select on the on-screen
 * Done key finishes, and Menu/Back dismisses the tray to show the caller's
 * toolbar (KB_MENU). While the keyboard is open every one of these presses is
 * consumed, so Previous, Next and Play/Pause never reach media playback. The on-screen
 * strip keeps the lowercase words space, delete and Done after the characters,
 * exactly as Iridium's tray and the RepriseOS Better Keyboard extension do.
 *
 * Only printable ASCII is typed: a WPA passphrase is 8-63 printable ASCII
 * characters, and the OS's fonts have every glyph of that range.
 *
 * Define KEYBOARD_HOST_TEST to build the model without the drawing part,
 * which needs the RVX core. kb_input only reads rv_input, so host tests can
 * still exercise the button map. */

#ifndef KEYBOARD_H
#define KEYBOARD_H
#include <stdint.h>

/* The longest text a field holds: a WPA passphrase's maximum. */
#define KB_MAX 63

/* The tray's pop-up: it rises from the bottom edge in eight frames, 240 ms in
 * all, eased out as the iPod's Search tray opens. */
#define KB_ANIM_FRAMES 8
#define KB_ANIM_STEP 30 /* milliseconds between frames */

/* What the text is for. */
enum kb_kind {
    KB_PLAIN,  /* anything, such as a name */
    KB_SECRET, /* a password: '*' for every character but the newest */
    KB_FIND,   /* what a search page looks for */
};

/* The three sets of characters, as Iridium's iridium-charset.h and the
 * Better Keyboard extension for RepriseOS: abc, ABC, 123 (digits then every
 * sign).  A search has only ABC and 123: it starts on ABC (KB_UPPER). */
enum kb_page { KB_LOWER, KB_UPPER, KB_DIGITS, KB_PAGE_COUNT };

/* The keys after a page's characters, in wheel order. */
enum kb_special {
    KB_SPACE,  /* inserts a space, the "space" key */
    KB_DELETE, /* deletes the last character, as Previous */
    KB_ENTER,  /* confirms and finishes, as Next */
    KB_SPECIAL_COUNT,
};

/* What an action did, for the caller to redraw or finish. */
enum kb_result {
    KB_IGNORED = -1, /* not the keyboard's input: let the system have it */
    KB_UNCHANGED = 0,
    KB_CHANGED = 1,
    KB_DONE = 2,
    KB_MENU = 3, /* Menu/Back: dismiss the tray and show the caller's toolbar */
};

/* One field and its keyboard. `text` is NUL-terminated and `len` long. */
struct kb {
    char text[KB_MAX + 1];
    uint8_t len;
    uint8_t page;   /* enum kb_page; a search starts on KB_UPPER (ABC) */
    uint8_t kind;          /* enum kb_kind */
    uint8_t reveal;        /* 1 while the newest character may still show */
    uint8_t confirm_armed; /* 1 after Next or Enter press, fires KB_DONE on release */
    uint16_t key;          /* the highlighted key */
    int16_t scroll;        /* how far the strip has moved left; drawing sets it */
    uint8_t appear;        /* frames of the pop-up still to show */
    uint8_t leave;         /* frames of the slide-away still to show */
    void (*left)(void *);  /* called when the slide-away finishes */
    void *left_arg;
    uint8_t dark;          /* the cursor blinks: 1 while it is not to be seen */
    void *owner;           /* the extension, from kb_show to kb_hide */
    struct rv_timer *blink, *strip, *rise, *fall;
};

struct rv_input;

/* Empty field, first page, first key highlighted. The tray pops up, but that of a
 * search page comes with its page, as the iPod's does. */
void kb_reset(struct kb *k, enum kb_kind kind);

/* Overwrite the typed text, for after the caller has used it: a password
 * should not stay in memory longer than the join that needed it. */
void kb_wipe(struct kb *k);

/* How many keys the current page has, characters and specials together. */
uint32_t kb_key_count(const struct kb *k);

/* How many of those are characters (the specials follow them). */
uint32_t kb_char_count(const struct kb *k);

/* The label of key `key` on the current page: a one-character string kept in
 * `buf` for a character, a word for a special. */
const char *kb_key_label(const struct kb *k, uint32_t key, char buf[2]);

/* Move the highlight by `delta` keys, stopping at the first and last key as a
 * list does. KB_CHANGED when it moved. */
int kb_wheel(struct kb *k, int delta);

/* Select on the highlighted key: type it, insert a space, delete or finish. */
int kb_press(struct kb *k);

/* Play/Pause: open the next character set, at its first key, as Iridium's
 * text entry does. */
int kb_next_page(struct kb *k);

/* The button shortcuts and the specials' actions. */
int kb_type(struct kb *k, char c);
int kb_delete(struct kb *k);
int kb_clear(struct kb *k);

/* The field as it is shown: the text, or '*' for all but the newest character
 * of a secret field. Always NUL-terminated within `capacity`. */
void kb_display(const struct kb *k, char *out, uint32_t capacity);

/* Apply one input: wheel, center press (including the Done key), Previous
 * (delete, long clears), Next (space) and Play/Pause (switch set) are consumed.
 * Menu/Back on a text field returns KB_MENU; on a search field it is KB_IGNORED
 * so the system can close the screen. KB_DONE for the Done key, otherwise
 * whether the canvas needs a redraw. A release is reported as KB_UNCHANGED
 * (consumed): its press went to this screen. */
int kb_input(struct kb *k, const struct rv_input *input);

/* Slide the tray away in KB_ANIM_FRAMES frames, then call done(arg) on the UI
 * task. The caller usually opens a toolbar or pops the screen from done. */
void kb_leave(struct kb *k, void (*done)(void *), void *arg);

#ifndef KEYBOARD_HOST_TEST
#include "rv_api.h"

/* What is asked for, at the top of the canvas: `title` in bold, `line` in grey below
 * it, a hairline. `line` may hold the button tokens {BACK}, {OK}, {WHEEL}, {PREV},
 * {NEXT} and {PLAY}; they draw as solar glyphs in the same grey. */
void kb_head(const char *title, const char *line, int width);

/* The tray is on the screen from kb_show to kb_hide: it pops up, when kb_reset said so
 * or after kb_appear, and its cursor blinks. */
void kb_appear(struct kb *k);
void kb_show(struct kb *k, rv_extension_handle self);
void kb_hide(struct kb *k);

/* The strip of letters, where it was drawn last: rv_ui_invalidate needs no more than
 * this when the lens has moved. */
const struct rv_rect *kb_strip(void);

/* Draw the tray over the bottom of the canvas being drawn: the field left, the keys
 * right. A secret field is wider, because it has to be read back. */
void kb_draw(struct kb *k, int width, int height);

/* Draw only the glossy tray at the bottom, without the centered hint lines,
 * so live search results can sit cleanly above the keyboard tray. */
void kb_draw_tray(struct kb *k, int width, int height);
#endif

#endif
