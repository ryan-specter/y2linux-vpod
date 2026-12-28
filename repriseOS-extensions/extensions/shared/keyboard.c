/* SPDX-License-Identifier: GPL-3.0-only */

/* The click-wheel keyboard of keyboard.h: the model (pages, keys, the field)
 * and, outside a host test, its drawing and input on a canvas screen. */

#include "keyboard.h"
#include "sets.h"
#include "rv_api.h"
#include "button-glyphs.h"
#include "ipod_page.h"
#include <stddef.h>

/* libgcc keeps its 32-bit divide helper in the same object as the 64-bit
 * divide-by-zero stub, which calls raise. This extension never divides by
 * zero; the weak stub lets the freestanding link resolve without a libc. */
__attribute__((weak)) void raise(int sig) { (void)sig; }

static uint32_t text_len(const char *s)
{
    uint32_t n = 0;

    while (s && s[n])
        n++;
    return n;
}

/* The sets come from better-keyboard/sets.c, the same table as the RepriseOS
 * Better Keyboard extension, Rockbox's plugin and Iridium's entry tray. */
static enum keyboard_kind kind_of(const struct kb *k)
{
    return k->kind == KB_FIND ? KEYBOARD_SEARCH : KEYBOARD_TEXT;
}

static uint32_t set_of(const struct kb *k)
{
    if (k->kind == KB_FIND)
        return k->page == KB_UPPER ? 0 : 1; /* ABC, then 123 */
    return k->page < KB_PAGE_COUNT ? k->page : 0;
}

static const char *chars_of(const struct kb *k)
{
    return set_characters(kind_of(k), set_of(k));
}

void kb_reset(struct kb *k, enum kb_kind kind)
{
    kb_wipe(k);
    k->page = kind == KB_FIND ? KB_UPPER : KB_LOWER;
    k->kind = (uint8_t)kind;
    k->key = 0;
    k->scroll = 0;
    k->appear = kind == KB_FIND ? 0 : KB_ANIM_FRAMES;
    k->leave = 0;
    k->left = NULL;
    k->left_arg = NULL;
    k->fall = NULL;
    k->dark = 0;
}

void kb_wipe(struct kb *k)
{
    /* volatile so the compiler cannot drop the stores as dead: the point is
     * that the bytes are gone, not that the field looks empty. */
    volatile char *p = k->text;
    uint32_t i;

    for (i = 0; i < sizeof k->text; i++)
        p[i] = 0;
    k->len = 0;
    k->reveal = 0;
    k->confirm_armed = 0;
}

uint32_t kb_char_count(const struct kb *k)
{
    return text_len(chars_of(k));
}

uint32_t kb_key_count(const struct kb *k)
{
    /* Search has only the space key after its characters (Previous deletes,
     * Next/Accept finishes); text entry has space, delete and Done. */
    return kb_char_count(k) + (k->kind == KB_FIND ? 1 : KB_SPECIAL_COUNT);
}

const char *kb_key_label(const struct kb *k, uint32_t key, char buf[2])
{
    uint32_t chars = kb_char_count(k);

    if (key < chars) {
        buf[0] = chars_of(k)[key];
        buf[1] = 0;
        return buf;
    }
    switch (set_key(kind_of(k), set_of(k), key)) {
    case KEY_SPACE: return "space";
    case KEY_DELETE: return "delete";
    case KEY_DONE: return "Done";
    default: return "";
    }
}

int kb_wheel(struct kb *k, int delta)
{
    int32_t next = (int32_t)k->key + delta;
    int32_t last = (int32_t)kb_key_count(k) - 1;

    if (next < 0)
        next = 0;
    if (next > last)
        next = last;
    k->reveal = 0;
    k->confirm_armed = 0;
    if ((uint16_t)next == k->key)
        return KB_UNCHANGED;
    k->key = (uint16_t)next;
    return KB_CHANGED;
}

int kb_type(struct kb *k, char c)
{
    if (k->len >= KB_MAX || c < 0x20 || c > 0x7e)
        return KB_UNCHANGED;
    k->text[k->len++] = c;
    k->text[k->len] = 0;
    k->reveal = 1;
    return KB_CHANGED;
}

int kb_delete(struct kb *k)
{
    k->reveal = 0;
    if (!k->len)
        return KB_UNCHANGED;
    k->text[--k->len] = 0;
    return KB_CHANGED;
}

int kb_clear(struct kb *k)
{
    int had = k->len != 0;

    kb_wipe(k);
    return had ? KB_CHANGED : KB_UNCHANGED;
}

int kb_press(struct kb *k)
{
    uint32_t chars = kb_char_count(k);

    if (k->key < chars) {
        char c = chars_of(k)[k->key];
        int r;

        if (k->kind == KB_FIND)
            return kb_type(k, c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c);
        r = kb_type(k, c);
        /* One capital, then back to abc, matching Iridium name entry. */
        if (k->page == KB_UPPER && c >= 'A' && c <= 'Z')
            k->page = KB_LOWER;
        return r;
    }
    switch (set_key(kind_of(k), set_of(k), k->key)) {
    case KEY_SPACE:
        return kb_type(k, ' ');
    case KEY_DELETE:
        return kb_delete(k);
    case KEY_DONE:
        k->reveal = 0;
        return KB_DONE;
    default:
        return KB_UNCHANGED;
    }
}

int kb_next_page(struct kb *k)
{
    if (k->kind == KB_FIND)
        k->page = k->page == KB_UPPER ? KB_DIGITS : KB_UPPER;
    else
        k->page = (uint8_t)((k->page + 1) % KB_PAGE_COUNT);
    k->key = 0;
    k->scroll = 0;
    k->reveal = 0;
    k->confirm_armed = 0;
    return KB_CHANGED;
}

/* The buttons of Iridium's text entry: Play/Pause changes the set, Previous
 * deletes (long clears), Next confirms on release. Firing KB_DONE on release
 * keeps the matching ButtonUp inside this canvas so it never leaks to media
 * playback when the caller pops or covers the screen. Only Menu goes to the
 * system, which closes the screen. */
int kb_input(struct kb *k, const struct rv_input *input)
{
    /* While the tray slides away, every event stays on this screen. */
    if (k->leave)
        return KB_UNCHANGED;
    switch (input->kind) {
    case RV_INPUT_WHEEL:
        return kb_wheel(k, page_steps(input));
    case RV_INPUT_PRESS:
        switch (input->button) {
        case RV_BUTTON_CENTER:
            if (k->kind != KB_FIND && k->key == kb_char_count(k) + KB_ENTER) {
                k->confirm_armed = 1;
                k->reveal = 0;
                return KB_UNCHANGED;
            }
            k->confirm_armed = 0;
            return kb_press(k);
        case RV_BUTTON_PREVIOUS:
            k->confirm_armed = 0;
            return kb_delete(k);
        case RV_BUTTON_NEXT:
            /* Next types a space, as Better Keyboard and the original iPod
             * keyboard do. Done is the on-screen key, or Menu/Back's toolbar. */
            k->confirm_armed = 0;
            k->reveal = 0;
            return kb_type(k, ' ');
        case RV_BUTTON_PLAY:
            return kb_next_page(k);
        case RV_BUTTON_MENU:
            return k->kind == KB_FIND ? KB_IGNORED : KB_MENU;
        default:
            return KB_IGNORED;
        }
    case RV_INPUT_LONG_PRESS:
        k->confirm_armed = 0;
        if (input->button == RV_BUTTON_PREVIOUS)
            return kb_clear(k);
        return input->button == RV_BUTTON_MENU ? KB_IGNORED : KB_UNCHANGED;
    case RV_INPUT_RELEASE:
        if (input->button == RV_BUTTON_MENU)
            return k->kind == KB_FIND ? KB_IGNORED : KB_UNCHANGED;
        if (input->button == RV_BUTTON_CENTER && k->confirm_armed) {
            k->confirm_armed = 0;
            return KB_DONE;
        }
        return KB_UNCHANGED;
    case RV_INPUT_HOLD:
        return KB_UNCHANGED;
    default:
        return KB_IGNORED;
    }
}

void kb_display(const struct kb *k, char *out, uint32_t capacity)
{
    uint32_t i;

    if (!out || !capacity)
        return;
    for (i = 0; i < k->len && i + 1 < capacity; i++) {
        int hidden = k->kind == KB_SECRET && !(k->reveal && i + 1 == k->len);
        out[i] = hidden ? '*' : k->text[i];
    }
    out[i] = 0;
}

#ifndef KEYBOARD_HOST_TEST
#include "osos-2.0.5.h"

/* The firmware's own Search tray, by picture id (osos 2.0.5): the glossy tray, the
 * white field, the dark letter strip and the blue lens over the chosen key. The
 * pictures stay in the firmware; nothing of them is copied here. */
#define PIC_TRAY_LEFT 0x0dad0175u    /* 8 x 80, shadow included */
#define PIC_TRAY_RIGHT 0x0dad0176u   /* 8 x 80 */
#define PIC_TRAY_MIDDLE 0x0dad0177u  /* 9 x 80, repeated */
#define PIC_FIELD_LEFT 0x0dad0197u   /* 10 x 26 */
#define PIC_FIELD_RIGHT 0x0dad0198u  /* 10 x 26 */
#define PIC_FIELD_MIDDLE 0x0dad0199u /* 10 x 26, repeated */
#define PIC_STRIP_LEFT 0x0dad0187u   /* 6 x 26, then its middle and right */
#define PIC_LENS_LEFT 0x0dad018au    /* 6 x 26, then its middle and right */

/* The tray's place, measured on the Search page: 280 pixels wide, the picture ends
 * with the screen, field and strip 21 below its top. */
#define TRAY_WIDTH 280
#define TRAY_UP 80
#define TRAY_INSET 21
#define TRAY_ROW 26
#define FIELD_X 7       /* from the tray's left edge */
#define FIELD_WIDTH 67  /* the Search page's field */
#define FIELD_WIDE 150  /* a password's: it has to be read back */
#define STRIP_GAP 10    /* between field and strip */
#define STRIP_END 7     /* from the strip to the tray's right edge */
#define KEY_PAD 2       /* on each side of a letter; the lens has as much again */
#define KEY_DRAWN 16    /* a key with a drawn sign */
#define KB_BLINK_MS 280 /* the cursor is seen and not seen this long */

static const void *picture(uint32_t id)
{
    return ResourceService_GetBitmap(UI_GetResourceService(), id);
}

/* A bar of three pictures: left end, repeated middle, right end. */
static void bar(int x, int y, int width, uint32_t left, uint32_t middle, uint32_t right, int cap)
{
    rv_gfx_bmap(x, y, picture(left));
    rv_gfx_bmap_tile(x + cap, y, width - 2 * cap, picture(middle));
    rv_gfx_bmap(x + width - cap, y, picture(right));
}

static void block(int x, int y, int width, int height, rv_color color)
{
    struct rv_rect r = {.x = (int16_t)x, .y = (int16_t)y,
                        .width = (int16_t)width, .height = (int16_t)height};

    rv_gfx_fill(&r, color);
}

/* The keys after the characters are a lowercase "space" label, a delete
 * arrow and a return arrow, as Iridium's tray draws them. `x` is the key's left. */
static void draw_sign(int which, int x, int y, rv_color c)
{
    int i;

    x += 3;
    for (i = 0; i < 4; i++) /* the arrow's head, pointing left */
        block(x + i, y + 13 - i, 1, 2 * i + 1, c);
    block(x + 4, y + 13, 6, 1, c);
    if (which == KB_ENTER)
        block(x + 9, y + 8, 1, 5, c);
    else
        block(x + 9, y + 10, 1, 7, c);
}

/* The label as the strip shows it: the page's own case (abc, ABC), or the
 * full lowercase word (space, delete, Done), as Iridium's tray draws it. */
static const char *strip_label(const struct kb *k, uint32_t key, char out[8])
{
    char one[2];
    const char *label = kb_key_label(k, key, one);
    int i;

    for (i = 0; i < 7 && label[i]; i++)
        out[i] = label[i];
    out[i] = 0;
    return out;
}

static int key_width(const struct kb *k, uint32_t key)
{
    char buf[8];

    if (k->kind != KB_FIND && key >= kb_char_count(k) + KB_DELETE)
        return KEY_DRAWN;
    return page_measure(PAGE_KEY, strip_label(k, key, buf)) + 2 * KEY_PAD;
}

/* One button name in written text: {BACK}, {OK}, {WHEEL}, {PREV}, {NEXT},
 * {PLAY}. Words stay text; only the printed button is drawn as its glyph. */
struct button_token { const char *text; int glyph; };
static const struct button_token button_tokens[] = {
    { "{BACK}", RV_GLYPH_BACK }, { "{OK}", RV_GLYPH_OK }, { "{WHEEL}", RV_GLYPH_WHEEL },
    { "{PREV}", RV_GLYPH_PREV }, { "{NEXT}", RV_GLYPH_NEXT }, { "{PLAY}", RV_GLYPH_PLAY },
};

static int button_token_at(const char *s, int *glyph)
{
    for (unsigned i = 0; i < sizeof button_tokens / sizeof button_tokens[0]; i++) {
        const char *t = button_tokens[i].text;
        int n = 0;
        while (t[n] && s[n] == t[n])
            n++;
        if (!t[n]) {
            *glyph = button_tokens[i].glyph;
            return n;
        }
    }
    return 0;
}

static int glyph_height(int line_h)
{
    int h = line_h > 4 ? line_h - 2 : 12;
    if (h < 10)
        h = 10;
    if (h > 14)
        h = 14;
    return h;
}

static int button_glyph_width(int glyph, int h)
{
    const struct rv_btn_glyph *g = &RV_BTN[glyph];
    return (g->w * h + g->h / 2) / g->h;
}

/* Draw one solar glyph in `ink`, batching runs of equal alpha per row. */
static void draw_button_glyph(int glyph, int x, int y, int h, rv_color ink)
{
    const struct rv_btn_glyph *g = &RV_BTN[glyph];
    int w = button_glyph_width(glyph, h);
    rv_color rgb = ink & 0x00ffffffu;

    for (int row = 0; row < h; row++) {
        const uint8_t *src = g->data + (row * g->h / h) * g->w;
        int col = 0;
        while (col < w) {
            uint8_t a = src[col * g->w / w];
            int start = col++;
            while (col < w && src[col * g->w / w] == a)
                col++;
            if (a >= 8) {
                struct rv_rect r = { (int16_t)(x + start), (int16_t)(y + row),
                                     (int16_t)(col - start), 1 };
                rv_gfx_fill(&r, rgb | ((rv_color)a << 24));
            }
        }
    }
}

static int rich_draw(int x, int y, uint8_t font, rv_color color, const char *s)
{
    char run[192];
    int n = 0, lh = rv_gfx_line_height(font), gh, gy;

    if (lh <= 0)
        lh = 14;
    gh = glyph_height(lh);
    gy = y + (lh - gh) / 2;

    while (*s) {
        int glyph, take = button_token_at(s, &glyph);
        if (take) {
            if (n) {
                run[n] = 0;
                rv_gfx_text(x, y, font, color, run);
                x += rv_gfx_measure(font, run);
                n = 0;
            }
            draw_button_glyph(glyph, x, gy, gh, color);
            x += button_glyph_width(glyph, gh) + 1;
            s += take;
        } else {
            if (n < (int)sizeof run - 1)
                run[n++] = *s;
            s++;
        }
    }
    if (n) {
        run[n] = 0;
        rv_gfx_text(x, y, font, color, run);
        x += rv_gfx_measure(font, run);
    }
    return x;
}

void kb_head(const char *title, const char *line, int width)
{
    page_text(PAGE_TITLE, 12, 10, rv_gfx_color(RV_COLOR_TEXT), title);
    rich_draw(12, 28, RV_FONT_TEXT, rv_gfx_color(RV_COLOR_DIM), line);
    block(0, 54, width, 1, rv_gfx_color(RV_COLOR_SEPARATOR));
}

static struct rv_rect strip_at, field_at;

const struct rv_rect *kb_strip(void)
{
    return &strip_at;
}

static void blink(void *arg)
{
    struct kb *k = arg;

    k->dark ^= 1;
    rv_ui_invalidate(k->owner, &field_at);
}

static void rise(void *arg)
{
    struct kb *k = arg;

    k->appear--;
    rv_ui_invalidate(k->owner, NULL);
    if (!k->appear)
        rv_timer_cancel(k->owner, &k->rise);
}

/* One frame of the tray sliding away; when it is gone, tell the caller. */
static void fall(void *arg)
{
    struct kb *k = arg;

    if (k->leave)
        k->leave--;
    rv_ui_invalidate(k->owner, NULL);
    if (k->leave)
        return;
    rv_timer_cancel(k->owner, &k->fall);
    void (*done)(void *) = k->left;
    void *done_arg = k->left_arg;
    k->left = NULL;
    k->left_arg = NULL;
    if (done)
        done(done_arg);
}

void kb_appear(struct kb *k)
{
    k->appear = KB_ANIM_FRAMES;
}

void kb_leave(struct kb *k, void (*done)(void *), void *arg)
{
    if (k->leave)
        return;
    rv_timer_cancel(k->owner, &k->rise);
    k->appear = 0;
    k->leave = KB_ANIM_FRAMES;
    k->left = done;
    k->left_arg = arg;
    k->fall = rv_timer_start(k->owner, KB_ANIM_STEP, 1, fall, k);
    if (!k->fall) {                  /* heap full: no animation, still go on */
        k->leave = 0;
        k->left = NULL;
        k->left_arg = NULL;
        if (done)
            done(arg);
    }
}

void kb_show(struct kb *k, rv_extension_handle self)
{
    kb_hide(k);
    page_letters(set_characters(KEYBOARD_TEXT, 2));
    page_letters(NULL);
    k->owner = self;
    k->dark = 0;
    k->blink = rv_timer_start(self, KB_BLINK_MS, 1, blink, k);
    if (k->appear)
        k->rise = rv_timer_start(self, KB_ANIM_STEP, 1, rise, k);
}

void kb_hide(struct kb *k)
{
    rv_timer_cancel(k->owner, &k->blink);
    rv_timer_cancel(k->owner, &k->strip);
    rv_timer_cancel(k->owner, &k->rise);
    rv_timer_cancel(k->owner, &k->fall);
    k->appear = 0;
    k->leave = 0;
    k->left = NULL;
    k->left_arg = NULL;
}

void kb_draw_tray(struct kb *k, int width, int height)
{
    const rv_color white = rv_gfx_stock_text(0xffffffffu), black = rv_gfx_stock_text(0xff000000u);
    int field_w = k->kind == KB_SECRET ? FIELD_WIDE : FIELD_WIDTH;
    int slide = 0;
    int tray = (width - TRAY_WIDTH) >> 1, y;

    /* The pop-up: the tray starts below the screen and rises to its place in
     * KB_ANIM_FRAMES frames, eased out as the Search page's tray opens. */
    if (k->leave) {
        int p = KB_ANIM_FRAMES - (int)k->leave;
        if (p < 1) p = 1;
        if (p > KB_ANIM_FRAMES) p = KB_ANIM_FRAMES;
        /* Slide away with the same eased shape, reversed. */
        slide = (TRAY_UP * p * p + (KB_ANIM_FRAMES * KB_ANIM_FRAMES) / 2) /
                (KB_ANIM_FRAMES * KB_ANIM_FRAMES);
    } else if (k->appear) {
        int t = KB_ANIM_FRAMES - (int)k->appear + 1;
        int e;
        if (t < 1) t = 1;
        if (t > KB_ANIM_FRAMES) t = KB_ANIM_FRAMES;
        e = 64 - (KB_ANIM_FRAMES - t) * (KB_ANIM_FRAMES - t); /* quad-out, x64 */
        slide = (TRAY_UP * (64 - e) + 32) / 64;
    }
    y = height - TRAY_UP + slide;
    int strip = tray + FIELD_X + field_w + STRIP_GAP, end = tray + TRAY_WIDTH - STRIP_END;
    int text_y = y + TRAY_INSET + ((TRAY_ROW - page_line_height(PAGE_KEY)) >> 1) + 1, x, w;
    char shown[KB_MAX + 1], buf[8];
    const char *visible = shown;
    uint32_t key, count = kb_key_count(k);

    bar(tray, y, TRAY_WIDTH, PIC_TRAY_LEFT, PIC_TRAY_MIDDLE, PIC_TRAY_RIGHT, 8);
    y += TRAY_INSET;

    /* The field. A long entry shows its end, where the cursor is. */
    bar(tray + FIELD_X, y, field_w, PIC_FIELD_LEFT, PIC_FIELD_MIDDLE, PIC_FIELD_RIGHT, 10);
    kb_display(k, shown, sizeof shown);
    while (*visible && page_measure(PAGE_KEY, visible) > field_w - 10)
        visible++;
    x = tray + FIELD_X + 4;
    page_text(PAGE_KEY, x, text_y, black, visible);
    x += *visible ? page_measure(PAGE_KEY, visible) : 0;
    if (!k->dark)
        block(x, y + 4, 1, 17, rv_gfx_stock_text(0xff424142u));

    /* The strip stands still while the lens walks over it, and moves by pixels when
     * the chosen key would leave it: the way the Search page does it. */
    bar(strip, y, end - strip, PIC_STRIP_LEFT, PIC_STRIP_LEFT + 1, PIC_STRIP_LEFT + 2, 6);
    field_at = (struct rv_rect){(int16_t)(tray + FIELD_X), (int16_t)y, (int16_t)field_w, TRAY_ROW};
    strip_at = (struct rv_rect){(int16_t)strip, (int16_t)y, (int16_t)(end - strip), TRAY_ROW};
    for (x = 0, key = 0; key < k->key; key++)
        x += key_width(k, key);
    w = key_width(k, k->key) + 2 * KEY_PAD;
    if (x < k->scroll)
        k->scroll = (int16_t)x;
    if (x + w > k->scroll + end - strip)
        k->scroll = (int16_t)(x + w - (end - strip));

    /* Every key is drawn in this one pass. A key comes only when its whole label
     * fits inside the strip: the canvas has no clip of its own, so a label cut by
     * the strip's ends would spill past them, and skipping it until the next
     * frame made the edge letters flash. A label that does not fit now appears
     * whole as the strip scrolls. */
    for (x = strip - k->scroll, key = 0; key < count && x < end; key++, x += w) {
        int sign = k->kind != KB_FIND && key >= kb_char_count(k) + KB_DELETE;
        int left, right;

        w = key_width(k, key);
        left = sign ? x + KEY_PAD + 3 : x + 2 * KEY_PAD;
        right = sign ? x + KEY_PAD + 13 : x + w;
        if (left < strip || right > end)
            continue;
        if (key == k->key)
            bar(x, y, w + 2 * KEY_PAD, PIC_LENS_LEFT, PIC_LENS_LEFT + 1, PIC_LENS_LEFT + 2, 6);
        if (sign)
            draw_sign((int)(key - kb_char_count(k)), x + KEY_PAD, y, white);
        else
            page_text(PAGE_KEY, x + 2 * KEY_PAD, text_y, white, strip_label(k, key, buf));
    }
}

void kb_draw(struct kb *k, int width, int height)
{
    enum keyboard_kind kind = kind_of(k);
    uint32_t next_set;
    const char *next_name;
    const rv_color dim = rv_gfx_color(RV_COLOR_DIM);
    int lh = rv_gfx_line_height(RV_FONT_TEXT), y, y2;
    char set_hint[48];

    if (kind == KEYBOARD_SEARCH)
        next_set = set_of(k) == 0 ? 1 : 0;
    else
        next_set = (set_of(k) + 1) % KB_PAGE_COUNT;
    next_name = set_name(kind, next_set);
    if (lh <= 0)
        lh = 14;
    y = 74 + (18 - lh) / 2;
    if (y < 74)
        y = 74;
    y2 = 94 + (18 - lh) / 2;
    if (y2 < 94)
        y2 = 94;
    set_hint[0] = 0;
    {
        static const char prefix[] = "{PLAY}: ";
        uint32_t p = 0, q = 0;
        while (prefix[p])
            set_hint[p] = prefix[p], p++;
        while (next_name[q] && p + 1 < sizeof set_hint)
            set_hint[p++] = next_name[q++];
        set_hint[p] = 0;
    }
    /* The same hints and words as Iridium's entry screen and the RepriseOS
     * Better Keyboard extension: space, delete, Done, and Play changes set. */
    rich_draw(60, y, RV_FONT_TEXT, dim, set_hint);
    if (kind == KEYBOARD_SEARCH) {
        rich_draw(60, y2, RV_FONT_TEXT, dim, "{PREV}: delete");
        rich_draw(172, y2, RV_FONT_TEXT, dim, "{NEXT}: space");
    } else {
        rich_draw(172, y, RV_FONT_TEXT, dim, "{NEXT}: space");
        rich_draw(60, y2, RV_FONT_TEXT, dim, "{PREV}: delete");
        rich_draw(172, y2, RV_FONT_TEXT, dim, "{BACK}: options");
    }
    kb_draw_tray(k, width, height);
}

#endif
