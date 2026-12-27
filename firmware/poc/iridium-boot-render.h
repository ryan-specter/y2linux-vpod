/* Render the OSOS Apple logo boot screen natively at 320x240.
 *
 * iridium-boot-art.h stores the real OSOS 2.0.5 boot background (as a 20x15
 * sample grid of the smooth gradient) and Apple logo (64x72 RGBA runs).
 * Rebuild them at the guest's native 320x240, including the logo at 240p.
 * The caller presents the buffer through iridium-scaler.h (the one guest
 * scaler, sharpening, contrast and upscale setting) like every Iridium
 * screen. Integer-only so the static initramfs splash and the front end can
 * both use it without libm.
 *
 * Normal startup and guest start show only a logo (the Apple logo for guests
 * and single-firmware packages, the Iridium wordmark for Iridium Full) with
 * an animated loading throbber. Startup captions are not drawn; text belongs
 * to the error page (iridium-error-render.h) and to messages. */
#ifndef IRIDIUM_BOOT_RENDER_H
#define IRIDIUM_BOOT_RENDER_H

#include <stdint.h>
#include <string.h>

#include "iridium-boot-art.h"
#include "podium-ui-font.h"
#include "iridium-osos.h"
#include "iridium-theme.h"
#include "iridium-list.h"

#define IR_BOOT_SRC_W 320
#define IR_BOOT_SRC_H 240
#define IR_BOOT_OUT_W 480
#define IR_BOOT_OUT_H 360
#define IR_STATUS_BASE 187    /* baseline of "Connected", measured on a guest frame */
#define IR_BOOT_SPIN_FRAMES 12
#define IR_BOOT_SPIN_CX 160
#define IR_BOOT_SPIN_CY 174
#define IR_BOOT_SPIN_R  16

static inline uint32_t ir_boot_pack(unsigned r, unsigned g, unsigned b)
{
    return (r << 16) | (g << 8) | b;
}

static inline unsigned ir_boot_channel(uint32_t c, int shift)
{
    return (c >> shift) & 255u;
}

/* Fill a 320x240 picture (XRGB8888) with the iPod's sky. */
static __attribute__((unused)) void ir_boot_sky(uint32_t *dst, int width, int height, int stride)
{
    /* 20x15 OSOS background grid, bilinear to 320x240. */
    for (int y = 0; y < IR_BOOT_SRC_H && y < height; y++) {
        int fy16 = y - 8;
        int gy = fy16 >= 0 ? fy16 / 16 : -((-fy16 + 15) / 16);
        int ty = fy16 - gy * 16;
        int gy0 = gy < 0 ? 0 : gy >= IR_BOOT_GRID_H ? IR_BOOT_GRID_H - 1 : gy;
        int gy1 = gy + 1 < 0 ? 0 : gy + 1 >= IR_BOOT_GRID_H ? IR_BOOT_GRID_H - 1 : gy + 1;
        for (int x = 0; x < IR_BOOT_SRC_W && x < width; x++) {
            int fx16 = x - 8;
            int gx = fx16 >= 0 ? fx16 / 16 : -((-fx16 + 15) / 16);
            int tx = fx16 - gx * 16;
            int gx0 = gx < 0 ? 0 : gx >= IR_BOOT_GRID_W ? IR_BOOT_GRID_W - 1 : gx;
            int gx1 = gx + 1 < 0 ? 0 : gx + 1 >= IR_BOOT_GRID_W ? IR_BOOT_GRID_W - 1 : gx + 1;
            int wx = tx * 16, wy = ty * 16;
            unsigned rgb[3];
            for (int c = 0; c < 3; c++) {
                int top = ir_boot_grid[gy0][gx0][c] * (256 - wx) +
                          ir_boot_grid[gy0][gx1][c] * wx;
                int bot = ir_boot_grid[gy1][gx0][c] * (256 - wx) +
                          ir_boot_grid[gy1][gx1][c] * wx;
                rgb[c] = (unsigned)((top * (256 - wy) + bot * wy + 32768) >> 16);
            }
            dst[(size_t)y * stride + x] = ir_boot_pack(rgb[0], rgb[1], rgb[2]);
        }
    }
}

/* Blend an RGBA-run bitmap (rw x rh) over dst with its top-left at (lx0, ly0). */
static __attribute__((unused)) void ir_boot_blit_rle(uint32_t *dst, int width, int height, int stride,
                                                     const unsigned char *rle, unsigned rle_len,
                                                     int rw, int rh, int lx0, int ly0)
{
    const unsigned char *p = rle, *end = rle + rle_len;
    int pos = 0;
    const int total = rw * rh;
    while (pos < total && p + 5 <= end) {
        unsigned count = p[0], r = p[1], g = p[2], b = p[3], a = p[4];
        p += 5;
        while (count-- && pos < total) {
            if (a) {
                int lx = pos % rw, ly = pos / rw;
                int x = lx0 + lx, y = ly0 + ly;
                if (x >= 0 && x < IR_BOOT_SRC_W && x < width && y >= 0 && y < IR_BOOT_SRC_H && y < height) {
                    uint32_t bg = dst[(size_t)y * stride + x];
                    uint32_t out = 0;
                    for (int shift = 0; shift <= 16; shift += 8) {
                        unsigned bc = ir_boot_channel(bg, shift);
                        unsigned fc = shift == 16 ? r : shift == 8 ? g : b;
                        out |= ((bc * (255u - a) + fc * a + 127u) / 255u) << shift;
                    }
                    dst[(size_t)y * stride + x] = out;
                }
            }
            pos++;
        }
    }
}

/* Blend the iPod's Apple logo (64x72) over dst with its top left at (lx0, ly0). */
static __attribute__((unused)) void ir_boot_logo(uint32_t *dst, int width, int height, int stride,
                                                 int lx0, int ly0)
{
    ir_boot_blit_rle(dst, width, height, stride, ir_boot_logo_rle, sizeof ir_boot_logo_rle,
                     IR_BOOT_LOGO_W, IR_BOOT_LOGO_H, lx0, ly0);
}

/* Iridium Full paints the word "Iridium" where the Apple logo sits. Child
 * packages keep the Apple logo. Compile with IR_BOOT_APPLE=0 for the Full
 * splash binary; callers that know the experience at runtime use
 * ir_boot_screen_loading_brand. */
#ifndef IR_BOOT_APPLE
#define IR_BOOT_APPLE 1
#endif

static __attribute__((unused)) void ir_boot_wordmark(uint32_t *px, int ly0)
{
    int wx = (IR_BOOT_SRC_W - IR_BOOT_WORDMARK_W) / 2;
    int wy = ly0 + (IR_BOOT_LOGO_H - IR_BOOT_WORDMARK_H) / 2;
    ir_boot_blit_rle(px, IR_BOOT_SRC_W, IR_BOOT_SRC_H, IR_BOOT_SRC_W,
                     ir_boot_wordmark_rle, sizeof ir_boot_wordmark_rle,
                     IR_BOOT_WORDMARK_W, IR_BOOT_WORDMARK_H, wx, wy);
}

/* Blend a white dot of radius sqrt(5) at (cx, cy) with the given opacity. */
static __attribute__((unused)) void ir_boot_spin_dot(uint32_t *px, int cx, int cy, unsigned alpha)
{
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            if (dx * dx + dy * dy > 5)
                continue;
            int x = cx + dx, y = cy + dy;
            if (x < 0 || x >= IR_BOOT_SRC_W || y < 0 || y >= IR_BOOT_SRC_H)
                continue;
            uint32_t bg = px[(size_t)y * IR_BOOT_SRC_W + x];
            uint32_t out = 0;
            for (int shift = 0; shift <= 16; shift += 8) {
                unsigned bc = ir_boot_channel(bg, shift);
                out |= ((bc * (255u - alpha) + 255u * alpha + 127u) / 255u) << shift;
            }
            px[(size_t)y * IR_BOOT_SRC_W + x] = out;
        }
    }
}

/* Draw the animated loading throbber: twelve dots on a ring under the logo.
 * The lit head turns with `frame`; the trail fades behind it. Costs only a
 * few hundred pixels per frame and uses no floating point. */
static __attribute__((unused)) void ir_boot_throbber(uint32_t *px, int frame)
{
    static const int cos64[IR_BOOT_SPIN_FRAMES] = {
        64, 55, 32, 0, -32, -55, -64, -55, -32, 0, 32, 55
    };
    static const int sin64[IR_BOOT_SPIN_FRAMES] = {
        0, 32, 55, 64, 55, 32, 0, -32, -55, -64, -55, -32
    };
    int head = frame % IR_BOOT_SPIN_FRAMES;
    if (head < 0)
        head += IR_BOOT_SPIN_FRAMES;
    for (int i = 0; i < IR_BOOT_SPIN_FRAMES; i++) {
        int x = IR_BOOT_SPIN_CX + (cos64[i] * IR_BOOT_SPIN_R +
                                   (cos64[i] >= 0 ? 32 : -32)) / 64;
        int y = IR_BOOT_SPIN_CY + (sin64[i] * IR_BOOT_SPIN_R +
                                   (sin64[i] >= 0 ? 32 : -32)) / 64;
        unsigned lag = (unsigned)((head - i + IR_BOOT_SPIN_FRAMES) % IR_BOOT_SPIN_FRAMES);
        unsigned alpha = 255u - lag * 19u;
        ir_boot_spin_dot(px, x, y, alpha);
    }
}

/* The loading screen: apple 1 is the Apple logo (guests and single-firmware
 * packages), apple 0 the Iridium wordmark (Iridium Full). `frame` turns the
 * throbber. No startup caption is drawn. */
static __attribute__((unused)) void ir_boot_screen_loading_brand(uint32_t *px, int apple, int frame)
{
    ir_boot_sky(px, IR_BOOT_SRC_W, IR_BOOT_SRC_H, IR_BOOT_SRC_W);
    if (apple)
        ir_boot_logo(px, IR_BOOT_SRC_W, IR_BOOT_SRC_H, IR_BOOT_SRC_W, IR_BOOT_LOGO_X, IR_BOOT_LOGO_Y);
    else
        ir_boot_wordmark(px, IR_BOOT_LOGO_Y);
    ir_boot_throbber(px, frame);
}

static __attribute__((unused)) void ir_boot_screen_loading(uint32_t *px, int frame)
{
    ir_boot_screen_loading_brand(px, IR_BOOT_APPLE, frame);
}

#endif
