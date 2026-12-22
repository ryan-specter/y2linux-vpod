/*
 * iridium-list.h - the iPod's own list screen, shared by every Iridium menu.
 *
 * The guest (iPod Classic 2.0.5, RepriseOS) draws all its menus from one
 * recipe on a 320x240 screen. The numbers here were measured on its frames
 * (docs/evidence/2026-12-22-iridium-osos-menus) so Iridium's menus and the
 * guest's look like one system:
 *
 *   - a 20 px title bar, the title at x 6, the battery 5 px from the right;
 *   - nine rows, the label at x 5, a blue value ending 6 px from the right;
 *   - an arrow on the selected row only, and only when it opens a screen and
 *     shows no value;
 *   - with a preview, the list takes the left half and the pane the right
 *     half over the full height, so the title bar covers the list only.
 *
 * Everything draws into a caller's XRGB8888 buffer of w x h pixels. Include
 * podium-ui-font.h, iridium-osos.h and iridium-theme.h first.
 */
#ifndef IRIDIUM_LIST_H
#define IRIDIUM_LIST_H

#include <stdint.h>
#include <string.h>

#define IR_LIST_TOP     20              /* below the title bar */
#define IR_LIST_ROWS    9               /* rows on one screen */
#define IR_SPLIT_W      160             /* the list's width beside a pane */
#define IR_LIST_INSET   5               /* label x */
#define IR_VALUE_INSET  6               /* a value's distance from the right edge */
#define IR_LIST_VALUE   0x3185D5u       /* the guest's value blue */

/* A canvas: the 320x240 picture a program draws before presenting it. */
struct ir_canvas { uint32_t *px; int w, h; };

/* How a row is drawn. */
enum ir_row_flags {
    IR_ROW_SELECTED = 1,                /* the blue bar */
    IR_ROW_PUSHES = 2,                  /* opens another screen */
    IR_ROW_DIMMED = 4,                  /* cannot be chosen now */
};

#define IR_LIST_FN static __attribute__((unused))

/* The width of text in font f, in px. Characters outside ASCII are skipped. */
IR_LIST_FN int ir_text_width(const struct ui_font *f, const char *s)
{
    int w = 0;
    for (; *s; s++)
        if ((unsigned char)*s >= 32 && (unsigned char)*s <= 126)
            w += f->glyphs[(unsigned char)*s - 32].advance;
    return w;
}

/* Draw text with its baseline at y, from x. Text wider than max_w ends in
 * "...". Returns the x after the last letter. */
IR_LIST_FN int ir_text(const struct ir_canvas *c, const struct ui_font *f, int x, int y,
                       const char *s, uint32_t rgb, int max_w)
{
    int whole = ir_text_width(f, s) <= max_w;
    int end = whole ? x + max_w : x + max_w - ir_text_width(f, "...");
    for (; *s; s++) {
        unsigned ch = (unsigned char)*s;
        if (ch < 32 || ch > 126)
            continue;
        const struct ui_glyph *g = &f->glyphs[ch - 32];
        if (x + g->advance > end)
            break;
        for (int r = 0; r < g->h; r++)
            for (int k = 0; k < g->w; k++)
                ir_osos_blend(c->px, c->w, c->h, x + g->left + k, y + g->top + r, rgb,
                              f->data[g->offset + (unsigned)(r * g->w + k)]);
        x += g->advance;
    }
    if (!whole && max_w > ir_text_width(f, "..."))
        return ir_text(c, f, x, y, "...", rgb, ir_text_width(f, "..."));
    return x;
}

/* Centre one line of text on x cx, at most max_w wide. */
IR_LIST_FN void ir_text_centred(const struct ir_canvas *c, const struct ui_font *f, int cx, int y,
                                const char *s, uint32_t rgb, int max_w)
{
    int w = ir_text_width(f, s);
    if (w > max_w)
        w = max_w;
    ir_text(c, f, cx - w / 2, y, s, rgb, max_w);
}

/* Row slot (0-8) geometry. Nine rows share 220 px: the first four are 25 px
 * high and the other five 24 px, as on the guest. */
IR_LIST_FN int ir_row_y(int slot) { return IR_LIST_TOP + 24 * slot + (slot < 4 ? slot : 4); }
IR_LIST_FN int ir_row_h(int slot) { return slot < 4 ? 25 : 24; }
IR_LIST_FN int ir_row_base(int slot) { return ir_row_y(slot) + (slot < 4 ? 18 : 17); }

/* Keep row sel of n on screen by moving the first visible row as little as
 * possible: the bar travels down the list and the list scrolls at its edge. */
IR_LIST_FN void ir_list_follow(int *first, int sel, int n)
{
    if (*first > sel)
        *first = sel;
    if (*first < sel - IR_LIST_ROWS + 1)
        *first = sel - IR_LIST_ROWS + 1;
    if (*first > n - IR_LIST_ROWS)
        *first = n - IR_LIST_ROWS;
    if (*first < 0)
        *first = 0;
}

/* The blue bar of the selected row, list_w wide. */
IR_LIST_FN void ir_list_bar(const struct ir_canvas *c, int slot, int list_w)
{
    int y = ir_row_y(slot), h = ir_row_h(slot);
    for (int r = 0; r < h; r++) {
        uint32_t rgb;
        if (r == 0) {
            rgb = 0x94C6DEu;            /* a light edge above */
        } else if (r == h - 1) {
            rgb = 0x004083u;            /* and a dark one below */
        } else {
            int t = r - 1, n = h - 3;   /* 08a5e6 down to 0065d5 */
            rgb = (uint32_t)(8 - 8 * t / n) << 16 | (uint32_t)(0xA5 - (0xA5 - 0x65) * t / n) << 8 |
                  (uint32_t)(0xE6 - (0xE6 - 0xD5) * t / n);
        }
        for (int x = 0; x < list_w; x++)
            ir_osos_put(c->px, c->w, c->h, x, y + r, rgb);
    }
}

/* Draw one row in slot. value may be NULL or empty. */
IR_LIST_FN void ir_list_row(const struct ir_canvas *c, int slot, int list_w, const char *label,
                            const char *value, int flags)
{
    const struct iridium_palette *pal = iridium_theme_current();
    int on = flags & IR_ROW_SELECTED, base = ir_row_base(slot);
    int right = list_w - IR_VALUE_INSET;
    uint32_t ink = on ? 0xFFFFFFu : flags & IR_ROW_DIMMED ? pal->ink_off : pal->ink;

    if (on)
        ir_list_bar(c, slot, list_w);
    if (value && value[0]) {
        int room = right - IR_LIST_INSET - 40, vw = ir_text_width(&UI_VALUE, value);
        if (vw > room)
            vw = room;
        uint32_t blue = iridium_theme_is_dark() ? pal->accent : IR_LIST_VALUE;
        ir_text(c, &UI_VALUE, right - vw, base, value, on ? 0xFFFFFFu : blue, vw);
        right -= vw + 6;
    } else if (on && (flags & IR_ROW_PUSHES)) {
        ir_osos_chevron(c->px, c->w, c->h, list_w - 15, ir_row_y(slot) + 5, 0xFFFFFFu);
        right = list_w - 18;
    }
    ir_text(c, &UI_ROW, IR_LIST_INSET, base, label, ink, right - IR_LIST_INSET);
}

/* The scroll bar of a list with more than nine rows: a 4 px grey thumb at
 * the list's right edge, over the rows. As on the iPod it shows while the
 * list moves and is gone at the next redraw. */
IR_LIST_FN void ir_list_scrollbar(const struct ir_canvas *c, int list_w, int first, int n)
{
    static int last_first = -1, last_n;
    int still = first == last_first && n == last_n;
    last_first = first;
    last_n = n;
    if (n <= IR_LIST_ROWS || still)
        return;
    int track = 214, top = IR_LIST_TOP + 3, len = track * IR_LIST_ROWS / n;
    if (len < 16)
        len = 16;
    int y = top + (track - len) * first / (n - IR_LIST_ROWS);
    uint32_t rgb = iridium_theme_is_dark() ? 0xFFFFFFu : 0x000000u;
    for (int r = 0; r < len; r++)
        for (int k = 0; k < 4; k++)
            ir_osos_blend(c->px, c->w, c->h, list_w - 5 + k, y + r, rgb,
                          (r == 0 || r == len - 1) && (k == 0 || k == 3) ? 30 : 83);
}

/* The title bar over the leftmost bar_w pixels, with the title and battery. */
IR_LIST_FN void ir_title_bar(const struct ir_canvas *c, int bar_w, const char *title)
{
    int pct, mark, dark = iridium_theme_is_dark();
    for (int y = 0; y < IR_LIST_TOP; y++)       /* the bitmap's columns are all alike */
        for (int x = 0; x < bar_w; x++) {
            uint32_t rgb = ir_osos_rgb565(IR_OSOS_TITLE[y * IR_OSOS_TITLE_W + x]);
            if (dark)
                rgb = (rgb >> 16 & 255) * 22 / 100 << 16 | (rgb >> 8 & 255) * 22 / 100 << 8 |
                      (rgb & 255) * 22 / 100;
            ir_osos_put(c->px, c->w, c->h, x, y, rgb);
        }
    ir_text(c, &UI_TITLE, 6, 14, title, dark ? 0xE8E8E8u : 0x000000u, bar_w - 6 - 38);
    ir_osos_battery_state(&pct, &mark);
    ir_osos_battery(c->px, c->w, IR_LIST_TOP, bar_w - 5, dark, pct, mark);
}

/* The preview pane on the right half: the sky, an icon tile (or
 * IR_ICON_NONE), a heading above it and a caption of up to two lines below.
 * heading and caption may be NULL. */
IR_LIST_FN void ir_pane(const struct ir_canvas *c, int icon, const char *heading, const char *caption)
{
    int cx = IR_SPLIT_W + 80, room = 150;
    ir_osos_pane(c->px, c->w, c->h, IR_SPLIT_W, 0, c->w - IR_SPLIT_W, c->h, icon,
                 iridium_theme_is_dark());
    if (heading)
        ir_text_centred(c, &UI_HEAD, cx, 34, heading, 0xFFFFFFu, room);
    if (!caption)
        return;
    if (icon == IR_ICON_NONE) {                 /* text alone is set larger */
        ir_text_centred(c, &UI_HEAD, cx, 221, caption, 0xFFFFFFu, room);
        return;
    }
    char line[64];
    size_t cut = 0;
    if (ir_text_width(&UI_TITLE, caption) > room)
        for (size_t i = 1; caption[i] && i < sizeof line - 1; i++) {
            memcpy(line, caption, i);
            line[i] = 0;
            if (caption[i] == ' ' && ir_text_width(&UI_TITLE, line) <= room)
                cut = i;
        }
    if (cut) {
        memcpy(line, caption, cut);
        line[cut] = 0;
        ir_text_centred(c, &UI_TITLE, cx, 201, line, 0xFFFFFFu, room);
        caption += cut + 1;
    }
    ir_text_centred(c, &UI_TITLE, cx, 216, caption, 0xFFFFFFu, room);
}

#endif
