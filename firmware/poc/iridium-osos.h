/*
 * iridium-osos.h: OSOS 2.0.5 / RepriseOS Classic widgets shared by every
 * Iridium screen (conduit, radio, YouTube Music).
 *
 * Art comes from iridium-osos-art.h, generated from osos.bin bitmaps and
 * RepriseOS extension icons at 240p. The 480x360 panel draws them 1.5x, the
 * same scale the guest frame upscaler uses.
 *
 * Pixel format is the panel back buffer: 0x00RRGGBB.
 */
#ifndef IRIDIUM_OSOS_H
#define IRIDIUM_OSOS_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "iridium-osos-art.h"

/* Right-pane icon ids. */
enum ir_osos_icon {
    IR_ICON_NONE = 0,
    IR_ICON_WIFI,
    IR_ICON_BT,
    IR_ICON_RADIO,
    IR_ICON_YTM,
};

static inline uint32_t ir_osos_rgb565(uint16_t v)
{
    unsigned r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
    return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}

static inline void ir_osos_put(uint32_t *px, int w, int h, int x, int y, uint32_t rgb)
{
    if (x >= 0 && y >= 0 && x < w && y < h)
        px[(size_t)y * w + x] = rgb;
}

static __attribute__((unused)) void ir_osos_blend(uint32_t *px, int w, int h, int x, int y, uint32_t rgb,
                          unsigned a)
{
    if (x < 0 || y < 0 || x >= w || y >= h || !a)
        return;
    uint32_t *p = &px[(size_t)y * w + x], d = *p, o = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        unsigned da = (d >> sh) & 0xff, sb = (rgb >> sh) & 0xff;
        o |= ((da * (255 - a) + sb * a + 127) / 255) << sh;
    }
    *p = o;
}

/* Draw the OSOS title bar bitmap across the top, scaled to bar_h. The dark
 * theme darkens the same real gradient instead of inventing another one. */
static __attribute__((unused)) void ir_osos_titlebar(uint32_t *px, int w, int bar_h, int dark)
{
    if (bar_h < 1)
        bar_h = 1;
    for (int y = 0; y < bar_h; y++) {
        int sy = y * IR_OSOS_TITLE_H / bar_h;
        for (int x = 0; x < w; x++) {
            int sx = x * IR_OSOS_TITLE_W / w;
            uint32_t rgb = ir_osos_rgb565(IR_OSOS_TITLE[sy * IR_OSOS_TITLE_W + sx]);
            if (dark) {
                unsigned r = (rgb >> 16) & 0xff, g = (rgb >> 8) & 0xff, b = rgb & 0xff;
                rgb = ((r * 22 / 100) << 16) | ((g * 22 / 100) << 8) | (b * 22 / 100);
            }
            ir_osos_put(px, w, bar_h, x, y, rgb);
        }
    }
}

/* Battery percent and charging flag from the platform power service. */
static __attribute__((unused)) void ir_osos_battery_state(int *pct, int *charging)
{
    char text[4096];
    *pct = -1;
    *charging = 0;
    FILE *f = fopen("/run/y2/power.json", "r");
    if (!f)
        return;
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    char *b = strstr(text, "\"battery\":{");
    char *p = b ? strstr(b, "\"percent\":") : NULL;
    if (!p)
        return;
    *pct = atoi(p + strlen("\"percent\":"));
    *charging = strstr(b, "\"charging\":true") != NULL;
}

/* Draw the real OSOS battery gauge at the right of the title bar. The sprite
 * follows the platform percentage (0..22 levels) and charging state. */
static __attribute__((unused)) void ir_osos_battery(uint32_t *px, int w, int bar_h, int right,
                                                    int dark, int pct, int charging)
{
    const uint16_t *tp;
    const uint8_t *ta;
    if (charging) {
        tp = IR_OSOS_BATT_CHARGE;
        ta = IR_OSOS_BATT_CHARGE_A;
    } else {
        int lvl = pct < 0 ? 18 : pct * (IR_OSOS_BATT_LEVELS_N - 1) / 100;
        if (lvl < 0)
            lvl = 0;
        if (lvl >= IR_OSOS_BATT_LEVELS_N)
            lvl = IR_OSOS_BATT_LEVELS_N - 1;
        tp = IR_OSOS_BATT_LEVELS + (size_t)lvl * IR_OSOS_BATT_W * IR_OSOS_BATT_H;
        ta = IR_OSOS_BATT_LEVELS_A + (size_t)lvl * IR_OSOS_BATT_W * IR_OSOS_BATT_H;
    }
    int dw, dh;
    if (bar_h <= 24) {              /* 240p: real 26x13 OSOS battery */
        dw = IR_OSOS_BATT_W;
        dh = IR_OSOS_BATT_H;
    } else {                        /* legacy 480x360 splash sizing */
        dw = IR_OSOS_BATT_W * bar_h * 3 / (IR_OSOS_BATT_H * 4);
        dh = bar_h * 3 / 4;
    }
    if (dw < 8)
        dw = 8;
    if (dh < 4)
        dh = 4;
    int x0 = right - dw, y0 = (bar_h - dh) / 2;
    for (int y = 0; y < dh; y++) {
        int sy = y * IR_OSOS_BATT_H / dh;
        for (int x = 0; x < dw; x++) {
            int sx = x * IR_OSOS_BATT_W / dw;
            int i = sy * IR_OSOS_BATT_W + sx;
            uint32_t rgb = ir_osos_rgb565(tp[i]);
            if (dark) {
                unsigned r = (rgb >> 16) & 0xff, g = (rgb >> 8) & 0xff, b = rgb & 0xff;
                rgb = (((r + 40 > 255 ? 255 : r + 40) * 80 / 100) << 16) |
                      (((g + 40 > 255 ? 255 : g + 40) * 80 / 100) << 8) |
                      ((b + 40 > 255 ? 255 : b + 40) * 80 / 100);
            }
            ir_osos_blend(px, w, bar_h, x0 + x, y0 + y, rgb, ta[i]);
        }
    }
}

/* RepriseOS right pane: the OSOS sky gradient with a real settings icon tile
 * and its coverage mask. The tile is composited through its own alpha mask so
 * its rounded corners and faded reflection blend into the sky instead of
 * showing the asset's unused RGB (stray white specks and a grey edge pixel).
 * Draws only the backdrop and icon; the caller puts its heading and subtitle
 * below the icon. */
static __attribute__((unused)) void ir_osos_pane(uint32_t *px, int w, int h, int x0, int y0, int pw, int ph,
                         int icon, int dark)
{
    if (pw < 1 || ph < 1)
        return;
    /* Bilinear OSOS sky sample across the pane. */
    for (int y = 0; y < ph; y++) {
        int gy = (y * (IR_OSOS_PANE_H - 1) * 256) / (ph > 1 ? ph - 1 : 1);
        int iy = gy >> 8, fy = gy & 255;
        if (iy >= IR_OSOS_PANE_H - 1) {
            iy = IR_OSOS_PANE_H - 1;
            fy = 0;
        }
        int iy2 = iy + 1 < IR_OSOS_PANE_H ? iy + 1 : iy;
        for (int x = 0; x < pw; x++) {
            int gx = (x * (IR_OSOS_PANE_W - 1) * 256) / (pw > 1 ? pw - 1 : 1);
            int ix = gx >> 8, fx = gx & 255;
            if (ix >= IR_OSOS_PANE_W - 1) {
                ix = IR_OSOS_PANE_W - 1;
                fx = 0;
            }
            int ix2 = ix + 1 < IR_OSOS_PANE_W ? ix + 1 : ix;
            uint32_t c[4] = {
                ir_osos_rgb565(IR_OSOS_PANE[iy * IR_OSOS_PANE_W + ix]),
                ir_osos_rgb565(IR_OSOS_PANE[iy * IR_OSOS_PANE_W + ix2]),
                ir_osos_rgb565(IR_OSOS_PANE[iy2 * IR_OSOS_PANE_W + ix]),
                ir_osos_rgb565(IR_OSOS_PANE[iy2 * IR_OSOS_PANE_W + ix2]),
            };
            uint32_t o = 0;
            for (int sh = 0; sh <= 16; sh += 8) {
                unsigned c0 = (c[0] >> sh) & 255, c1 = (c[1] >> sh) & 255;
                unsigned c2 = (c[2] >> sh) & 255, c3 = (c[3] >> sh) & 255;
                unsigned top = (c0 * (256 - fx) + c1 * fx) >> 8;
                unsigned bot = (c2 * (256 - fx) + c3 * fx) >> 8;
                unsigned v = (top * (256 - fy) + bot * fy) >> 8;
                if (dark)
                    v = v * 26 / 100;
                o |= v << sh;
            }
            ir_osos_put(px, w, h, x0 + x, y0 + y, o);
        }
    }
    if (icon == IR_ICON_NONE)
        return;
    /* 240p icon: 52x81 in a 107 wide pane -> 78x121 in the 160 wide pane. */
    int dw = IR_OSOS_ICON_W, dh = IR_OSOS_ICON_H;
    int ix0 = x0 + (pw - dw) / 2, iy0 = y0 + ph / 5;
    if (iy0 + dh > y0 + ph - 46)
        iy0 = y0 + ph - 46 - dh;
    if (iy0 < y0 + 8)
        iy0 = y0 + 8;
    for (int y = 0; y < dh; y++) {
        for (int x = 0; x < dw; x++) {
            int i = y * IR_OSOS_ICON_W + x;
            uint32_t rgb = ir_osos_rgb565(IR_OSOS_PANEL[i]);
            if (dark) {
                unsigned r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
                rgb = ((r * 45 / 100) << 16) | ((g * 45 / 100) << 8) | (b * 45 / 100);
            }
            ir_osos_blend(px, w, h, ix0 + x, iy0 + y, rgb, IR_OSOS_PANEL_A[i]);
        }
    }
    if (icon == IR_ICON_YTM) {
        int ox = ix0 + (dw - IR_OSOS_YTM_W) / 2, oy = iy0 + (dh - IR_OSOS_YTM_H) / 2;
        for (int y = 0; y < IR_OSOS_YTM_H; y++)
            for (int x = 0; x < IR_OSOS_YTM_W; x++) {
                unsigned a = IR_OSOS_YTM[y * IR_OSOS_YTM_W + x];
                if (a) {
                    unsigned shade = dark ? 235 : 245;
                    uint32_t rgb = (shade << 16) | (shade << 8) | shade;
                    ir_osos_blend(px, w, h, ox + x, oy + y, rgb, a);
                }
            }
        return;
    }
    const uint8_t *mask = icon == IR_ICON_WIFI ? IR_OSOS_WIFI :
                          icon == IR_ICON_BT ? IR_OSOS_BT : IR_OSOS_RADIO;
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++)
            ir_osos_blend(px, w, h, ix0 + x, iy0 + y, 0xF4F7FA, mask[y * IR_OSOS_ICON_W + x]);
}

/* Draw one OSOS 3-slice across width x height at (x, y), alpha-blended over
 * what is already there. The caps are cap_w wide and the slice is src_h rows
 * tall (the OSOS slices are 8x29 on the White bar and 6x26 on the Black bar);
 * caps are stored row by row (index y * cap_w + x) and the right cap already
 * faces right, so its outer column lands on the slice's last pixel. Caps
 * shrink with the height and never take more than half the width. */
static __attribute__((unused)) void ir_osos_slice3(uint32_t *px, int w, int h, int x, int y,
                                                    int width, int height,
                                                    int cap_w, int src_h,
                                                    const uint16_t *l, const uint8_t *la,
                                                    const uint16_t *m, const uint8_t *ma,
                                                    const uint16_t *rc, const uint8_t *ra)
{
    int cap = height * cap_w / src_h;
    if (cap > width / 2)
        cap = width / 2;
    for (int r = 0; r < height; r++) {
        int sy = (r * src_h + src_h / 2) / height;
        if (sy >= src_h)
            sy = src_h - 1;
        for (int c = 0; c < width; c++) {
            const uint16_t *tp = m;
            const uint8_t *ta = ma;
            int i = sy;
            if (c < cap) {
                tp = l; ta = la; i = sy * cap_w + c * cap_w / cap;
            } else if (c >= width - cap) {
                tp = rc; ta = ra; i = sy * cap_w + cap_w - 1 - (width - 1 - c) * cap_w / cap;
            }
            ir_osos_blend(px, w, h, x + c, y + r, ir_osos_rgb565(tp[i]), ta[i]);
        }
    }
}

/* OSOS OptionBar, used for volume and every on-screen bar/slider: the bevel
 * well across the whole width, then the glossy thumb over the filled part as
 * its own 3-slice, so the fill has a rounded end wherever it stops and the
 * well shows through the thumb's transparent edge. fill = 0..100; heights
 * under 12 are drawn 12 tall. dark picks the real OSOS Black bar (alpha
 * edges for the dark ground) instead of the White slice (light ground). */
static __attribute__((unused)) void ir_osos_bar(uint32_t *px, int w, int h, int x, int y, int width, int height,
                        int fill, int dark)
{
    if (height <= 0 || width <= 0)
        return;
    if (height < 12)
        height = 12;
    int fillw = width * (fill < 0 ? 0 : fill > 100 ? 100 : fill) / 100;
    if (dark) {
        ir_osos_slice3(px, w, h, x, y, width, height,
                       IR_OSOS_BAR_BLACK_WELL_LEFTCAP_W, IR_OSOS_BAR_BLACK_WELL_LEFTCAP_H,
                       IR_OSOS_BAR_BLACK_WELL_LEFTCAP, IR_OSOS_BAR_BLACK_WELL_LEFTCAP_A,
                       IR_OSOS_BAR_BLACK_WELL_CENTER, IR_OSOS_BAR_BLACK_WELL_CENTER_A,
                       IR_OSOS_BAR_BLACK_WELL_RIGHTCAP, IR_OSOS_BAR_BLACK_WELL_RIGHTCAP_A);
        if (fillw > 0)
            ir_osos_slice3(px, w, h, x, y, fillw, height,
                           IR_OSOS_BAR_BLACK_THUMB_LEFTCAP_W, IR_OSOS_BAR_BLACK_THUMB_LEFTCAP_H,
                           IR_OSOS_BAR_BLACK_THUMB_LEFTCAP, IR_OSOS_BAR_BLACK_THUMB_LEFTCAP_A,
                           IR_OSOS_BAR_BLACK_THUMB_CENTER, IR_OSOS_BAR_BLACK_THUMB_CENTER_A,
                           IR_OSOS_BAR_BLACK_THUMB_RIGHTCAP, IR_OSOS_BAR_BLACK_THUMB_RIGHTCAP_A);
        return;
    }
    ir_osos_slice3(px, w, h, x, y, width, height,
                   IR_OSOS_BAR_WHITE_WELL_LEFTCAP_W, IR_OSOS_BAR_WHITE_WELL_LEFTCAP_H,
                   IR_OSOS_BAR_WHITE_WELL_LEFTCAP, IR_OSOS_BAR_WHITE_WELL_LEFTCAP_A,
                   IR_OSOS_BAR_WHITE_WELL_CENTER, IR_OSOS_BAR_WHITE_WELL_CENTER_A,
                   IR_OSOS_BAR_WHITE_WELL_RIGHTCAP, IR_OSOS_BAR_WHITE_WELL_RIGHTCAP_A);
    if (fillw > 0)
        ir_osos_slice3(px, w, h, x, y, fillw, height,
                       IR_OSOS_BAR_WHITE_THUMB_LEFTCAP_W, IR_OSOS_BAR_WHITE_THUMB_LEFTCAP_H,
                       IR_OSOS_BAR_WHITE_THUMB_LEFTCAP, IR_OSOS_BAR_WHITE_THUMB_LEFTCAP_A,
                       IR_OSOS_BAR_WHITE_THUMB_CENTER, IR_OSOS_BAR_WHITE_THUMB_CENTER_A,
                       IR_OSOS_BAR_WHITE_THUMB_RIGHTCAP, IR_OSOS_BAR_WHITE_THUMB_RIGHTCAP_A);
}

/* Return 1 inside a rounded pill (w x h) at (c,r): full-height rounded ends. */
static __attribute__((unused)) int ir_osos_pill_in(int c, int r, int w, int h)
{
    if (c < 0 || r < 0 || c >= w || r >= h)
        return 0;
    int rad = h / 2;
    if (c < rad || c >= w - rad) {
        int cx = c < rad ? rad - 1 : w - rad;
        int cy = r < rad ? rad - 1 : r >= h - rad ? h - rad : r;
        if (r < rad || r >= h - rad) {
            int dx = c - cx, dy = r - cy;
            return dx * dx + dy * dy <= (rad - 1) * (rad - 1);
        }
    }
    return 1;
}

/* iPod Classic row chevron at 240p: a clean 9 px tall chevron pointing right,
 * two pixels wide per row and one pixel further right each row (the selector's
 * glyph). A two-pixel step leaves a stippled diagonal at this size. */
static __attribute__((unused)) void ir_osos_chevron(uint32_t *px, int w, int h, int x, int cy,
                                                     uint32_t rgb)
{
    for (int i = 0; i <= 4; i++) {
        ir_osos_put(px, w, h, x + i, cy - 4 + i, rgb);
        ir_osos_put(px, w, h, x + i + 1, cy - 4 + i, rgb);
        ir_osos_put(px, w, h, x + i, cy + 4 - i, rgb);
        ir_osos_put(px, w, h, x + i + 1, cy + 4 - i, rgb);
    }
}

/* OSOS-style glossy toggle switch at 240p: grey bevel pill (or blue when on)
 * with a dark outline so it stays visible on the blue selection row, and a
 * white knob on the right when on. */
static __attribute__((unused)) void ir_osos_toggle(uint32_t *px, int w, int h, int x, int y,
                                                    int on, int dark)
{
    const int tw = 30, th = 16;
    unsigned outline = on ? 0x004C99u : (dark ? 0x171717u : 0x6D747Cu);
    unsigned top = dark ? 0x4A4A4Au : 0xB8BDC4u;
    unsigned bot = dark ? 0x262626u : 0x8C9199u;
    if (on) {
        top = dark ? 0x35B5F5u : 0x18ABF2u;
        bot = dark ? 0x0060D0u : 0x0064DCu;
    }
    for (int r = 0; r < th; r++)
        for (int c = 0; c < tw; c++)
            if (ir_osos_pill_in(c, r, tw, th))
                ir_osos_put(px, w, h, x + c, y + r, outline);
    for (int r = 1; r < th - 1; r++) {
        uint32_t fill = 0;
        for (int sh = 0; sh <= 16; sh += 8) {
            unsigned a = (top >> sh) & 255u, b = (bot >> sh) & 255u;
            fill |= (((a * (th - 2 - r) + b * (r - 1) + (th - 3) / 2) / (th - 3)) << sh);
        }
        for (int c = 1; c < tw - 1; c++)
            if (ir_osos_pill_in(c - 1, r - 1, tw - 2, th - 2))
                ir_osos_put(px, w, h, x + c, y + r, fill);
    }
    int kx = (on ? tw - 14 : 1) + 1;
    for (int r = 0; r < 12; r++)
        for (int c = 0; c < 12; c++) {
            int dx = c * 2 - 11, dy = r * 2 - 11;
            int d = dx * dx + dy * dy;
            if (d <= 120) {
                uint32_t k = d >= 88 ? (dark ? 0x8C929Au : 0x9AA1AAu)
                                     : (r < 5 ? 0xFFFFFFu : 0xE7EBEFu);
                ir_osos_put(px, w, h, x + kx + c, y + 2 + r, k);
            }
        }
}

#endif
