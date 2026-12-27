/* RGB565 to the guest's planar YUV video frame: see s5l8702.h.
 *
 * This is the machine-independent part of the Classic decoder sink. It is a
 * header-only inline so a host test can check the conversion without mapping
 * guest DRAM. The guest's own scaler takes this source to its destination.
 */
#ifndef VIDEO_YUV_H
#define VIDEO_YUV_H
#include <string.h>
#include "s5l8702.h"

/* BT.601 limited-range. Chroma is the nearest luma sample of each block: a
 * decoder's frame is already filtered, and this keeps the write one pass. */
static inline void s5l8702_rgb565_to_plane(const struct s5l_video_plane *p,
                                           const uint8_t *rgb, int width, int height) {
    /* Per-channel terms: the arithmetic is the same as the per-pixel BT.601
     * form, but a frame lands in the guest's plane between its 30 pictures a
     * second without stalling housekeeping for a division on every pixel. */
    static int y_r[32], y_g[64], y_b[32];
    static int u_r[32], u_g[64], u_b[32];
    static int v_r[32], v_g[64], v_b[32];
    static int ready;
    if (!ready) {
        for (int i = 0; i < 32; i++) {
            int r = (i << 3) | (i >> 2);
            int b = r;
            y_r[i] = 66 * r;  u_r[i] = -38 * r;  v_r[i] = 112 * r;
            y_b[i] = 25 * b;  u_b[i] = 112 * b;  v_b[i] = -18 * b;
        }
        for (int i = 0; i < 64; i++) {
            int g = (i << 2) | (i >> 4);
            y_g[i] = 129 * g; u_g[i] = -74 * g;  v_g[i] = -94 * g;
        }
        ready = 1;
    }
    if (p->width <= 0 || p->height <= 0) return;

    int xmap[1024];
    int use_map = p->width <= (int)(sizeof xmap / sizeof xmap[0]);
    if (use_map)
        for (int dx = 0; dx < p->width; dx++)
            xmap[dx] = (int)((uint32_t)dx * (uint32_t)width / (uint32_t)p->width);

    int sub = p->subsample;
    int by2 = (sub != 444);
    for (int dy = 0; dy < p->height; dy++) {
        int sy = (int)((uint32_t)dy * (uint32_t)height / (uint32_t)p->height);
        const uint8_t *srow = rgb + (size_t)sy * (size_t)width * 2u;
        uint8_t *yrow = p->y + (size_t)dy * (size_t)p->y_stride;
        int uy = dy / (sub == 420 ? 2 : 1);
        uint8_t *urow = p->u + (size_t)uy * (size_t)p->uv_stride;
        uint8_t *vrow = p->v + (size_t)uy * (size_t)p->uv_stride;
        int chroma_dy = (sub == 444 || sub == 422 || (dy & 1) == 0);
        for (int dx = 0; dx < p->width; dx++) {
            int sx = use_map ? xmap[dx]
                             : (int)((uint32_t)dx * (uint32_t)width / (uint32_t)p->width);
            const uint8_t *sp = srow + (size_t)sx * 2u;
            uint32_t px = (uint32_t)sp[0] | ((uint32_t)sp[1] << 8);
            int r5 = (int)(px >> 11), g6 = (int)((px >> 5) & 63u), b5 = (int)(px & 31u);
            int yy = ((y_r[r5] + y_g[g6] + y_b[b5] + 128) >> 8) + 16;
            yrow[dx] = (uint8_t)(yy < 0 ? 0 : yy > 255 ? 255 : yy);
            if (chroma_dy && (sub == 444 || (dx & 1) == 0)) {
                int uu = ((u_r[r5] + u_g[g6] + u_b[b5] + 128) >> 8) + 128;
                int vv = ((v_r[r5] + v_g[g6] + v_b[b5] + 128) >> 8) + 128;
                int cx = by2 ? (dx >> 1) : dx;
                urow[cx] = (uint8_t)(uu < 0 ? 0 : uu > 255 ? 255 : uu);
                vrow[cx] = (uint8_t)(vv < 0 ? 0 : vv > 255 ? 255 : vv);
            }
        }
    }
}

/* Planar YUV420 (tight Y, then U, then V, as sws_scale writes it) to the
 * guest's planar video plane. Same geometry and subsampling rules as the
 * RGB565 conversion above; the common same-size 4:2:0 case is row copies. */
static inline void s5l8702_yuv420_to_plane(const struct s5l_video_plane *p,
                                           const uint8_t *yuv, int width, int height) {
    if (p->width <= 0 || p->height <= 0 || width < 2 || height < 2 ||
        (width & 1) || (height & 1))
        return;
    const uint8_t *sy = yuv;
    const uint8_t *su = yuv + (size_t)width * (size_t)height;
    const uint8_t *sv = su + (size_t)(width / 2) * (size_t)(height / 2);
    int sw2 = width / 2, sh2 = height / 2;
    int dw = p->width, dh = p->height, sub = p->subsample;
    int xmap[1024];
    int use_map = dw <= (int)(sizeof xmap / sizeof xmap[0]);
    if (use_map)
        for (int dx = 0; dx < dw; dx++)
            xmap[dx] = (int)((uint32_t)dx * (uint32_t)width / (uint32_t)dw);
    int chroma_rows = sub == 420 ? (dh + 1) / 2 : dh;
    for (int dy = 0; dy < dh; dy++) {
        int syy = (int)((uint32_t)dy * (uint32_t)height / (uint32_t)dh);
        const uint8_t *srow = sy + (size_t)syy * (size_t)width;
        uint8_t *yrow = p->y + (size_t)dy * (size_t)p->y_stride;
        if (width == dw) {
            memcpy(yrow, srow, (size_t)dw);
        } else {
            for (int dx = 0; dx < dw; dx++) {
                int sx = use_map ? xmap[dx]
                                 : (int)((uint32_t)dx * (uint32_t)width / (uint32_t)dw);
                yrow[dx] = srow[sx];
            }
        }
        if (sub == 420 && (dy & 1)) continue;
        int cy = (sub == 420) ? dy / 2 : dy;
        int uy = (int)((uint32_t)cy * (uint32_t)sh2 / (uint32_t)chroma_rows);
        const uint8_t *urow = su + (size_t)uy * (size_t)sw2;
        const uint8_t *vrow = sv + (size_t)uy * (size_t)sw2;
        uint8_t *du = p->u + (size_t)cy * (size_t)p->uv_stride;
        uint8_t *dv = p->v + (size_t)cy * (size_t)p->uv_stride;
        if (sub == 444) {
            for (int dx = 0; dx < dw; dx++) {
                int sx = (use_map ? xmap[dx]
                                  : (int)((uint32_t)dx * (uint32_t)width / (uint32_t)dw)) / 2;
                du[dx] = urow[sx]; dv[dx] = vrow[sx];
            }
        } else {
            for (int dx = 0; dx + 1 < dw; dx += 2) {
                int sx = (use_map ? xmap[dx]
                                  : (int)((uint32_t)dx * (uint32_t)width / (uint32_t)dw)) / 2;
                du[dx / 2] = urow[sx]; dv[dx / 2] = vrow[sx];
            }
            if (dw & 1) {
                int sx = sw2 - 1;
                du[dw / 2] = urow[sx]; dv[dw / 2] = vrow[sx];
            }
        }
    }
}

#endif
