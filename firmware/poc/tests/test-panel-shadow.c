/*
 * Host test for podium-emulator.c's shadow-buffer presentation.
 *
 * Includes the real emulator source with main renamed. A panel with a shadow
 * buffer must copy the whole shadow frame into the mapped fb0 on
 * panel_present() and return without FBIOPAN_DISPLAY, even when
 * FBIO_WAITFORVSYNC fails (a pipe gives ENOTTY). A panel without a shadow
 * buffer keeps the old pan path and leaves the mapped bytes alone.
 */
#define main podium_emulator_main
#include "../podium-emulator.c"
#undef main

/* GPU stubs: the test panel has no graphics chip (panel.gpu stays NULL). */
struct iridium_gpu *iridium_gpu_open(int w, int h, char *why, size_t n)
{ (void)w; (void)h; (void)why; (void)n; return NULL; }
int iridium_gpu_present_565(struct iridium_gpu *g, const uint16_t *p, int w, int h) { (void)g; (void)p; return w < h; }
int iridium_gpu_present_565_native(struct iridium_gpu *g, const uint16_t *p, int w, int h) { (void)g; (void)p; return w < h; }
int iridium_gpu_present_xrgb(struct iridium_gpu *g, const uint32_t *p, int w, int h) { (void)g; (void)p; return w < h; }
int iridium_gpu_present_xrgb_native(struct iridium_gpu *g, const uint32_t *p, int w, int h) { (void)g; (void)p; return w < h; }
void iridium_gpu_close(struct iridium_gpu *g) { (void)g; }

int main(void)
{
    static struct panel p;
    static uint32_t visible[480 * 360];
    static uint32_t shadow[480 * 360];
    int fds[2];

    if (pipe(fds) != 0) {
        perror("pipe");
        return 2;
    }

    memset(visible, 0x11, sizeof visible);
    memset(shadow, 0x22, sizeof shadow);
    p.fd = fds[0];
    p.width = 480;
    p.height = 360;
    p.stride = 480 * 4;
    p.mapping = (uint8_t *)visible;
    p.mapping_bytes = sizeof visible;
    p.pixels = shadow;
    p.shadow = (uint8_t *)shadow;

    /* The pipe rejects FBIO_WAITFORVSYNC (ENOTTY); panel_present must still
     * copy the complete shadow frame over the mapped panel. */
    panel_present(&p);
    if (memcmp(visible, shadow, sizeof visible) != 0) {
        printf("test-panel-shadow: FAIL (shadow frame was not copied to the panel)\n");
        return 1;
    }
    if (p.pixels != shadow) {
        printf("test-panel-shadow: FAIL (pixels no longer point at the shadow)\n");
        return 1;
    }

    /* No shadow (headless/hand-built panel): old path, no copy. */
    {
        static uint32_t direct[480 * 360];
        memset(direct, 0x33, sizeof direct);
        p.shadow = NULL;
        p.pixels = direct;
        p.mapping = (uint8_t *)direct;
        panel_present(&p);
        if (memcmp(direct, shadow, sizeof direct) == 0) {
            printf("test-panel-shadow: FAIL (no-shadow panel copied a shadow)\n");
            return 1;
        }
    }

    close(fds[0]);
    close(fds[1]);
    printf("test-panel-shadow: PASS\n");
    return 0;
}
