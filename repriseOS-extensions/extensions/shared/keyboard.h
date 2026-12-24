/* SPDX-License-Identifier: GPL-3.0-only */

/* The iPod's Search tray for a canvas screen: a field and a strip of letters, the
 * wheel moves a lens along the strip one key per step, Select types.
 *
 * The OS has no text-entry screen an extension can open, and a password must
 * not have to travel through a host-drawn screen, so an extension that needs
 * text (a Wi-Fi password, a search) puts one of these on a canvas:
 *
 *     static struct kb kb;
 *     draw:   kb_draw(&kb, width, height);
 *     input:  r = kb_input(&kb, input);  KB_DONE -> use kb.text, then kb_wipe
 *
 * The same buttons as Iridium's text entry: the wheel moves the lens, Select
 * types the highlighted key, Play/Pause switches the character set (abc, ABC,
 * 123, #+=), Previous deletes (a long Previous clears the field), Next
 * confirms, and Menu goes back to the system, which closes the screen (the
 * caller treats that as Cancel). While the keyboard is open every one of these
 * presses is consumed, so Previous, Next and Play/Pause never reach media
 * playback. The on-screen strip keeps a Space key for spaces, a Delete key and
 * a Done (return) key after the characters.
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

/* The four pages of characters, as Iridium's iridium-charset.h. */
enum kb_page { KB_LOWER, KB_UPPER, KB_DIGITS, KB_SYMBOLS, KB_PAGE_COUNT };

/* The keys after a page's characters, in wheel order. */
enum kb_special {
    KB_SPACE,  /* inserts a space, as Iridium's on-screen SPC key */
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
};

/* One field and its keyboard. `text` is NUL-terminated and `len` long. */
struct kb {
    char text[KB_MAX + 1];
    uint8_t len;
    uint8_t page;   /* enum kb_page */
    uint8_t secret;        /* show '*' for every character but the newest */
    uint8_t reveal;        /* 1 while the newest character may still show */
    uint8_t confirm_armed; /* 1 after Next or Enter press, fires KB_DONE on release */
    uint16_t key;          /* the highlighted key */
    uint16_t first;        /* the first key on the strip; kb_draw moves it */
    uint8_t appear;        /* frames of the pop-up still to show */
};

struct rv_input;

/* Empty field, lower-case page, first key highlighted. A secret field shows
 * its characters as '*', the last one typed excepted until the next action. */
void kb_reset(struct kb *k, int secret);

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

/* Start the pop-up from the bottom edge again (kb_reset does this too). */
void kb_appear(struct kb *k);

/* 1 while the pop-up still has frames to show. The caller keeps a repeating
 * timer of KB_ANIM_STEP ms that calls kb_anim_advance and redraws. */
int kb_animating(const struct kb *k);
void kb_anim_advance(struct kb *k);

/* Apply one input: wheel, center press, Previous (delete, long clears), Next
 * (confirm) and Play/Pause (switch set) are consumed. KB_IGNORED for Menu and
 * anything else the system should handle, KB_DONE for Done or Next, otherwise
 * whether the canvas needs a redraw. A release is reported as KB_UNCHANGED
 * (consumed): its press went to this screen. */
int kb_input(struct kb *k, const struct rv_input *input);

#ifndef KEYBOARD_HOST_TEST
#include "rv_api.h"

/* The magnifier the Search page shows on its first row. */
#define KB_TILE_SEARCH 0x0dad0728u

/* The Search page's first row at the top of the canvas: a 55 x 55 picture of the
 * firmware (0 for none), `title` in bold, `line` in grey below it, a hairline.
 * `line` may hold the button tokens {BACK}, {OK}, {WHEEL}, {PREV}, {NEXT} and
 * {PLAY}; they draw as solar glyphs in the same grey. */
void kb_head(uint32_t tile, const char *title, const char *line, int width);

/* Draw the tray over the bottom of the canvas being drawn: the field left, the keys
 * right. A secret field is wider, because it has to be read back. */
void kb_draw(struct kb *k, int width, int height);

/* Draw only the glossy tray at the bottom, without the centered hint lines,
 * so live search results can sit cleanly above the keyboard tray. */
void kb_draw_tray(struct kb *k, int width, int height);
#endif

#endif
