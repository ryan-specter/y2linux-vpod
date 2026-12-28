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
#include <unistd.h>

#include "iridium-osos-art.h"
#include "../runner/battery_anchor.h"

/* Right-pane icon ids. */
enum ir_osos_icon {
    IR_ICON_NONE = 0,
    IR_ICON_WIFI,
    IR_ICON_BT,
    IR_ICON_RADIO,
    IR_ICON_IPOD,
    IR_ICON_SPEAKER,
    IR_ICON_MENU,
    IR_ICON_RESET,
    IR_ICON_EXTENSIONS,
    IR_ICON_INFO,
    IR_ICON_POWER,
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

/* Draw the OSOS title bar bitmap across the top, scaled to bar_h. Dark mode
 * uses the dark-theme status bar bitmap instead of darkening the white one. */
static __attribute__((unused)) void ir_osos_titlebar(uint32_t *px, int w, int bar_h, int dark)
{
    if (bar_h < 1)
        bar_h = 1;
    const uint16_t *src = dark ? IR_OSOS_TITLE_DARK : IR_OSOS_TITLE;
    for (int y = 0; y < bar_h; y++) {
        int sy = y * IR_OSOS_TITLE_H / bar_h;
        for (int x = 0; x < w; x++) {
            int sx = x * IR_OSOS_TITLE_W / w;
            ir_osos_put(px, w, bar_h, x, y, ir_osos_rgb565(src[sy * IR_OSOS_TITLE_W + sx]));
        }
    }
}

/* What the battery gauge shows over its level. */
enum ir_battery_mark { IR_BATT_NONE, IR_BATT_BOLT, IR_BATT_PLUG };

/* True once charging on this cable reached the end voltage. podium-charge
 * keeps /run/podium/charged while the cable stays in and the pack stays above
 * 4.0 V; every Iridium screen reads the plug through this one helper. */
static __attribute__((unused)) int ir_osos_charged(void)
{
    const char *path = getenv("IRIDIUM_CHARGED_PATH");
    return access(path && *path ? path : "/run/podium/charged", F_OK) == 0;
}

/* Shared finish-anchor helpers live in ../runner/battery_anchor.h. */
static inline int ir_osos_full_anchor(const char *battery)
{
    return podium_full_anchor(battery, 0);
}

static inline int ir_osos_full_scaled(int percent, int anchor)
{
    return podium_full_scaled(percent, anchor);
}

/* Battery percent (-1 when unknown) and mark from the platform power service.
 * The plug is Charged at 100 % or when podium-charge's end-of-charge mark
 * (`/run/podium/charged`) is present on a high pack: the platform gauge can
 * hold at 92-97 % while the charger tops off, so `percent >= 100` alone never
 * showed the plug. Under 100 % a cable, Charging or Not charging is the bolt.
 * A stale finish mark on a low pack, or an unplugged (Discharging) sample,
 * must not show the plug. */
static __attribute__((unused)) void ir_osos_battery_state(int *pct, int *mark)
{
    char text[4096];
    const char *path = getenv("IRIDIUM_POWER_JSON");
    *pct = -1;
    *mark = IR_BATT_NONE;
    FILE *f = fopen(path && *path ? path : "/run/y2/power.json", "r");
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
    int discharging = strstr(b, "\"status\":\"Discharging\"") != NULL;
    int full = strstr(b, "\"full_latched\":true") != NULL ||
               strstr(b, "\"status\":\"Full\"") != NULL;
    int finish = ir_osos_charged() && *pct >= 90;
    int source = ir_osos_charged() || full ||
                 strstr(b, "\"charging\":true") ||
                 strstr(b, "\"status\":\"Charging\"") ||
                 strstr(b, "\"status\":\"Not charging\"");
    if (discharging) {
        full = 0;
        finish = 0;
        source = 0;
    }
    /* The finish anchor scales the percent only: the plug still needs the
     * full latch, the finish mark, or a raw 100 % on a charge source. */
    int raw_pct = *pct;
    if (!full && !finish)
        *pct = ir_osos_full_scaled(*pct, ir_osos_full_anchor(b));
    if (full || finish) {
        *pct = 100;
        *mark = IR_BATT_PLUG;
    } else if (raw_pct >= 100 && source) {
        *mark = IR_BATT_PLUG;
    } else if (source) {
        *mark = IR_BATT_BOLT;
    }
}

/* Draw one 26x13 gauge layer at (x0, y0). */
static __attribute__((unused)) void ir_osos_battery_layer(uint32_t *px, int w, int h, int x0, int y0,
                                                          const uint16_t *art, const uint8_t *alpha,
                                                          int dark)
{
    (void)dark;
    for (int i = 0; i < IR_OSOS_BATT_W * IR_OSOS_BATT_H; i++) {
        uint32_t rgb = ir_osos_rgb565(art[i]);
        if (dark)
            rgb = 0xE8E8E8u;            /* white bolt/plug glyphs stay legible on the dark gauge */
        ir_osos_blend(px, w, h, x0 + i % IR_OSOS_BATT_W, y0 + i / IR_OSOS_BATT_W, rgb, alpha[i]);
    }
}

/* Draw the OSOS battery gauge ending at x right of a title bar bar_h high:
 * the level (0..22) and over it, as the guest does, the bolt or the plug.
 * Dark mode uses the dedicated dark-theme battery levels and StatusBarBlack
 * bolt/plug alpha masks tinted light for contrast. */
static __attribute__((unused)) void ir_osos_battery(uint32_t *px, int w, int bar_h, int right,
                                                    int dark, int pct, int mark)
{
    int lvl = pct < 0 ? 18 : pct * (IR_OSOS_BATT_LEVELS_N - 1) / 100;
    if (lvl >= IR_OSOS_BATT_LEVELS_N)
        lvl = IR_OSOS_BATT_LEVELS_N - 1;
    int x0 = right - IR_OSOS_BATT_W, y0 = (bar_h - IR_OSOS_BATT_H) / 2;
    size_t at = (size_t)lvl * IR_OSOS_BATT_W * IR_OSOS_BATT_H;
    const uint16_t *lv = dark ? IR_OSOS_BATT_DARK_LEVELS : IR_OSOS_BATT_LEVELS;
    const uint8_t *la = dark ? IR_OSOS_BATT_DARK_LEVELS_A : IR_OSOS_BATT_LEVELS_A;
    ir_osos_battery_layer(px, w, bar_h, x0, y0, lv + at, la + at, 0);
    if (mark == IR_BATT_BOLT)
        ir_osos_battery_layer(px, w, bar_h, x0, y0,
                              dark ? IR_OSOS_BATT_DARK_CHARGE : IR_OSOS_BATT_CHARGE,
                              dark ? IR_OSOS_BATT_DARK_CHARGE_A : IR_OSOS_BATT_CHARGE_A, dark);
    else if (mark == IR_BATT_PLUG)
        ir_osos_battery_layer(px, w, bar_h, x0, y0,
                              dark ? IR_OSOS_BATT_DARK_PLUG : IR_OSOS_BATT_PLUG,
                              dark ? IR_OSOS_BATT_DARK_PLUG_A : IR_OSOS_BATT_PLUG_A, dark);
}

/* RepriseOS right pane: the OSOS sky gradient with a real settings icon tile
 * and its coverage mask. The tile is composited through its own alpha mask so
 * its rounded corners and faded reflection blend into the sky instead of
 * showing the asset's unused RGB (stray white specks and a grey edge pixel).
 * The list beside the pane casts the guest's own shadow on its left edge.
 * Draws only the backdrop and icon; ir_pane() in iridium-list.h adds the
 * heading and the caption. */
static __attribute__((unused)) void ir_osos_pane(uint32_t *px, int w, int h, int x0, int y0, int pw, int ph,
                         int icon, int dark)
{
    if (pw < 1 || ph < 1)
        return;
    /* Bilinear sky sample across the pane (dedicated dark backdrop in Dark mode). */
    const uint16_t *pane_src = dark ? IR_OSOS_PANE_DARK : IR_OSOS_PANE;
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
                ir_osos_rgb565(pane_src[iy * IR_OSOS_PANE_W + ix]),
                ir_osos_rgb565(pane_src[iy * IR_OSOS_PANE_W + ix2]),
                ir_osos_rgb565(pane_src[iy2 * IR_OSOS_PANE_W + ix]),
                ir_osos_rgb565(pane_src[iy2 * IR_OSOS_PANE_W + ix2]),
            };
            uint32_t o = 0;
            for (int sh = 0; sh <= 16; sh += 8) {
                unsigned c0 = (c[0] >> sh) & 255, c1 = (c[1] >> sh) & 255;
                unsigned c2 = (c[2] >> sh) & 255, c3 = (c[3] >> sh) & 255;
                unsigned top = (c0 * (256 - fx) + c1 * fx) >> 8;
                unsigned bot = (c2 * (256 - fx) + c3 * fx) >> 8;
                unsigned v = (top * (256 - fy) + bot * fy) >> 8;
                o |= v << sh;
            }
            if (x < IR_OSOS_SHADOW_W) {
                unsigned keep = 255u - IR_OSOS_SHADOW[x];
                o = ((o >> 16 & 255) * keep / 255) << 16 | ((o >> 8 & 255) * keep / 255) << 8 |
                    (o & 255) * keep / 255;
            }
            ir_osos_put(px, w, h, x0 + x, y0 + y, o);
        }
    }
    if (icon == IR_ICON_NONE)
        return;
    /* The guest draws its 78x121 tile at (202, 81), inside a 160x240 pane. */
    int dw = IR_OSOS_ICON_W, dh = IR_OSOS_ICON_H;
    int ix0 = x0 + (pw - dw) / 2 + 1, iy0 = y0 + ph / 3 + 1;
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
        int ox = ix0 + (dw - IR_OSOS_YTM_W) / 2, oy = iy0 + (dw - IR_OSOS_YTM_H) / 2;   /* the tile face is square */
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
    if (icon > IR_OSOS_GLYPHS)
        return;
    const uint8_t *mask = IR_OSOS_GLYPH[icon - 1];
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

/* One piece of a question's choices at the picture's own height: the dark well
 * they lie in, or, lit, the blue one that is chosen. dark selects the Black
 * 3-slice set so dark dialogs have no light matte halo. */
static __attribute__((unused)) void ir_osos_option_themed(uint32_t *px, int w, int h, int x, int y,
                                                          int width, int lit, int dark)
{
    if (dark) {
        if (lit)
            ir_osos_slice3(px, w, h, x, y, width, IR_OSOS_BAR_BLACK_THUMB_LEFTCAP_H,
                           IR_OSOS_BAR_BLACK_THUMB_LEFTCAP_W, IR_OSOS_BAR_BLACK_THUMB_LEFTCAP_H,
                           IR_OSOS_BAR_BLACK_THUMB_LEFTCAP, IR_OSOS_BAR_BLACK_THUMB_LEFTCAP_A,
                           IR_OSOS_BAR_BLACK_THUMB_CENTER, IR_OSOS_BAR_BLACK_THUMB_CENTER_A,
                           IR_OSOS_BAR_BLACK_THUMB_RIGHTCAP, IR_OSOS_BAR_BLACK_THUMB_RIGHTCAP_A);
        else
            ir_osos_slice3(px, w, h, x, y, width, IR_OSOS_BAR_BLACK_WELL_LEFTCAP_H,
                           IR_OSOS_BAR_BLACK_WELL_LEFTCAP_W, IR_OSOS_BAR_BLACK_WELL_LEFTCAP_H,
                           IR_OSOS_BAR_BLACK_WELL_LEFTCAP, IR_OSOS_BAR_BLACK_WELL_LEFTCAP_A,
                           IR_OSOS_BAR_BLACK_WELL_CENTER, IR_OSOS_BAR_BLACK_WELL_CENTER_A,
                           IR_OSOS_BAR_BLACK_WELL_RIGHTCAP, IR_OSOS_BAR_BLACK_WELL_RIGHTCAP_A);
        return;
    }
    if (lit)
        ir_osos_slice3(px, w, h, x, y, width, IR_OSOS_BAR_WHITE_THUMB_LEFTCAP_H,
                       IR_OSOS_BAR_WHITE_THUMB_LEFTCAP_W, IR_OSOS_BAR_WHITE_THUMB_LEFTCAP_H,
                       IR_OSOS_BAR_WHITE_THUMB_LEFTCAP, IR_OSOS_BAR_WHITE_THUMB_LEFTCAP_A,
                       IR_OSOS_BAR_WHITE_THUMB_CENTER, IR_OSOS_BAR_WHITE_THUMB_CENTER_A,
                       IR_OSOS_BAR_WHITE_THUMB_RIGHTCAP, IR_OSOS_BAR_WHITE_THUMB_RIGHTCAP_A);
    else
        ir_osos_slice3(px, w, h, x, y, width, IR_OSOS_BAR_WHITE_WELL_LEFTCAP_H,
                       IR_OSOS_BAR_WHITE_WELL_LEFTCAP_W, IR_OSOS_BAR_WHITE_WELL_LEFTCAP_H,
                       IR_OSOS_BAR_WHITE_WELL_LEFTCAP, IR_OSOS_BAR_WHITE_WELL_LEFTCAP_A,
                       IR_OSOS_BAR_WHITE_WELL_CENTER, IR_OSOS_BAR_WHITE_WELL_CENTER_A,
                       IR_OSOS_BAR_WHITE_WELL_RIGHTCAP, IR_OSOS_BAR_WHITE_WELL_RIGHTCAP_A);
}

static __attribute__((unused)) void ir_osos_option(uint32_t *px, int w, int h, int x, int y, int width, int lit)
{
    ir_osos_option_themed(px, w, h, x, y, width, lit, 0);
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

/* The arrow of a selected row that opens another screen: the guest's own
 * 9x13 glyph as coverage (0-255), read from its selected row. */
#define IR_CHEVRON_W 9
#define IR_CHEVRON_H 13
static const uint8_t IR_CHEVRON[IR_CHEVRON_W * IR_CHEVRON_H] = {
     16, 197,   8,   0,   0,   0,   0,   0,   0,
    255, 255, 222,   8,   0,   0,   0,   0,   0,
    246, 255, 255, 230,   8,   0,   0,   0,   0,
     16, 255, 255, 255, 238,   8,   0,   0,   0,
      0,  16, 255, 255, 255, 238,   8,   0,   0,
      0,   0,  16, 246, 255, 255, 238,  16,   0,
      0,   0,   0,  57, 255, 255, 255, 222,   0,
      0,   0,  16, 230, 255, 255, 246,  16,   0,
      0,  16, 230, 255, 255, 255,  32,   0,   0,
      8, 246, 255, 255, 255,  41,   0,   0,   0,
    246, 255, 255, 255,  49,   0,   0,   0,   0,
    189, 255, 255,  65,   0,   0,   0,   0,   0,
      0, 156,  74,   0,   0,   0,   0,   0,   0,
};

/* Draw the arrow with its top-left at (x, y). */
static __attribute__((unused)) void ir_osos_chevron(uint32_t *px, int w, int h, int x, int y,
                                                     uint32_t rgb)
{
    for (int r = 0; r < IR_CHEVRON_H; r++)
        for (int c = 0; c < IR_CHEVRON_W; c++)
            ir_osos_blend(px, w, h, x + c, y + r, rgb, IR_CHEVRON[r * IR_CHEVRON_W + c]);
}

#endif
