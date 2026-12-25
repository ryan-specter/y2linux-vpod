/* Draw the Classic Charging / Charged / Connect to Power screen at 320x240.
 *
 * Uses the OSOS 2.0.5 ChargingMode pieces in iridium-charge-art.h on the
 * same sky as the boot screen. Fill width is an activity sweep while
 * charging, never a claimed percentage: the offline charger has no trusted
 * capacity reading. */
#ifndef IRIDIUM_CHARGE_RENDER_H
#define IRIDIUM_CHARGE_RENDER_H

#include <stdint.h>
#include <string.h>

#include "iridium-boot-render.h"
#include "iridium-charge-art.h"

#define IR_CHG_SRC_W 320
#define IR_CHG_SRC_H 240
#define IR_CHG_BODY 96                  /* tiled middle, 12 x 8 px */
#define IR_CHG_BAT_W (IR_CHG_EMPTY_CAP_L_W + IR_CHG_BODY + IR_CHG_EMPTY_CAP_R_W)
#define IR_CHG_BAT_X ((IR_CHG_SRC_W - IR_CHG_BAT_W) / 2)
#define IR_CHG_BAT_Y 72

static inline void ir_chg_blend(uint32_t *dst, int x, int y, unsigned r, unsigned g, unsigned b, unsigned a)
{
    if (a == 0 || x < 0 || y < 0 || x >= IR_CHG_SRC_W || y >= IR_CHG_SRC_H)
        return;
    uint32_t bg = dst[y * IR_CHG_SRC_W + x];
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        unsigned bc = (bg >> shift) & 255u;
        unsigned fc = shift == 16 ? r : shift == 8 ? g : b;
        out |= ((bc * (255u - a) + fc * a + 127u) / 255u) << shift;
    }
    dst[y * IR_CHG_SRC_W + x] = out;
}

/* Blit one RGBA-run bitmap. mask: treat luminance as coverage and paint ink. */
static inline void ir_chg_blit(uint32_t *dst, int x0, int y0, int w, int h,
                               const unsigned char *rle, unsigned rle_len, int mask, unsigned ink)
{
    const unsigned char *p = rle, *end = rle + rle_len;
    int pos = 0, total = w * h;
    while (pos < total && p + 5 <= end) {
        unsigned count = p[0], r = p[1], g = p[2], b = p[3], a = p[4];
        p += 5;
        while (count-- && pos < total) {
            int x = x0 + pos % w, y = y0 + pos / w;
            if (mask) {
                unsigned cover = r > g ? r : g;
                if (b > cover) cover = b;
                if (cover)
                    ir_chg_blend(dst, x, y, (ink >> 16) & 255, (ink >> 8) & 255, ink & 255, cover);
            } else {
                ir_chg_blend(dst, x, y, r, g, b, a);
            }
            pos++;
        }
    }
}

static inline void ir_chg_tile_mid(uint32_t *dst, int x, int y, int width,
                                   const unsigned char *rle, unsigned rle_len, int mw, int mh)
{
    for (int dx = 0; dx < width; dx += mw)
        ir_chg_blit(dst, x + dx, y, mw, mh, rle, rle_len, 0, 0);
}

/* fill: 0 empty .. IR_CHG_BODY+caps full. charging overlays the bolt. */
static inline void ir_charge_screen(uint32_t *px, const char *title, int fill, int charged, int critical)
{
    struct ir_canvas c = { px, IR_CHG_SRC_W, IR_CHG_SRC_H };
    ir_boot_sky(px, IR_CHG_SRC_W, IR_CHG_SRC_H, IR_CHG_SRC_W);
    /* Classic charging titles sit on the 20 px bar with no corner battery. */
    for (int y = 0; y < IR_LIST_TOP; y++)
        for (int x = 0; x < IR_CHG_SRC_W; x++)
            ir_osos_put(px, IR_CHG_SRC_W, IR_CHG_SRC_H, x, y,
                        ir_osos_rgb565(IR_OSOS_TITLE[y * IR_OSOS_TITLE_W + x]));
    ir_text_centred(&c, &UI_TITLE, IR_CHG_SRC_W / 2, 14, title, 0x000000u, IR_CHG_SRC_W - 24);

    if (critical) {
        ir_chg_blit(px, (IR_CHG_SRC_W - IR_CHG_CRITICAL_W) / 2, 48,
                    IR_CHG_CRITICAL_W, IR_CHG_CRITICAL_H,
                    ir_chg_critical_rle, sizeof ir_chg_critical_rle, 0, 0);
        return;
    }

    int x = IR_CHG_BAT_X, y = IR_CHG_BAT_Y;
    ir_chg_blit(px, x, y, IR_CHG_EMPTY_CAP_L_W, IR_CHG_EMPTY_CAP_L_H,
                ir_chg_empty_cap_l_rle, sizeof ir_chg_empty_cap_l_rle, 0, 0);
    ir_chg_tile_mid(px, x + IR_CHG_EMPTY_CAP_L_W, y, IR_CHG_BODY,
                    ir_chg_empty_mid_rle, sizeof ir_chg_empty_mid_rle,
                    IR_CHG_EMPTY_MID_W, IR_CHG_EMPTY_MID_H);
    ir_chg_blit(px, x + IR_CHG_EMPTY_CAP_L_W + IR_CHG_BODY, y,
                IR_CHG_EMPTY_CAP_R_W, IR_CHG_EMPTY_CAP_R_H,
                ir_chg_empty_cap_r_rle, sizeof ir_chg_empty_cap_r_rle, 0, 0);

    if (fill < 0) fill = 0;
    int full_w = IR_CHG_BAT_W;
    if (fill > full_w) fill = full_w;
    if (fill > 0) {
        ir_chg_blit(px, x, y, IR_CHG_GREEN_CAP_L_W, IR_CHG_GREEN_CAP_L_H,
                    ir_chg_green_cap_l_rle, sizeof ir_chg_green_cap_l_rle, 0, 0);
        int inner = fill - IR_CHG_GREEN_CAP_L_W;
        if (inner > IR_CHG_BODY) inner = IR_CHG_BODY;
        if (inner > 0)
            ir_chg_tile_mid(px, x + IR_CHG_GREEN_CAP_L_W, y, inner,
                            ir_chg_green_mid_rle, sizeof ir_chg_green_mid_rle,
                            IR_CHG_GREEN_MID_W, IR_CHG_GREEN_MID_H);
        if (fill >= full_w)
            ir_chg_blit(px, x + IR_CHG_GREEN_CAP_L_W + IR_CHG_BODY, y,
                        IR_CHG_GREEN_CAP_R_W, IR_CHG_GREEN_CAP_R_H,
                        ir_chg_green_cap_r_rle, sizeof ir_chg_green_cap_r_rle, 0, 0);
        else if (inner >= 0)
            ir_chg_blit(px, x + IR_CHG_GREEN_CAP_L_W + (inner > 0 ? inner : 0), y,
                        IR_CHG_GREEN_MID_CAP_W, IR_CHG_GREEN_MID_CAP_H,
                        ir_chg_green_mid_cap_rle, sizeof ir_chg_green_mid_cap_rle, 0, 0);
    }

    if (charged)
        ir_chg_blit(px, x + (IR_CHG_BAT_W - IR_CHG_PLUG_W) / 2,
                    y + (IR_CHG_EMPTY_CAP_L_H - IR_CHG_PLUG_H) / 2,
                    IR_CHG_PLUG_W, IR_CHG_PLUG_H,
                    ir_chg_plug_rle, sizeof ir_chg_plug_rle, 1, 0x2a2a2au);
    else
        ir_chg_blit(px, x + (IR_CHG_BAT_W - IR_CHG_BOLT_W) / 2,
                    y + (IR_CHG_EMPTY_CAP_L_H - IR_CHG_BOLT_H) / 2,
                    IR_CHG_BOLT_W, IR_CHG_BOLT_H,
                    ir_chg_bolt_rle, sizeof ir_chg_bolt_rle, 1, 0x2a2a2au);

    /* Floor reflection, fading over 28 px, as on the Classic charging frame. */
    int base = y + IR_CHG_EMPTY_CAP_L_H;
    for (int row = 0; row < 28 && base + row < IR_CHG_SRC_H; row++) {
        int src = y + IR_CHG_EMPTY_CAP_L_H - 1 - row;
        unsigned a = (unsigned)(90 - row * 3);
        for (int col = 0; col < IR_CHG_BAT_W; col++) {
            uint32_t p = px[src * IR_CHG_SRC_W + x + col];
            ir_chg_blend(px, x + col, base + row, (p >> 16) & 255, (p >> 8) & 255, p & 255, a);
        }
    }
}

/* Nearest 3/2 scale of a 320x240 XRGB frame into a 480x360 destination. */
static inline void ir_charge_scale_480(const uint32_t *src, uint32_t *dst)
{
    for (int y = 0; y < 360; y++) {
        int sy = y * 240 / 360;
        for (int x = 0; x < 480; x++)
            dst[y * 480 + x] = src[sy * 320 + x * 320 / 480];
    }
}

#endif
