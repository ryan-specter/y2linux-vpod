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
    for (int dy = 0; dy < p->height; dy++) {
        int sy = (int)((int64_t)dy * height / p->height);
        uint8_t *yrow = p->y + (size_t)dy * (size_t)p->y_stride;
        int uy = dy / (p->subsample == 420 ? 2 : 1);
        uint8_t *urow = p->u + (size_t)uy * (size_t)p->uv_stride;
        uint8_t *vrow = p->v + (size_t)uy * (size_t)p->uv_stride;
        for (int dx = 0; dx < p->width; dx++) {
            int sx = (int)((int64_t)dx * width / p->width);
            const uint8_t *sp = rgb + ((size_t)sy * (size_t)width + (size_t)sx) * 2u;
            uint32_t px = (uint32_t)sp[0] | ((uint32_t)sp[1] << 8);
            int r5 = (int)((px >> 11) & 31u), g6 = (int)((px >> 5) & 63u), b5 = (int)(px & 31u);
            int r = (r5 << 3) | (r5 >> 2);
            int g = (g6 << 2) | (g6 >> 4);
            int b = (b5 << 3) | (b5 >> 2);
            int yy = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
            yrow[dx] = (uint8_t)(yy < 0 ? 0 : yy > 255 ? 255 : yy);
            if (p->subsample == 444 || ((dx & 1) == 0 && (p->subsample == 422 || (dy & 1) == 0))) {
                int uu = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
                int vv = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
                int cx = dx / (p->subsample == 444 ? 1 : 2);
                urow[cx] = (uint8_t)(uu < 0 ? 0 : uu > 255 ? 255 : uu);
                vrow[cx] = (uint8_t)(vv < 0 ? 0 : vv > 255 ? 255 : vv);
            }
        }
    }
}

#endif
