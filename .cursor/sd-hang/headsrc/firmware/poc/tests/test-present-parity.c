/* test-present-parity: a guest 320x240 RGB565 frame and the same frame
 * presented through ir_present_240p (the path every Iridium menu uses) must
 * give byte-identical 480x360 panel output, with upscaling on (enhanced
 * Catmull-Rom) and off (native 1:1 centred). The output must also be the
 * right picture: with upscaling off the 320x240 frame centred at (80,60) with
 * black borders, and with upscaling on a lit scaled frame with a black inset
 * border that differs from the native frame.
 *
 * Inputs: a real Iridium menu frame in Light and Dark (drawn by
 * podium-conduit.c) and a fine-detail frame with 1-pixel text edges, all
 * quantised to RGB565. Path (a) is the emulator's guest path: expand the
 * RGB565 frame to XRGB, then panel_present_guest(), which scales/plays it as
 * a guest frame. Path (b) is the menu path: expand the same RGB565 frame the
 * same way (ir_present_240p takes XRGB), then present it with a caller-owned
 * surface, as podium-conduit.c ui_present() does (upscale = ir_upscale_setting,
 * enhance = ir_enhance_setting, both on for the enhanced case).
 *
 * It also times both paths over 300 frames (median and p95 wall time per
 * frame). Guest time is expand_565_to_xrgb + panel_present_guest (which
 * includes frame_hash565 and the present stats); menu time is the two setting
 * reads + ir_present_240p (which copies the 320x240 frame into its surface
 * source before scaling), as the menu callers run it. On the Mac Docker arm64
 * container this runs the NEON scaler, but it is a Mac Docker number, not a
 * Y2/Cortex-A7 measurement.
 *
 * Usage: test-present-parity FRAMES_DIR
 *        (light.ppm, dark.ppm, fine.ppm are 320x240 P6 frames made by
 *         test-present-parity.sh; that script builds and runs this.)
 */
#define main podium_emulator_main
#include "../podium-emulator.c"
#undef main

#include <time.h>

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

#define FRAME_W 320
#define FRAME_H 240
#define PANEL_W 480
#define PANEL_H 360
#define FRAME_PX (FRAME_W * FRAME_H)
#define PANEL_PX (PANEL_W * PANEL_H)
#define TIMING_N 300

static uint16_t frames[3][FRAME_PX];
static uint32_t guest_px[PANEL_PX];
static uint32_t menu_px[PANEL_PX];
static uint32_t on_out[PANEL_PX];
static uint32_t light_on[PANEL_PX];
static uint32_t menu_src[FRAME_PX];
static struct panel gpanel;
static struct surface gsurf, msurf;
static struct ir_scale_out mo = { menu_px, PANEL_W, PANEL_H, PANEL_W * 4 };
static int g_failures;

static const char *const frame_names[3] = { "light", "dark", "fine" };

/* Load a 320x240 PPM and quantise it to RGB565 (the guest frame format). */
static int load565(const char *path, uint16_t *out)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return -1;
    }
    char head[64];
    if (!fgets(head, sizeof head, f) || strncmp(head, "P6 320 240 255", 14) != 0) {
        fprintf(stderr, "test-present-parity: %s: not a 320x240 P6 PPM\n", path);
        fclose(f);
        return -1;
    }
    for (int i = 0; i < FRAME_PX; i++) {
        int r = fgetc(f), g = fgetc(f), b = fgetc(f);
        if (r < 0 || g < 0 || b < 0) {
            fprintf(stderr, "test-present-parity: %s: short PPM\n", path);
            fclose(f);
            return -1;
        }
        unsigned r5 = (unsigned)(r * 31 + 127) / 255;
        unsigned g6 = (unsigned)(g * 63 + 127) / 255;
        unsigned b5 = (unsigned)(b * 31 + 127) / 255;
        out[i] = (uint16_t)((r5 << 11) | (g6 << 5) | b5);
    }
    fclose(f);
    return 0;
}

/* Present one RGB565 frame through the emulator guest path. */
static void guest_present(const uint16_t *rgb, int upscale)
{
    g_guest_upscale = upscale;
    g_guest_enhance = 1;
    expand_565_to_xrgb(gsurf.source, rgb, FRAME_PX);
    gpanel.present_frames = 0;   /* suppress the once-per-120-frame log line */
    panel_present_guest(&gpanel, &gsurf, rgb);
}

/* Present the same picture through ir_present_240p as the menus do. */
static void menu_present(const uint16_t *rgb, int upscale)
{
    expand_565_to_xrgb(menu_src, rgb, FRAME_PX);
    ir_present_240p(&mo, menu_src, &msurf, upscale, 1);
}

static long compare_outputs(const char *name, int upscale)
{
    long diff = 0;
    for (int i = 0; i < PANEL_PX; i++) {
        if (guest_px[i] != menu_px[i]) {
            if (diff < 8)
                fprintf(stderr, "  %s %s: x=%d y=%d guest=%08x menu=%08x\n",
                        name, upscale ? "on" : "off", i % PANEL_W, i / PANEL_W,
                        (unsigned)guest_px[i], (unsigned)menu_px[i]);
            diff++;
        }
    }
    printf("test-present-parity: frame=%s upscale=%s pixels=%d differing=%ld\n",
           name, upscale ? "on" : "off", PANEL_PX, diff);
    if (diff) {
        fprintf(stderr, "test-present-parity: FAIL: %s upscale %s differs in %ld pixels\n",
                name, upscale ? "on" : "off", diff);
        g_failures++;
    }
    return diff;
}

/* Upscale off: both outputs must be the 320x240 frame centred at (80,60)
 * byte for byte, with black borders on all sides. */
static void check_native(const char *name, const uint16_t *rgb)
{
    static uint32_t src[FRAME_PX];
    expand_565_to_xrgb(src, rgb, FRAME_PX);
    long bad = 0;
    for (int y = 0; y < PANEL_H; y++) {
        for (int x = 0; x < PANEL_W; x++) {
            uint32_t want = 0;
            if (x >= (PANEL_W - FRAME_W) / 2 && x < (PANEL_W + FRAME_W) / 2 &&
                y >= (PANEL_H - FRAME_H) / 2 && y < (PANEL_H + FRAME_H) / 2)
                want = src[(y - (PANEL_H - FRAME_H) / 2) * FRAME_W +
                           (x - (PANEL_W - FRAME_W) / 2)];
            int i = y * PANEL_W + x;
            if (guest_px[i] != want || menu_px[i] != want) {
                if (bad < 4)
                    fprintf(stderr, "  native %s: x=%d y=%d want=%08x guest=%08x menu=%08x\n",
                            name, x, y, (unsigned)want, (unsigned)guest_px[i],
                            (unsigned)menu_px[i]);
                bad++;
            }
        }
    }
    printf("test-present-parity: native %s: %s (centred 320x240, black border, bad=%ld)\n",
           name, bad ? "FAIL" : "ok", bad);
    if (bad)
        g_failures++;
}

/* Upscale on: black inset corners, a lit picture and a clear difference from
 * the native frame, so a broken scaler cannot pass by drawing the same thing. */
static void check_scaled(const char *name)
{
    long lit = 0, diff = 0;
    for (int i = 0; i < PANEL_PX; i++) {
        if ((on_out[i] & 0xFFFFFFu) != 0)
            lit++;
        if (guest_px[i] != on_out[i])
            diff++;
    }
    int corner = (on_out[0] & 0xFFFFFFu) == 0 &&
                 (on_out[PANEL_W - 1] & 0xFFFFFFu) == 0;
    int ok = corner && lit > 150000 && diff > 50000;
    printf("test-present-parity: scaled %s: %s (inset corner %s, lit=%ld, differs from native in %ld pixels)\n",
           name, ok ? "ok" : "FAIL", corner ? "black" : "not black", lit, diff);
    if (!ok)
        g_failures++;
}

static int cmp_ns(const void *pa, const void *pb)
{
    uint64_t a = *(const uint64_t *)pa, b = *(const uint64_t *)pb;
    return a < b ? -1 : a > b ? 1 : 0;
}

static uint64_t mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* Time the guest path (expand + panel_present_guest) or the menu path
 * (setting reads + ir_present_240p with its copy into surface->source),
 * 300 frames after a 10-frame warm-up, and print median and nearest-rank p95
 * in microseconds. */
static void time_path(const char *path, int upscale, const char *name,
                      const uint16_t *rgb)
{
    static uint64_t samples[TIMING_N];
    int guest = strcmp(path, "guest") == 0;

    g_guest_upscale = upscale;
    g_guest_enhance = 1;
    if (!guest) {
        /* The menus read these two settings on every present. */
        setenv("IRIDIUM_UPSCALE", upscale ? "1" : "0", 1);
        setenv("IRIDIUM_ENHANCE", "1", 1);
    }
    for (int i = 0; i < 10 + TIMING_N; i++) {
        uint64_t t0 = mono_ns();
        if (guest) {
            gpanel.present_frames = 0;
            guest_present(rgb, upscale);
        } else {
            int up = ir_upscale_setting();
            int enhance = ir_enhance_setting();
            ir_present_240p(&mo, menu_src, &msurf, up, enhance);
        }
        if (i >= 10)
            samples[i - 10] = mono_ns() - t0;
    }
    qsort(samples, TIMING_N, sizeof samples[0], cmp_ns);
    uint64_t median = (samples[TIMING_N / 2 - 1] + samples[TIMING_N / 2]) / 2;
    uint64_t p95 = samples[(TIMING_N * 95 + 99) / 100 - 1];
    printf("test-present-parity: timing path=%s upscale=%s frame=%s n=%d median_us=%.2f p95_us=%.2f\n",
           path, upscale ? "on" : "off", name, TIMING_N,
           (double)median / 1000.0, (double)p95 / 1000.0);
    if (median == 0)
        g_failures++;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: test-present-parity FRAMES_DIR\n");
        return 2;
    }
    char path[512];
    for (int i = 0; i < 3; i++) {
        snprintf(path, sizeof path, "%s/%s.ppm", argv[1], frame_names[i]);
        if (load565(path, frames[i]) != 0)
            return 1;
    }

    memset(&gpanel, 0, sizeof gpanel);
    gpanel.fd = -1;
    gpanel.pixels = guest_px;
    gpanel.width = PANEL_W;
    gpanel.height = PANEL_H;
    gpanel.stride = PANEL_W * 4;

    for (int f = 0; f < 3; f++) {
        for (int up = 1; up >= 0; up--) {
            memset(guest_px, 0x5a, sizeof guest_px);
            guest_present(frames[f], up);
            if (up)
                memcpy(on_out, guest_px, sizeof on_out);
            if (f == 0 && up)
                memcpy(light_on, guest_px, sizeof light_on);

            memset(menu_px, 0x5a, sizeof menu_px);
            menu_present(frames[f], up);
            compare_outputs(frame_names[f], up);

            if (!up) {
                check_native(frame_names[f], frames[f]);
                check_scaled(frame_names[f]);
            }
        }
        if (f == 1 && memcmp(light_on, on_out, sizeof on_out) == 0) {
            fprintf(stderr, "test-present-parity: FAIL: Light and Dark outputs are identical\n");
            g_failures++;
        }
    }

    /* Timing uses the expanded Dark frame, common to both paths. */
    expand_565_to_xrgb(menu_src, frames[1], FRAME_PX);
    time_path("guest", 1, "dark", frames[1]);
    time_path("menu", 1, "dark", frames[1]);
    time_path("guest", 0, "dark", frames[1]);
    time_path("menu", 0, "dark", frames[1]);

    if (g_failures) {
        printf("test-present-parity: FAIL (%d)\n", g_failures);
        return 1;
    }
    printf("test-present-parity: ok (6/6 comparisons byte-identical)\n");
    return 0;
}
