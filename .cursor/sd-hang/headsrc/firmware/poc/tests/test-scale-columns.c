/* test-scale-columns: every output column of the enhanced (NEON Catmull-Rom)
 * upscaler reads its own part of the source row.
 *
 * The guest draws 320x240; the panel is 480x360 with the picture inset to
 * SCALE_INSET, so source column 256 lands near output column 383. The frame
 * here is dark (0x10) in source columns 0..255 and bright (0xF0) in 256..319,
 * so output columns up to 380 must stay dark and 388 on must be bright (the
 * columns between carry the filter's overshoot and are not judged, nor are
 * the inset's black edge columns, whose taps are marked invalid). A per-block source offset that wraps at 256
 * draws the frame's left edge again on the right quarter of the panel; this
 * test fails on that (seen live on 2026-12-21: emulator 3182e012).
 *
 * Build (ARMv7 NEON, the player's flags) and run under the 32-bit ARM box:
 *   arm-linux-gnueabihf-gcc -O2 -mcpu=cortex-a7 -mfpu=neon-vfpv4 \
 *     -mfloat-abi=hard -std=gnu99 -static -I../runner \
 *     tests/test-scale-columns.c snapshot_guard.c keep_awake.c \
 *     -o test-scale-columns -lm -lpthread
 * It includes podium-emulator.c to reach the static scaler; the emulator's
 * own main() is renamed and never runs. Prints "test-scale-columns: ok". */
#define main podium_emulator_main
#include "../podium-emulator.c"
#undef main

/* The GPU presenter is never opened here; these satisfy the link only. */
struct iridium_gpu *iridium_gpu_open(int w, int h, char *why, size_t n)
{ (void)w; (void)h; (void)why; (void)n; return NULL; }
int iridium_gpu_present_565(struct iridium_gpu *g, const uint16_t *p, int w, int h)
{ (void)g; (void)p; (void)w; (void)h; return -1; }
int iridium_gpu_present_565_native(struct iridium_gpu *g, const uint16_t *p, int w, int h)
{ (void)g; (void)p; (void)w; (void)h; return -1; }
int iridium_gpu_present_xrgb(struct iridium_gpu *g, const uint32_t *p, int w, int h)
{ (void)g; (void)p; (void)w; (void)h; return -1; }
int iridium_gpu_present_xrgb_native(struct iridium_gpu *g, const uint32_t *p, int w, int h)
{ (void)g; (void)p; (void)w; (void)h; return -1; }
void iridium_gpu_close(struct iridium_gpu *g) { (void)g; }

int main(void)
{
    static struct surface s;
    static struct panel p;
    static uint32_t px[480 * 360];

    build_cubic_taps(s.x_ctaps, 480, SOURCE_WIDTH);
    build_cubic_taps(s.y_ctaps, 360, SOURCE_HEIGHT);
    for (int y = 0; y < SOURCE_HEIGHT; y++)
        for (int x = 0; x < SOURCE_WIDTH; x++) {
            uint32_t v = x < 256 ? 0x10u : 0xF0u;
            s.source[y * SOURCE_WIDTH + x] = 0xFF000000u | v << 16 | v << 8 | v;
        }
    p.pixels = px;
    p.width = 480;
    p.height = 360;
    p.stride = 480 * 4;

    fast_scale_frame(&p, &s);

    int bad = 0;
    for (int y = 8; y < 352; y += 50)
        for (int x = 0; x < 480; x++) {
            if (!s.x_ctaps[x].valid || !s.y_ctaps[y].valid)
                continue;   /* the inset's black border, drawn on purpose */
            int g = (int)(px[y * 480 + x] >> 8 & 0xFF);
            if ((x <= 380 && g > 0x60) || (x >= 388 && g < 0xA0)) {
                if (bad++ < 5)
                    printf("test-scale-columns: x=%d y=%d green=0x%02x\n", x, y, g);
            }
        }
    if (bad) {
        printf("test-scale-columns: FAIL (%d pixels on the wrong side of source column 256)\n", bad);
        return 1;
    }
    printf("test-scale-columns: ok\n");
    return 0;
}
