/*
 * Regression test for the VideoCore model across backlight sleeps: retailOS
 * powers the chip off ("power_control videocore 0") and, after each wake,
 * creates its two 320x240 frame surfaces again. The model must give every
 * wake its surfaces; before 2026-12-06 the table filled after four sleeps
 * and the screen froze ("no room for a 320x240 surface").
 */
#include <assert.h>
#include <stdio.h>
#include "../../runner/dev_bcm.c"
#include "../../runner/video.h"

/* Stubs for what dev_bcm.c reaches outside this test. */
int g_dev_replay;
int g_frame_presented;

/* The host movie service is exercised by its own test; this one compiles the
 * VideoCore model standalone, so the media-player commands answer "no decoder"
 * here. video.h is included so the compiler checks these against the real
 * declarations. */
void video_select(const char *p) { (void)p; }
int video_start(void) { return -1; }
int video_play(void) { return -1; }
void video_stop(void) {}
void video_pause(int on) { (void)on; }
int video_paused(void) { return 0; }
int video_active(void) { return 0; }
unsigned video_frames(void) { return 0; }
int video_duration_ms(void) { return 0; }
int video_elapsed_ms(void) { return 0; }
int video_seek(int ms) { (void)ms; return -1; }
const char *video_state(void) { return "idle"; }
void video_poll(void) {}
void frameout_send(const uint8_t *p, uint32_t w, uint32_t h, uint32_t s, uint32_t b)
{ (void)p; (void)w; (void)h; (void)s; (void)b; }
void mach_key_log_present(void) {}
void frameout_poll(void) {}
void usb_bridge_poll(void) {}

/* Ask the model for one 320x240 RGB565 surface; returns its handle (0 = none). */
static uint32_t create_surface(void)
{
    uint8_t req[32] = {0}, reply[16];
    req[4] = VC_FORMAT_RGB565;
    st32(req + 8, 320); st32(req + 12, 240); st32(req + 16, 640);
    vc_handle_gfx(VC_GFX_CREATE, req, sizeof req, reply);
    return ld32(reply);
}

/* Run ten sleep/wake cycles and require two fresh surfaces after each. */
int main(void)
{
    char reply[64];
    bcm_reset();
    for (int wake = 0; wake < 10; wake++) {
        assert(create_surface() != 0);
        assert(create_surface() != 0);
        vc_handle_gencmd("display_control 0 freeze=1", reply, sizeof reply);
        vc_handle_gencmd("power_control videocore 0", reply, sizeof reply);
    }
    puts("test-vc-sleep: ok");
    return 0;
}
