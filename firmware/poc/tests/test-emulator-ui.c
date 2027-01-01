/* test-emulator-ui: the emulator's own 320x240 Iridium UI (boot splash,
 * status pages, package backdrop) must present through the shared scaler
 * with valid taps on the default CPU path, and must not poison the guest
 * scaler tables. Also checks the scalar path honours enhance off (bilinear)
 * differently from enhance on (Catmull-Rom + sharpening). */
#define main podium_emulator_main
#include "../podium-emulator.c"
#undef main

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

/* Optional frame evidence: VPOD_UI_FRAME_DIR names a folder to write the
 * presented 480x360 pixels into as binary PPM (P6) files. */
static void dump_frame(const char *name, const uint32_t *px)
{
    const char *dir = getenv("VPOD_UI_FRAME_DIR");
    if (!dir || !*dir)
        return;
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", 480, 360);
    for (int i = 0; i < 480 * 360; i++) {
        unsigned char rgb[3] = { (unsigned char)(px[i] >> 16),
                                 (unsigned char)(px[i] >> 8),
                                 (unsigned char)(px[i]) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main(void)
{
    static struct panel p;
    static uint32_t px[480 * 360];
    static struct surface guest;
    static uint32_t off_px[480 * 360];
    static uint32_t on_px[480 * 360];

    p.pixels = px;
    p.width = 480;
    p.height = 360;
    p.stride = 480 * 4;
    p.fd = -1;
    g_guest_upscale = 1;
    g_guest_enhance = 1;

    /* Default boot screen must render bright Apple logo and throbber pixels,
     * not black, with no startup caption. */
    ir_boot_screen_loading(ui_back, 0);
    panel_present_ui(&p);
    if (!ui_surface.taps_ready || !g_xblk_ready) {
        printf("test-emulator-ui: FAIL (taps not built for UI)\n");
        return 1;
    }
    int white = 0, nonblack = 0;
    for (int i = 0; i < 480 * 360; i++) {
        uint32_t v = px[i] & 0xFFFFFFu;
        if (v) nonblack++;
        if (((v >> 16) & 255) > 180 && ((v >> 8) & 255) > 180 && (v & 255) > 180)
            white++;
    }
    if (nonblack < 100000 || white < 100) {
        printf("test-emulator-ui: FAIL (boot UI nonblack=%d white=%d)\n", nonblack, white);
        return 1;
    }
    dump_frame("boot-screen", px);

    /* A guest frame after the UI must still scale with valid, unpoisoned
     * tables: dark left half, bright right half as in test-scale-columns.
     * Only validate columns inside the inset (invalid taps are black). */
    for (int y = 0; y < SOURCE_HEIGHT; y++)
        for (int x = 0; x < SOURCE_WIDTH; x++) {
            uint32_t v = x < 256 ? 0x10u : 0xF0u;
            guest.source[y * SOURCE_WIDTH + x] = v << 16 | v << 8 | v;
        }
    panel_present_surface(&p, &guest);
    int bad = 0;
    for (int x = 0; x < 480; x++) {
        if (!guest.x_ctaps[x].valid || !guest.y_ctaps[180].valid)
            continue;   /* the inset's black border, drawn on purpose */
        int g = (int)(px[180 * 480 + x] >> 8 & 0xFF);
        if (x <= 380 && g > 0x60) bad++;
        if (x >= 388 && g < 0xA0) bad++;
    }
    if (bad) {
        printf("test-emulator-ui: FAIL (guest frame after UI has %d bad columns)\n", bad);
        return 1;
    }
    dump_frame("guest-frame-scaled", px);

    /* Scalar path parity: enhance off uses plain bilinear, enhance on the
     * sharpened Catmull-Rom path, so their outputs must differ. */
    struct ir_scale_out o = { off_px, 480, 360, 480 * 4 };
    struct ir_scale_out o2 = { on_px, 480, 360, 480 * 4 };
    static struct surface s_off;
    ir_prepare_surface(&s_off);
    memcpy(s_off.source, guest.source, sizeof(s_off.source));
    ir_scale_frame(&o, &s_off, 0);
    ir_scale_frame(&o2, &s_off, 1);
    int diff = 0;
    for (int i = 0; i < 480 * 360; i++)
        if (off_px[i] != on_px[i]) diff++;
    if (diff < 1000) {
        printf("test-emulator-ui: FAIL (enhance off/on differ in only %d pixels)\n", diff);
        return 1;
    }
    printf("test-emulator-ui: ok\n");
    return 0;
}
