/* RGB565 to the guest's planar YUV video frame: see s5l8702.h.
 *
 * This is the machine-independent part of the Classic decoder sink. It is a
 * header-only inline so a host test can check the conversion without mapping
 * guest DRAM. The guest's own scaler takes this source to its destination.
 */
#ifndef VIDEO_YUV_H
#define VIDEO_YUV_H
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

#endif
