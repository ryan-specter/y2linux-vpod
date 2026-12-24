/*
 * iridium-entry.h - text entry with the wheel, as the iPod's own Search does it.
 *
 * The guest floats a glossy black bar over the bottom of the screen with the
 * text so far in a white field, a strip of letters and a blue key on the
 * chosen one. This draws the same bar from the same bitmaps for every Iridium
 * screen that asks for text (Wi-Fi passwords, names, searches), with
 * Iridium's extra character sets. The row above it repeats the text in full,
 * because the field holds only a few letters.
 *
 * Include iridium-list.h and iridium-charset.h first. The caller owns the
 * keys: the wheel moves pick, Select adds, Previous deletes, Play/Pause
 * changes the set, Next finishes and Menu goes back.
 */
#ifndef IRIDIUM_ENTRY_H
#define IRIDIUM_ENTRY_H

#include "podium-button-glyphs.h"

#define IR_ENTRY_KEYS   11              /* letters on the strip at once */
#define IR_ENTRY_KEY_W  16

/* Draw one of the bar's 3-slices at its own height. */
#define IR_ENTRY_SLICE(cv, left, top, width, ART) \
    ir_osos_slice3((cv)->px, (cv)->w, (cv)->h, left, top, width, IR_OSOS_##ART##_H, IR_OSOS_##ART##_CAP, \
                   IR_OSOS_##ART##_H, IR_OSOS_##ART##_L, IR_OSOS_##ART##_L_A, IR_OSOS_##ART##_M, \
                   IR_OSOS_##ART##_M_A, IR_OSOS_##ART##_R, IR_OSOS_##ART##_R_A)

/* The end of s that fits in max px, so the newest letter stays in view. */
IR_LIST_FN const char *ir_text_tail(const struct ui_font *f, const char *s, int max)
{
    while (*s && ir_text_width(f, s) > max)
        s++;
    return s;
}

/* Width and draw for one solar button glyph in UI_SMALL hints, baseline-aligned. */
IR_LIST_FN int ir_entry_btn_w(int which, int h)
{
    const struct ui_btn_glyph *g = &UI_BTN[which];
    return (g->w * h + g->h / 2) / g->h;
}

IR_LIST_FN void ir_entry_btn_draw(const struct ir_canvas *c, int which, int x, int baseline,
                                  int h, uint32_t rgb)
{
    const struct ui_btn_glyph *g = &UI_BTN[which];
    int w = ir_entry_btn_w(which, h), top = baseline - 11;
    for (int dy = 0; dy < h; dy++)
        for (int dx = 0; dx < w; dx++) {
            uint8_t a = g->data[(dy * g->h / h) * g->w + dx * g->w / w];
            if (a >= 8)
                ir_osos_blend(c->px, c->w, c->h, x + dx, top + dy, rgb, a);
        }
}

/* 12x12 left-arrow Delete glyph matching RepriseOS keyboard.c. */
IR_LIST_FN void ir_entry_draw_delete(const struct ir_canvas *c, int cx, int cy, uint32_t col)
{
    int x = cx - 5, y = cy - 4;
    for (int i = 0; i < 4; i++)
        for (int dy = -i; dy <= i; dy++)
            ir_osos_put(c->px, c->w, c->h, x + i, y + 4 + dy, col);
    for (int dx = 4; dx <= 9; dx++)
        ir_osos_put(c->px, c->w, c->h, x + dx, y + 4, col);
    for (int dy = 1; dy <= 6; dy++)
        ir_osos_put(c->px, c->w, c->h, x + 9, y + dy, col);
}

/* Draw just the floating glossy keyboard tray at the bottom of the screen so
 * callers (such as YouTube Music live search) can show live results above it
 * without overlapping hint text. The OSOS overlay is already the dark Search
 * tray; ir_dialog uses that same overlay when the dark appearance is on. */
IR_LIST_FN void ir_entry_tray(const struct ir_canvas *c, const char *typed, int set, int pick, int wide_field)
{
    static int first, last_set = -1;
    const char *chars = IR_CHARSET_SETS[set];
    int space = ir_charset_space_index(set);
    int del = ir_charset_delete_index(set);
    int enter = ir_charset_enter_index(set), choices = enter + 1;
    int field_w = wide_field ? 128 : 66;
    int strip_x = 30 + field_w + 8;
    int vis_keys = (290 - strip_x - 8) / IR_ENTRY_KEY_W;
    if (vis_keys < 6) vis_keys = 6;
    if (vis_keys > IR_ENTRY_KEYS) vis_keys = IR_ENTRY_KEYS;

    IR_ENTRY_SLICE(c, 22, c->h - IR_OSOS_OVERLAY_H, 276, OVERLAY);
    IR_ENTRY_SLICE(c, 30, 182, field_w, FIELD);
    const char *tail = ir_text_tail(&UI_SMALL, typed, field_w - 16);
    int caret = ir_text(c, &UI_SMALL, 37, 199, tail, 0x000000u, field_w - 14);
    for (int r = 0; r < 15; r++)
        ir_osos_put(c->px, c->w, c->h, caret + 1, 187 + r, 0x2A7FD6u);
    IR_ENTRY_SLICE(c, strip_x, 182, vis_keys * IR_ENTRY_KEY_W + 8, STRIP);

    if (set != last_set)
        first = 0;
    last_set = set;
    if (first > pick)
        first = pick;
    if (first < pick - vis_keys + 1)
        first = pick - vis_keys + 1;
    for (int i = first; i < choices && i < first + vis_keys; i++) {
        int kx = strip_x + 4 + (i - first) * IR_ENTRY_KEY_W, cx = kx + IR_ENTRY_KEY_W / 2;
        if (i == pick)
            IR_ENTRY_SLICE(c, kx, 184, IR_ENTRY_KEY_W, KEY);
        if (i == enter) {
            for (int k = 0; k < IR_ENTER_GLYPH_W * IR_ENTER_GLYPH_H; k++)
                ir_osos_blend(c->px, c->w, c->h, cx - IR_ENTER_GLYPH_W / 2 + k % IR_ENTER_GLYPH_W,
                              187 + k / IR_ENTER_GLYPH_W, 0xFFFFFFu, IR_ENTER_GLYPH[k]);
        } else if (i == del) {
            ir_entry_draw_delete(c, cx, 195, 0xFFFFFFu);
        } else if (i == space) {
            ir_text_centred(c, &UI_TITLE, cx, 199, "SPC", 0xFFFFFFu, IR_ENTRY_KEY_W + 4);
        } else {
            char key[2] = { chars[i], 0 };
            ir_text_centred(c, &UI_HEAD, cx, 201, key, 0xFFFFFFu, IR_ENTRY_KEY_W + 4);
        }
    }
}

/* Draw the whole screen. label names what is asked for, hint explains it
 * while nothing is typed (may be NULL), typed is the text so far as it should
 * be read (stars for a password), set and pick choose the character. search
 * shows the magnifying glass of the guest's Search row. */
IR_LIST_FN void ir_entry_screen(const struct ir_canvas *c, const char *title, const char *label,
                                const char *hint, const char *typed, int set, int pick, int search)
{
    const struct iridium_palette *pal = iridium_theme_current();
    int x = search ? 66 : 12, room = c->w - x - 12;

    for (int i = 0; i < c->w * c->h; i++)
        c->px[i] = pal->ground;
    ir_title_bar(c, c->w, title);

    /* the row: what is asked for, and the text in full */
    if (search) {
        const uint16_t *icon = iridium_theme_is_dark() ? IR_OSOS_SEARCH_DARK : IR_OSOS_SEARCH;
        for (int i = 0; i < IR_OSOS_SEARCH_W * IR_OSOS_SEARCH_H; i++)
            ir_osos_put(c->px, c->w, c->h, i % IR_OSOS_SEARCH_W, IR_LIST_TOP + i / IR_OSOS_SEARCH_W,
                        ir_osos_rgb565(icon[i]));
    }
    ir_text(c, &UI_ROW, x, 43, label, pal->ink, room);
    if (typed[0])
        ir_text(c, &UI_SMALL, x, 61, ir_text_tail(&UI_SMALL, typed, room), pal->ink_soft, room);
    else if (hint)
        ir_text(c, &UI_SMALL, x, 61, hint, pal->ink_soft, room);
    for (int k = 0; k < c->w; k++)
        ir_osos_put(c->px, c->w, c->h, k, IR_LIST_TOP + IR_OSOS_SEARCH_H, pal->row_div);

    /* what the buttons do: solar glyphs in the hint ink, sized to UI_SMALL */
    {
        const int gh = 12, gap = 14;
        const uint32_t ink = pal->ink_soft;
        char name[32];
        snprintf(name, sizeof(name), ": %s", IR_CHARSET_NAMES[(set + 1) % IR_CHARSET_COUNT]);
        int pw = ir_entry_btn_w(UG_PLAY, gh), total = pw + 2 + ir_text_width(&UI_SMALL, name);
        int x = (c->w - total) / 2;
        if (x < 12) x = 12;
        ir_entry_btn_draw(c, UG_PLAY, x, 118, gh, ink);
        x += pw + 2;
        ir_text(c, &UI_SMALL, x, 118, name, ink, c->w - x - 12);

        const char *del = ": delete", *done = ": done";
        int vw = ir_entry_btn_w(UG_PREV, gh), nw = ir_entry_btn_w(UG_NEXT, gh);
        total = vw + 2 + ir_text_width(&UI_SMALL, del) + gap + nw + 2 + ir_text_width(&UI_SMALL, done);
        x = (c->w - total) / 2;
        if (x < 12) x = 12;
        ir_entry_btn_draw(c, UG_PREV, x, 136, gh, ink);
        x += vw + 2;
        x = ir_text(c, &UI_SMALL, x, 136, del, ink, c->w - x - 12) + gap;
        ir_entry_btn_draw(c, UG_NEXT, x, 136, gh, ink);
        x += nw + 2;
        ir_text(c, &UI_SMALL, x, 136, done, ink, c->w - x - 12);
    }

    ir_entry_tray(c, typed, set, pick, 0);
}

#endif
