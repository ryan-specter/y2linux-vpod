/* The Classic decoder sink's conversion, on host memory: no guest DRAM.
 *
 * The guest programs the plane; this checks that a decoder frame lands in it
 * with the right BT.601 values, stride, scaling and 4:2:0/4:2:2/4:4:4 layout.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "s5l8702.h"
#include "video_yuv.h"

static void solid(uint8_t *rgb, int w, int h, uint16_t px) {
    for (int i = 0; i < w * h; i++) {
        rgb[i * 2] = (uint8_t)px;
        rgb[i * 2 + 1] = (uint8_t)(px >> 8);
    }
}

int main(void) {
    /* 4:2:0, 16x16 source, padded 32-byte luma stride. */
    uint8_t y[16 * 32], u[8 * 8], v[8 * 8];
    memset(y, 0, sizeof y);
    memset(u, 0, sizeof u);
    memset(v, 0, sizeof v);
    struct s5l_video_plane p = {
        .y = y, .u = u, .v = v,
        .width = 16, .height = 16,
        .y_stride = 32, .uv_stride = 8,
        .subsample = 420, .format = 8,
    };
    uint8_t rgb[16 * 16 * 2];
    solid(rgb, 16, 16, 0xf800u);                 /* red */

    s5l8702_rgb565_to_plane(&p, rgb, 16, 16);
    assert(y[0] == 82 && y[15] == 82 && y[15 * 32 + 15] == 82);
    assert(u[0] == 90 && v[0] == 240);
    assert(u[7] == 90 && v[7] == 240);
    assert(y[16] == 0);                           /* padding is untouched */
    assert(y[15 * 32] == 82);                     /* row stride is honoured */

    /* 4:2:2: chroma every row, half width. */
    uint8_t u422[8 * 16], v422[8 * 16];
    memset(u422, 0, sizeof u422);
    memset(v422, 0, sizeof v422);
    p.u = u422; p.v = v422; p.uv_stride = 8; p.subsample = 422;
    s5l8702_rgb565_to_plane(&p, rgb, 16, 16);
    assert(u422[0] == 90 && u422[8 * 15] == 90 && v422[8 * 15] == 240);

    /* 4:4:4: full chroma. */
    uint8_t u444[16 * 16], v444[16 * 16];
    memset(u444, 0, sizeof u444);
    memset(v444, 0, sizeof v444);
    p.u = u444; p.v = v444; p.uv_stride = 16; p.subsample = 444;
    s5l8702_rgb565_to_plane(&p, rgb, 16, 16);
    assert(u444[15] == 90 && v444[16 * 15 + 15] == 240);

    /* Scaling: an 8x8 source to the 16x16 plane repeats each sample. */
    uint8_t small[8 * 8 * 2];
    solid(small, 8, 8, 0xf800u);
    memset(y, 0, sizeof y);
    p.u = u; p.v = v; p.uv_stride = 8; p.subsample = 420;
    s5l8702_rgb565_to_plane(&p, small, 8, 8);
    assert(y[0] == 82 && y[15] == 82 && y[15 * 32 + 15] == 82);
    assert(u[7] == 90 && v[7] == 240);

    puts("video yuv: ok");
    return 0;
}
