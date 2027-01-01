/*
 * iridium-scaler.h: the one 320x240 -> 480x360 presentation path shared by the
 * guest front end (podium-emulator.c) and every Iridium screen (conduit,
 * Quick Menu/radio, YouTube Music). Extracted from podium-emulator.c so a
 * scaler, sharpening, contrast or upscale-toggle change applies to both.
 *
 * The screen is drawn at 320x240 (IR_UI_W x IR_UI_H), then:
 *   upscale off: copied 1:1 centred on the 480x360 panel with black borders;
 *   upscale on + enhance on: Catmull-Rom bicubic 1.5x with 0.3 unsharp, 5%
 *     contrast and 2-level black point (NEON fast path on the Y2);
 *   upscale on + enhance off: plain bilinear 1.5x.
 * /data/iridium/upscale and /data/iridium/enhance hold the shared settings.
 */
#ifndef IRIDIUM_SCALER_INCLUDED
#define IRIDIUM_SCALER_INCLUDED

#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef SOURCE_WIDTH
#define SOURCE_WIDTH 320
#endif
#ifndef SOURCE_HEIGHT
#define SOURCE_HEIGHT 240
/* Integer-only rounding helpers keep the shared scaler free of libm, so the
 * static front end links with the same -lm-before-source link order as the
 * rest of build-poc. */
static inline int ir_floor_d(double x)
{
    int i = (int)x;
    return (double)i > x ? i - 1 : i;
}

static inline int ir_round_d(double x)
{
    return (int)(x >= 0.0 ? x + 0.5 : x - 0.5);
}

#endif
#define IR_UI_W 320
#define IR_UI_H 240

/* One horizontal or vertical Catmull-Rom sample: four source neighbours and
 * their Q15 weights. */
struct ctap {
    int idx[4];
    int32_t w[4];
    int valid;
};

/* The 320x240 source work buffers, in the panel's pixel format. */
struct surface {
    uint32_t source[SOURCE_WIDTH * SOURCE_HEIGHT];
    uint32_t intermediate[SOURCE_HEIGHT * 480];
    uint32_t scaled[480 * 360];
    struct ctap x_ctaps[480];
    struct ctap y_ctaps[360];
    int taps_ready;
};

/* Minimal panel view the scaler writes to. */
struct ir_scale_out {
    uint32_t *pixels;
    int width;
    int height;
    int stride;
};

/* ---- Catmull-Rom bicubic presentation ----
 * A 1.5x upscale of the guest's 320x240 frame to the 480x360 panel. The
 * source coordinate is the pixel-centre mapping (4i - 1) / 6. The content is
 * inset by 1.2% diagonally (0.988 linear) so the panel shows a thin black
 * border, matching the reference Classic's visible LCD area. Each axis uses
 * the four-tap Catmull-Rom kernel (a = 0.5), precomputed once in Q15. A mild
 * unsharp mask (0.3), 5% contrast and a two-level black-point stretch follow
 * the interpolation.
 *
 * The horizontal pass writes 480x240 XRGB rows; the vertical pass writes
 * 480x360 into surface->scaled; the post-process writes the mapped panel.
 * The NEON paths gather the four taps per output pixel and do the multiply-
 * accumulate four pixels at a time, which is the Cortex-A7's natural width
 * and keeps the working set inside its cache. */
#define SCALE_INSET 0.988
#define SCALE_SHARPEN_NUM 3
#define SCALE_SHARPEN_DEN 10
#define SCALE_CONTRAST_NUM 105
#define SCALE_CONTRAST_DEN 100
#define SCALE_BLACK_LEVEL 2

static inline int clamp255(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

/* Build the four-tap table for one axis. `destination` is 480 or 360 and
 * `source` is 320 or 240. A destination pixel whose inset coordinate falls
 * outside the source is marked invalid: the caller writes black there. */
static void build_cubic_taps(struct ctap *taps, int destination, int source)
{
    for (int i = 0; i < destination; i++) {
        double u = ((double)i + 0.5) / (double)destination;
        double ui = (u - 0.5) / SCALE_INSET + 0.5;
        if (ui < 0.0 || ui > 1.0) {
            taps[i].valid = 0;
            for (int k = 0; k < 4; k++) {
                taps[i].idx[k] = 0;
                taps[i].w[k] = 0;
            }
            continue;
        }
        taps[i].valid = 1;
        double src = ui * (double)source - 0.5;
        int base = ir_floor_d(src);
        double t = src - (double)base;
        double t2 = t * t, t3 = t2 * t;
        double wf[4] = {
            -0.5 * t3 + t2 - 0.5 * t,
             1.5 * t3 - 2.5 * t2 + 1.0,
            -1.5 * t3 + 2.0 * t2 + 0.5 * t,
             0.5 * t3 - 0.5 * t2
        };
        int32_t wi[4], sum = 0;
        for (int k = 0; k < 4; k++) {
            wi[k] = (int32_t)ir_round_d(wf[k] * 32768.0);
            sum += wi[k];
        }
        wi[1] += 32768 - sum;   /* keep the DC gain at one */
        for (int k = 0; k < 4; k++) {
            int idx = base - 1 + k;
            if (idx < 0)
                idx = 0;
            if (idx >= source)
                idx = source - 1;
            taps[i].idx[k] = idx;
            taps[i].w[k] = wi[k];
        }
    }
}

/* Build the 480x360 Catmull-Rom taps once per surface. Every presentation
 * path calls this before scaling so a surface can never reach the NEON or
 * scalar scaler with zeroed tables. */
static void ir_prepare_surface(struct surface *surface)
{
    if (surface->taps_ready)
        return;
    build_cubic_taps(surface->x_ctaps, 480, SOURCE_WIDTH);
    build_cubic_taps(surface->y_ctaps, 360, SOURCE_HEIGHT);
    surface->taps_ready = 1;
}

#ifdef __ARM_NEON
/* Horizontal 4-pixel block: each output pixel has its own four source taps. */
static __attribute__((unused)) void scale_horizontal_neon(const uint32_t *srow, uint32_t *drow,
                                  const struct ctap *taps, int count)
{
    int x = 0;
    for (; x + 4 <= count; x += 4) {
        const struct ctap *p = taps + x;
        int32_t rt[4][4], gt[4][4], bt[4][4], wt[4][4];
        for (int k = 0; k < 4; k++) {
            for (int j = 0; j < 4; j++) {
                if (!p[j].valid) {
                    rt[k][j] = gt[k][j] = bt[k][j] = wt[k][j] = 0;
                } else {
                    uint32_t c = srow[p[j].idx[k]];
                    rt[k][j] = (int32_t)((c >> 16) & 255u);
                    gt[k][j] = (int32_t)((c >> 8) & 255u);
                    bt[k][j] = (int32_t)(c & 255u);
                    wt[k][j] = p[j].w[k];
                }
            }
        }
        int32x4_t ar = vdupq_n_s32(0), ag = vdupq_n_s32(0), ab = vdupq_n_s32(0);
        for (int k = 0; k < 4; k++) {
            int32x4_t w = vld1q_s32(wt[k]);
            ar = vmlaq_s32(ar, vld1q_s32(rt[k]), w);
            ag = vmlaq_s32(ag, vld1q_s32(gt[k]), w);
            ab = vmlaq_s32(ab, vld1q_s32(bt[k]), w);
        }
        int32x4_t bias = vdupq_n_s32(16384);
        int32x4_t zero = vdupq_n_s32(0), lim = vdupq_n_s32(255);
        ar = vshrq_n_s32(vaddq_s32(ar, bias), 15);
        ag = vshrq_n_s32(vaddq_s32(ag, bias), 15);
        ab = vshrq_n_s32(vaddq_s32(ab, bias), 15);
        ar = vminq_s32(vmaxq_s32(ar, zero), lim);
        ag = vminq_s32(vmaxq_s32(ag, zero), lim);
        ab = vminq_s32(vmaxq_s32(ab, zero), lim);
        uint16x4_t r16 = vqmovun_s32(ar);
        uint16x4_t g16 = vqmovun_s32(ag);
        uint16x4_t b16 = vqmovun_s32(ab);
        uint32x4_t out = vorrq_u32(vshlq_n_u32(vmovl_u16(r16), 16),
                                   vorrq_u32(vshlq_n_u32(vmovl_u16(g16), 8),
                                             vmovl_u16(b16)));
        vst1q_u32(drow + x, out);
    }
    for (; x < count; x++) {
        const struct ctap *p = taps + x;
        if (!p->valid) {
            drow[x] = 0;
            continue;
        }
        int32_t r = 0, g = 0, b = 0;
        for (int k = 0; k < 4; k++) {
            uint32_t c = srow[p->idx[k]];
            int32_t w = p->w[k];
            r += (int32_t)((c >> 16) & 255u) * w;
            g += (int32_t)((c >> 8) & 255u) * w;
            b += (int32_t)(c & 255u) * w;
        }
        drow[x] = ((uint32_t)clamp255((r + 16384) >> 15) << 16) |
                  ((uint32_t)clamp255((g + 16384) >> 15) << 8) |
                  (uint32_t)clamp255((b + 16384) >> 15);
    }
}

/* Vertical 4-pixel block: four contiguous intermediate rows and one tap. */
static __attribute__((unused)) void scale_vertical_neon(const uint32_t *r0, const uint32_t *r1,
                                const uint32_t *r2, const uint32_t *r3,
                                uint32_t *out, int count, const int32_t w[4])
{
    int x = 0;
    uint32x4_t mask = vdupq_n_u32(255u);
    for (; x + 4 <= count; x += 4) {
        uint32x4_t p0 = vld1q_u32(r0 + x);
        uint32x4_t p1 = vld1q_u32(r1 + x);
        uint32x4_t p2 = vld1q_u32(r2 + x);
        uint32x4_t p3 = vld1q_u32(r3 + x);
        uint32x4_t r0v = vandq_u32(vshrq_n_u32(p0, 16), mask);
        uint32x4_t g0v = vandq_u32(vshrq_n_u32(p0, 8), mask);
        uint32x4_t b0v = vandq_u32(p0, mask);
        uint32x4_t r1v = vandq_u32(vshrq_n_u32(p1, 16), mask);
        uint32x4_t g1v = vandq_u32(vshrq_n_u32(p1, 8), mask);
        uint32x4_t b1v = vandq_u32(p1, mask);
        uint32x4_t r2v = vandq_u32(vshrq_n_u32(p2, 16), mask);
        uint32x4_t g2v = vandq_u32(vshrq_n_u32(p2, 8), mask);
        uint32x4_t b2v = vandq_u32(p2, mask);
        uint32x4_t r3v = vandq_u32(vshrq_n_u32(p3, 16), mask);
        uint32x4_t g3v = vandq_u32(vshrq_n_u32(p3, 8), mask);
        uint32x4_t b3v = vandq_u32(p3, mask);
        int32x4_t ar = vmulq_n_s32(vreinterpretq_s32_u32(r0v), w[0]);
        int32x4_t ag = vmulq_n_s32(vreinterpretq_s32_u32(g0v), w[0]);
        int32x4_t ab = vmulq_n_s32(vreinterpretq_s32_u32(b0v), w[0]);
        ar = vmlaq_n_s32(ar, vreinterpretq_s32_u32(r1v), w[1]);
        ag = vmlaq_n_s32(ag, vreinterpretq_s32_u32(g1v), w[1]);
        ab = vmlaq_n_s32(ab, vreinterpretq_s32_u32(b1v), w[1]);
        ar = vmlaq_n_s32(ar, vreinterpretq_s32_u32(r2v), w[2]);
        ag = vmlaq_n_s32(ag, vreinterpretq_s32_u32(g2v), w[2]);
        ab = vmlaq_n_s32(ab, vreinterpretq_s32_u32(b2v), w[2]);
        ar = vmlaq_n_s32(ar, vreinterpretq_s32_u32(r3v), w[3]);
        ag = vmlaq_n_s32(ag, vreinterpretq_s32_u32(g3v), w[3]);
        ab = vmlaq_n_s32(ab, vreinterpretq_s32_u32(b3v), w[3]);
        int32x4_t bias = vdupq_n_s32(16384);
        int32x4_t zero = vdupq_n_s32(0), lim = vdupq_n_s32(255);
        ar = vshrq_n_s32(vaddq_s32(ar, bias), 15);
        ag = vshrq_n_s32(vaddq_s32(ag, bias), 15);
        ab = vshrq_n_s32(vaddq_s32(ab, bias), 15);
        ar = vminq_s32(vmaxq_s32(ar, zero), lim);
        ag = vminq_s32(vmaxq_s32(ag, zero), lim);
        ab = vminq_s32(vmaxq_s32(ab, zero), lim);
        uint16x4_t r16 = vqmovun_s32(ar);
        uint16x4_t g16 = vqmovun_s32(ag);
        uint16x4_t b16 = vqmovun_s32(ab);
        uint32x4_t pack = vorrq_u32(vshlq_n_u32(vmovl_u16(r16), 16),
                                    vorrq_u32(vshlq_n_u32(vmovl_u16(g16), 8),
                                              vmovl_u16(b16)));
        vst1q_u32(out + x, pack);
    }
    for (; x < count; x++) {
        uint32_t p[4] = { r0[x], r1[x], r2[x], r3[x] };
        int32_t cr = 0, cg = 0, cb = 0;
        for (int k = 0; k < 4; k++) {
            cr += (int32_t)((p[k] >> 16) & 255u) * w[k];
            cg += (int32_t)((p[k] >> 8) & 255u) * w[k];
            cb += (int32_t)(p[k] & 255u) * w[k];
        }
        out[x] = ((uint32_t)clamp255((cr + 16384) >> 15) << 16) |
                 ((uint32_t)clamp255((cg + 16384) >> 15) << 8) |
                 (uint32_t)clamp255((cb + 16384) >> 15);
    }
}
#endif

/* One scalar post-processed pixel (used for the row edges and non-NEON). */
static inline uint32_t postprocess_pixel(uint32_t c, uint32_t l, uint32_t r,
                                         uint32_t u, uint32_t d)
{
    int cr = (int)((c >> 16) & 255u), cg = (int)((c >> 8) & 255u), cb = (int)(c & 255u);
    int br = (cr + (int)((l >> 16) & 255u) + (int)((r >> 16) & 255u) +
              (int)((u >> 16) & 255u) + (int)((d >> 16) & 255u) + 2) / 5;
    int bg = (cg + (int)((l >> 8) & 255u) + (int)((r >> 8) & 255u) +
              (int)((u >> 8) & 255u) + (int)((d >> 8) & 255u) + 2) / 5;
    int bb = (cb + (int)(l & 255u) + (int)(r & 255u) +
              (int)(u & 255u) + (int)(d & 255u) + 2) / 5;
    cr += (SCALE_SHARPEN_NUM * (cr - br)) / SCALE_SHARPEN_DEN;
    cg += (SCALE_SHARPEN_NUM * (cg - bg)) / SCALE_SHARPEN_DEN;
    cb += (SCALE_SHARPEN_NUM * (cb - bb)) / SCALE_SHARPEN_DEN;
    cr = ((cr - 128) * SCALE_CONTRAST_NUM) / SCALE_CONTRAST_DEN + 128;
    cg = ((cg - 128) * SCALE_CONTRAST_NUM) / SCALE_CONTRAST_DEN + 128;
    cb = ((cb - 128) * SCALE_CONTRAST_NUM) / SCALE_CONTRAST_DEN + 128;
    cr = (cr - SCALE_BLACK_LEVEL) * 255 / (255 - SCALE_BLACK_LEVEL);
    cg = (cg - SCALE_BLACK_LEVEL) * 255 / (255 - SCALE_BLACK_LEVEL);
    cb = (cb - SCALE_BLACK_LEVEL) * 255 / (255 - SCALE_BLACK_LEVEL);
    return ((uint32_t)clamp255(cr) << 16) |
           ((uint32_t)clamp255(cg) << 8) |
           (uint32_t)clamp255(cb);
}

#ifdef __ARM_NEON
/* Eight XRGB8888 pixels to three uint16x8 channel vectors. */
static inline void load8_rgb(const uint32_t *p, uint16x8_t *r, uint16x8_t *g,
                             uint16x8_t *b)
{
    uint32x4_t a = vld1q_u32(p);
    uint32x4_t c = vld1q_u32(p + 4);
    uint32x4_t m = vdupq_n_u32(255u);
    *r = vcombine_u16(vmovn_u32(vandq_u32(vshrq_n_u32(a, 16), m)),
                      vmovn_u32(vandq_u32(vshrq_n_u32(c, 16), m)));
    *g = vcombine_u16(vmovn_u32(vandq_u32(vshrq_n_u32(a, 8), m)),
                      vmovn_u32(vandq_u32(vshrq_n_u32(c, 8), m)));
    *b = vcombine_u16(vmovn_u32(vandq_u32(a, m)),
                      vmovn_u32(vandq_u32(c, m)));
}
#endif

/* Sharpen, contrast, black-point stretch and pack, eight pixels at a time on
 * NEON (the scalar per-pixel path would dominate the frame time on the A7). */
static __attribute__((unused)) void scale_postprocess(struct ir_scale_out *panel, struct surface *surface)
{
    const uint32_t *scaled = surface->scaled;
    int w = panel->width, h = panel->height;

    for (int y = 0; y < h; y++) {
        uint32_t *out = (uint32_t *)((uint8_t *)panel->pixels +
                                     (size_t)y * (size_t)panel->stride);
        const uint32_t *row = scaled + (size_t)y * (size_t)w;
        const uint32_t *up = scaled + (size_t)(y > 0 ? y - 1 : 0) * (size_t)w;
        const uint32_t *dn = scaled + (size_t)(y + 1 < h ? y + 1 : h - 1) * (size_t)w;
        int x = 0;

#ifdef __ARM_NEON
        const uint16x8_t two_u = vdupq_n_u16(2);
        const int16x8_t blur_k = vdupq_n_s16(6554);       /* 0.200012 * 32768 */
        const int16x8_t sharpen_k = vdupq_n_s16(9830);    /* 0.3 * 32768 */
        const int16x8_t contrast_k = vdupq_n_s16(1638);   /* 0.05 * 32768 */
        const int16x8_t black_k = vdupq_n_s16(259);       /* (255/253 - 1) * 32768 */
        const int16x8_t c128 = vdupq_n_s16(128);
        const int16x8_t two_s = vdupq_n_s16(SCALE_BLACK_LEVEL);
        const int16x8_t zero_s = vdupq_n_s16(0);
        const int16x8_t limit_s = vdupq_n_s16(255);

        for (int i = 0; i < 8 && i < w; i++)
            out[i] = postprocess_pixel(row[i], row[i > 0 ? i - 1 : 0],
                                       row[i + 1 < w ? i + 1 : w - 1],
                                       up[i], dn[i]);
        x = 8;
        for (; x + 8 < w; x += 8) {
            uint16x8_t cr, cg, cb, lr, lg, lb, rr, rg, rb, ur, ug, ub, dr, dg, db;
            load8_rgb(row + x, &cr, &cg, &cb);
            load8_rgb(row + x - 1, &lr, &lg, &lb);
            load8_rgb(row + x + 1, &rr, &rg, &rb);
            load8_rgb(up + x, &ur, &ug, &ub);
            load8_rgb(dn + x, &dr, &dg, &db);

            int16x8_t sr = vreinterpretq_s16_u16(vaddq_u16(
                vaddq_u16(vaddq_u16(cr, lr), vaddq_u16(vaddq_u16(rr, ur), dr)), two_u));
            int16x8_t sg = vreinterpretq_s16_u16(vaddq_u16(
                vaddq_u16(vaddq_u16(cg, lg), vaddq_u16(vaddq_u16(rg, ug), dg)), two_u));
            int16x8_t sb = vreinterpretq_s16_u16(vaddq_u16(
                vaddq_u16(vaddq_u16(cb, lb), vaddq_u16(vaddq_u16(rb, ub), db)), two_u));
            int16x8_t br = vqdmulhq_s16(sr, blur_k);
            int16x8_t bg = vqdmulhq_s16(sg, blur_k);
            int16x8_t bb = vqdmulhq_s16(sb, blur_k);

            int16x8_t ar = vreinterpretq_s16_u16(cr);
            int16x8_t ag = vreinterpretq_s16_u16(cg);
            int16x8_t ab = vreinterpretq_s16_u16(cb);
            ar = vaddq_s16(ar, vqrdmulhq_s16(vsubq_s16(ar, br), sharpen_k));
            ag = vaddq_s16(ag, vqrdmulhq_s16(vsubq_s16(ag, bg), sharpen_k));
            ab = vaddq_s16(ab, vqrdmulhq_s16(vsubq_s16(ab, bb), sharpen_k));
            ar = vsubq_s16(ar, c128);
            ag = vsubq_s16(ag, c128);
            ab = vsubq_s16(ab, c128);
            ar = vaddq_s16(vaddq_s16(ar, vqrdmulhq_s16(ar, contrast_k)), c128);
            ag = vaddq_s16(vaddq_s16(ag, vqrdmulhq_s16(ag, contrast_k)), c128);
            ab = vaddq_s16(vaddq_s16(ab, vqrdmulhq_s16(ab, contrast_k)), c128);
            ar = vsubq_s16(ar, two_s);
            ag = vsubq_s16(ag, two_s);
            ab = vsubq_s16(ab, two_s);
            ar = vaddq_s16(ar, vqrdmulhq_s16(ar, black_k));
            ag = vaddq_s16(ag, vqrdmulhq_s16(ag, black_k));
            ab = vaddq_s16(ab, vqrdmulhq_s16(ab, black_k));
            ar = vminq_s16(vmaxq_s16(ar, zero_s), limit_s);
            ag = vminq_s16(vmaxq_s16(ag, zero_s), limit_s);
            ab = vminq_s16(vmaxq_s16(ab, zero_s), limit_s);

            uint16x8_t ru = vreinterpretq_u16_s16(ar);
            uint16x8_t gu = vreinterpretq_u16_s16(ag);
            uint16x8_t bu = vreinterpretq_u16_s16(ab);
            uint32x4_t out0 = vorrq_u32(
                vshlq_n_u32(vmovl_u16(vget_low_u16(ru)), 16),
                vorrq_u32(vshlq_n_u32(vmovl_u16(vget_low_u16(gu)), 8),
                          vmovl_u16(vget_low_u16(bu))));
            uint32x4_t out1 = vorrq_u32(
                vshlq_n_u32(vmovl_u16(vget_high_u16(ru)), 16),
                vorrq_u32(vshlq_n_u32(vmovl_u16(vget_high_u16(gu)), 8),
                          vmovl_u16(vget_high_u16(bu))));
            vst1q_u32(out + x, out0);
            vst1q_u32(out + x + 4, out1);
        }
#endif
        for (; x < w; x++)
            out[x] = postprocess_pixel(row[x], row[x > 0 ? x - 1 : 0],
                                       row[x + 1 < w ? x + 1 : w - 1],
                                       up[x], dn[x]);
    }
}

#ifdef __ARM_NEON
/* Fast NEON path for the Cortex-A7. The horizontal pass converts a 320px
 * source row to biased planar bytes (pixel - 128, so they fit signed bytes)
 * and runs 8 output pixels through a 16-byte NEON table lookup (vtbl) per
 * tap, accumulating four Q15 taps in 32-bit lanes. The vertical pass uses
 * Q7 weights in signed 8-bit multiply-adds over the biased planar rows and
 * keeps three padded 16-bit rows in a ring; the post-process is fused per
 * row and writes the panel with one vst4_u8. This is the sharp Catmull-Rom
 * look with the per-channel 0.3 definition, contrast and black level. */
struct xblk {
    uint16_t base;           /* first source column in the 16-byte table */
    uint8_t validmask;       /* bit i set if output pixel i has valid taps */
    uint8_t idx[4][8];       /* table offsets, one row per tap */
    int8_t w[4][8];          /* Q7 weights, sum 128 per valid pixel */
};
static struct xblk g_xblk[60];
static int8_t g_wy[360][4];   /* Q7 vertical weights, sum 128 per row */
static int g_xblk_ready;

/* Quantise four Q15 taps to signed 8-bit weights with a forced sum of 128.
 * Fits the biased s8 pixel lanes used by the vtbl/madd passes. */
static void quantize_q7(const int32_t w[4], int8_t out[4])
{
    int q[4] = { 0, 0, 0, 0 }, sum = 0;
    for (int k = 0; k < 4; k++) {
        int v = ir_round_d((double)w[k] * 128.0 / 32768.0);
        if (v > 127) v = 127;
        if (v < -128) v = -128;
        q[k] = v;
        sum += v;
    }
    int diff = 128 - sum;
    for (int pass = 0; pass < 2 && diff; pass++) {
        for (int k = 1; k < 4 && diff; k++) {
            int nq = q[k] + diff;
            if (nq > 127) nq = 127;
            if (nq < -128) nq = -128;
            diff -= nq - q[k];
            q[k] = nq;
        }
    }
    for (int k = 0; k < 4; k++)
        out[k] = (int8_t)q[k];
}

static void build_scale_tables(const struct ctap *xtaps, const struct ctap *ytaps)
{
    for (int b = 0; b < 60; b++) {
        struct xblk *blk = &g_xblk[b];
        int min_idx = SOURCE_WIDTH - 1, max_idx = 0;
        uint8_t mask = 0;
        for (int i = 0; i < 8; i++) {
            const struct ctap *t = &xtaps[b * 8 + i];
            if (!t->valid) {
                for (int k = 0; k < 4; k++)
                    blk->w[k][i] = 0;
                continue;
            }
            mask |= (uint8_t)(1u << i);
            for (int k = 0; k < 4; k++) {
                if (t->idx[k] < min_idx) min_idx = t->idx[k];
                if (t->idx[k] > max_idx) max_idx = t->idx[k];
            }
        }
        int base = min_idx;
        if (base > SOURCE_WIDTH - 16)
            base = SOURCE_WIDTH - 16;
        if (max_idx - base > 15)
            base = max_idx - 15;
        if (base < 0)
            base = 0;
        blk->base = (uint16_t)base;
        blk->validmask = mask;
        for (int i = 0; i < 8; i++) {
            const struct ctap *t = &xtaps[b * 8 + i];
            if (!t->valid)
                continue;
            int32_t wt[4];
            for (int k = 0; k < 4; k++) {
                int off = t->idx[k] - base;
                if (off < 0) off = 0;
                if (off > 15) off = 15;
                blk->idx[k][i] = (uint8_t)off;
                wt[k] = t->w[k];
            }
            int8_t q[4];
            quantize_q7(wt, q);
            for (int k = 0; k < 4; k++)
                blk->w[k][i] = q[k];
        }
    }
    for (int y = 0; y < 360; y++) {
        const struct ctap *t = &ytaps[y];
        if (t->valid) {
            int32_t wt[4] = { t->w[0], t->w[1], t->w[2], t->w[3] };
            quantize_q7(wt, g_wy[y]);
        } else {
            for (int k = 0; k < 4; k++)
                g_wy[y][k] = 0;
        }
    }
    g_xblk_ready = 1;
}

static inline void cubic_h_channel(int8x8x2_t tbl, int8_t *dst,
                                   int8x8_t i0, int8x8_t i1, int8x8_t i2, int8x8_t i3,
                                   int8x8_t w0, int8x8_t w1, int8x8_t w2, int8x8_t w3,
                                   int16x8_t round64, int16x8_t lo_lim, int16x8_t hi_lim)
{
    int16x8_t a = vmull_s8(vtbl2_s8(tbl, i0), w0);
    a = vmlal_s8(a, vtbl2_s8(tbl, i1), w1);
    a = vmlal_s8(a, vtbl2_s8(tbl, i2), w2);
    a = vmlal_s8(a, vtbl2_s8(tbl, i3), w3);
    a = vaddq_s16(a, round64);
    a = vshrq_n_s16(a, 7);
    a = vminq_s16(vmaxq_s16(a, lo_lim), hi_lim);
    vst1_s8(dst, vmovn_s16(a));
}

static __attribute__((noinline)) void fast_horizontal_row(const uint32_t *srow,
                                                          int8_t *dr, int8_t *dg, int8_t *db)
{
    static __thread int8_t sx[3][SOURCE_WIDTH] __attribute__((aligned(16)));
    uint8x16_t bias = vdupq_n_u8(128);
    for (int x = 0; x < SOURCE_WIDTH; x += 16) {
        uint8x16x4_t p = vld4q_u8((const uint8_t *)(srow + x));
        vst1q_s8(sx[0] + x, vreinterpretq_s8_u8(vsubq_u8(p.val[2], bias)));
        vst1q_s8(sx[1] + x, vreinterpretq_s8_u8(vsubq_u8(p.val[1], bias)));
        vst1q_s8(sx[2] + x, vreinterpretq_s8_u8(vsubq_u8(p.val[0], bias)));
    }
    int16x8_t round64 = vdupq_n_s16(64), lo_lim = vdupq_n_s16(-128), hi_lim = vdupq_n_s16(127);
    for (int b = 0; b < 60; b++) {
        const struct xblk *blk = &g_xblk[b];
        int base = blk->base;
        int8x8x2_t t0, t1, t2;
        t0.val[0] = vld1_s8(sx[0] + base);
        t0.val[1] = vld1_s8(sx[0] + base + 8);
        t1.val[0] = vld1_s8(sx[1] + base);
        t1.val[1] = vld1_s8(sx[1] + base + 8);
        t2.val[0] = vld1_s8(sx[2] + base);
        t2.val[1] = vld1_s8(sx[2] + base + 8);
        int8x8_t i0 = vld1_s8((const int8_t *)blk->idx[0]);
        int8x8_t i1 = vld1_s8((const int8_t *)blk->idx[1]);
        int8x8_t i2 = vld1_s8((const int8_t *)blk->idx[2]);
        int8x8_t i3 = vld1_s8((const int8_t *)blk->idx[3]);
        int8x8_t w0 = vld1_s8(blk->w[0]);
        int8x8_t w1 = vld1_s8(blk->w[1]);
        int8x8_t w2 = vld1_s8(blk->w[2]);
        int8x8_t w3 = vld1_s8(blk->w[3]);
        int x = b * 8;
        cubic_h_channel(t0, dr + x, i0, i1, i2, i3, w0, w1, w2, w3, round64, lo_lim, hi_lim);
        cubic_h_channel(t1, dg + x, i0, i1, i2, i3, w0, w1, w2, w3, round64, lo_lim, hi_lim);
        cubic_h_channel(t2, db + x, i0, i1, i2, i3, w0, w1, w2, w3, round64, lo_lim, hi_lim);
        if (blk->validmask != 0xff) {
            for (int i = 0; i < 8; i++) {
                if (!(blk->validmask & (1u << i))) {
                    dr[x + i] = -128;
                    dg[x + i] = -128;
                    db[x + i] = -128;
                }
            }
        }
    }
}

static __attribute__((noinline)) void fast_vertical_row(const int8_t *r0, const int8_t *r1,
                                                        const int8_t *r2, const int8_t *r3,
                                                        uint16_t *out, int count,
                                                        const int8_t wq[4])
{
    int8x8_t w0 = vdup_n_s8(wq[0]);
    int8x8_t w1 = vdup_n_s8(wq[1]);
    int8x8_t w2 = vdup_n_s8(wq[2]);
    int8x8_t w3 = vdup_n_s8(wq[3]);
    int16x8_t round64 = vdupq_n_s16(64), bias128 = vdupq_n_s16(128);
    int16x8_t zero = vdupq_n_s16(0), max255 = vdupq_n_s16(255);
    int x = 0;
    for (; x + 8 <= count; x += 8) {
        int16x8_t a = vmull_s8(vld1_s8(r0 + x), w0);
        a = vmlal_s8(a, vld1_s8(r1 + x), w1);
        a = vmlal_s8(a, vld1_s8(r2 + x), w2);
        a = vmlal_s8(a, vld1_s8(r3 + x), w3);
        a = vaddq_s16(a, round64);
        a = vshrq_n_s16(a, 7);
        a = vaddq_s16(a, bias128);
        a = vminq_s16(vmaxq_s16(a, zero), max255);
        vst1q_u16(out + x, vreinterpretq_u16_s16(a));
    }
    uint16_t *o = out + x;
    for (; x < count; x++) {
        int32_t s = (int32_t)r0[x] * wq[0] + (int32_t)r1[x] * wq[1] +
                    (int32_t)r2[x] * wq[2] + (int32_t)r3[x] * wq[3];
        *o++ = (uint16_t)clamp255(((s + 64) >> 7) + 128);
    }
}

/* The scale post-process sharpens R, G and B separately with a 0.3 unsharp
 * mask, then applies the 5% contrast and two-level black point as one affine
 * gain (Q15 1.0583) and offset (-8). It replaces the green-only detail pass
 * that looked softer than the earlier Catmull-Rom build. The ring rows are
 * padded by one pixel on each side, so every group of 8 pixels uses NEON. */
static inline int16x8_t postprocess_chan8(uint16x8_t c, uint16x8_t l, uint16x8_t r,
                                          uint16x8_t u, uint16x8_t d, int16x8_t blur_k,
                                          int16x8_t sharpen_k, int16x8_t gain_k,
                                          int16x8_t offset8)
{
    /* round(sum * 6554 / 32768) equals floor((sum + 2) / 5) for 0..1275. */
    int16x8_t sum = vreinterpretq_s16_u16(
        vaddq_u16(vaddq_u16(c, l), vaddq_u16(vaddq_u16(r, u), d)));
    int16x8_t blur = vqrdmulhq_s16(sum, blur_k);
    int16x8_t a = vreinterpretq_s16_u16(c);
    a = vaddq_s16(a, vqrdmulhq_s16(vsubq_s16(a, blur), sharpen_k));
    a = vaddq_s16(a, vqrdmulhq_s16(a, gain_k));
    a = vsubq_s16(a, offset8);
    return vminq_s16(vmaxq_s16(a, vdupq_n_s16(0)), vdupq_n_s16(255));
}

static __attribute__((noinline)) void legacy_postprocess_row(
    uint32_t *out, const uint16_t *cur_r, const uint16_t *cur_g, const uint16_t *cur_b,
    const uint16_t *up_r, const uint16_t *up_g, const uint16_t *up_b,
    const uint16_t *dn_r, const uint16_t *dn_g, const uint16_t *dn_b, int w)
{
    const int16x8_t blur_k = vdupq_n_s16(6554);
    const int16x8_t sharpen_k = vdupq_n_s16(9830);
    const int16x8_t gain_k = vdupq_n_s16(1910);
    const int16x8_t offset8 = vdupq_n_s16(8);
    for (int x = 0; x < w; x += 8) {
        uint8x8x4_t pix;
        pix.val[0] = vmovn_u16(vreinterpretq_u16_s16(postprocess_chan8(
            vld1q_u16(cur_b + x), vld1q_u16(cur_b + x - 1), vld1q_u16(cur_b + x + 1),
            vld1q_u16(up_b + x), vld1q_u16(dn_b + x), blur_k, sharpen_k, gain_k, offset8)));
        pix.val[1] = vmovn_u16(vreinterpretq_u16_s16(postprocess_chan8(
            vld1q_u16(cur_g + x), vld1q_u16(cur_g + x - 1), vld1q_u16(cur_g + x + 1),
            vld1q_u16(up_g + x), vld1q_u16(dn_g + x), blur_k, sharpen_k, gain_k, offset8)));
        pix.val[2] = vmovn_u16(vreinterpretq_u16_s16(postprocess_chan8(
            vld1q_u16(cur_r + x), vld1q_u16(cur_r + x - 1), vld1q_u16(cur_r + x + 1),
            vld1q_u16(up_r + x), vld1q_u16(dn_r + x), blur_k, sharpen_k, gain_k, offset8)));
        pix.val[3] = vdup_n_u8(0);
        vst4_u8((uint8_t *)(out + x), pix);
    }
}

/* Scale output rows [y0, y1). Horizontal rows and vertical rows are made on
 * demand into small per-thread rings that stay in L1 instead of writing the
 * whole 345 KB planar image out and reading it back. The rings let two
 * threads scale the top and bottom halves of a frame at the same time. */
static __attribute__((noinline)) void fast_scale_band(struct ir_scale_out *panel, struct surface *surface,
                                                      int y0, int y1)
{
    int w = panel->width, h = panel->height;
    static __thread int8_t hrows[5][3][480] __attribute__((aligned(16)));
    static __thread int hrow_tag[5];
    static __thread uint16_t ring_r[3][512] __attribute__((aligned(16)));
    static __thread uint16_t ring_g[3][512] __attribute__((aligned(16)));
    static __thread uint16_t ring_b[3][512] __attribute__((aligned(16)));
    static __thread int ring_tag[3];
    for (int i = 0; i < 5; i++)
        hrow_tag[i] = -1;
    for (int i = 0; i < 3; i++)
        ring_tag[i] = -1;
    for (int out_y = y0; out_y < y1; out_y++) {
        int need[3] = { out_y > 0 ? out_y - 1 : out_y, out_y,
                        out_y + 1 < h ? out_y + 1 : out_y };
        for (int n = 0; n < 3; n++) {
            int vy = need[n];
            int slot = vy % 3;
            if (ring_tag[slot] == vy)
                continue;
            uint16_t *rr = ring_r[slot] + 16, *rg = ring_g[slot] + 16, *rb = ring_b[slot] + 16;
            const struct ctap *t = &surface->y_ctaps[vy];
            if (!t->valid) {
                memset(rr, 0, 480u * 2);
                memset(rg, 0, 480u * 2);
                memset(rb, 0, 480u * 2);
            } else {
                const int8_t *p[4];
                for (int k = 0; k < 4; k++) {
                    int sr = t->idx[k];
                    int hs = sr % 5;
                    if (hrow_tag[hs] != sr) {
                        fast_horizontal_row(surface->source + (size_t)sr * SOURCE_WIDTH,
                                            hrows[hs][0], hrows[hs][1], hrows[hs][2]);
                        hrow_tag[hs] = sr;
                    }
                    p[k] = hrows[hs][0];
                }
                fast_vertical_row(p[0], p[1], p[2], p[3], rr, 480, g_wy[vy]);
                fast_vertical_row(p[0] + 480, p[1] + 480, p[2] + 480, p[3] + 480, rg, 480, g_wy[vy]);
                fast_vertical_row(p[0] + 960, p[1] + 960, p[2] + 960, p[3] + 960,
                                  rb, 480, g_wy[vy]);
            }
            rr[-1] = rr[0]; rr[480] = rr[479];
            rg[-1] = rg[0]; rg[480] = rg[479];
            rb[-1] = rb[0]; rb[480] = rb[479];
            ring_tag[slot] = vy;
        }
        int cs = need[1] % 3, us = need[0] % 3, ds = need[2] % 3;
        uint32_t *out = (uint32_t *)((uint8_t *)panel->pixels +
                                     (size_t)out_y * (size_t)panel->stride);
        legacy_postprocess_row(out, ring_r[cs] + 16, ring_g[cs] + 16, ring_b[cs] + 16,
                               ring_r[us] + 16, ring_g[us] + 16, ring_b[us] + 16,
                               ring_r[ds] + 16, ring_g[ds] + 16, ring_b[ds] + 16, w);
    }
}

/* Second scaler thread: the presenter scales the top half while this one
 * scales the bottom half. Keeps the sharp Catmull-Rom look inside 16.7 ms. */
static struct {
    pthread_mutex_t lock;
    pthread_cond_t wake;
    pthread_cond_t done;
    struct ir_scale_out *panel;
    struct surface *surface;
    int y0, y1;
    int pending;
    int started;
    pthread_t thread;
} g_scale = {
    .lock = PTHREAD_MUTEX_INITIALIZER,
    .wake = PTHREAD_COND_INITIALIZER,
    .done = PTHREAD_COND_INITIALIZER,
};

static void *scale_worker(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_scale.lock);
        while (!g_scale.pending)
            pthread_cond_wait(&g_scale.wake, &g_scale.lock);
        struct ir_scale_out *panel = g_scale.panel;
        struct surface *surface = g_scale.surface;
        int y0 = g_scale.y0, y1 = g_scale.y1;
        pthread_mutex_unlock(&g_scale.lock);
        fast_scale_band(panel, surface, y0, y1);
        pthread_mutex_lock(&g_scale.lock);
        g_scale.pending = 0;
        pthread_cond_broadcast(&g_scale.done);
        pthread_mutex_unlock(&g_scale.lock);
    }
    return NULL;
}

static __attribute__((noinline)) void ir_fast_scale_frame(struct ir_scale_out *panel, struct surface *surface)
{
    int h = panel->height;
    ir_prepare_surface(surface);
    if (!g_xblk_ready)
        build_scale_tables(surface->x_ctaps, surface->y_ctaps);
    if (h < 8) {
        fast_scale_band(panel, surface, 0, h);
        return;
    }
    if (!g_scale.started) {
        if (pthread_create(&g_scale.thread, NULL, scale_worker, NULL) != 0) {
            fast_scale_band(panel, surface, 0, h);
            return;
        }
        g_scale.started = 1;
    }
    int mid = h / 2;
    pthread_mutex_lock(&g_scale.lock);
    g_scale.panel = panel;
    g_scale.surface = surface;
    g_scale.y0 = mid;
    g_scale.y1 = h;
    g_scale.pending = 1;
    pthread_cond_signal(&g_scale.wake);
    pthread_mutex_unlock(&g_scale.lock);
    fast_scale_band(panel, surface, 0, mid);
    pthread_mutex_lock(&g_scale.lock);
    while (g_scale.pending)
        pthread_cond_wait(&g_scale.done, &g_scale.lock);
    pthread_mutex_unlock(&g_scale.lock);
}
#endif

/* Fast plain bilinear 1.5x scaler for the 320x240 -> 480x360 panel, used when
 * image enhancement is off. The enhanced path uses the Catmull-Rom bicubic
 * scaler above with the per-channel sharpen/contrast/black post-process, the
 * sharp "retina" look from the 2026-12-17/18 build. */
struct btap {
    uint16_t i0, i1, f;   /* source indices and Q8 fraction (0..256) */
};
static struct btap g_bx[480], g_by[360];
static int g_btaps_ready;

static __attribute__((unused)) void build_bilinear_taps(void)
{
    for (int i = 0; i < 480; i++) {
        double u = ((double)i + 0.5) * (double)SOURCE_WIDTH / 480.0 - 0.5;
        if (u < 0.0) u = 0.0;
        if (u > (double)(SOURCE_WIDTH - 1)) u = (double)(SOURCE_WIDTH - 1);
        int i0 = ir_floor_d(u);
        if (i0 >= SOURCE_WIDTH - 1) i0 = SOURCE_WIDTH - 2;
        double f = u - (double)i0;
        if (f < 0.0) f = 0.0;
        if (f > 1.0) f = 1.0;
        g_bx[i].i0 = (uint16_t)i0;
        g_bx[i].i1 = (uint16_t)(i0 + 1);
        g_bx[i].f = (uint16_t)ir_round_d(f * 256.0);
    }
    for (int i = 0; i < 360; i++) {
        double u = ((double)i + 0.5) * (double)SOURCE_HEIGHT / 360.0 - 0.5;
        if (u < 0.0) u = 0.0;
        if (u > (double)(SOURCE_HEIGHT - 1)) u = (double)(SOURCE_HEIGHT - 1);
        int i0 = ir_floor_d(u);
        if (i0 >= SOURCE_HEIGHT - 1) i0 = SOURCE_HEIGHT - 2;
        double f = u - (double)i0;
        if (f < 0.0) f = 0.0;
        if (f > 1.0) f = 1.0;
        g_by[i].i0 = (uint16_t)i0;
        g_by[i].i1 = (uint16_t)(i0 + 1);
        g_by[i].f = (uint16_t)ir_round_d(f * 256.0);
    }
    g_btaps_ready = 1;
}

static inline uint32_t bilinear_lerp(uint32_t a, uint32_t b, unsigned f)
{
    unsigned g = 256u - f;
    /* Both terms must be summed before the shift and mask: each channel's
     * weight is complementary, so the lanes cannot overflow, and the single
     * round constant then applies once. Shifting and rounding each term on
     * its own overflowed into the other channels and turned white cyan. */
    unsigned rb = (((a & 0x00ff00ffu) * g + (b & 0x00ff00ffu) * f + 0x00800080u) >> 8) & 0x00ff00ffu;
    unsigned gr = ((((a >> 8) & 0xffu) * g + ((b >> 8) & 0xffu) * f + 0x80u) >> 8) & 0xffu;
    return rb | (gr << 8);
}

/* 320 -> 480 bilinear row with the 1.5x tap pattern unrolled (the six
 * outputs per four source pixels repeat with weights 213, 128, 43, 213, 128,
 * 43). The constants let the compiler inline the blends: 1.8 ms per frame
 * instead of 3.4 ms for a table loop, with identical output pixels. */
static void bilinear_horizontal_row(const uint32_t *srow, uint32_t *drow)
{
    drow[0] = srow[0];
    for (int x = 1; x < 6; x++) {
        const struct btap *t = &g_bx[x];
        drow[x] = bilinear_lerp(srow[t->i0], srow[t->i1], t->f);
    }
    for (int k = 1; k <= 78; k++) {
        const uint32_t *sp = srow + 4 * k - 1;
        uint32_t s0 = sp[0], s1 = sp[1], s2 = sp[2], s3 = sp[3], s4 = sp[4], s5 = sp[5];
        uint32_t *dp = drow + 6 * k;
        dp[0] = bilinear_lerp(s0, s1, 213);
        dp[1] = bilinear_lerp(s1, s2, 128);
        dp[2] = bilinear_lerp(s2, s3, 43);
        dp[3] = bilinear_lerp(s2, s3, 213);
        dp[4] = bilinear_lerp(s3, s4, 128);
        dp[5] = bilinear_lerp(s4, s5, 43);
    }
    for (int x = 474; x < 480; x++) {
        const struct btap *t = &g_bx[x];
        drow[x] = bilinear_lerp(srow[t->i0], srow[t->i1], t->f);
    }
}

static void scale_frame_bilinear(struct ir_scale_out *panel, struct surface *surface)
{
    uint32_t *inter = surface->intermediate;
    const uint32_t *src = surface->source;
    int w = panel->width, h = panel->height;

    if (!g_btaps_ready)
        build_bilinear_taps();
    for (int y = 0; y < SOURCE_HEIGHT; y++)
        bilinear_horizontal_row(src + (size_t)y * SOURCE_WIDTH,
                                inter + (size_t)y * 480);
    for (int y = 0; y < h; y++) {
        const struct btap *t = &g_by[y];
        const uint32_t *row0 = inter + (size_t)t->i0 * 480;
        const uint32_t *row1 = inter + (size_t)t->i1 * 480;
        uint32_t *out = (uint32_t *)((uint8_t *)panel->pixels +
                                     (size_t)y * (size_t)panel->stride);
        unsigned f = t->f;
        int x = 0;
#ifdef __ARM_NEON
        /* The vertical pass is contiguous: 16 XRGB pixels at a time, four
         * 8-bit channels widened to 16-bit lanes and blended in parallel. */
        uint16x8_t w0 = vdupq_n_u16((uint16_t)(256u - f));
        uint16x8_t w1 = vdupq_n_u16((uint16_t)f);
        uint16x8_t half = vdupq_n_u16(128u);
        for (; x + 16 <= w; x += 16) {
            uint8x16x4_t va = vld4q_u8((const uint8_t *)(row0 + x));
            uint8x16x4_t vb = vld4q_u8((const uint8_t *)(row1 + x));
            uint8x16x4_t res;
            for (int c = 0; c < 4; c++) {
                uint16x8_t a_lo = vmovl_u8(vget_low_u8(va.val[c]));
                uint16x8_t a_hi = vmovl_u8(vget_high_u8(va.val[c]));
                uint16x8_t b_lo = vmovl_u8(vget_low_u8(vb.val[c]));
                uint16x8_t b_hi = vmovl_u8(vget_high_u8(vb.val[c]));
                uint16x8_t s_lo = vmlaq_u16(vmlaq_u16(half, a_lo, w0), b_lo, w1);
                uint16x8_t s_hi = vmlaq_u16(vmlaq_u16(half, a_hi, w0), b_hi, w1);
                res.val[c] = vcombine_u8(vshrn_n_u16(s_lo, 8),
                                         vshrn_n_u16(s_hi, 8));
            }
            vst4q_u8((uint8_t *)(out + x), res);
        }
#endif
        for (; x < w; x++)
            out[x] = bilinear_lerp(row0[x], row1[x], f);
    }
}

/* Scale one 320x240 frame into the mapped panel: the sharp Catmull-Rom
 * bicubic resample with the per-channel 0.3 definition/contrast/black pass
 * when image enhancement is on (the owner's pin-sharp earlier build), or the
 * plain bilinear 1.5x scale when it is off. This is the single scaler used by
 * the vPod guest and every Iridium screen. */
static void ir_scale_frame(struct ir_scale_out *panel, struct surface *surface, int enhance)
{
    ir_prepare_surface(surface);
    if (!enhance) {
        scale_frame_bilinear(panel, surface);
        return;
    }
#ifdef __ARM_NEON
    ir_fast_scale_frame(panel, surface);
#else
    uint32_t *inter = surface->intermediate;
    uint32_t *scaled = surface->scaled;
    int w = panel->width, h = panel->height;

    for (int y = 0; y < SOURCE_HEIGHT; y++) {
        const uint32_t *srow = surface->source + (size_t)y * SOURCE_WIDTH;
        uint32_t *drow = inter + (size_t)y * (size_t)w;
        for (int x = 0; x < w; x++) {
            const struct ctap *t = &surface->x_ctaps[x];
            if (!t->valid) {
                drow[x] = 0;
                continue;
            }
            int32_t r = 0, g = 0, b = 0;
            for (int k = 0; k < 4; k++) {
                uint32_t c = srow[t->idx[k]];
                int32_t wt = t->w[k];
                r += (int32_t)((c >> 16) & 255u) * wt;
                g += (int32_t)((c >> 8) & 255u) * wt;
                b += (int32_t)(c & 255u) * wt;
            }
            drow[x] = ((uint32_t)clamp255((r + 16384) >> 15) << 16) |
                      ((uint32_t)clamp255((g + 16384) >> 15) << 8) |
                      (uint32_t)clamp255((b + 16384) >> 15);
        }
    }
    for (int y = 0; y < h; y++) {
        const struct ctap *t = &surface->y_ctaps[y];
        uint32_t *out = scaled + (size_t)y * (size_t)w;
        if (!t->valid) {
            memset(out, 0, (size_t)w * 4u);
            continue;
        }
        const uint32_t *r0 = inter + (size_t)t->idx[0] * (size_t)w;
        const uint32_t *r1 = inter + (size_t)t->idx[1] * (size_t)w;
        const uint32_t *r2 = inter + (size_t)t->idx[2] * (size_t)w;
        const uint32_t *r3 = inter + (size_t)t->idx[3] * (size_t)w;
        for (int x = 0; x < w; x++) {
            uint32_t p[4] = { r0[x], r1[x], r2[x], r3[x] };
            int32_t cr = 0, cg = 0, cb = 0;
            for (int k = 0; k < 4; k++) {
                cr += (int32_t)((p[k] >> 16) & 255u) * t->w[k];
                cg += (int32_t)((p[k] >> 8) & 255u) * t->w[k];
                cb += (int32_t)(p[k] & 255u) * t->w[k];
            }
            out[x] = ((uint32_t)clamp255((cr + 16384) >> 15) << 16) |
                     ((uint32_t)clamp255((cg + 16384) >> 15) << 8) |
                     (uint32_t)clamp255((cb + 16384) >> 15);
        }
    }
    scale_postprocess(panel, surface);
#endif
}



/* ---- Shared presentation and settings ---- */
#define IR_UPSCALE_SETTING "/data/iridium/upscale"
#define IR_ENHANCE_SETTING "/data/iridium/enhance"

static __attribute__((unused)) int ir_setting_read(const char *path, const char *env, int def)
{
    const char *e = env ? getenv(env) : NULL;
    if (e && *e)
        return !(e[0] == '0' || (e[0] == 'o' && e[1] == 'f'));
    FILE *f = fopen(path, "r");
    if (!f)
        return def;
    char b[16] = { 0 };
    size_t n = fread(b, 1, sizeof(b) - 1, f);
    fclose(f);
    if (n == 0)
        return def;
    if (b[0] == '0' || (b[0] == 'o' && b[1] == 'f'))
        return 0;
    return 1;
}

static __attribute__((unused)) int ir_upscale_setting(void)
{
    return ir_setting_read(IR_UPSCALE_SETTING, "IRIDIUM_UPSCALE", 1);
}

static __attribute__((unused)) int ir_enhance_setting(void)
{
    return ir_setting_read(IR_ENHANCE_SETTING, "IRIDIUM_ENHANCE", 1);
}

static __attribute__((unused)) int ir_upscale_save(int on)
{
    mkdir("/data/iridium", 0755);
    FILE *f = fopen(IR_UPSCALE_SETTING ".tmp", "w");
    if (!f)
        return -1;
    fputs(on ? "1\n" : "0\n", f);
    if (fclose(f) != 0 || rename(IR_UPSCALE_SETTING ".tmp", IR_UPSCALE_SETTING) != 0)
        return -1;
    return 0;
}

/* Copy the 320x240 picture 1:1 in the centre of the panel with black
 * borders (the upscale-off mode), no interpolation. */
static __attribute__((unused)) void ir_present_native_240p(struct ir_scale_out *out, const uint32_t *src)
{
    int x0 = (out->width - SOURCE_WIDTH) / 2;
    int y0 = (out->height - SOURCE_HEIGHT) / 2;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    int copy_w = out->width < SOURCE_WIDTH ? out->width : SOURCE_WIDTH;
    int copy_h = out->height < SOURCE_HEIGHT ? out->height : SOURCE_HEIGHT;
    uint8_t *base = (uint8_t *)out->pixels;
    for (int y = 0; y < out->height; y++)
        memset(base + (size_t)y * (size_t)out->stride, 0, (size_t)out->width * 4u);
    for (int y = 0; y < copy_h; y++) {
        uint32_t *dst = (uint32_t *)(base + (size_t)(y0 + y) * (size_t)out->stride) + x0;
        memcpy(dst, src + (size_t)y * SOURCE_WIDTH, (size_t)copy_w * 4u);
    }
}

/* Present any 320x240 XRGB picture through the guest's own path. surface is
 * caller-owned scratch (kept out of the stack). Returns 1 if scaled, 0 if
 * presented native/centred. */
static int ir_present_240p(struct ir_scale_out *out, const uint32_t *src,
                           struct surface *surface, int upscale, int enhance)
{
    if (!upscale || out->width != 480 || out->height != 360) {
        ir_present_native_240p(out, src);
        return 0;
    }
    if (surface->source != src)
        memcpy(surface->source, src, sizeof(surface->source));
    ir_prepare_surface(surface);
    ir_scale_frame(out, surface, enhance);
    return 1;
}

#endif
