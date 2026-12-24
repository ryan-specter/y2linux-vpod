/*
 * Regression test for the VideoCore handover frame: retailOS hands the screen
 * to a VideoCore application (photo slideshow, video player) by presenting a
 * blank surface, and nothing in this model paints over it, so the panel would
 * stay black for good. The model must keep the last drawn frame instead, and
 * must still forward a blank frame the guest presents on purpose.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../runner/dev_bcm.c"

/* Stubs for what dev_bcm.c reaches outside this test. */
int g_dev_replay;
static int sends;

/* The movie service is exercised by its own test; the handover test needs
 * the model linkable without it. */
static char last_select[128];
void video_select(const char *p) { snprintf(last_select, sizeof last_select, "%s", p); }
int video_start(void) { return -1; }
int video_play(void) { return -1; }
void video_stop(void) {}
static int stub_paused;
void video_pause(int on) { stub_paused = on; }
int video_paused(void) { return stub_paused; }
int video_active(void) { return 0; }
unsigned video_frames(void) { return 0; }
int video_duration_ms(void) { return 0; }
int video_elapsed_ms(void) { return 0; }
int video_seek(int ms) { (void)ms; return -1; }
const char *video_state(void) { return "idle"; }
void video_poll(void) {}
static uint8_t last_frame[320 * 240 * 4];
static uint32_t last_w, last_h, last_bpp;

void frameout_send(const uint8_t *p, uint32_t w, uint32_t h, uint32_t s, uint32_t b)
{
    sends++;
    last_w = w; last_h = h; last_bpp = b;
    assert((size_t)s * h <= sizeof last_frame);
    memcpy(last_frame, p, (size_t)s * h);
}
void mach_key_log_present(void) {}
void frameout_poll(void) {}
void usb_bridge_poll(void) {}

/* Ask the model for one surface of the given size and format. */
static uint32_t create_surface(uint32_t w, uint32_t h, uint32_t format)
{
    uint8_t req[32] = {0}, reply[16];
    uint32_t bpp = format == VC_FORMAT_RGBA32 ? 4 : 2;
    req[4] = (uint8_t)format;
    st32(req + 8, w); st32(req + 12, h); st32(req + 16, w * bpp);
    vc_handle_gfx(VC_GFX_CREATE, req, sizeof req, reply);
    return ld32(reply);
}

/* the chip address of a surface, from its handle */
static uint32_t surface_addr(uint32_t handle) { return bcm.surface[handle - 1].addr; }

/* paint every pixel of a surface with one RGB565 value */
static void fill_rgb565(uint32_t handle, uint16_t px)
{
    struct vc_surface *s = &bcm.surface[handle - 1];
    for (uint32_t y = 0; y < s->height; y++)
        for (uint32_t x = 0; x < s->width; x++)
            st16(bcm_mem + s->addr + (uint64_t)y * s->stride + x * 2, px);
}

/* present a surface the way the guest's display call does */
static void present(uint32_t handle)
{
    uint8_t req[32] = {0}, reply[16];
    st32(req + 12, handle);
    vc_handle_gfx(VC_GFX_PRESENT, req, sizeof req, reply);
}

/* send one VideoCore text command and throw the reply away */
static void gencmd(const char *cmd)
{
    char reply[128];
    vc_handle_gencmd(cmd, reply, sizeof reply);
}

int main(void)
{
    bcm_reset();
    uint32_t photo = create_surface(320, 240, VC_FORMAT_RGB565);
    assert(photo != 0);
    assert(surface_addr(photo) + 640u * 240u <= BCM_MEM_SIZE);

    /* a drawn frame reaches the app */
    fill_rgb565(photo, 0x1234);
    present(photo);
    assert(sends == 1 && last_w == 320 && last_h == 240 && last_bpp == 2);
    assert(last_frame[0] == 0x34 && last_frame[1] == 0x12);

    /* a blank frame with no VideoCore application asked for is the guest's
     * own choice and still goes out */
    fill_rgb565(photo, 0x0000);
    present(photo);
    assert(sends == 2);

    /* the handover after "load_application mplayer.vll" (the one application
     * this model serves): the panel keeps the drawn frame, and the guest
     * still counts as alive */
    gencmd("load_application mplayer.vll");
    uint64_t before = bcm_presents();
    fill_rgb565(photo, 0x0000);
    present(photo);
    assert(sends == 2);
    assert(bcm_presents() == before + 1);
    assert(g_frame_presented);

    /* the next real frame reaches the app, and the hold is spent: a black
     * frame after it passes again */
    fill_rgb565(photo, 0x4321);
    present(photo);
    assert(sends == 3);
    fill_rgb565(photo, 0x0000);
    present(photo);
    assert(sends == 4);

    /* A handover surface can carry a stray coloured pixel; it is still the
     * handover, so the panel must keep the frame before it. */
    gencmd("load_application mplayer.vll");
    fill_rgb565(photo, 0x0001);
    present(photo);
    assert(sends == 4);                 /* held: first present after the load */
    fill_rgb565(photo, 0x4321);
    present(photo);
    assert(sends == 5);                 /* the application's first real frame */

    /* "end_application" drops the hold as well */
    gencmd("load_application mplayer.vll");
    gencmd("end_application");
    present(photo);
    assert(sends == 6);

    /* The photo slideshow's ss_* service is not implemented; its commands
     * fail, so the guest keeps its own screen instead of waiting on a
     * slideshow that would never draw. Failing them must not disturb the
     * next present. */
    char ss_reply[128];
    vc_handle_gencmd("ss_selectplay i:black?width=320&height=240", ss_reply, sizeof ss_reply);
    assert(strstr(ss_reply, "error=1") != NULL);
    fill_rgb565(photo, 0x4321);
    present(photo);
    assert(sends == 7);                 /* the photo's own frame still passes */

    /* an RGBA32 surface of opaque black is blank too */
    uint32_t shot = create_surface(160, 120, VC_FORMAT_RGBA32);
    assert(shot != 0);
    struct vc_surface *s = &bcm.surface[shot - 1];
    for (uint32_t y = 0; y < s->height; y++)
        for (uint32_t x = 0; x < s->width; x++)
            bcm_mem[s->addr + (uint64_t)y * s->stride + x * 4 + 3] = 0xFF;  /* alpha only */
    gencmd("load_application mplayer.vll");
    present(shot);
    assert(sends == 7);                 /* held: black is black at any alpha */
    s = &bcm.surface[shot - 1];
    bcm_mem[s->addr] = 0x10;            /* one coloured pixel */
    present(shot);
    assert(sends == 8);

    /* An application the host does not run (the photo slideshow) fails its
     * load: the guest keeps its own screen and never hands the panel over.
     * A pending ss_selectplay is dropped with it, so the next real frame the
     * guest draws still reaches the app. */
    gencmd("ss_selectplay i:black?width=320&height=240");
    gencmd("load_application slideshow.vll");
    fill_rgb565(photo, 0x4321);
    present(photo);
    assert(sends == 9);

    /* The media-player transport: mp_pause 1 pauses, mp_pause 0 and mp_play
     * resume, and a bare mp_pause toggles. The video service is stubbed here,
     * so this checks the command dispatch only; the visible pause on the
     * panel was not captured (the guest's pause key sent no mp_pause). */
    stub_paused = 0;
    gencmd("mp_pause 1");
    assert(video_paused() == 1);
    gencmd("mp_pause 0");
    assert(video_paused() == 0);
    gencmd("mp_pause");
    assert(video_paused() == 1);
    gencmd("mp_play");
    assert(video_paused() == 0);

    /* The select's payload reaches the video service as the guest sent it;
     * the service, not the VideoCore model, owns the file identity. */
    gencmd("mp_selectplay passthru:0 0");
    assert(strstr(last_select, "passthru:0 0") != NULL);

    puts("test-vc-blank: ok");
    return 0;
}
