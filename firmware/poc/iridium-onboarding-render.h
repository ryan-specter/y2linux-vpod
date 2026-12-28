/* iPod-style no-microSD onboarding pages at 320x240.
 *
 * The screen matches the iPod's own Synchronizing / Connected pages: the sky,
 * a black status bar titled "iPod", the OSOS orange aqua disc, the firmware's
 * white heading font and a smaller detail line. "Insert MicroSD" draws an
 * outlined microSD card (angled corner, side notch, eight contact pads) in
 * the disc. "Please Wait" uses the stock orange disc with the turning sync
 * arrows, like the other Iridium waiting pages. */
#ifndef IRIDIUM_ONBOARDING_RENDER_H
#define IRIDIUM_ONBOARDING_RENDER_H

#include <stdint.h>

#include "iridium-sky.h"

#define IR_ONBOARD_FRAME_MS 120

/* Point-in-polygon for a 16x coordinate grid: pixel (x, y) is tested at the
 * subpixel sample point (px, py). Vertices are pairs in the 16x grid. */
static inline int ir_onboard_in_poly(int px, int py, const int *v, int n)
{
    int inside = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        int xi = v[i * 2], yi = v[i * 2 + 1];
        int xj = v[j * 2], yj = v[j * 2 + 1];
        if ((yi > py) != (yj > py) &&
            px < xi + (xj - xi) * (py - yi) / (yj - yi))
            inside = !inside;
    }
    return inside;
}

/* Coverage (0..255) of the black microSD glyph at one pixel of its 64x64
 * box: a 4x4 supersampled card outline with its cut top-left corner, side
 * notch and eight contact pads. Coordinates below are screen pixels x16. */
static inline unsigned ir_onboard_sd_alpha(int x, int y)
{
    static const int outer[] = {
        14 * 16, 19 * 16, 23 * 16, 10 * 16, 49 * 16, 10 * 16,
        49 * 16, 21 * 16, 45 * 16, 24 * 16, 45 * 16, 31 * 16,
        49 * 16, 34 * 16, 49 * 16, 55 * 16, 14 * 16, 55 * 16
    };
    static const int inner[] = {
        17 * 16, 21 * 16, 25 * 16, 13 * 16, 46 * 16, 13 * 16,
        46 * 16, 22 * 16, 42 * 16, 25 * 16, 42 * 16, 32 * 16,
        46 * 16, 35 * 16, 46 * 16, 52 * 16, 17 * 16, 52 * 16
    };
    int lit = 0;
    for (int sy = 0; sy < 4; sy++) {
        for (int sx = 0; sx < 4; sx++) {
            int px = x * 16 + sx * 4 + 2;
            int py = y * 16 + sy * 4 + 2;
            if (!ir_onboard_in_poly(px, py, outer, 9))
                continue;
            int pad = 0;
            for (int i = 0; i < 8 && !pad; i++) {
                int cx = 20 + i * 3;
                pad = px >= cx * 16 && px < (cx + 2) * 16 &&
                      py >= 17 * 16 && py < 24 * 16;
            }
            if (!ir_onboard_in_poly(px, py, inner, 9) || pad)
                lit++;
        }
    }
    return (unsigned)((lit * 255 + 8) / 16);
}

/* Draw the outlined microSD card centred at (cx, cy) in black ink. */
static inline void ir_onboard_sd_glyph(const struct ir_canvas *c, int cx, int cy)
{
    int x0 = cx - 32, y0 = cy - 32;
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            unsigned a = ir_onboard_sd_alpha(x, y);
            if (a)
                ir_osos_blend(c->px, c->w, c->h, x0 + x, y0 + y, 0x000000u, (uint8_t)a);
        }
    }
}

/* No card: the Insert MicroSD page. Static, like the OSOS message pages. */
static inline void ir_onboard_no_card_screen(uint32_t *px, int w, int h)
{
    struct ir_canvas c = { px, w, h };
    int mid = w / 2;
    ir_sky_page(&c, "iPod");
    IR_SKY_IMAGE(&c, mid - IR_SKY_DISC_W / 2, 100 - IR_SKY_DISC_H / 2, DISC);
    ir_onboard_sd_glyph(&c, mid, 100);
    ir_text_centred(&c, &UI_HEAD, mid, IR_STATUS_BASE, "Insert MicroSD", 0xFFFFFFu, w - 24);
    ir_text_centred(&c, &UI_SMALL, mid, IR_STATUS_BASE + 19, "No card in your Y2.", 0xF0F0F0u, w - 16);
}

/* Card detected / setup deciding what comes next: the Please Wait page with
 * the stock turning arrows. frame advances the arrows (120 ms per count). */
static inline void ir_onboard_please_wait_screen(uint32_t *px, int w, int h, int frame)
{
    struct ir_canvas c = { px, w, h };
    ir_sky_working(&c, "iPod", "Please Wait", NULL, -1, frame);
}

#endif
