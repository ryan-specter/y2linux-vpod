/* Render the OSOS Apple logo boot screen natively at 320x240.
 *
 * iridium-boot-art.h stores the real OSOS 2.0.5 boot background (as a 20x15
 * sample grid of the smooth gradient) and Apple logo (64x72 RGBA runs).
 * Rebuild them at the guest's native 320x240, including the logo at 240p.
 * The caller presents the buffer through iridium-scaler.h (the one guest
 * scaler, sharpening, contrast and upscale setting) like every Iridium
 * screen. Integer-only so the static initramfs splash and the front end can
 * both use it without libm. */
#ifndef IRIDIUM_BOOT_RENDER_H
#define IRIDIUM_BOOT_RENDER_H

#include <stdint.h>
#include <string.h>

#include "iridium-boot-art.h"

#define IR_BOOT_SRC_W 320
#define IR_BOOT_SRC_H 240
#define IR_BOOT_OUT_W 480
#define IR_BOOT_OUT_H 360

static inline uint32_t ir_boot_pack(unsigned r, unsigned g, unsigned b)
{
    return (r << 16) | (g << 8) | b;
}

static inline unsigned ir_boot_channel(uint32_t c, int shift)
{
    return (c >> shift) & 255u;
}

/* Render the OSOS Apple logo boot screen natively at 320x240 into dst
 * (XRGB8888). The caller presents it through iridium-scaler.h with the
 * guest's own scaler, sharpening and upscale toggle. */
static void ir_boot_render_240p(uint32_t *dst, int width, int height, int stride)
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
    /* OSOS Apple logo, alpha blended at 240p. */
    const unsigned char *p = ir_boot_logo_rle;
    int pos = 0;
    const int total = IR_BOOT_LOGO_W * IR_BOOT_LOGO_H;
    while (pos < total && p + 5 <= ir_boot_logo_rle + sizeof ir_boot_logo_rle) {
        unsigned count = p[0], r = p[1], g = p[2], b = p[3], a = p[4];
        p += 5;
        while (count-- && pos < total) {
            if (a) {
                int lx = pos % IR_BOOT_LOGO_W, ly = pos / IR_BOOT_LOGO_W;
                int x = IR_BOOT_LOGO_X + lx, y = IR_BOOT_LOGO_Y + ly;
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

#endif
