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
#include "podium-button-glyphs.h"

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

/* Inline hardware button tokens: {OK}, {BACK}, {WHEEL}, {PREV}, {NEXT},
 * {PLAY}. They draw the solar button glyph in the text's own colour, sized to
 * the font's height, so every Iridium menu can name a button without words. */
IR_LIST_FN int ir_text_token(const char **pp)
{
    static const struct { const char *tag; int glyph; } tokens[] = {
        {"{OK}", UG_OK}, {"{BACK}", UG_BACK}, {"{WHEEL}", UG_WHEEL},
        {"{PREV}", UG_PREV}, {"{NEXT}", UG_NEXT}, {"{PLAY}", UG_PLAY},
    };
    const char *s = *pp;
    if (s[0] != '{')
        return -1;
    for (unsigned i = 0; i < sizeof(tokens) / sizeof(tokens[0]); i++) {
        size_t n = strlen(tokens[i].tag);
        if (!strncmp(s, tokens[i].tag, n)) {
            *pp = s + n;
            return tokens[i].glyph;
        }
    }
    return -1;
}

IR_LIST_FN int ir_glyph_w(int which, const struct ui_font *f)
{
    const struct ui_btn_glyph *g = &UI_BTN[which];
    int h = f->height > 1 ? f->height - 1 : f->height;
    int w = (g->w * h + g->h / 2) / g->h;
    return w + 1;
}

IR_LIST_FN void ir_glyph_draw(const struct ir_canvas *c, int which, int x, int y,
                              const struct ui_font *f, uint32_t rgb)
{
    const struct ui_btn_glyph *g = &UI_BTN[which];
    int h = f->height > 1 ? f->height - 1 : f->height;
    int w = (g->w * h + g->h / 2) / g->h;
    int top = y - f->ascent + 1;
    for (int dy = 0; dy < h; dy++)
        for (int dx = 0; dx < w; dx++) {
            int sx = dx * g->w / w, sy = dy * g->h / h;
            unsigned a = g->data[sy * g->w + sx];
            if (a)
                ir_osos_blend(c->px, c->w, c->h, x + dx, top + dy, rgb, a);
        }
}

/* The width of text in font f, in px. Characters outside ASCII are skipped;
 * a button token takes its scaled glyph width. */
IR_LIST_FN int ir_text_width(const struct ui_font *f, const char *s)
{
    int w = 0;
    while (*s) {
        const char *q = s;
        int tok = ir_text_token(&q);
        if (tok >= 0) {
            w += ir_glyph_w(tok, f);
            s = q;
            continue;
        }
        if ((unsigned char)*s >= 32 && (unsigned char)*s <= 126)
            w += f->glyphs[(unsigned char)*s - 32].advance;
        s++;
    }
    return w;
}

/* Draw text with its baseline at y, from x. Text wider than max_w ends in
 * "...". Returns the x after the last letter. */
IR_LIST_FN int ir_text(const struct ir_canvas *c, const struct ui_font *f, int x, int y,
                       const char *s, uint32_t rgb, int max_w)
{
    int whole = ir_text_width(f, s) <= max_w;
    int end = whole ? x + max_w : x + max_w - ir_text_width(f, "...");
    while (*s) {
        const char *q = s;
        int tok = ir_text_token(&q);
        if (tok >= 0) {
            int adv = ir_glyph_w(tok, f);
            if (x + adv > end)
                break;
            ir_glyph_draw(c, tok, x, y, f, rgb);
            x += adv;
            s = q;
            continue;
        }
        unsigned ch = (unsigned char)*s++;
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

/* Finger-on-wheel state reported by input code (read-only here; wheel decoding
 * stays in its owner). Defaults to 0 so the scrollbar stays hidden at rest. */
static int ir_wheel_finger_state;
IR_LIST_FN void ir_wheel_finger_set(int down) { ir_wheel_finger_state = down ? 1 : 0; }
IR_LIST_FN int ir_wheel_finger_get(void) { return ir_wheel_finger_state; }

/* The scroll bar of a list with more than nine rows: real 6 px OSOS 3-part
 * bitmap (Light or Dark set) at the list's right edge. Shows only while a
 * finger rests on the wheel, matching the iPod Classic. */
IR_LIST_FN void ir_list_scrollbar_finger(const struct ir_canvas *c, int list_w, int first, int n,
                                         int finger_on_wheel)
{
    if (!finger_on_wheel || n <= IR_LIST_ROWS)
        return;
    int dark = iridium_theme_is_dark();
    int min_h = IR_OSOS_SCROLL_TOP_H + IR_OSOS_SCROLL_BOTTOM_H;
    int track = 216, top = IR_LIST_TOP + 2, len = track * IR_LIST_ROWS / n;
    if (len < min_h)
        len = min_h;
    if (len > track)
        len = track;
    if (first < 0)
        first = 0;
    if (first > n - IR_LIST_ROWS)
        first = n - IR_LIST_ROWS;
    int y = top + (track - len) * first / (n - IR_LIST_ROWS);
    int x0 = list_w - IR_OSOS_SCROLL_TOP_W - 1;
    const uint16_t *tpx = dark ? IR_OSOS_SCROLL_DARK_TOP : IR_OSOS_SCROLL_TOP;
    const uint8_t *ta = dark ? IR_OSOS_SCROLL_DARK_TOP_A : IR_OSOS_SCROLL_TOP_A;
    const uint16_t *cpx = dark ? IR_OSOS_SCROLL_DARK_CENTER : IR_OSOS_SCROLL_CENTER;
    const uint8_t *ca = dark ? IR_OSOS_SCROLL_DARK_CENTER_A : IR_OSOS_SCROLL_CENTER_A;
    const uint16_t *bpx = dark ? IR_OSOS_SCROLL_DARK_BOTTOM : IR_OSOS_SCROLL_BOTTOM;
    const uint8_t *ba = dark ? IR_OSOS_SCROLL_DARK_BOTTOM_A : IR_OSOS_SCROLL_BOTTOM_A;
    for (int r = 0; r < IR_OSOS_SCROLL_TOP_H; r++)
        for (int k = 0; k < IR_OSOS_SCROLL_TOP_W; k++) {
            int i = r * IR_OSOS_SCROLL_TOP_W + k;
            ir_osos_blend(c->px, c->w, c->h, x0 + k, y + r, ir_osos_rgb565(tpx[i]), ta[i]);
        }
    int mid_y = y + IR_OSOS_SCROLL_TOP_H, mid_end = y + len - IR_OSOS_SCROLL_BOTTOM_H;
    for (int r = 0; mid_y + r < mid_end; r++) {
        int sr = r % IR_OSOS_SCROLL_CENTER_H;
        for (int k = 0; k < IR_OSOS_SCROLL_CENTER_W; k++) {
            int i = sr * IR_OSOS_SCROLL_CENTER_W + k;
            ir_osos_blend(c->px, c->w, c->h, x0 + k, mid_y + r, ir_osos_rgb565(cpx[i]), ca[i]);
        }
    }
    for (int r = 0; r < IR_OSOS_SCROLL_BOTTOM_H; r++)
        for (int k = 0; k < IR_OSOS_SCROLL_BOTTOM_W; k++) {
            int i = r * IR_OSOS_SCROLL_BOTTOM_W + k;
            ir_osos_blend(c->px, c->w, c->h, x0 + k, mid_end + r, ir_osos_rgb565(bpx[i]), ba[i]);
        }
}

IR_LIST_FN void ir_list_scrollbar(const struct ir_canvas *c, int list_w, int first, int n)
{
    ir_list_scrollbar_finger(c, list_w, first, n, ir_wheel_finger_get());
}

/* Measured OSOS 2.0.5 menu push/pop slide (8 frames, quadratic ease-out
 * 1 - (1 - t)^2; 160 px split-list positions [0, 38, 70, 98, 120, 138, 150,
 * 158, 160]). Wall-clock duration defaults to 250 ms (~30 Hz). */
#define IR_SLIDE_FRAMES 8
#define IR_SLIDE_MS     250

IR_LIST_FN int ir_slide_ease_q16(int elapsed_ms, int duration_ms)
{
    if (duration_ms <= 0 || elapsed_ms >= duration_ms)
        return 65536;
    if (elapsed_ms <= 0)
        return 0;
    int inv = 65536 - (int)((long long)elapsed_ms * 65536 / duration_ms);
    int inv2 = (int)(((long long)inv * inv + 32768) >> 16);
    return 65536 - inv2;
}

/* Composite one frame of a horizontal list slide across [0, slide_w) below
 * IR_LIST_TOP, leaving the title bar and right preview pane untouched.
 * push=1 slides to_px in from the right; push=0 pops to_px in from the left. */
IR_LIST_FN void ir_slide_composite(const struct ir_canvas *dst, const uint32_t *from_px,
                                   const uint32_t *to_px, int slide_w, int push, int progress_q16)
{
    if (slide_w <= 0)
        return;
    if (slide_w > dst->w)
        slide_w = dst->w;
    if (progress_q16 < 0)
        progress_q16 = 0;
    if (progress_q16 > 65536)
        progress_q16 = 65536;
    int dx = (int)(((long long)slide_w * progress_q16 + 32768) >> 16);
    int split = push ? slide_w - dx : dx;
    for (int y = IR_LIST_TOP; y < dst->h; y++) {
        uint32_t *row = dst->px + (size_t)y * dst->w;
        const uint32_t *fr = from_px + (size_t)y * dst->w;
        const uint32_t *tr = to_px + (size_t)y * dst->w;
        if (push) {
            for (int x = 0; x < split; x++)
                row[x] = fr[x + dx];
            for (int x = split; x < slide_w; x++)
                row[x] = tr[x - split];
        } else {
            for (int x = 0; x < split; x++)
                row[x] = tr[slide_w - split + x];
            for (int x = split; x < slide_w; x++)
                row[x] = fr[x - dx];
        }
    }
}

/* The title bar over the leftmost bar_w pixels, with the title and battery. */
IR_LIST_FN void ir_title_bar(const struct ir_canvas *c, int bar_w, const char *title)
{
    int pct, mark, dark = iridium_theme_is_dark();
    const uint16_t *src = dark ? IR_OSOS_TITLE_DARK : IR_OSOS_TITLE;
    for (int y = 0; y < IR_LIST_TOP; y++)       /* the bitmap's columns are all alike */
        for (int x = 0; x < bar_w; x++)
            ir_osos_put(c->px, c->w, c->h, x, y, ir_osos_rgb565(src[y * IR_OSOS_TITLE_W + x]));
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
