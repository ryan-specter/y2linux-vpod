/* Draw the Classic Charging / Charged / Connect to Power screen at 320x240.
 *
 * Matches OSOS 2.0.5: the dark 320x24 NowPlaying_StatusBar_Image over the
 * sky, UI_TITLE at y=15 in 0xd2d2d2, the 206 px battery assembly at (60,63)
 * (left cap, 16 tiled 8 px cells, right cap overlapping the last 5 cells),
 * and the bolt/plug masks at their native OSOS coordinates.  The charging
 * animation is the five native states: three partial cap positions, full,
 * empty. */
#ifndef IRIDIUM_CHARGE_RENDER_H
#define IRIDIUM_CHARGE_RENDER_H

#include <stdint.h>
#include <string.h>

#include "iridium-boot-render.h"
#include "iridium-charge-art.h"

#define IR_CHG_SRC_W 320
#define IR_CHG_SRC_H 240
#define IR_CHG_BAT_X 60
#define IR_CHG_BAT_Y 63
#define IR_CHG_MID_X (IR_CHG_BAT_X + IR_CHG_EMPTY_CAP_L_W)      /* 98 */
#define IR_CHG_MID_TILES 16
#define IR_CHG_RIGHT_X 221                                       /* overlaps last cell */
#define IR_CHG_BAT_W (IR_CHG_RIGHT_X + IR_CHG_EMPTY_CAP_R_W - IR_CHG_BAT_X) /* 206 */
#define IR_CHG_BAT_H IR_CHG_EMPTY_CAP_L_H
#define IR_CHG_CAP_L_X 60
#define IR_CHG_CAPS_0_X 109
#define IR_CHG_CAPS_1_X 157
#define IR_CHG_CAPS_2_X 200
#define IR_CHG_BOLT_X 151
#define IR_CHG_BOLT_Y 92
#define IR_CHG_PLUG_X 137
#define IR_CHG_PLUG_Y 106
#define IR_CHG_STATE_0 0                /* partial cap at 109 */
#define IR_CHG_STATE_1 1                /* partial cap at 157 */
#define IR_CHG_STATE_2 2                /* partial cap at 200 */
#define IR_CHG_STATE_FULL 3             /* full green right cap at 221 */
#define IR_CHG_STATE_EMPTY 4            /* empty battery */
#define IR_CHG_STATE_COUNT 5
#define IR_CHG_FRAME_MS 571u            /* measured OSOS cadence: 7 presents / 4 s */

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
                if (cover) {
                    /* OSOS MASK4 glyphs top out at nibble 9 (153/255); scale to crisp ~75% peak coverage. */
                    cover = (cover * 192u + 76u) / 153u;
                    if (cover > 255u) cover = 255u;
                    ir_chg_blend(dst, x, y, (ink >> 16) & 255, (ink >> 8) & 255, ink & 255, cover);
                }
            } else {
                ir_chg_blend(dst, x, y, r, g, b, a);
            }
            pos++;
        }
    }
}

static inline void ir_chg_tiles(uint32_t *dst, int x, int y, int count,
                                const unsigned char *rle, unsigned rle_len, int mw, int mh)
{
    for (int i = 0; i < count; i++)
        ir_chg_blit(dst, x + i * mw, y, mw, mh, rle, rle_len, 0, 0);
}

/* stage: IR_CHG_STATE_0..IR_CHG_STATE_EMPTY.  Charging overlays the bolt;
 * charged (full battery + plug) is the Charged screen. */
static inline void ir_charge_screen(uint32_t *px, const char *title, int stage, int charged, int critical)
{
    struct ir_canvas c = { px, IR_CHG_SRC_W, IR_CHG_SRC_H };
    ir_boot_sky(px, IR_CHG_SRC_W, IR_CHG_SRC_H, IR_CHG_SRC_W);
    ir_chg_blit(px, 0, 0, IR_CHG_NOWPLAYING_STATUSBAR_W, IR_CHG_NOWPLAYING_STATUSBAR_H,
                ir_chg_nowplaying_statusbar_rle, sizeof ir_chg_nowplaying_statusbar_rle, 0, 0);
    ir_text_centred(&c, &UI_TITLE, IR_CHG_SRC_W / 2, 15, title, 0xD2D2D2u, 296);

    if (critical) {
        ir_chg_blit(px, (IR_CHG_SRC_W - IR_CHG_CRITICAL_W) / 2, 48,
                    IR_CHG_CRITICAL_W, IR_CHG_CRITICAL_H,
                    ir_chg_critical_rle, sizeof ir_chg_critical_rle, 0, 0);
        return;
    }

    if (stage < 0) stage = 0;
    if (stage >= IR_CHG_STATE_COUNT) stage = IR_CHG_STATE_EMPTY;
    const int y = IR_CHG_BAT_Y;
    ir_chg_blit(px, IR_CHG_BAT_X, y, IR_CHG_EMPTY_CAP_L_W, IR_CHG_EMPTY_CAP_L_H,
                ir_chg_empty_cap_l_rle, sizeof ir_chg_empty_cap_l_rle, 0, 0);
    ir_chg_tiles(px, IR_CHG_MID_X, y, IR_CHG_MID_TILES,
                 ir_chg_empty_mid_rle, sizeof ir_chg_empty_mid_rle,
                 IR_CHG_EMPTY_MID_W, IR_CHG_EMPTY_MID_H);
    ir_chg_blit(px, IR_CHG_RIGHT_X, y, IR_CHG_EMPTY_CAP_R_W, IR_CHG_EMPTY_CAP_R_H,
                ir_chg_empty_cap_r_rle, sizeof ir_chg_empty_cap_r_rle, 0, 0);

    if (stage != IR_CHG_STATE_EMPTY) {
        ir_chg_blit(px, IR_CHG_CAP_L_X, y, IR_CHG_GREEN_CAP_L_W, IR_CHG_GREEN_CAP_L_H,
                    ir_chg_green_cap_l_rle, sizeof ir_chg_green_cap_l_rle, 0, 0);
        if (stage == IR_CHG_STATE_FULL) {
            ir_chg_tiles(px, IR_CHG_MID_X, y, IR_CHG_MID_TILES,
                         ir_chg_green_mid_rle, sizeof ir_chg_green_mid_rle,
                         IR_CHG_GREEN_MID_W, IR_CHG_GREEN_MID_H);
            ir_chg_blit(px, IR_CHG_RIGHT_X, y, IR_CHG_GREEN_CAP_R_W, IR_CHG_GREEN_CAP_R_H,
                        ir_chg_green_cap_r_rle, sizeof ir_chg_green_cap_r_rle, 0, 0);
        } else {
            static const int cap_x[3] = { IR_CHG_CAPS_0_X, IR_CHG_CAPS_1_X, IR_CHG_CAPS_2_X };
            int cx = cap_x[stage];
            int tiles = (cx - IR_CHG_MID_X + IR_CHG_GREEN_MID_W - 1) / IR_CHG_GREEN_MID_W;
            if (tiles > IR_CHG_MID_TILES) tiles = IR_CHG_MID_TILES;
            ir_chg_tiles(px, IR_CHG_MID_X, y, tiles,
                         ir_chg_green_mid_rle, sizeof ir_chg_green_mid_rle,
                         IR_CHG_GREEN_MID_W, IR_CHG_GREEN_MID_H);
            ir_chg_blit(px, cx, y, IR_CHG_GREEN_MID_CAP_W, IR_CHG_GREEN_MID_CAP_H,
                        ir_chg_green_mid_cap_rle, sizeof ir_chg_green_mid_cap_rle, 0, 0);
        }
    }

    if (charged)
        ir_chg_blit(px, IR_CHG_PLUG_X, IR_CHG_PLUG_Y, IR_CHG_PLUG_W, IR_CHG_PLUG_H,
                    ir_chg_plug_rle, sizeof ir_chg_plug_rle, 1, 0x000000u);
    else
        ir_chg_blit(px, IR_CHG_BOLT_X, IR_CHG_BOLT_Y, IR_CHG_BOLT_W, IR_CHG_BOLT_H,
                    ir_chg_bolt_rle, sizeof ir_chg_bolt_rle, 1, 0x000000u);
}

#endif
