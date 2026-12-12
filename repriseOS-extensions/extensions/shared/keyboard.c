/* SPDX-License-Identifier: GPL-3.0-only */

/* The click-wheel keyboard of keyboard.h: the model (pages, keys, the field)
 * and, outside a host test, its drawing and input on a canvas screen. */

#include "keyboard.h"
#include <stddef.h>

/* libgcc keeps its 32-bit divide helper in the same object as the 64-bit
 * divide-by-zero stub, which calls raise. This extension never divides by
 * zero; the weak stub lets the freestanding link resolve without a libc. */
__attribute__((weak)) void raise(int sig) { (void)sig; }

/* Each page's characters, in the order the wheel visits them. Together they
 * are every printable ASCII character but the space, which has its own key. */
static const char *const page_chars[KB_PAGE_COUNT] = {
    "abcdefghijklmnopqrstuvwxyz",
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
    "1234567890-_.@!?#$%&*+=/\\:;,'\"()[]{}<>^~`|",
};

/* A page switch is named after the page it opens. */
static const char *const page_names[KB_PAGE_COUNT] = {"abc", "ABC", "123"};

/* Columns of the character grid: ten keys of about 30 pixels fit the 320-pixel
 * screen with a margin, and ten is the most a person counts at a glance. */
#define KB_COLUMNS 10

static uint32_t text_len(const char *s)
{
    uint32_t n = 0;

    while (s && s[n])
        n++;
    return n;
}

void kb_reset(struct kb *k, int secret)
{
    kb_wipe(k);
    k->page = KB_LOWER;
    k->secret = secret ? 1 : 0;
    k->key = 0;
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
}

uint32_t kb_char_count(const struct kb *k)
{
    return text_len(page_chars[k->page < KB_PAGE_COUNT ? k->page : KB_LOWER]);
}

uint32_t kb_key_count(const struct kb *k)
{
    return kb_char_count(k) + KB_SPECIAL_COUNT;
}

/* The page a switch key opens: the pages other than the current one, in
 * order, so the A key on the upper-case page returns to lower case. */
static uint8_t switch_target(const struct kb *k, int which)
{
    uint8_t found = 0, page;

    for (page = 0; page < KB_PAGE_COUNT; page++) {
        if (page == k->page)
            continue;
        if (found++ == which)
            return page;
    }
    return KB_LOWER;
}

const char *kb_key_label(const struct kb *k, uint32_t key, char buf[2])
{
    uint32_t chars = kb_char_count(k);

    if (key < chars) {
        buf[0] = page_chars[k->page][key];
        buf[1] = 0;
        return buf;
    }
    switch (key - chars) {
    case KB_SWITCH_A: return page_names[switch_target(k, 0)];
    case KB_SWITCH_B: return page_names[switch_target(k, 1)];
    case KB_SPACE: return "Space";
    case KB_DELETE: return "Delete";
    case KB_ENTER: return "Done";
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
    uint32_t special;

    if (k->key < chars)
        return kb_type(k, page_chars[k->page][k->key]);
    special = k->key - chars;
    switch (special) {
    case KB_SWITCH_A:
    case KB_SWITCH_B:
        /* Keep the highlight on the same switch, so a second press goes back. */
        k->page = switch_target(k, special == KB_SWITCH_A ? 0 : 1);
        k->key = (uint16_t)(kb_char_count(k) + special);
        k->reveal = 0;
        return KB_CHANGED;
    case KB_SPACE:
        return kb_type(k, ' ');
    case KB_DELETE:
        return kb_delete(k);
    case KB_ENTER:
        k->reveal = 0;
        return KB_DONE;
    default:
        return KB_UNCHANGED;
    }
}

void kb_display(const struct kb *k, char *out, uint32_t capacity)
{
    uint32_t i;

    if (!out || !capacity)
        return;
    for (i = 0; i < k->len && i + 1 < capacity; i++) {
        int hidden = k->secret && !(k->reveal && i + 1 == k->len);
        out[i] = hidden ? '*' : k->text[i];
    }
    out[i] = 0;
}

#ifndef KEYBOARD_HOST_TEST

/* Outer margin and the gaps between the prompt, the field and the grid. */
#define KB_MARGIN 8
#define KB_GAP 6
/* Text inset inside the field, and the caret's width. */
#define KB_INSET 6
#define KB_CARET 2
/* The tallest a key row gets on a screen with room to spare. */
#define KB_ROW_MAX 26

/* `a / b` for the small non-negative layout numbers below. The ARM926 has no
 * divide instruction and the core's libc carries no division helpers, so a
 * `/` here would pull in the toolchain's Linux runtime; the values are a few
 * hundred at most, so counting is cheap. */
static int quotient(int a, int b)
{
    int q = 0;

    while (b > 0 && a >= b) {
        a -= b;
        q++;
    }
    return q;
}

/* One key: a selection bar when highlighted, its label centred. Done is in
 * the accent colour so the way out of the screen is easy to find. */
static void draw_key(const struct kb *k, uint32_t key, const struct rv_rect *cell)
{
    char buf[2];
    const char *label = kb_key_label(k, key, buf);
    int done = key == kb_char_count(k) + KB_ENTER;
    uint8_t role = done ? RV_COLOR_ACCENT_TEXT : RV_COLOR_TEXT;

    if (key == k->key) {
        rv_gfx_bar(cell);
        role = RV_COLOR_HIGHLIGHT_TEXT;
    }
    rv_gfx_text_in(cell, RV_FONT_TEXT, rv_gfx_color(role), label, RV_ALIGN_CENTER);
}

void kb_draw(const struct kb *k, const char *prompt, int width, int height)
{
    char shown[KB_MAX + 1];
    const char *visible = shown;
    int line = rv_gfx_line_height(RV_FONT_TEXT);
    int inner = width - 2 * KB_MARGIN;
    int y = KB_GAP;
    uint32_t chars = kb_char_count(k);
    int rows = quotient((int)chars + KB_COLUMNS - 1, KB_COLUMNS);
    uint32_t i;
    int cell_w = quotient(inner, KB_COLUMNS);
    int row_h, text_w, col = 0, row = 0;
    struct rv_rect field, cell;

    if (prompt && prompt[0]) {
        rv_gfx_text(KB_MARGIN, y, RV_FONT_TEXT, rv_gfx_color(RV_COLOR_DIM), prompt);
        y += line + 2;
    }

    /* The field. A long entry shows its end, where the caret is. */
    field.x = KB_MARGIN;
    field.y = (int16_t)y;
    field.width = (int16_t)inner;
    field.height = (int16_t)(line + 8);
    rv_gfx_fill(&field, rv_gfx_color(RV_COLOR_FILL));
    kb_display(k, shown, sizeof shown);
    while (*visible && rv_gfx_measure(RV_FONT_TEXT, visible) >
                           inner - 2 * KB_INSET - KB_CARET)
        visible++;
    rv_gfx_text(field.x + KB_INSET, field.y + 4, RV_FONT_TEXT, rv_gfx_color(RV_COLOR_TEXT),
                visible);
    text_w = *visible ? rv_gfx_measure(RV_FONT_TEXT, visible) : 0;
    cell.x = (int16_t)(field.x + KB_INSET + text_w + 1);
    cell.y = (int16_t)(field.y + 4);
    cell.width = KB_CARET;
    cell.height = (int16_t)line;
    rv_gfx_fill(&cell, rv_gfx_color(RV_COLOR_ACCENT_TEXT));
    y += field.height + KB_GAP + 2;

    /* The grid: character rows, then one row of the five specials. */
    row_h = quotient(height - y - KB_GAP, rows + 1);
    if (row_h > KB_ROW_MAX)
        row_h = KB_ROW_MAX;
    for (i = 0; i < chars; i++) {
        cell.x = (int16_t)(KB_MARGIN + col * cell_w);
        cell.y = (int16_t)(y + row * row_h);
        cell.width = (int16_t)cell_w;
        cell.height = (int16_t)row_h;
        draw_key(k, i, &cell);
        if (++col == KB_COLUMNS) {
            col = 0;
            row++;
        }
    }
    y += rows * row_h;
    /* Five specials across ten columns: two columns each, aligned with the
     * character keys above them. */
    for (i = 0; i < KB_SPECIAL_COUNT; i++) {
        cell.x = (int16_t)(KB_MARGIN + (int)i * 2 * cell_w);
        cell.y = (int16_t)y;
        cell.width = (int16_t)(2 * cell_w);
        cell.height = (int16_t)row_h;
        draw_key(k, chars + i, &cell);
    }
}

int kb_input(struct kb *k, const struct rv_input *input)
{
    switch (input->kind) {
    case RV_INPUT_WHEEL:
        return kb_wheel(k, input->delta);
    case RV_INPUT_PRESS:
        switch (input->button) {
        case RV_BUTTON_CENTER: return kb_press(k);
        case RV_BUTTON_PREVIOUS: return kb_delete(k);
        case RV_BUTTON_NEXT: return kb_type(k, ' ');
        case RV_BUTTON_PLAY: return KB_DONE;
        default: return KB_IGNORED; /* Menu: the system closes the screen */
        }
    case RV_INPUT_LONG_PRESS:
        if (input->button == RV_BUTTON_PREVIOUS)
            return kb_clear(k);
        return input->button == RV_BUTTON_MENU ? KB_IGNORED : KB_UNCHANGED;
    case RV_INPUT_RELEASE:
        return input->button == RV_BUTTON_MENU ? KB_IGNORED : KB_UNCHANGED;
    default:
        return KB_IGNORED;
    }
}

#endif
