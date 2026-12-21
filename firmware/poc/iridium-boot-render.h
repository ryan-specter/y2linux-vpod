/* Render the OSOS Apple logo boot screen into an XRGB 480x360 panel.
 *
 * iridium-boot-art.h stores the real OSOS 2.0.5 boot background (as a 20x15
 * sample grid of the smooth gradient) and Apple logo (64x72 RGBA runs).
 * Rebuild them at the guest's native 320x240, including the logo at 240p, then
 * apply the same enhancement as the guest presenter in podium-emulator.c:
 * 1.5x Catmull-Rom bicubic, 0.3 unsharp, 5% contrast, black-point offset -8.
 * Integer-only so both the static initramfs splash and the front end can use
 * it without libm. Caller passes the top-left of the 480x360 area. */
#ifndef IRIDIUM_BOOT_RENDER_H
#define IRIDIUM_BOOT_RENDER_H

#include <stdint.h>
#include <string.h>

#include "iridium-boot-art.h"

#define IR_BOOT_SRC_W 320
#define IR_BOOT_SRC_H 240
#define IR_BOOT_OUT_W 480
#define IR_BOOT_OUT_H 360

static uint32_t ir_boot_src[IR_BOOT_SRC_W * IR_BOOT_SRC_H];
static uint32_t ir_boot_h[IR_BOOT_OUT_W * IR_BOOT_SRC_H];
static uint32_t ir_boot_scaled[IR_BOOT_OUT_W * IR_BOOT_OUT_H];

static inline uint32_t ir_boot_pack(unsigned r, unsigned g, unsigned b)
{
    return (r << 16) | (g << 8) | b;
}

/* Catmull-Rom taps for 1.5x: source coordinate is (4*i - 1) / 6. Weights
 * scaled by 432 (sixths cubed times two) keep the sum at 432. */
static void ir_boot_taps(int i, int source, int idx[4], int w[4])
{
    int n = 4 * i - 1;
    int base = n >= 0 ? n / 6 : -((-n + 5) / 6);
    int r = n - base * 6;
    int r2 = r * r, r3 = r2 * r;
    w[0] = -r3 + 12 * r2 - 36 * r;
    w[1] = 3 * r3 - 30 * r2 + 432;
    w[2] = -3 * r3 + 24 * r2 + 36 * r;
    w[3] = r3 - 6 * r2;
    for (int k = 0; k < 4; k++) {
        int p = base - 1 + k;
        if (p < 0) p = 0;
        if (p >= source) p = source - 1;
        idx[k] = p;
    }
}

static inline unsigned ir_boot_clamp(int v)
{
    return v < 0 ? 0u : v > 255 ? 255u : (unsigned)v;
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

static void ir_boot_render(uint32_t *dst, int width, int height, int stride,
                           int ox, int oy)
{
    /* 1. 20x15 OSOS background grid, bilinear to 320x240. */
    for (int y = 0; y < IR_BOOT_SRC_H; y++) {
        /* grid centres sit every 16 px: fx = x/16 - 0.5. */
        int fy16 = y - 8;
        int gy = fy16 >= 0 ? fy16 / 16 : -((-fy16 + 15) / 16);
        int ty = fy16 - gy * 16;
        int gy0 = gy < 0 ? 0 : gy >= IR_BOOT_GRID_H ? IR_BOOT_GRID_H - 1 : gy;
        int gy1 = gy + 1 < 0 ? 0 : gy + 1 >= IR_BOOT_GRID_H ? IR_BOOT_GRID_H - 1 : gy + 1;
        for (int x = 0; x < IR_BOOT_SRC_W; x++) {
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
            ir_boot_src[y * IR_BOOT_SRC_W + x] = ir_boot_pack(rgb[0], rgb[1], rgb[2]);
        }
    }

    /* 2. OSOS Apple logo, alpha blended at 240p. */
    {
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
                    if (x >= 0 && x < IR_BOOT_SRC_W && y >= 0 && y < IR_BOOT_SRC_H) {
                        uint32_t bg = ir_boot_src[y * IR_BOOT_SRC_W + x];
                        uint32_t out = 0;
                        for (int shift = 0; shift <= 16; shift += 8) {
                            unsigned bc = ir_boot_channel(bg, shift);
                            unsigned fc = shift == 16 ? r : shift == 8 ? g : b;
                            out |= ((bc * (255u - a) + fc * a + 127u) / 255u) << shift;
                        }
                        ir_boot_src[y * IR_BOOT_SRC_W + x] = out;
                    }
                }
                pos++;
            }
        }
    }

    /* 3. Horizontal Catmull-Rom: 320 -> 480 rows. */
    for (int y = 0; y < IR_BOOT_SRC_H; y++) {
        const uint32_t *row = &ir_boot_src[y * IR_BOOT_SRC_W];
        uint32_t *out = &ir_boot_h[y * IR_BOOT_OUT_W];
        for (int x = 0; x < IR_BOOT_OUT_W; x++) {
            int idx[4], w[4];
            ir_boot_taps(x, IR_BOOT_SRC_W, idx, w);
            int rr = 0, gg = 0, bb = 0;
            for (int k = 0; k < 4; k++) {
                uint32_t c = row[idx[k]];
                rr += (int)ir_boot_channel(c, 16) * w[k];
                gg += (int)ir_boot_channel(c, 8) * w[k];
                bb += (int)ir_boot_channel(c, 0) * w[k];
            }
            out[x] = ir_boot_pack(ir_boot_clamp((rr + 216) / 432),
                                  ir_boot_clamp((gg + 216) / 432),
                                  ir_boot_clamp((bb + 216) / 432));
        }
    }

    /* 4. Vertical Catmull-Rom: 240 -> 360 rows. */
    for (int y = 0; y < IR_BOOT_OUT_H; y++) {
        int idx[4], w[4];
        ir_boot_taps(y, IR_BOOT_SRC_H, idx, w);
        const uint32_t *r0 = &ir_boot_h[idx[0] * IR_BOOT_OUT_W];
        const uint32_t *r1 = &ir_boot_h[idx[1] * IR_BOOT_OUT_W];
        const uint32_t *r2 = &ir_boot_h[idx[2] * IR_BOOT_OUT_W];
        const uint32_t *r3 = &ir_boot_h[idx[3] * IR_BOOT_OUT_W];
        uint32_t *out = &ir_boot_scaled[y * IR_BOOT_OUT_W];
        for (int x = 0; x < IR_BOOT_OUT_W; x++) {
            int rr = 0, gg = 0, bb = 0;
            for (int k = 0; k < 4; k++) {
                uint32_t c = (k == 0 ? r0 : k == 1 ? r1 : k == 2 ? r2 : r3)[x];
                rr += (int)ir_boot_channel(c, 16) * w[k];
                gg += (int)ir_boot_channel(c, 8) * w[k];
                bb += (int)ir_boot_channel(c, 0) * w[k];
            }
            out[x] = ir_boot_pack(ir_boot_clamp((rr + 216) / 432),
                                  ir_boot_clamp((gg + 216) / 432),
                                  ir_boot_clamp((bb + 216) / 432));
        }
    }

    /* 5. Guest post-process: 0.3 unsharp on a 5-tap cross, then gain 1.0583
     * (105/100 contrast folded with the two-level black stretch) and -8. */
    for (int y = 0; y < IR_BOOT_OUT_H; y++) {
        int dy = oy + y;
        if (dy < 0 || dy >= height) continue;
        int sy0 = y > 0 ? y - 1 : 0, sy1 = y + 1 < IR_BOOT_OUT_H ? y + 1 : IR_BOOT_OUT_H - 1;
        for (int x = 0; x < IR_BOOT_OUT_W; x++) {
            int dx = ox + x;
            if (dx < 0 || dx >= width) continue;
            int sx0 = x > 0 ? x - 1 : 0, sx1 = x + 1 < IR_BOOT_OUT_W ? x + 1 : IR_BOOT_OUT_W - 1;
            uint32_t c = ir_boot_scaled[y * IR_BOOT_OUT_W + x];
            uint32_t l = ir_boot_scaled[y * IR_BOOT_OUT_W + sx0];
            uint32_t r = ir_boot_scaled[y * IR_BOOT_OUT_W + sx1];
            uint32_t u = ir_boot_scaled[sy0 * IR_BOOT_OUT_W + x];
            uint32_t d = ir_boot_scaled[sy1 * IR_BOOT_OUT_W + x];
            uint32_t out = 0;
            for (int shift = 16; shift >= 0; shift -= 8) {
                int cv = (int)ir_boot_channel(c, shift);
                int sum = cv + (int)ir_boot_channel(l, shift) + (int)ir_boot_channel(r, shift) +
                          (int)ir_boot_channel(u, shift) + (int)ir_boot_channel(d, shift);
                int blur5 = (sum + 2) / 5;
                int delta = cv - blur5;
                int sharp = delta >= 0 ? (3 * delta + 5) / 10 : -((-3 * delta + 5) / 10);
                int a = cv + sharp;
                if (a < 0) a = 0;
                if (a > 255) a = 255;
                /* Same Q15 gain 1910 (1.0583) and -8 offset as the guest. */
                int e = a + ((a * 1910 + 16384) >> 15) - 8;
                out |= ir_boot_clamp(e) << shift;
            }
            dst[(size_t)dy * stride + dx] = out;
        }
    }
}

#endif
