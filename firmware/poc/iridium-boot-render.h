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
 * an animated loading throbber: twelve white rounded radial capsules, the
 * OS X Tiger boot spinner scaled to match the Apple logo. Startup captions are not drawn; text belongs
 * to the error page (iridium-error-render.h) and to messages.
 *
 * Only a screen that really animates (the iridium-splash daemon, the front
 * end's guest start) draws the turning throbber. A one-shot screen that cannot
 * animate (iridium-splash --fb-once, the conduit's synchronous card checks)
 * draws the same logo in the same place with a centred "..." where the
 * throbber's centre would be, never a frozen throbber frame. */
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

/* Blend white over one pixel with the given opacity. */
static inline void ir_boot_white(uint32_t *px, int x, int y, unsigned alpha)
{
    if (!alpha || x < 0 || x >= IR_BOOT_SRC_W || y < 0 || y >= IR_BOOT_SRC_H)
        return;
    uint32_t bg = px[(size_t)y * IR_BOOT_SRC_W + x];
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        unsigned bc = ir_boot_channel(bg, shift);
        out |= ((bc * (255u - alpha) + 255u * alpha + 127u) / 255u) << shift;
    }
    px[(size_t)y * IR_BOOT_SRC_W + x] = out;
}

/* The static "..." shown where the throbber would turn: three white round
 * dots centred on the throbber's centre (IR_BOOT_SPIN_CX, IR_BOOT_SPIN_CY).
 * Dot centres are 7 px apart, 3 px across. Used by one-shot screens that
 * cannot animate. */
static __attribute__((unused)) void ir_boot_ellipsis(uint32_t *px)
{
    enum { DOT_R16 = 24, DOT_STEP = 7 }; /* 1.5 px radius, 7 px pitch */
    for (int k = -1; k <= 1; k++) {
        int cx = IR_BOOT_SPIN_CX + k * DOT_STEP, cy = IR_BOOT_SPIN_CY;
        for (int y = cy - 2; y <= cy + 2; y++) {
            for (int x = cx - 2; x <= cx + 2; x++) {
                int dx16 = x * 16 + 8 - (cx * 16 + 8);
                int dy16 = y * 16 + 8 - (cy * 16 + 8);
                int e = DOT_R16 * DOT_R16 - dx16 * dx16 - dy16 * dy16;
                if (e <= 0)
                    continue;
                int c = e * 16 / DOT_R16;
                if (c > 255)
                    c = 255;
                ir_boot_white(px, x, y, (unsigned)c);
            }
        }
    }
}

/* Draw the animated loading throbber: the OS X Tiger boot spinner, twelve
 * rounded radial capsules at 30-degree pitch in white. The wheel is 20.25 px
 * across (R_OUT 9 px plus a 1.125 px round brush) with a 6.75 px open centre,
 * matching the 28 px Tiger spinner beside its 102px Apple logo scaled to our
 * 72 px logo. The brightest capsule starts at the top and turns clockwise
 * with `frame`; the tail fades counter-clockwise behind it. Fixed point, no
 * floating point. For screens that animate it; static screens call
 * ir_boot_screen_static_brand() instead. */
static __attribute__((unused)) void ir_boot_throbber(uint32_t *px, int frame)
{
    enum {
        SPIN_N = 12, BOX = 24, HALF = BOX / 2,
        R_IN16 = 72, R_OUT16 = 144, STEP16 = 2, BRUSH16 = 18
    };
    static const int cos1024[SPIN_N] = {
        0, 512, 887, 1024, 887, 512, 0, -512, -887, -1024, -887, -512
    };
    static const int sin1024[SPIN_N] = {
        -1024, -887, -512, 0, 512, 887, 1024, 887, 512, 0, -512, -887
    };
    /* Coverage of the whole spinner in 1/255, so overlapping brushes of one
     * capsule blend once and the background is touched only where white is. */
    uint8_t cov[BOX * BOX];
    memset(cov, 0, sizeof cov);
    int head = frame % SPIN_N;
    if (head < 0)
        head += SPIN_N;
    for (int i = 0; i < SPIN_N; i++) {
        unsigned lag = (unsigned)((head - i + SPIN_N) % SPIN_N);
        unsigned alpha = (unsigned)(SPIN_N - (int)lag) * 255u / SPIN_N;
        for (int r16 = R_IN16; r16 <= R_OUT16; r16 += STEP16) {
            int x16 = IR_BOOT_SPIN_CX * 16 + (cos1024[i] * r16) / 1024;
            int y16 = IR_BOOT_SPIN_CY * 16 + (sin1024[i] * r16) / 1024;
            int x0 = (x16 - BRUSH16 - 8) / 16, x1 = (x16 + BRUSH16 + 8) / 16;
            int y0 = (y16 - BRUSH16 - 8) / 16, y1 = (y16 + BRUSH16 + 8) / 16;
            for (int y = y0; y <= y1; y++) {
                int ly = y - (IR_BOOT_SPIN_CY - HALF);
                if (ly < 0 || ly >= BOX)
                    continue;
                int dy16 = y * 16 + 8 - y16;
                for (int x = x0; x <= x1; x++) {
                    int lx = x - (IR_BOOT_SPIN_CX - HALF);
                    if (lx < 0 || lx >= BOX)
                        continue;
                    int dx16 = x * 16 + 8 - x16;
                    /* Signed distance from the round brush edge, 1/256 px. */
                    int e = BRUSH16 * BRUSH16 + 16 * BRUSH16 + 64 - dx16 * dx16 - dy16 * dy16;
                    if (e <= 0)
                        continue;
                    int c = e * 8 / BRUSH16;
                    if (c > 255)
                        c = 255;
                    unsigned a = (alpha * (unsigned)c) >> 8;
                    if (a > cov[(size_t)ly * BOX + lx])
                        cov[(size_t)ly * BOX + lx] = (uint8_t)a;
                }
            }
        }
    }
    for (int ly = 0; ly < BOX; ly++) {
        int y = IR_BOOT_SPIN_CY - HALF + ly;
        if (y < 0 || y >= IR_BOOT_SRC_H)
            continue;
        for (int lx = 0; lx < BOX; lx++) {
            unsigned a = cov[(size_t)ly * BOX + lx];
            int x = IR_BOOT_SPIN_CX - HALF + lx;
            if (!a || x < 0 || x >= IR_BOOT_SRC_W)
                continue;
            ir_boot_white(px, x, y, a);
        }
    }
}

/* Draw the logo or wordmark over the sky, in the one startup position. */
static __attribute__((unused)) void ir_boot_brand(uint32_t *px, int apple)
{
    ir_boot_sky(px, IR_BOOT_SRC_W, IR_BOOT_SRC_H, IR_BOOT_SRC_W);
    if (apple)
        ir_boot_logo(px, IR_BOOT_SRC_W, IR_BOOT_SRC_H, IR_BOOT_SRC_W, IR_BOOT_LOGO_X, IR_BOOT_LOGO_Y);
    else
        ir_boot_wordmark(px, IR_BOOT_LOGO_Y);
}

/* The animated loading screen: apple 1 is the Apple logo (guests and
 * single-firmware packages), apple 0 the Iridium wordmark (Iridium Full).
 * `frame` turns the throbber. No startup caption is drawn. */
static __attribute__((unused)) void ir_boot_screen_loading_brand(uint32_t *px, int apple, int frame)
{
    ir_boot_brand(px, apple);
    ir_boot_throbber(px, frame);
}

static __attribute__((unused)) void ir_boot_screen_loading(uint32_t *px, int frame)
{
    ir_boot_screen_loading_brand(px, IR_BOOT_APPLE, frame);
}

/* The one-shot loading screen for screens that cannot animate: the same
 * brand in the same place, with a centred "..." where the throbber would be. */
static __attribute__((unused)) void ir_boot_screen_static_brand(uint32_t *px, int apple)
{
    ir_boot_brand(px, apple);
    ir_boot_ellipsis(px);
}

static __attribute__((unused)) void ir_boot_screen_static(uint32_t *px)
{
    ir_boot_screen_static_brand(px, IR_BOOT_APPLE);
}

#endif
