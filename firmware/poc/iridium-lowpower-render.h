/* Draw Iridium's clock-only Connect to Power screen at 320x240.
 *
 * The chrome is the Classic Connect to Power screen (sky or RepriseOS dark
 * background, NowPlaying status bar and title). The battery graphic is
 * replaced by a large current time. */
#ifndef IRIDIUM_LOWPOWER_RENDER_H
#define IRIDIUM_LOWPOWER_RENDER_H

#include "iridium-charge-render.h"

#define IR_LP_W 320
#define IR_LP_H 240
#define IR_LP_CLOCK_SCALE 5

/* Draw text from a UI font at an integer scale, centred on cx, with the same
 * baseline convention as ir_text_centred. */
static __attribute__((unused)) void ir_lp_big_text(uint32_t *px, const struct ui_font *font,
                                                   const char *text, int scale, int cx,
                                                   int baseline, uint32_t rgb)
{
    if (!text || !*text || !font || scale < 1)
        return;
    int total = 0;
    for (const char *p = text; *p; p++) {
        int idx = (unsigned char)*p - 32;
        if (idx < 0 || idx >= 95)
            idx = '?' - 32;
        total += font->glyphs[idx].advance * scale;
    }
    int pen = cx - total / 2;
    for (const char *p = text; *p; p++) {
        int idx = (unsigned char)*p - 32;
        if (idx < 0 || idx >= 95)
            idx = '?' - 32;
        const struct ui_glyph *g = &font->glyphs[idx];
        if (g->w && g->h) {
            for (int r = 0; r < g->h; r++) {
                for (int c = 0; c < g->w; c++) {
                    unsigned cover = font->data[g->offset + r * g->w + c];
                    if (!cover)
                        continue;
                    int x0 = pen + (g->left + c) * scale;
                    int y0 = baseline + (g->top + r) * scale;
                    for (int dy = 0; dy < scale; dy++)
                        for (int dx = 0; dx < scale; dx++)
                            ir_chg_blend(px, x0 + dx, y0 + dy,
                                         (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, cover);
                }
            }
        }
        pen += g->advance * scale;
    }
}

/* dark: use the RepriseOS Classic dark background.  clock: "HH:MM". */
static __attribute__((unused)) void ir_lowpower_screen(uint32_t *px, const char *clock, int dark)
{
    struct ir_canvas c = { px, IR_LP_W, IR_LP_H };
    if (dark)
        ir_chg_blit(px, 0, 0, IR_CHG_DARK_BG_W, IR_CHG_DARK_BG_H,
                    ir_chg_dark_bg_rle, sizeof ir_chg_dark_bg_rle, 0, 0);
    else
        ir_boot_sky(px, IR_LP_W, IR_LP_H, IR_LP_W);
    ir_chg_blit(px, 0, 0, IR_CHG_NOWPLAYING_STATUSBAR_W, IR_CHG_NOWPLAYING_STATUSBAR_H,
                ir_chg_nowplaying_statusbar_rle, sizeof ir_chg_nowplaying_statusbar_rle, 0, 0);
    ir_text_centred(&c, &UI_TITLE, IR_LP_W / 2, 15, "Connect to Power",
                    dark ? 0xE8E8E8u : 0xD2D2D2u, 296);
    ir_lp_big_text(px, &UI_HEAD, clock, IR_LP_CLOCK_SCALE, IR_LP_W / 2, 160,
                   dark ? 0xE8E8E8u : 0x000000u);
}

#endif
