/* Host unit test for S5L8702 machine logic and MSR immediate privtrap encoding.
 * Uses stubbed runner hooks so all hardware paths run cleanly on the host CPU.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "acc.h"
#include "dev.h"
#include "dock.h"
#include "frameout.h"
#include "interp.h"
#include "machine.h"
#include "privtrap.h"
#include "s5l8702.h"

/* Stubbed runner globals/hooks needed by s5l8702.c without linking cpu.c/machine.c */
int g_frame_presented = 0;
static uint32_t g_last_audio_rate;
void frameout_state(uint32_t kind, uint32_t value) {
    if (kind == FRAMEOUT_EVENT_AUDIO_RATE) g_last_audio_rate = value;
}
void i2s_status(char *buf, int len) { if (len > 0) buf[0] = 0; }
void i2s_set_route(char route) { (void)route; }
void i2s_set_volume(uint32_t l, uint32_t r) { (void)l; (void)r; }
void i2s_set_clicker_route(uint32_t route) { (void)route; }
static int g_test_i2s_playing, g_test_i2s_muted;
static uint32_t g_test_hle_vol_sync = 0xffffffffu;
void i2s_set_external(int on) { (void)on; }
int i2s_guest_playing(void) { return g_test_i2s_playing; }
int i2s_volume_muted(void) { return g_test_i2s_muted; }
void hle_classic_volume_sync(uint32_t cb) { g_test_hle_vol_sync = cb; }
void media_disk_read(uint64_t lba, uint32_t n, const uint8_t *buf)
{
    (void)lba; (void)n; (void)buf;
}
static uint64_t g_test_us = 1000000ull;

#ifdef S5L8702_TEST_CLOCK_WRAP
/* Host unit test only: act like the root runner's clock_settime() without
 * changing the computer's clock. __wrap_time keeps the guest RTC reads in
 * step with the last time the guest set. */
static time_t g_fake_now = 1700000000;
static unsigned g_clock_sets;
time_t __wrap_time(time_t *t) {
    if (t) *t = g_fake_now;
    return g_fake_now;
}
int __wrap_clock_settime(clockid_t clock_id, const struct timespec *ts) {
    if (clock_id != CLOCK_REALTIME) return -1;
    g_fake_now = ts->tv_sec;
    g_clock_sets++;
    return 0;
}
#endif

/* The click wheel measures its 60 ms press guard and its step spacing on
 * CLOCK_MONOTONIC, because the guest clock stops in wfi, so advancing the fake
 * guest clock is not enough: the harness must spend that time for real. This
 * file failed here at HEAD for exactly that reason. */
static void wheel_wait_us(uint32_t us) {
    struct timespec ts;
    ts.tv_sec = (time_t)(us / 1000000u);
    ts.tv_nsec = (long)(us % 1000000u) * 1000L;
    while (nanosleep(&ts, &ts) != 0) { }
}

static uint64_t host_now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
}

/* Send one pad touch position (0..119 wire scan) as the front end's @xx. */
static void wheel_pad_at(unsigned pos) {
    static const char hex[] = "0123456789abcdef";
    pos %= 120u;
    s5l8702_wheel_key('@');
    s5l8702_wheel_key(hex[pos >> 4]);
    s5l8702_wheel_key(hex[pos & 15u]);
}

/* The 2.0.5 OS's own wheel path, copied from the shipped body for the scroll
 * checks: the interrupt handler (0x0805f688) re-arms a 6-count dead zone on
 * every packet without the finger and keeps (pos & 0x3ff) | touch otherwise;
 * the decoder (0x08093718) wraps a delta into -72..72, collects deltas under
 * the threshold until four counts are held, then discards them and opens the
 * threshold (0x080937c0), and adds a delta within -35..35 to the total as one
 * event. Volume moves two levels per counted count (0x081ed7a4). */
struct os_wheel {
    uint32_t prev;
    int32_t thr, held, total, events, biggest;
};

/* Feed every packet the model has queued through os_wheel. Side effect: pops
 * the model's wheel FIFO. */
static void os_wheel_take(struct os_wheel *w) {
    uint32_t pkt, cur;
    while (s5l8702_irq_pending()) {
        s5l8702_mem_read(0x3c200018u, 4, &pkt);
        if ((pkt & 0xbc0000ffu) != 0x8000001au) continue;    /* not a ring packet */
        if (!(pkt & 0x40000000u)) { w->thr = 6; w->held = 0; cur = 0; }
        else cur = ((pkt >> 16) & 0x3ffu) | 0x40000000u;
        if ((cur & 0x40000000u) && (w->prev & 0x40000000u)) {
            int32_t d = (int32_t)(cur - w->prev);
            if (d > 72) d -= 96;
            else if (d < -72) d += 96;
            if (d < w->thr && d > -w->thr) w->held += d;
            else if ((uint32_t)(d + 35) < 71u) {
                w->total += d; w->held = 0; w->events++;
                if (abs(d) > w->biggest) w->biggest = abs(d);
            }
            if ((uint32_t)(w->held + 3) >= 7u) { w->thr = 0; w->held = 0; }
        }
        w->prev = cur;
    }
}

/* Advance the fake guest clock past one I2C byte time and service the bus. */
static void i2c_step(void) {
    g_test_us += 300ull;
    s5l8702_tick(g_test_us);
}

/* Write one PCF50635 register (device 0x73) through I2C0 exactly as the guest's
 * driver does: address, register index, data, STOP. Side effect: the chip's
 * register pointer is left at reg. */
static void pmu_i2c_write(uint8_t reg, uint8_t val) {
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);          /* master transmit, START */
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, reg);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* GO: register index */
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, val);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* GO: data byte */
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);          /* STOP */
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
}

/* Read one PCF50635 register: index write, STOP, then a one-byte receive. */
static uint8_t pmu_i2c_read(uint8_t reg) {
    uint32_t v = 0;
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, reg);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
    s5l8702_mem_write(0x3c60000cu, 4, (0x73u << 1) | 1u);
    s5l8702_mem_write(0x3c600004u, 4, 0xb0u);          /* master receive, START */
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x1100u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    i2c_step();
    s5l8702_mem_read(0x3c60000cu, 4, &v);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c600004u, 4, 0x90u);          /* STOP */
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
    return (uint8_t)v;
}

#ifdef S5L8702_TEST_CLOCK_WRAP
/* A guest (Rockbox, RepriseOS, iPod classic) sets the PCF50635 calendar by
 * writing 0x59..0x5f, year last. The host clock must move to that local civil
 * time, reads must show it, and an invalid calendar must leave it alone. */
static void test_guest_rtc_set(void) {
    setenv("TZ", "UTC", 1);
    tzset();
    g_fake_now = 1700000000;
    g_clock_sets = 0;
    /* 2026-12-28 10:00:00 UTC, Monday. */
    const uint8_t good[7] = {0x00, 0x00, 0x10, 0x01, 0x28, 0x12, 0x26};
    for (int i = 0; i < 7; i++)
        pmu_i2c_write((uint8_t)(0x59 + i), good[i]);
    assert(g_clock_sets == 1);
    assert(g_fake_now == 1798452000);
    for (int i = 0; i < 7; i++)
        assert(pmu_i2c_read((uint8_t)(0x59 + i)) == good[i]);

    /* February 30 and a non-decimal second nibble are refused. */
    const uint8_t feb30[7] = {0x00, 0x00, 0x10, 0x01, 0x30, 0x02, 0x26};
    for (int i = 0; i < 7; i++)
        pmu_i2c_write((uint8_t)(0x59 + i), feb30[i]);
    assert(g_clock_sets == 1 && g_fake_now == 1798452000);
    const uint8_t bad_bcd[7] = {0x0a, 0x00, 0x10, 0x01, 0x28, 0x12, 0x26};
    for (int i = 0; i < 7; i++)
        pmu_i2c_write((uint8_t)(0x59 + i), bad_bcd[i]);
    assert(g_clock_sets == 1 && g_fake_now == 1798452000);
    const uint8_t year2019[7] = {0x00, 0x00, 0x10, 0x01, 0x28, 0x12, 0x19};
    for (int i = 0; i < 7; i++)
        pmu_i2c_write((uint8_t)(0x59 + i), year2019[i]);
    assert(g_clock_sets == 1 && g_fake_now == 1798452000);
}
#endif

/* One ADC conversion on mux channel ch, the way the Classic OS starts it
 * (ADCC1 = 0x0d | ch << 4, plus bit 1 for an 8-bit result), returned as the
 * 10-bit value the OS assembles from ADCS1 and ADCS3. */
static uint32_t pmu_adc(unsigned ch, int eight_bit) {
    pmu_i2c_write(0x54u, (uint8_t)(0x0du | (ch << 4) | (eight_bit ? 2u : 0u)));
    uint8_t s3 = pmu_i2c_read(0x57u);
    assert(s3 & 0x80u);                                /* ADCRDY */
    uint8_t s1 = pmu_i2c_read(0x55u);
    return eight_bit ? s1 : (((uint32_t)s1 << 2) | (s3 & 3u));
}

/* The battery reading in millivolts by the OS's own conversion (0x082dbf80). */
static uint32_t pmu_batt_mv(void) {
    return pmu_adc(1u, 0) * 2000u / 1023u + 2250u;
}

static void send_battery_frame(const char *frame) {
    for (int i = 0; frame[i]; i++) s5l8702_wheel_key(frame[i]);
}

/* Point the live host-battery poll at a scratch gauge; the poll is disabled
 * by main() until this is called so the %NNNc/f/u frame tests stay hermetic. */
static void write_live_power_json(const char *body) {
    static char path[] = "/tmp/test-s5l-power-XXXXXX";
    static int ready;

    if (!ready) {
        int fd = mkstemp(path);
        assert(fd >= 0);
        close(fd);
        ready = 1;
    }
    /* A later block may point the variable back at the hermetic test path;
     * every call must reconnect the poll to this scratch gauge. */
    assert(setenv("PODIUM_POWER_JSON", path, 1) == 0);
    FILE *f = fopen(path, "w");
    assert(f != NULL);
    assert(fputs(body, f) >= 0);
    assert(fclose(f) == 0);
}

static void poll_live_power(void) {
    wheel_wait_us(260000u);              /* past the cable sample the gauge shares */
    for (int i = 0; i < 50; i++) s5l8702_pmu_tick();
}

/* One CS42L55 register write over I2C0, in the START/index/data/STOP shape the
 * guest uses. Used to check the volume registers the Classic changes while a
 * track plays. */
static void codec_test_write(uint8_t reg, uint8_t val) {
    s5l8702_mem_write(0x3c600020u, 4, 0x3f00u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x4au << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, reg);
    s5l8702_mem_write(0x3c600000u, 4, 0x10u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, val);
    s5l8702_mem_write(0x3c600000u, 4, 0x10u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600004u, 4, 0xc0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
}

static int g_last_bl = -1;
static uint32_t g_last_vol_l = 0, g_last_vol_r = 0;
static uint32_t g_i2s_bytes = 0;
static uint32_t g_last_frame_w = 0, g_last_frame_h = 0;
static uint16_t g_last_px[8];
static uint16_t g_last_fb[320 * 240];
static int g_poweroff_called = 0, g_reboot_called = 0;
static int g_jit_flushes = 0;
static uint8_t g_disk[16384];
static int g_disk_write_refuse;

void jit_flush(void) { g_jit_flushes++; }
void jit_static_code(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; }
int pv_active(void) { return 0; }
int pv_patch_scan(uint32_t *image, size_t words) { (void)image; (void)words; return 0; }
/* This build links s5l8702.c without hle.c, and the loader now offers the
 * whole-function hooks to a Classic body. pv_active() is 0 here, so the call
 * is never reached; the stub exists so the link does not depend on that. */
int hle_patch(uint32_t *image, size_t words) { (void)image; (void)words; return 0; }
/* The loader applies body patches through machine.c; this host build has no
 * patch directory (test-patches.sh covers the patch code). */
void image_patches_apply_path(uint32_t *image, size_t bytes, const char *path)
{
    (void)image; (void)bytes; (void)path;
}

/* The player's live cable switch (usb_bridge.c, not linked here): 1 while USB
 * power is on the port. The Classic power chip reports the cable from it. */
static int g_test_cable = 1;
int usb_bridge_cable(void) { return g_test_cable; }
int usb_bridge_vbus(void) { return g_test_cable; }
int usb_bridge_host_attached(void) { return g_test_cable; }

uint64_t cpu_guest_time_us(void) { return g_test_us; }
void cpu_clock_poll(void) {}
void mach_backlight(int level) { g_last_bl = level; }
void mach_volume(uint32_t l, uint32_t r) { g_last_vol_l = l; g_last_vol_r = r; }
static int g_host_clicks, g_tone_count;
static uint32_t g_tone_hz, g_tone_dur;
void mach_click(void) {}
void mach_click_host(void) { g_host_clicks++; }
void mach_click_tone(uint32_t hz, uint32_t dur_ms) {
    g_tone_count++; g_tone_hz = hz; g_tone_dur = dur_ms;
}
void mach_request_poweroff(void) { g_poweroff_called++; }
void mach_request_reboot(void) { g_reboot_called++; }
void mach_key_log_present(void) {}
uint64_t mach_disk_sectors(void) { return sizeof g_disk / 512u; }
void mach_disk_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    memset(buf, 0, n * 512u);
    if ((lba + n) * 512u <= sizeof g_disk) memcpy(buf, g_disk + lba * 512u, n * 512u);
}
int mach_disk_write(uint64_t lba, uint32_t n, const uint8_t *buf) {
    if (g_disk_write_refuse) return -1;
    if ((lba + n) * 512u <= sizeof g_disk) memcpy(g_disk + lba * 512u, buf, n * 512u);
    return 0;
}
void i2s_out(const void *pcm, uint32_t len) { (void)pcm; g_i2s_bytes += len; }
void frameout_send(const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride, uint32_t bpp) {
    (void)stride; (void)bpp;
    g_last_frame_w = w; g_last_frame_h = h;
    if (px && w * h >= 8u) memcpy(g_last_px, px, sizeof g_last_px);
    if (px && w == 320u && h == 240u) memcpy(g_last_fb, px, sizeof g_last_fb);
}
void frameout_poll(void) {}
uint32_t dev_access_pc(void) { return 0; }
void vcpu_reset(struct vcpu *v, uint32_t cpsr) { (void)v; (void)cpsr; }
void rb_root_read(uint64_t lba, uint32_t n, uint8_t *buf) { (void)lba; (void)n; (void)buf; }
const uint8_t *rb_root_write(uint64_t lba, uint32_t n, const uint8_t *buf, uint8_t **copy) {
    (void)lba; (void)n;
    *copy = NULL;
    return buf;
}

/* Evidence frame for the video-plane test: the composed RGB565 panel as P6. */
static void write_video_ppm(const char *path) {
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    fprintf(f, "P6\n320 240\n255\n");
    for (int i = 0; i < 320 * 240; i++) {
        uint16_t p = g_last_fb[i];
        uint8_t rgb[3] = {
            (uint8_t)(((p >> 11) & 0x1fu) << 3),
            (uint8_t)(((p >> 5) & 0x3fu) << 2),
            (uint8_t)((p & 0x1fu) << 3),
        };
        assert(fwrite(rgb, 1, sizeof rgb, f) == sizeof rgb);
    }
    assert(fclose(f) == 0);
    fprintf(stderr, "video test: wrote %s\n", path);
}

/* The video-plane checks name the defect. A bare assert only prints an
 * expression, which cannot prove which failure mode a mutation caused. */
static void video_fail(const char *what, unsigned got, unsigned want) {
    fprintf(stderr, "VIDEO-PLANE FAIL: %s (got 0x%04x, want 0x%04x)\n", what, got, want);
    exit(1);
}

static void video_px(const char *what, uint16_t got, uint16_t want) {
    if (got != want) video_fail(what, got, want);
}

static void video_range(const char *what, unsigned got, unsigned lo, unsigned hi) {
    if (got < lo || got > hi) {
        fprintf(stderr, "VIDEO-PLANE FAIL: %s (got %u, want %u..%u)\n", what, got, lo, hi);
        exit(1);
    }
}

static int wheel_fifo_ready(void) {
    uint32_t v = 0;
    s5l8702_mem_read(0x3c200014u, 4, &v);
    return (v & 1u) != 0u;
}

static void drain_wheel_fifo(void) {
    uint32_t pkt = 0;
    while (wheel_fifo_ready())
        s5l8702_mem_read(0x3c200018u, 4, &pkt);
}

/* Hold blocks guest input at the runner boundary as well as the front end:
 * buttons, wheel, touch and volume keys are dropped while it is on, in-flight
 * touch is lifted when it turns on, and H/L/U and lift still work. */
static void test_hold_gating(void) {
    s5l8702_set_hold(0);
    drain_wheel_fifo();
    s5l8702_wheel_key('@');
    s5l8702_wheel_key('1');
    s5l8702_wheel_key('0');
    assert(wheel_fifo_ready());
    drain_wheel_fifo();

    s5l8702_set_hold(1);
    assert(s5l8702_hold_on());
    assert(wheel_fifo_ready());                     /* touch lift for the held finger */
    drain_wheel_fifo();

    s5l8702_wheel_key('@'); s5l8702_wheel_key('2'); s5l8702_wheel_key('0');
    s5l8702_wheel_key('C'); s5l8702_wheel_key('c');
    s5l8702_wheel_key('M'); s5l8702_wheel_key('m');
    s5l8702_wheel_key('\n');
    s5l8702_wheel_key('e'); s5l8702_wheel_key('q'); s5l8702_wheel_key('T');
    s5l8702_wheel_key('V'); s5l8702_wheel_key('v');
    s5l8702_wheel_key('N'); s5l8702_wheel_key('n');
    s5l8702_wheel_poll(host_now_us() + 1000000ull);
    assert(!wheel_fifo_ready());

    s5l8702_wheel_key('&');                         /* lift stays harmless */
    s5l8702_wheel_key('U');
    assert(!s5l8702_hold_on());
    drain_wheel_fifo();
    s5l8702_wheel_key('M');
    assert(wheel_fifo_ready());                     /* input flows again */
    s5l8702_wheel_key('m');
    drain_wheel_fifo();
    s5l8702_wheel_key('L');
    assert(s5l8702_hold_on());
    drain_wheel_fifo();
    s5l8702_wheel_key('H');
    assert(!s5l8702_hold_on());
    drain_wheel_fifo();
    s5l8702_set_hold(0);
    drain_wheel_fifo();
}

/* Guest piezo is the only click source on S5L8702: wheel touches and key
 * bytes must not invent host clicks, and Timer A startup reports pitch. */
static void test_piezo_click_contract(void) {
    s5l8702_set_hold(0);
    drain_wheel_fifo();
    g_host_clicks = 0;
    wheel_pad_at(10);
    wheel_pad_at(30);
    s5l8702_wheel_key('&');
    assert(g_host_clicks == 0);                  /* no synthetic wheel ticks */

    /* Real Timer A trace: ECLK/4, PRE=29, DATA0=40, DATA1=80 -> 1250 Hz. */
    g_tone_count = 0; g_tone_hz = 0; g_tone_dur = 1;
    s5l8702_mem_write(0x3cf00000u, 4, 0x53000000u); /* PCON0: TA_OUT on GPIO */
    s5l8702_mem_write(0x3c700004u, 4, 2u);       /* TA_CLR */
    s5l8702_mem_write(0x3c700010u, 4, 0x1du);
    s5l8702_mem_write(0x3c700000u, 4, 0x2150u);
    s5l8702_mem_write(0x3c700008u, 4, 0x28u);
    s5l8702_mem_write(0x3c70000cu, 4, 0x50u);
    s5l8702_mem_write(0x3c700004u, 4, 1u);       /* TA_EN starts the tone */
    assert(g_tone_count == 1 && g_tone_hz == 1250u && g_tone_dur == 0u);
}

/* One Mikey register write/read (device 0x39) over I2C0 like the guest's
 * MikeyTask does. */
static void mikey_i2c_write(uint8_t reg, uint8_t val) {
    s5l8702_mem_write(0x3c60000cu, 4, 0x39u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, reg);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, val);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
}

static uint8_t mikey_i2c_read(uint8_t reg) {
    uint32_t v = 0;
    s5l8702_mem_write(0x3c60000cu, 4, 0x39u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, reg);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
    s5l8702_mem_write(0x3c60000cu, 4, (0x39u << 1) | 1u);
    s5l8702_mem_write(0x3c600004u, 4, 0xb0u);
    i2c_step();
    s5l8702_mem_write(0x3c600020u, 4, 0x1100u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    i2c_step();
    s5l8702_mem_read(0x3c60000cu, 4, &v);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c600004u, 4, 0x90u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
    return (uint8_t)v;
}

/* The chip always reports a 3.5 mm headset with inline remote (ID 2) and
 * mic: reg4=0x44 and reg6=0x28. Volume and center keys use the remote
 * channel encoding: press latches bit 0, release adds bit 1 for 100 ms. */
static void test_mikey_headset(void) {
    uint64_t t;

    mikey_i2c_write(1u, 0x80u);                 /* software reset to defaults */
    assert(mikey_i2c_read(0u) == 0x05u);
    assert(mikey_i2c_read(4u) == 0x44u);
    assert(mikey_i2c_read(6u) == 0x28u);
    assert(mikey_i2c_read(5u) == 0x00u);

    /* Volume up: latched press (0x04), release adds 0x08, clears after 100 ms. */
    s5l8702_wheel_key('V');
    assert(mikey_i2c_read(5u) == 0x04u);
    t = g_test_us;
    g_test_us = t + 50000ull;
    assert(mikey_i2c_read(5u) == 0x04u);         /* still held */
    s5l8702_wheel_key('v');
    assert(mikey_i2c_read(5u) == 0x0cu);
    g_test_us = t + 200000ull;                   /* release was at t + 50 ms */
    assert(mikey_i2c_read(5u) == 0x00u);

    /* Volume down: press 0x01, release 0x03. */
    s5l8702_wheel_key('N');
    assert(mikey_i2c_read(5u) == 0x01u);
    s5l8702_wheel_key('n');
    assert(mikey_i2c_read(5u) == 0x03u);
    g_test_us += 120000ull;
    assert(mikey_i2c_read(5u) == 0x00u);

    /* A press and release between two guest polls still reads as a click. */
    s5l8702_wheel_key('V');
    s5l8702_wheel_key('v');
    assert(mikey_i2c_read(5u) == 0x0cu);
    g_test_us += 120000ull;
    assert(mikey_i2c_read(5u) == 0x00u);

    /* Center: press on reg6 bits 0-1, release/click, then back to 0x28. */
    s5l8702_wheel_key('R');
    assert(mikey_i2c_read(6u) == 0x29u);
    s5l8702_wheel_key('r');
    assert(mikey_i2c_read(6u) == 0x2bu);
    g_test_us += 120000ull;
    assert(mikey_i2c_read(6u) == 0x28u);
    s5l8702_wheel_key('K');
    assert(mikey_i2c_read(6u) == 0x2bu);
    g_test_us += 120000ull;
    assert(mikey_i2c_read(6u) == 0x28u);

    /* Hold drops volume and center keys at the runner boundary. */
    s5l8702_set_hold(1);
    s5l8702_wheel_key('V');
    s5l8702_wheel_key('v');
    s5l8702_wheel_key('R');
    s5l8702_wheel_key('r');
    s5l8702_wheel_key('K');
    assert(mikey_i2c_read(5u) == 0x00u);
    assert(mikey_i2c_read(6u) == 0x28u);
    s5l8702_set_hold(0);

    /* A guest reset (reg1 bit 7) restores the headset presentation. */
    mikey_i2c_write(1u, 0x80u);
    assert(mikey_i2c_read(4u) == 0x44u);
    assert(mikey_i2c_read(6u) == 0x28u);
}

/* One data call as an extension makes it: request in, reply out, both in guest
 * memory. Returns what the call returns. */
static int32_t radio_call(uint32_t op, const char *request, char *reply, uint32_t cap)
{
    const uint32_t block = 0x08800000u, req = 0x08800100u, rep = 0x08801000u;
    const uint32_t words[6] = { op, req, (uint32_t)strlen(request), rep, cap, 0 };
    int32_t rc;

    for (int i = 0; i < 6; i++) s5l8702_mem_write(block + 4u * (uint32_t)i, 4, words[i]);
    memcpy(s5l8702_ram_ptr(req, (uint32_t)strlen(request) + 1u), request, strlen(request) + 1u);
    rc = s5l8702_radio_data(block);
    memcpy(reply, s5l8702_ram_ptr(rep, cap), cap);
    return rc;
}

/* Look at a job until it has ended; its answer is left in reply. */
static void radio_finish(const char *started, char *reply, uint32_t cap)
{
    char number[16];

    assert(strncmp(started, "ok\t", 3) == 0);
    snprintf(number, sizeof number, "%d", atoi(started + 3));
    for (int i = 0; i < 500; i++) {
        assert(radio_call(30, number, reply, cap) == 0);
        if (strncmp(reply, "run\t", 4) != 0) return;
        usleep(10000);
    }
    assert(!"the job never ended");
}

/* Calls 29 to 32: a song fetched while the guest runs, and a password that
 * reaches the radio tool without ever being an argument. */
static void test_radio_jobs(void)
{
    char dir[] = "/tmp/test-radio.XXXXXX", tool[64], in[64], started[64], reply[4096], line[96];
    FILE *f;

    assert(mkdtemp(dir));
    snprintf(tool, sizeof tool, "%s/tool", dir);
    snprintf(in, sizeof in, "%s/in", dir);
    f = fopen(tool, "w");
    assert(f);
    fprintf(f, "#!/bin/sh\ncase $1 in\n"
               "queue) [ \"$2 $3 $4\" = 'dQw4 Halo Some One' ] && [ -z \"$IRIDIUM_YT_OUTDIR\" ] || exit 1\n"
               "  printf 'ok\\tqueued\\n' ;;\n"
               "download) [ \"$2 $3 $4\" = 'dQw4 Halo Some One' ] || exit 1; printf 'the song' > \"$IRIDIUM_YT_OUTDIR/Halo.m4a\"\n"
               "  printf 'ok\\t%%s/Halo.m4a\\n' \"$IRIDIUM_YT_OUTDIR\" ;;\n"
               "wifi-join) read -r p; printf 'ok\\t%%s|%%s|%%s\\n' \"$#\" \"$2\" \"$p\" ;;\nesac\n");
    fclose(f);
    assert(chmod(tool, 0755) == 0);
    setenv("VPOD_YOUTUBE_CTL", tool, 1);
    setenv("VPOD_RADIO_CTL", tool, 1);
    setenv("VPOD_INCOMING", in, 1);

    /* No poll follows 26: even more than JOBS requests must leave the
     * four job slots available to readers of the streaming ABI. */
    for (int i = 0; i < 5; i++) {
        assert(radio_call(26, "dQw4\tHalo\tSome One", reply, sizeof reply) == 0);
        assert(strcmp(reply, "ok\tqueued\n") == 0);
    }
    assert(radio_call(26, "../x", reply, sizeof reply) == -2);
    assert(radio_call(29, "26\tdQw4\tHalo\tSome One", started, sizeof started) == 0);
    radio_finish(started, reply, sizeof reply);
    assert(strcmp(reply, "ok\tHalo.m4a\t8\n") == 0);
    snprintf(line, sizeof line, "%d\t4", atoi(started + 3));
    assert(radio_call(32, line, reply, sizeof reply) == 4 && memcmp(reply, "song", 4) == 0);
    snprintf(line, sizeof line, "%d\t8", atoi(started + 3));
    assert(radio_call(32, line, reply, sizeof reply) == 0);
    snprintf(line, sizeof line, "%d", atoi(started + 3));
    assert(radio_call(31, line, reply, sizeof reply) == 0);
    assert(radio_call(32, line, reply, sizeof reply) < 0);

    assert(radio_call(29, "9\tHome\tnot in the arguments", started, sizeof started) == 0);
    radio_finish(started, reply, sizeof reply);
    assert(strcmp(reply, "ok\t2|Home|not in the arguments\n") == 0);

    /* Not a song's id, not an operation with a program, and one that takes too
     * long to be asked for inside a call. */
    assert(radio_call(29, "26\t../x", reply, sizeof reply) == 0 && strncmp(reply, "error\t", 6) == 0);
    assert(radio_call(29, "33", reply, sizeof reply) == 0 && strncmp(reply, "error\t", 6) == 0);
    assert(radio_call(36, "extension\tflac", reply, sizeof reply) == -2);

    unlink(tool);
    rmdir(in);
    rmdir(dir);
    puts("radio jobs: PASS");
}

/* Native zero-fork op 46 (fm-state) and op 49 (usb-cable-state), Voice Memos
 * mute-restore, and Rockbox audio DMA LLI-extend 0-ppm cadence tests. */
static void test_audio_core_fixes(void)
{
    char dir[] = "/tmp/test-audio-core.XXXXXX", path[512], reply[1024];
    FILE *f;

    assert(mkdtemp(dir) != NULL);

    /* 1. Native op 49 (usb-cable-state) without VPOD_RADIO_CTL. */
    unsetenv("VPOD_RADIO_CTL");
    snprintf(path, sizeof path, "%s/ask", dir);
    f = fopen(path, "w"); assert(f); fclose(f);
    setenv("PODIUM_USB_CABLE_ASK", path, 1);
    snprintf(path, sizeof path, "%s/mtp", dir);
    f = fopen(path, "w"); assert(f); fclose(f);
    setenv("PODIUM_USB_MTP_FILE", path, 1);
    snprintf(path, sizeof path, "%s/ans", dir);
    f = fopen(path, "w"); assert(f); fputs("sync\n", f); fclose(f);
    setenv("PODIUM_USB_CABLE_ANSWER", path, 1);
    snprintf(path, sizeof path, "%s/phase", dir);
    f = fopen(path, "w"); assert(f); fputs("syncing\n", f); fclose(f);
    setenv("PODIUM_USB_GUEST_PHASE", path, 1);
    snprintf(path, sizeof path, "%s/prog", dir);
    f = fopen(path, "w"); assert(f); fputs("42\n", f); fclose(f);
    setenv("PODIUM_USB_GUEST_PROGRESS", path, 1);
    snprintf(path, sizeof path, "%s/power.json", dir);
    f = fopen(path, "w"); assert(f);
    fputs("{\"battery\":{\"percent\":87,\"status\":\"Charging\"}}\n", f);
    fclose(f);
    setenv("PODIUM_POWER_JSON", path, 1);
    assert(radio_call(49, "", reply, sizeof reply) == 0);
    assert(strstr(reply, "ask\t1\n") != NULL);
    assert(strstr(reply, "pref\tmtp\n") != NULL);
    assert(strstr(reply, "answer\tsync\n") != NULL);
    assert(strstr(reply, "phase\tsyncing\n") != NULL);
    assert(strstr(reply, "progress\t42\n") != NULL);
    assert(strstr(reply, "battery\t87\n") != NULL);

    /* 2. Native op 46 (fm-state) steady state without VPOD_RADIO_CTL. */
    char fm_dir[256], acc_dir[256], pcm_path[256], mode_path[256], rds_path[512];
    snprintf(fm_dir, sizeof fm_dir, "%s/fm", dir);
    snprintf(acc_dir, sizeof acc_dir, "%s/acc", dir);
    assert(mkdir(fm_dir, 0755) == 0 && mkdir(acc_dir, 0755) == 0);
    snprintf(path, sizeof path, "%s/power", fm_dir);
    f = fopen(path, "w"); assert(f); fputs("1\n", f); fclose(f);
    snprintf(path, sizeof path, "%s/frequency", fm_dir);
    f = fopen(path, "w"); assert(f); fputs("101100\n", f); fclose(f);
    snprintf(path, sizeof path, "%s/signal", fm_dir);
    f = fopen(path, "w"); assert(f); fputs("rssi_dbm=-48 stereo=1\n", f); fclose(f);
    snprintf(path, sizeof path, "%s/fm", acc_dir);
    f = fopen(path, "w"); assert(f); fputs("on\n101100\n", f); fclose(f);
    snprintf(pcm_path, sizeof pcm_path, "%s/pcm", dir);
    f = fopen(pcm_path, "w"); assert(f);
    fputs("00-00: Y2 Headphone Playback :  : playback 1\n"
          "00-02: Y2 FM Capture snd-soc-dummy-dai-2 :  : capture 1\n", f);
    fclose(f);
    snprintf(mode_path, sizeof mode_path, "%s/fm-mode", dir);
    f = fopen(mode_path, "w"); assert(f); fputs("on\n", f); fclose(f);
    snprintf(rds_path, sizeof rds_path, "%s/rds", acc_dir);
    f = fopen(rds_path, "w"); assert(f); fputs("psn\tBBC R1\nrt\tLive\n", f); fclose(f);
    setenv("PODIUM_FM_SYSFS", fm_dir, 1);
    setenv("PODIUM_ACCESSORY_DIR", acc_dir, 1);
    setenv("PODIUM_ASOUND_PCM", pcm_path, 1);
    setenv("PODIUM_FM_MODE_FILE", mode_path, 1);
    setenv("PODIUM_RDS_FILE", rds_path, 1);
    setenv("PODIUM_DOCK_JACK", "1", 1);
    assert(radio_call(46, "", reply, sizeof reply) == 0);
    assert(strstr(reply, "available\t1\n") != NULL);
    assert(strstr(reply, "jack\t1\n") != NULL);
    assert(strstr(reply, "mode\ton\n") != NULL);
    assert(strstr(reply, "powered\t1\n") != NULL);
    assert(strstr(reply, "khz\t101100\n") != NULL);
    assert(strstr(reply, "signal\t-48\n") != NULL);
    assert(strstr(reply, "stereo\t1\n") != NULL);
    assert(strstr(reply, "capture\tplughw:0,2\n") != NULL);
    assert(strstr(reply, "rds_ps\tBBC R1\n") != NULL);
    assert(strstr(reply, "rds_rt\tLive\n") != NULL);

    unsetenv("PODIUM_USB_CABLE_ASK");
    unsetenv("PODIUM_USB_MTP_FILE");
    unsetenv("PODIUM_USB_CABLE_ANSWER");
    unsetenv("PODIUM_USB_GUEST_PHASE");
    unsetenv("PODIUM_USB_GUEST_PROGRESS");
    unsetenv("PODIUM_FM_SYSFS");
    unsetenv("PODIUM_ACCESSORY_DIR");
    unsetenv("PODIUM_ASOUND_PCM");
    unsetenv("PODIUM_FM_MODE_FILE");
    unsetenv("PODIUM_RDS_FILE");
    unsetenv("PODIUM_DOCK_JACK");
    setenv("PODIUM_POWER_JSON", "/nonexistent-s5l8702-test-power", 1);

    /* 3. Voice Memos stuck-mute recovery in s5l8702_volume_poll(). */
    uint32_t vol_word = 200u;
    uint8_t *vp = s5l8702_ram_ptr(0x08b70688u, 4u);
    assert(vp != NULL);
    memcpy(vp, &vol_word, 4u);
    uint32_t pcm_addr = 0x08100000u;
    uint32_t d0 = 0x38200100u;
    s5l8702_mem_write(d0 + 0x10u, 4, 0u);
    s5l8702_mem_write(d0 + 0x00u, 4, pcm_addr);
    s5l8702_mem_write(d0 + 0x04u, 4, 0x3ca00010u);
    s5l8702_mem_write(d0 + 0x08u, 4, 0u);
    s5l8702_mem_write(d0 + 0x0cu, 4, (1u << 31) | (1u << 26) | (2u << 18) | 1024u);
    s5l8702_mem_write(d0 + 0x10u, 4, 1u);
    s5l8702_volume_hooked();
    g_test_i2s_muted = 1;
    g_test_i2s_playing = 1;
    g_last_vol_l = VOLUME_MUTE;
    g_test_hle_vol_sync = 0xffffffffu;
    /* While RX capture is running (Voice Memos recording), keep muted. */
    s5l8702_mem_write(0x3ca00034u, 4, 0x4u);
    s5l8702_volume_poll(g_test_us + 200000ull);
    assert(g_last_vol_l == VOLUME_MUTE);
    /* Once recording stops and guest plays non-silent audio, restore 200/256 (214 cB). */
    s5l8702_mem_write(0x3ca00034u, 4, 0x0u);
    s5l8702_volume_poll(g_test_us + 400000ull);
    assert(g_last_vol_l == 214u && g_last_vol_r == 214u && g_test_hle_vol_sync == 214u);
    /* If the user actually turned volume to 0, keep muted. */
    vol_word = 0u;
    memcpy(vp, &vol_word, 4u);
    g_last_vol_l = VOLUME_MUTE;
    s5l8702_volume_poll(g_test_us + 600000ull);
    assert(g_last_vol_l == VOLUME_MUTE);
    g_test_i2s_muted = 0;
    g_test_i2s_playing = 0;

    /* 4. Rockbox LLI-extend anchoring + fractional-us cadence (1000 x 4096 B
     * at 44.1 kHz = 23219.955 ms exact, even with 3 ms ISR latency each buffer). */
    uint32_t lli_addr = 0x08104000u;
    uint32_t lli[4] = { pcm_addr, 0x3ca00010u, 0u, (1u << 31) | (1u << 26) | (2u << 18) | 1024u };
    memcpy(s5l8702_ram_ptr(lli_addr, sizeof lli), lli, sizeof lli);
    s5l8702_mem_write(d0 + 0x10u, 4, 0u);
    uint64_t t_start = g_test_us;
    s5l8702_mem_write(d0 + 0x00u, 4, pcm_addr);
    s5l8702_mem_write(d0 + 0x04u, 4, 0x3ca00010u);
    s5l8702_mem_write(d0 + 0x08u, 4, 0u);
    s5l8702_mem_write(d0 + 0x0cu, 4, (1u << 31) | (1u << 26) | (2u << 18) | 1024u);
    s5l8702_mem_write(d0 + 0x10u, 4, 1u);
    for (int i = 0; i < 999; i++) {
        uint64_t due = s5l8702_next_deadline_us();
        g_test_us = due + 3000ull; /* simulate 3 ms ISR latency on every refill */
        s5l8702_tick(g_test_us);
        s5l8702_mem_write(0x38200008u, 4, 1u); /* clear TC IRQ */
        s5l8702_mem_write(d0 + 0x08u, 4, lli_addr); /* extend stopped chain */
    }
    uint64_t final_due = s5l8702_next_deadline_us();
    uint64_t elapsed_us = final_due - t_start;
    /* Expected: 1000 * 4096 * 1e6 / 176400 = 23,219,954.6 us (0-ppm, no 3 s drift!) */
    assert(elapsed_us >= 23219950ull && elapsed_us <= 23219960ull);
    s5l8702_mem_write(d0 + 0x10u, 4, 0u);

    char rm_cmd[300];
    snprintf(rm_cmd, sizeof rm_cmd, "rm -rf '%s'", dir);
    (void)system(rm_cmd);
    puts("audio-core fixes: PASS");
}

/* Words of a guest routine by address, for arm_publishes_code. */
static int routine_fetch(void *ctx, uint32_t pc, uint32_t *word) {
    if (pc / 4u >= 8u) return 0;
    *word = ((const uint32_t *)ctx)[pc / 4u];
    return 1;
}

/* RepriseOS's routine for new program code (0x08a1b6f8): its line clean must
 * keep trapping, because the handler needs the address. The same loop without
 * the instruction-cache invalidation serves DMA and may become a no-op. */
static void test_new_code_is_recognised(void) {
    uint32_t w[8] = { 0xee070f3au, 0xe2800020u, 0xe1500001u, 0x3afffffbu,
                      0xe3a00000u, 0xee070f9au, 0xee070f15u, 0xe12fff1eu };
    assert(arm_publishes_code(routine_fetch, w, 0u, w[0]));
    assert(!arm_publishes_code(routine_fetch, w, 20u, w[5]));    /* the drain */
    w[0] = 0xee070f3eu;                                          /* clean and invalidate */
    assert(arm_publishes_code(routine_fetch, w, 0u, w[0]));
    w[6] = 0xe1a00000u;
    assert(!arm_publishes_code(routine_fetch, w, 0u, w[0]));
}

int main(void) {
    test_new_code_is_recognised();
    /* Only the live-power test below gives the runner a readable host gauge. */
    setenv("PODIUM_POWER_JSON", "/nonexistent-s5l8702-test-power", 1);
    /* 1. privtrap MSR immediate + APSR pass-through */
    uint32_t msr_c_d3 = 0xe321f0d3u; /* msr cpsr_c, #0xd3 */
    uint32_t t1 = priv_encode(msr_c_d3);
    assert(t1 != 0 && priv_decode(t1) == msr_c_d3);
    uint32_t msr_f = 0xe328f000u;    /* msr APSR_nzcvq, #0 (must stay native) */
    assert(priv_encode(msr_f) == 0);

    /* 2. CP15 ID, DCache test-and-clean, and WFI */
    /* The scroll checks below are written for one detent of 4 wire units
     * delivered as 4 single-unit steps 4 ms apart, each step moving the reported
     * position by two scan counts, so a detent reads 0,2,4,6,8. Pin the wire
     * shape here so an environment variable on the host cannot change what is
     * asserted; the model documents these as the front-end's contract. */
    setenv("WHEEL_UNITS", "8", 1);
    setenv("WHEEL_PACKET", "8", 1);
    setenv("WHEEL_STEP_US", "8500", 1);
    setenv("WHEEL_ANCHOR_US", "0", 1);
    setenv("WHEEL_SCALE", "1", 1);        /* one position count per wire unit */
    setenv("WHEEL_QUIET_US", "100000", 1); /* the finger rests 100 ms after a detent */
    setenv("WHEEL_SETTLE", "0", 1);       /* the one-packet shape has no settle movement */
    s5l8702_select(1);
    int p0 = 0;
    (void)s5l8702_init_memory(&p0);
#ifdef S5L8702_TEST_CLOCK_WRAP
    test_guest_rtc_set();
#endif
    assert(s5l8702_ram_ptr(0x08400000u, 512u) != NULL);
    /* The peripheral window must be reserved PROT_NONE: native guest code
     * reaches a device model only through the fault on an unmapped page. A
     * host mapping here (the heap reached 0x38400000 after ~90 MB of malloc)
     * turns a guest register read into a silent host-memory read. */
    {
        FILE *fm = fopen("/proc/self/maps", "r");
        if (fm) {
            char line[256], perm[8];
            unsigned long a, b;
            int reserved = 0;
            while (fgets(line, sizeof line, fm)) {
                if (sscanf(line, "%lx-%lx %7s", &a, &b, perm) != 3) continue;
                assert(!(a < 0x40000000ul && b > 0x38000000ul) || perm[0] == '-');
                if (a <= 0x38000000ul && b >= 0x40000000ul && perm[0] == '-') reserved = 1;
            }
            fclose(fm);
            assert(reserved);
        }
    }
    struct arm_cpu cpu;
    memset(&cpu, 0, sizeof cpu);
    assert(s5l8702_cp15_op(NULL, &cpu, 0xee100f10u) == 1 && cpu.r[0] == 0x41069265u);

    /* 2a. A refused guest access must leave the ARM926 fault state where the
     * guest reads it: DFAR at CP15 c6,c0 and DFSR at c5,c0. The retail body
     * aborts at `ldr r1,[r1,#40]` with r1=0, so the address its panic screen has
     * to print is 0x28; DFSR bit 11 (WnR) must follow the access direction. */
    {
        /* MRC p15, <op1>, r<rt>, c<crn>, c<crm>, <op2>. Built from the fields
         * rather than written as a literal: a hand-typed word puts crn and rt
         * in the wrong nibbles and then the check "proves" the wrong register. */
#define MRC_CP15(rt, crn, op1, op2, crm) \
        (0xee000000u | ((op1) << 21) | (1u << 20) | ((crn) << 16) | \
         ((rt) << 12) | (15u << 8) | ((op2) << 5) | (crm))
        const uint32_t RD_DFAR = MRC_CP15(0, 6, 0, 0, 0);
        const uint32_t RD_DFSR = MRC_CP15(0, 5, 0, 0, 0);
        struct arm_cpu fc = {0};
        uint32_t v = 0, refused = 0;
        /* The address the retail body's panic would report if the machine
         * refused its null read, then three windows known to be holes. Page 0 is
         * served on this host, so it is a candidate, not an assumption. */
        static const uint32_t cand[] = {0x28u, 0x3CA00000u, 0x3F000000u, 0x20000000u};
        for (unsigned i = 0; i < sizeof cand / sizeof cand[0] && !refused; i++)
            if (s5l8702_mem_read(cand[i], 4, &v) != 0) refused = cand[i];
        assert(refused != 0);                                   /* something is refused */
        int hr = s5l8702_cp15_op(NULL, &fc, RD_DFSR);
        fprintf(stderr, "s5l8702: refused %08x; MRC(DFSR) %08x -> handled=%d r0=%08x\n",
               refused, RD_DFSR, hr, fc.r[0]);
        assert(hr == 1);
        assert(fc.r[0] == 0x00000005u);                         /* translation fault, read */
        int hw = s5l8702_cp15_op(NULL, &fc, RD_DFAR);
        fprintf(stderr, "s5l8702: MRC(DFAR) %08x -> handled=%d r0=%08x (fault address %08x)\n",
               RD_DFAR, hw, fc.r[0], refused);
        assert(hw == 1);
        assert(fc.r[0] == refused);                             /* DFAR is the true address */
        assert(s5l8702_mem_write(refused, 4, 1) != 0);          /* refused write */
        assert(s5l8702_cp15_op(NULL, &fc, RD_DFSR) == 1 && fc.r[0] == 0x00000805u);
        assert(s5l8702_cp15_op(NULL, &fc, RD_DFAR) == 1 && fc.r[0] == refused);
        fprintf(stderr, "s5l8702: data abort reports DFAR %08x, DFSR 0x5 (read) and 0x805 (write)\n",
               refused);
#undef MRC_CP15
    }
    /* 2b. The panic site's guard, demonstrated rather than asserted: it passes
     * on the values the boot run prints and fails on the photographed slot, so
     * a run that reaches the site with a branch in the pointer slot cannot pass
     * unnoticed. */
    {
        static const struct { uint32_t site, slot; int fails; } g[] = {
            {0xe5911028u, 0x0898baecu, 0},   /* the boot run's own observation */
            {0xe5911028u, 0xea000002u, 1},   /* the photographed slot value */
            {0xe5911028u, 0xeb000002u, 1},   /* a branch-link encoding */
            {0xe1a0000du, 0x0898baecu, 1},   /* the unpatched site word */
            {0xe5911028u, 0x00000028u, 1},   /* page 0 IRAM: maps, but is not DRAM */
        };
        for (unsigned i = 0; i < sizeof g / sizeof g[0]; i++) {
            const char *why = s5l8702_panic_site_check(g[i].site, g[i].slot);

            fprintf(stderr, "s5l8702: guard site=%08x slot=%08x -> %s\n",
                    g[i].site, g[i].slot, why ? why : "pass");
            assert((why != NULL) == g[i].fails);
        }
    }
    assert(s5l8702_cp15_op(NULL, &cpu, 0xee070f90u) == 1 && s5l8702_sleeping() == 1);
    cpu.cpsr = 0;
    assert(s5l8702_cp15_op(NULL, &cpu, 0xee17ff7au) == 1 && (cpu.cpsr & ARM_CPSR_Z));
    int fl_before = g_jit_flushes;
    assert(s5l8702_cp15_op(NULL, &cpu, 0xee070f15u) == 1 && g_jit_flushes == fl_before + 1);

    /* 2b. The game window. The 2.0.5 OS maps virtual 0x18000000 as one section
     * onto the top megabyte of DRAM (descriptor 0x0BF00C1E at TTB+0x600) and
     * checks a loaded game's 'eapp' header there. With the MMU off the address
     * is unmapped; with it on, the guest's own descriptor decides; an access
     * may not cross the section; and after the descriptor is cleared, a TLB
     * invalidate drops the window and discards translated code. */
    {
        const uint32_t TTB = 0x2200c000u, GAME = 0x18000000u;
        uint8_t *slot = s5l8702_ram_ptr(TTB + (GAME >> 20) * 4u, 4u);
        uint8_t *top = s5l8702_ram_ptr(0x0bf00010u, 4u);
        uint32_t desc = 0x0bf00c1eu, eapp = 0x70706165u, old_slot, sctlr0, ttb0;
        assert(slot && top);
        memcpy(&old_slot, slot, 4);
        memcpy(slot, &desc, 4);
        memcpy(top, &eapp, 4);
        assert(s5l8702_cp15_op(NULL, &cpu, 0xee110f10u) == 1); sctlr0 = cpu.r[0];
        assert(s5l8702_cp15_op(NULL, &cpu, 0xee120f10u) == 1); ttb0 = cpu.r[0];
        cpu.r[0] = sctlr0 & ~1u;
        assert(s5l8702_cp15_op(NULL, &cpu, 0xee010f10u) == 1);  /* MMU off */
        assert(s5l8702_ram_ptr(GAME + 0x10u, 4u) == NULL);
        cpu.r[0] = TTB;
        assert(s5l8702_cp15_op(NULL, &cpu, 0xee020f10u) == 1);  /* TTB */
        cpu.r[0] = sctlr0 | 1u;
        assert(s5l8702_cp15_op(NULL, &cpu, 0xee010f10u) == 1);  /* MMU on */
        assert(s5l8702_ram_ptr(GAME + 0x10u, 4u) == top);
        assert(s5l8702_ram_ptr(GAME + 0x10u, 4u) == top);         /* the alias is reused */
        assert(s5l8702_ram_ptr(GAME + 0xffffeu, 4u) == NULL);     /* crosses the section */
        desc = 0;
        memcpy(slot, &desc, 4);
        fl_before = g_jit_flushes;
        assert(s5l8702_cp15_op(NULL, &cpu, 0xee080f17u) == 1);  /* invalidate TLB */
        assert(g_jit_flushes == fl_before + 1);
        assert(s5l8702_ram_ptr(GAME + 0x10u, 4u) == NULL);
        cpu.r[0] = sctlr0;
        assert(s5l8702_cp15_op(NULL, &cpu, 0xee010f10u) == 1);
        cpu.r[0] = ttb0;
        assert(s5l8702_cp15_op(NULL, &cpu, 0xee020f10u) == 1);
        memcpy(slot, &old_slot, 4);
        memset(top, 0, 4);
    }

    /* 3. Timer TECNT 1 MHz monotonicity + Timer F match IRQ 7 */
    uint32_t t_a = 0, t_b = 0;
    s5l8702_mem_read(0x3c7000b4u, 4, &t_a);
    g_test_us += 5000ull;
    s5l8702_mem_read(0x3c7000b4u, 4, &t_b);
    assert(t_b - t_a == 5000u);

    s5l8702_mem_write(0x38e00010u, 4, 1u << 7);        /* enable VIC0 IRQ 7 */
    s5l8702_mem_write(0x3c7000d0u, 4, 11u);            /* prescale 12 -> 1 MHz */
    s5l8702_mem_write(0x3c7000c8u, 4, 10000u);         /* 10 ms period */
    s5l8702_mem_write(0x3c7000c0u, 4, 0x1440u);        /* CS=4 (ECLK), IRQ enable */
    s5l8702_mem_write(0x3c7000c4u, 4, 1u);             /* start Timer F */
    g_test_us += 10500ull;
    s5l8702_tick(g_test_us);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 7 && s5l8702_sleeping() == 0);
    s5l8702_mem_write(0x3c700118u, 4, 0x00070000u);    /* clear Timer F status */
    s5l8702_mem_write(0x3c7000c4u, 4, 0u);             /* stop Timer F */
    assert(s5l8702_irq_pending() == 0);

    /* 3b. The OS's reset routine (0x0835E934) writes 0xAA5 to CLKCON + 0x50.
     * On silicon the boot ROM then reloads the OS from the disk, so the
     * machine asks for a cold restart rather than jumping back over RAM the
     * last run changed. Any other value there is only a register write. */
    {
        int before = g_reboot_called;
        s5l8702_mem_write(0x3c500050u, 4, 0x123u);
        assert(g_reboot_called == before);
        s5l8702_mem_write(0x3c500050u, 4, 0xaa5u);
        assert(g_reboot_called == before + 1);
    }

    /* 4. LCD status, window setup, WDATA pixels, and frame present */
    uint32_t lcd_st = 0;
    s5l8702_mem_read(0x3830001cu, 4, &lcd_st);
    assert((lcd_st & 0x02u) != 0 && (lcd_st & 0x10u) == 0);
    s5l8702_mem_write(0x38300004u, 4, 0x2au);
    s5l8702_mem_write(0x38300040u, 4, 0x3f010000u);    /* x0=0, x1=319 */
    s5l8702_mem_write(0x38300004u, 4, 0x2bu);
    s5l8702_mem_write(0x38300040u, 4, 0xef000000u);    /* y0=0, y1=239 */
    s5l8702_mem_write(0x38300004u, 4, 0x2cu);
    s5l8702_mem_write(0x38300000u, 4, 0x80000da8u);    /* LCDCON[20]=0: packed 2 pixels / 32-bit write */
    s5l8702_mem_write(0x38300040u, 4, 0x22221111u);
    s5l8702_mem_write(0x38300000u, 4, 0x80100db1u);    /* LCDCON[20]=1: 1 pixel / 32-bit write */
    s5l8702_mem_write(0x38300040u, 4, 0x00003333u);
    s5l8702_mem_write(0x38300040u, 4, 0x00004444u);
    s5l8702_mem_write(0x38300000u, 4, 0x80000da8u);    /* restore packed mode */
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_frame_w == 320 && g_last_frame_h == 240 && g_frame_presented == 1);
    assert(s5l8702_presents() == 1);
    assert(g_last_px[0] == 0x1111u && g_last_px[1] == 0x2222u &&
           g_last_px[2] == 0x3333u && g_last_px[3] == 0x4444u);

    /* 4b. The display sleep path writes the second LCD window at 0x39300280.
     * It must be served, not refused: a data abort there ends in the RepriseOS
     * crash screen. */
    {
        uint32_t win = 0xffffffffu;
        assert(s5l8702_mem_write(0x39300280u, 4, 1u) == 0);
        assert(s5l8702_mem_read(0x39300280u, 4, &win) == 0 && win == 0);
    }

    /* 5. ClickWheel IRQ 23, hold/click separation, scroll spacing, and TX decoding */
    s5l8702_mem_write(0x38e00010u, 4, 1u << 23);
    s5l8702_wheel_key('M');
    s5l8702_wheel_key(0);                              /* tap release must NOT drop held 'M' */
    fprintf(stderr, "s5l8702: wheel IRQ pending=%d line=%d\n",
            s5l8702_irq_pending(), s5l8702_irq_line());
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 23);
    uint32_t wpkt = 0;
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert((wpkt & 0x800010ffu) == 0x8000101au);
    s5l8702_mem_write(0x3c200014u, 4, 7u);
    assert(s5l8702_irq_pending() == 0);
    wheel_wait_us(70000u); g_test_us += 70000ull;
    s5l8702_wheel_key('m');                            /* delayed release succeeds after 60 ms */
    s5l8702_mem_write(0x3c200014u, 4, 7u);             /* pre-read ack must preserve queued packet */
    assert(s5l8702_irq_pending() == 1);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert((wpkt & 0x80001fffu) == 0x8000001au);
    assert(s5l8702_irq_pending() == 0);

    /* Scrollwheel. 'e' is a touch anchor followed by one packet of 8 units:
     * one stock click. A second 'e' that arrives during the turn continues in
     * the same touch and emits its own 8-count packet, because the stock OS
     * re-bases its UI delta at each touch-down and a lift between quick keys
     * threw movement away. The guest must see one event per key: volume and
     * Coverflow use that event's magnitude, while a list only steps once. The
     * finger lifts only after WHEEL_QUIET_US of rest. A reverse 'q' then turns
     * back the same way. */
    s5l8702_wheel_key('e');
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert((wpkt & 0x407f00ffu) == 0x4000001au);       /* stationary touch anchor first (pos=0, touch=1) */
    s5l8702_wheel_key('e');                            /* second 'e' queues behind the active detent */
    assert(s5l8702_irq_pending() == 0);
    for (int i = 1; i <= 2; i++) {                     /* both detents, one packet each, one touch */
        wheel_wait_us(8500u); g_test_us += 8500ull;
        s5l8702_wheel_poll(g_test_us);
        s5l8702_mem_read(0x3c200018u, 4, &wpkt);
        fprintf(stderr, "s5l8702: scroll step %d pos=%u touch=%u\n", i,
                (wpkt >> 16) & 0x7fu, (wpkt >> 30) & 1u);
        assert(((wpkt >> 16) & 0x7fu) == (uint32_t)(i * 8) && (wpkt & 0x40000000u) != 0);
    }
    wheel_wait_us(85000u); g_test_us += 85000ull;      /* still resting: nothing sent */
    s5l8702_wheel_poll(g_test_us);
    assert(s5l8702_irq_pending() == 0);
    wheel_wait_us(30000u); g_test_us += 30000ull;      /* quiet over: the finger lifts at pos=16 */
    s5l8702_wheel_poll(g_test_us);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    fprintf(stderr, "s5l8702: lift pkt=%08x pos=%u touch=%u\n", wpkt,
            (wpkt >> 16) & 0x7fu, (wpkt >> 30) & 1u);
    assert(((wpkt >> 16) & 0x7fu) == 16u && (wpkt & 0x40000000u) == 0u);

    /* Reverse turn ('q') steps cleanly from pos=16 back to pos=8 and lifts */
    wheel_wait_us(8500u); g_test_us += 8500ull;
    s5l8702_wheel_poll(g_test_us);
    s5l8702_wheel_key('q');
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(((wpkt >> 16) & 0x7fu) == 16u && (wpkt & 0x40000000u) != 0);
    for (int i = 1; i <= 1; i++) {
        wheel_wait_us(8500u); g_test_us += 8500ull;
        s5l8702_wheel_poll(g_test_us);
        s5l8702_mem_read(0x3c200018u, 4, &wpkt);
        assert(((wpkt >> 16) & 0x7fu) == (uint32_t)(16 - i * 8) && (wpkt & 0x40000000u) != 0);
    }
    /* A Select pressed while the finger rests keeps the touch down and sends
     * the press at once: the finger is still on the ring, so the packet keeps
     * the touch bit and the ring position instead of lifting. */
    s5l8702_wheel_key('\n');
    wheel_wait_us(8500u); g_test_us += 8500ull;
    s5l8702_wheel_poll(g_test_us);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(((wpkt >> 8) & 0x1fu) == 0x01u);
    assert((wpkt & 0x40000000u) != 0u && ((wpkt >> 16) & 0x7fu) == 8u);
    s5l8702_wheel_key(0);
    for (int i = 0; i < 40; i++) {                     /* Select released after its 250 ms pulse */
        struct timespec mono;                          /* the pulse is timed on the host clock, */
        wheel_wait_us(10000u); g_test_us += 10000ull;  /* which is what the runner's callers pass */
        clock_gettime(CLOCK_MONOTONIC, &mono);
        s5l8702_wheel_poll((uint64_t)mono.tv_sec * 1000000ull + (uint64_t)mono.tv_nsec / 1000ull);
        while (s5l8702_irq_pending()) s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    }
    assert(((wpkt >> 8) & 0x1fu) == 0u);

    /* A second Select press before the pulse ends must not cancel the
     * release deadline. Clearing it left the bit latched forever. */
    s5l8702_wheel_key('\n');
    s5l8702_wheel_key('\n');
    s5l8702_wheel_key(0);
    int saw_select = 0;
    for (int i = 0; i < 40; i++) {
        struct timespec mono;
        wheel_wait_us(10000u); g_test_us += 10000ull;
        clock_gettime(CLOCK_MONOTONIC, &mono);
        uint64_t mono_us = (uint64_t)mono.tv_sec * 1000000ull + (uint64_t)mono.tv_nsec / 1000ull;
        s5l8702_wheel_poll(mono_us);
        while (s5l8702_irq_pending()) {
            s5l8702_mem_read(0x3c200018u, 4, &wpkt);
            if (((wpkt >> 8) & 0x1fu) == 0x01u) saw_select = 1;
        }
    }
    assert(saw_select == 1 && ((wpkt >> 8) & 0x1fu) == 0u);

    /* A press and release that arrive while the wheel packet ring is full
     * must still reach the guest in order: the press waits for room, stays
     * down for its minimum width from the moment it is queued, and only then
     * releases. Before this, the release cleared the held bit while the press
     * was still waiting, so the press disappeared. */
    {
        for (int i = 0; i < 15; i++) s5l8702_wheel_key('T');   /* fill the ring */
        assert(s5l8702_irq_pending() == 1);
        s5l8702_wheel_key('M');
        s5l8702_wheel_key('m');
        wheel_wait_us(70000u);
        s5l8702_wheel_poll(host_now_us());
        s5l8702_mem_read(0x3c200018u, 4, &wpkt);               /* one old touch frees room */
        assert((wpkt & 0x40000000u) != 0u);
        wheel_wait_us(10000u);
        s5l8702_wheel_poll(host_now_us());                     /* press is queued now */
        int saw_press = 0, saw_release = 0;
        uint32_t release_pkt = 0;
        for (int i = 0; i < 40 && !(saw_press && saw_release); i++) {
            while (s5l8702_irq_pending()) {
                s5l8702_mem_read(0x3c200018u, 4, &wpkt);
                uint32_t btn = (wpkt >> 8) & 0x1fu;
                if (btn == 0x10u) saw_press = 1;
                else if (!btn && saw_press && !saw_release) {
                    saw_release = 1;
                    release_pkt = wpkt;
                }
            }
            if (saw_press && !saw_release) {
                wheel_wait_us(70000u);
                s5l8702_wheel_poll(host_now_us());
            } else if (!saw_press) {
                wheel_wait_us(10000u);
                s5l8702_wheel_poll(host_now_us());
            }
        }
        assert(saw_press == 1 && saw_release == 1);
        /* The finger never left, so the release keeps the touch bit. */
        assert((release_pkt & 0x40000000u) != 0u);
        while (s5l8702_irq_pending()) s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    }

    /* A physical button pressed and released while a finger rests on the pad
     * must reach the guest at once. Before this, wheel_sync_buttons deferred
     * every change while touched, so a released Menu/Right stayed down until
     * the finger lifted: Menu went back a second time in Cover Flow and
     * fast-forward kept running after Right was released. The button packet
     * keeps the touch bit and repeats the last ring position, so it is not a
     * spurious lift or touch-down either. */
    {
        const uint32_t W = 0x3c200018u;
        s5l8702_wheel_key('&');                       /* clear any earlier touch */
        while (s5l8702_irq_pending()) s5l8702_mem_read(W, 4, &wpkt);

        /* Finger rests at pad position 10 -> guest raw 8. */
        wheel_pad_at(10);
        assert(s5l8702_irq_pending());
        s5l8702_mem_read(W, 4, &wpkt);
        assert((wpkt & 0x40000000u) != 0u && ((wpkt >> 16) & 0x7fu) == 8u);

        /* Menu pressed and held while the pad keeps reporting the finger. */
        s5l8702_wheel_key('M');
        assert(s5l8702_irq_pending());
        s5l8702_mem_read(W, 4, &wpkt);
        assert(((wpkt >> 8) & 0x1fu) == 0x10u);       /* Menu down */
        assert((wpkt & 0x40000000u) != 0u && ((wpkt >> 16) & 0x7fu) == 8u);
        for (int i = 0; i < 3; i++) {                 /* stationary pad frames */
            wheel_pad_at(10);
            assert(s5l8702_irq_pending());
            s5l8702_mem_read(W, 4, &wpkt);
            assert(((wpkt >> 8) & 0x1fu) == 0x10u);
            assert((wpkt & 0x40000000u) != 0u && ((wpkt >> 16) & 0x7fu) == 8u);
        }
        wheel_wait_us(70000u); g_test_us += 70000ull;
        s5l8702_wheel_key('m');
        assert(s5l8702_irq_pending());                /* release is not deferred */
        s5l8702_mem_read(W, 4, &wpkt);
        assert(((wpkt >> 8) & 0x1fu) == 0u);          /* Menu released now */
        assert((wpkt & 0x40000000u) != 0u && ((wpkt >> 16) & 0x7fu) == 8u);
        assert(s5l8702_irq_pending() == 0);           /* no duplicate edge/lift */

        /* The later lift is quiet: no second button edge. */
        s5l8702_wheel_key('&');
        assert(s5l8702_irq_pending());
        s5l8702_mem_read(W, 4, &wpkt);
        assert((wpkt & 0x40000000u) == 0u && ((wpkt >> 8) & 0x1fu) == 0u);
        assert(s5l8702_irq_pending() == 0);

        /* Right (fast-forward): press, pad frames, release before lift. */
        wheel_pad_at(10);
        assert(s5l8702_irq_pending());
        s5l8702_mem_read(W, 4, &wpkt);
        s5l8702_wheel_key('F');
        assert(s5l8702_irq_pending());
        s5l8702_mem_read(W, 4, &wpkt);
        assert(((wpkt >> 8) & 0x1fu) == 0x02u);       /* Right down */
        assert((wpkt & 0x40000000u) != 0u && ((wpkt >> 16) & 0x7fu) == 8u);
        wheel_pad_at(30);                             /* moved 8 -> 24, unread */
        wheel_wait_us(70000u); g_test_us += 70000ull;
        s5l8702_wheel_key('f');
        assert(s5l8702_irq_pending());                /* normal speed at once */
        s5l8702_mem_read(W, 4, &wpkt);
        assert(((wpkt >> 8) & 0x1fu) == 0x02u && (wpkt & 0x40000000u) != 0u);
        assert(((wpkt >> 16) & 0x7fu) == 24u);        /* the queued pad frame */
        s5l8702_mem_read(W, 4, &wpkt);
        assert(((wpkt >> 8) & 0x1fu) == 0u);          /* Right released */
        assert((wpkt & 0x40000000u) != 0u);           /* finger still down */
        assert(((wpkt >> 16) & 0x7fu) == 24u);        /* same ring position */
        assert(s5l8702_irq_pending() == 0);
        s5l8702_wheel_key('&');
        while (s5l8702_irq_pending()) s5l8702_mem_read(W, 4, &wpkt);
        assert(s5l8702_irq_pending() == 0);

        /* A quick Menu tap (< 60 ms) while the pad is held waits for the
         * guard, then releases while the finger is still down. */
        wheel_pad_at(10);
        s5l8702_mem_read(W, 4, &wpkt);
        s5l8702_wheel_key('M');
        s5l8702_mem_read(W, 4, &wpkt);
        assert(((wpkt >> 8) & 0x1fu) == 0x10u);
        wheel_wait_us(10000u); g_test_us += 10000ull;
        s5l8702_wheel_key('m');
        s5l8702_wheel_poll(host_now_us());
        assert(s5l8702_irq_pending() == 0);           /* still inside the guard */
        wheel_pad_at(10);
        s5l8702_mem_read(W, 4, &wpkt);                /* held pad frame */
        assert(((wpkt >> 8) & 0x1fu) == 0x10u);
        wheel_wait_us(60000u); g_test_us += 60000ull;
        s5l8702_wheel_poll(host_now_us());
        assert(s5l8702_irq_pending());
        s5l8702_mem_read(W, 4, &wpkt);
        assert(((wpkt >> 8) & 0x1fu) == 0u && (wpkt & 0x40000000u) != 0u);
        assert(s5l8702_irq_pending() == 0);
        s5l8702_wheel_key('&');
        while (s5l8702_irq_pending()) s5l8702_mem_read(W, 4, &wpkt);

        /* Select click pulse ends while the pad touch is still held. */
        wheel_pad_at(10);
        s5l8702_mem_read(W, 4, &wpkt);
        s5l8702_wheel_key('\n');
        assert(s5l8702_irq_pending());
        s5l8702_mem_read(W, 4, &wpkt);
        assert(((wpkt >> 8) & 0x1fu) == 0x01u && (wpkt & 0x40000000u) != 0u);
        s5l8702_wheel_key(0);
        assert(s5l8702_irq_pending() == 0);
        wheel_wait_us(270000u); g_test_us += 270000ull;
        s5l8702_wheel_poll(host_now_us());
        assert(s5l8702_irq_pending());
        s5l8702_mem_read(W, 4, &wpkt);
        assert(((wpkt >> 8) & 0x1fu) == 0u && (wpkt & 0x40000000u) != 0u);
        assert(((wpkt >> 16) & 0x7fu) == 8u);
        assert(s5l8702_irq_pending() == 0);
        s5l8702_wheel_key('&');
        while (s5l8702_irq_pending()) s5l8702_mem_read(W, 4, &wpkt);
        assert(s5l8702_irq_pending() == 0);

        /* An unread lift before a new touch must stay in order when a button
         * edge arrives; dropping it would merge the two touches. */
        wheel_pad_at(10);
        s5l8702_mem_read(W, 4, &wpkt);
        assert((wpkt & 0x40000000u) != 0u);
        s5l8702_wheel_key('&');                      /* lift stays unread */
        wheel_pad_at(20);
        s5l8702_wheel_key('M');                      /* button edge behind them */
        s5l8702_mem_read(W, 4, &wpkt);
        assert((wpkt & 0x40000000u) == 0u && ((wpkt >> 8) & 0x1fu) == 0u);
        s5l8702_mem_read(W, 4, &wpkt);
        assert((wpkt & 0x40000000u) != 0u && ((wpkt >> 16) & 0x7fu) == 16u);
        s5l8702_mem_read(W, 4, &wpkt);
        assert(((wpkt >> 8) & 0x1fu) == 0x10u && (wpkt & 0x40000000u) != 0u);
        wheel_wait_us(70000u); g_test_us += 70000ull;
        s5l8702_wheel_key('m');
        s5l8702_wheel_key('&');
        while (s5l8702_irq_pending()) s5l8702_mem_read(W, 4, &wpkt);
        assert(s5l8702_irq_pending() == 0);
    }

    /* The Keep screen on (USB) nudge is 'e' then 'q': one packet of one click
     * each way. The guest sees two detents (the input its backlight timer
     * answers to) and the reported position returns to where it started, so
     * no selection moves. */
    s5l8702_wheel_key('e');
    s5l8702_wheel_key('q');
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    uint32_t nudge_base = (wpkt >> 16) & 0x7fu;
    for (int i = 1; i <= 40; i++) {          /* one packet out, one back, rest, lift */
        wheel_wait_us(8500u); g_test_us += 8500ull;
        s5l8702_wheel_poll(g_test_us);
        if (s5l8702_irq_pending()) s5l8702_mem_read(0x3c200018u, 4, &wpkt);
        if (!(wpkt & 0x40000000u)) break;
    }
    fprintf(stderr, "s5l8702: nudge base=%u end=%u touch=%u\n", nudge_base,
            (wpkt >> 16) & 0x7fu, (wpkt >> 30) & 1u);
    assert(((wpkt >> 16) & 0x7fu) == nudge_base && (wpkt & 0x40000000u) == 0u);

    /* The default gesture: eight counts per key in 2-count packets, after a
     * 4-count settle movement at touch-down, replayed through a copy of the
     * 2.0.5 OS's own wheel path (os_wheel_take). Without the settle movement
     * the first key of a touch loses four counts to the dead zone, which is
     * what the setting is for. Keys 50 ms apart are a hand turning slowly:
     * every packet stays at two counts, a 4-level volume step. Keys pressed
     * together drain in wider packets and still deliver every count. */
    for (int settle = 4; settle >= 0; settle -= 4) {
        char sv[4];
        struct os_wheel w = { 0, 6, 0, 0, 0, 0 };
        snprintf(sv, sizeof sv, "%d", settle);
        setenv("WHEEL_PACKET", "2", 1);
        setenv("WHEEL_SETTLE", sv, 1);
        s5l8702_wheel_config();
        for (int key = 0; key < 3; key++) {
            s5l8702_wheel_key('e');
            for (int i = 0; i < 6; i++) {
                wheel_wait_us(8500u); g_test_us += 8500ull;
                s5l8702_wheel_poll(g_test_us);
                os_wheel_take(&w);
            }
        }
        for (int i = 0; i < 40 && (w.prev & 0x40000000u); i++) {
            wheel_wait_us(8500u); g_test_us += 8500ull;
            s5l8702_wheel_poll(g_test_us);
            os_wheel_take(&w);
        }
        fprintf(stderr, "s5l8702: 3 slow keys, settle %d: OS counts %d in %d events, "
                "largest %d counts (volume step %d levels)\n",
                settle, w.total, w.events, w.biggest, 2 * w.biggest);
        assert(!(w.prev & 0x40000000u));                  /* the finger lifted */
        assert(w.biggest == 2 && w.events >= 10);
        assert(w.total == (settle ? 24 : 20));
    }
    {
        struct os_wheel w = { 0, 6, 0, 0, 0, 0 };
        setenv("WHEEL_SETTLE", "4", 1);
        s5l8702_wheel_config();
        for (int key = 0; key < 4; key++) s5l8702_wheel_key('e');
        for (int i = 0; i < 60; i++) {
            wheel_wait_us(8500u); g_test_us += 8500ull;
            s5l8702_wheel_poll(g_test_us);
            os_wheel_take(&w);
            if (i > 4 && !(w.prev & 0x40000000u)) break;
        }
        fprintf(stderr, "s5l8702: 4 keys at once: OS counts %d in %d events, largest %d\n",
                w.total, w.events, w.biggest);
        assert(!(w.prev & 0x40000000u) && w.total == 32 && w.biggest <= 8);
    }
    /* Select pressed while a finger rests on the ring keeps the touch (and
     * the button packet carries its position). The next detent must still
     * fill the guest's 6-count dead zone once before its own 8 counts, or the
     * OS eats half the detent and the list does not move one row. */
    {
        s5l8702_wheel_key('&');
        while (s5l8702_irq_pending()) {
            uint32_t junk;
            s5l8702_mem_read(0x3c200018u, 4, &junk);
        }
        setenv("WHEEL_UNITS", "8", 1);
        setenv("WHEEL_PACKET", "2", 1);
        setenv("WHEEL_SETTLE", "4", 1);
        setenv("WHEEL_STEP_US", "8500", 1);
        setenv("WHEEL_ANCHOR_US", "0", 1);
        s5l8702_wheel_config();
        struct os_wheel w = { 0, 6, 0, 0, 0, 0 };
        wheel_pad_at(10);                       /* finger down at raw 8 */
        os_wheel_take(&w);
        assert((w.prev & 0x40000000u) != 0u);
        s5l8702_wheel_key('\n');                /* Select press */
        os_wheel_take(&w);
        s5l8702_wheel_key(0);
        for (int i = 0; i < 30; i++) {          /* release after the 250 ms pulse */
            wheel_wait_us(10000u); g_test_us += 10000ull;
            s5l8702_wheel_poll(host_now_us());
            os_wheel_take(&w);
        }
        assert((w.prev & 0x40000000u) != 0u);   /* touch did not lift */
        s5l8702_wheel_key('e');                 /* one detent, same touch */
        for (int i = 0; i < 20; i++) {
            wheel_wait_us(8500u); g_test_us += 8500ull;
            s5l8702_wheel_poll(host_now_us());
            os_wheel_take(&w);
        }
        fprintf(stderr, "s5l8702: Select then detent in one touch: OS counts %d in %d events\n",
                w.total, w.events);
        assert(w.total == 8 && w.biggest <= 2); /* one row: 8 counted units */
        s5l8702_wheel_key('&');
        while (s5l8702_irq_pending()) {
            uint32_t junk;
            s5l8702_mem_read(0x3c200018u, 4, &junk);
        }
    }
    setenv("WHEEL_PACKET", "8", 1);
    setenv("WHEEL_SETTLE", "0", 1);
    s5l8702_wheel_config();

    /* Both unshifted (0x8000023a) and shifted (0xc000011d) TX commands, and silent 0x062a ACK */
    s5l8702_mem_write(0x3c20001cu, 4, 0x8000023au);
    s5l8702_mem_write(0x3c200004u, 4, 1u);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(wpkt == 0x8000023au);
    s5l8702_mem_write(0x3c20001cu, 4, 0xc000011du);
    s5l8702_mem_write(0x3c200004u, 4, 1u);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(wpkt == 0x8000023au);
    s5l8702_mem_write(0x3c20001cu, 4, 0xc0000315u);   /* shifted 0x8000062a ACK */
    s5l8702_mem_write(0x3c200004u, 4, 1u);
    assert(s5l8702_irq_pending() == 0);
    s5l8702_mem_write(0x3c20001cu, 4, 0x8000062au);   /* unshifted 0x8000062a ACK */
    s5l8702_mem_write(0x3c200004u, 4, 1u);
    assert(s5l8702_irq_pending() == 0);

    /* The command handshake: +0x04 bit 0 starts the transfer, +0x0C bit 3 is
     * TX-busy while it clocks out and clears when the answer is in the RX FIFO,
     * and +0x0C bit 0 then reports the answer. The retail send path waits on
     * bit 3 and returns when it clears (0x08364530), then the query path waits
     * for +0x14 bit 0 and reads +0x18. */
    uint32_t wstat = 0;
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);           /* drain */
    s5l8702_mem_write(0x3c20001cu, 4, 0x8000023au);
    s5l8702_mem_write(0x3c200004u, 4, 1u);
    s5l8702_mem_read(0x3c20000cu, 4, &wstat);
    fprintf(stderr, "s5l8702: after command status=%08x\n", wstat);
    assert((wstat & 8u) == 0u);                        /* transfer complete */
    assert((wstat & 1u) != 0u);                        /* answer waiting */
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(wpkt == 0x8000023au);
    s5l8702_mem_write(0x3c20000cu, 4, 8u);             /* ack TX-busy is harmless */
    s5l8702_mem_read(0x3c20000cu, 4, &wstat);
    assert((wstat & 8u) == 0u);

    /* +0x14 is write-one-to-clear status. A write of 1 is what Rockbox's ISR
     * sends for an RX event; the model used to treat it as "start a scan" and
     * answered with another packet, so the handler re-armed its own interrupt
     * (~45,000/s) and the guest never reached ATA or USB. An ack with an empty
     * FIFO must leave the line quiet and produce no packet. */
    s5l8702_mem_write(0x3c200014u, 4, 7u);
    assert(s5l8702_irq_pending() == 0);
    for (int i = 0; i < 3; i++)
        s5l8702_mem_write(0x3c200014u, 4, 1u);
    assert(s5l8702_irq_pending() == 0);
    /* The pre-read ack form still preserves a packet that is already queued:
     * +0x14 bit 0 is re-derived from the FIFO, so the ISR can ack then read. */
    s5l8702_wheel_key('M');
    s5l8702_mem_write(0x3c200014u, 4, 1u);
    assert(s5l8702_irq_pending() == 1);
    uint32_t wscan = 0;
    s5l8702_mem_read(0x3c200014u, 4, &wscan);
    assert((wscan & 1u) != 0u);                        /* RX-ready still set */
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);           /* collect it */
    assert(s5l8702_irq_pending() == 0);

    /* 6. Hold switch PMU 0x85/0x87 + EIC group 3 (VIC0 line 3) + Standby wakeup */
    uint8_t dummy_direct[1u << 16];
    s5l8702_update_direct(dummy_direct, 0);
    /* The direct map covers what this process mapped: the ARM build maps IRAM
     * at 0x2000 even when page 0 is denied, a host build has no mapping there
     * and reads IRAM through the backing store, so the block is not direct. The
     * model states that in s5l8702_update_direct(); assert the build's own
     * contract and prove the host still reaches the same bytes. */
#if defined(__arm__)
    assert(dummy_direct[0] == 1u);
#else
    assert(dummy_direct[0] == 0u);
    assert(s5l8702_ram_ptr(0x2000u, 4u) != NULL);      /* IRAM is reachable anyway */
#endif

    s5l8702_mem_write(0x38e00014u, 4, 0xffffffffu);    /* clear VIC0 enables */
    s5l8702_mem_write(0x38e00010u, 4, (1u << 3) | (1u << 21)); /* enable VIC0 line 3 (EIC) & 21 (I2C0) */
    s5l8702_mem_write(0x39a000ccu, 4, 1u << 3);        /* enable EIC pin 123 (group 3, reg 3, bit 3) */
    uint32_t g144 = 0, eic_pend = 0, eic_jack = 0;
    s5l8702_set_hold(1);
    /* The headset plug edge is presented 300 ms after the guest first samples
     * the top-plug line, so detection sees a real insertion. */
    s5l8702_mem_read(0x3cf00144u, 4, &g144);
    assert(((g144 >> 6) & 1u) == 0u);
    g_test_us += 300000ull;
    s5l8702_mem_read(0x3cf00144u, 4, &g144);
    assert((g144 >> 6) & 1u);                         /* pin 86 media-present stays independent */
    s5l8702_mem_read(0x39a000b0u, 4, &eic_jack);       /* EIC group 4 (pin 86) latch */
    assert((eic_jack & (1u << 14)) != 0u);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 3);
    s5l8702_mem_read(0x39a000acu, 4, &eic_pend);
    assert((eic_pend & (1u << 3)) != 0u);
    s5l8702_mem_write(0x39a000acu, 4, 1u << 3);        /* W1C clears pending EIC bit and drops VIC0 line 3 */
    assert(s5l8702_irq_pending() == 0);
    /* Verify PMU 0x87 == 0x00 and PMU 0x85 == 0x02 (clear-on-read) via I2C0 read */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x85u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, (0x73u << 1) | 1u);
    s5l8702_mem_write(0x3c600004u, 4, 0xb0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600000u, 4, 0x114u);        /* ACK off -> last read byte */
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    uint32_t pmu85 = 0;
    s5l8702_mem_read(0x3c60000cu, 4, &pmu85);
    assert((pmu85 & 0xffu) == 0x02u);                  /* hold change flag in INT6 */
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0x90u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    s5l8702_set_hold(0);
    s5l8702_mem_write(0x39a000acu, 4, 1u << 3);        /* clear hold-off EIC edge */
    /* Masked-wheel WFI standby wakeup via EIC line 3 */
    struct arm_cpu wfi_cpu;
    memset(&wfi_cpu, 0, sizeof wfi_cpu);
    s5l8702_mem_write(0x38e00014u, 4, 0xffffffffu);
    s5l8702_mem_write(0x38e00010u, 4, (1u << 3) | (1u << 19));
    assert(s5l8702_cp15_op(NULL, &wfi_cpu, 0xee070f90u) == 1); /* WFI */
    assert(s5l8702_sleeping() == 1);
    s5l8702_wheel_key('M');
    s5l8702_wheel_key('m');
    assert(s5l8702_sleeping() == 0);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 3);
    s5l8702_mem_write(0x39a000acu, 4, 1u << 3);
    s5l8702_mem_write(0x38e00014u, 4, 0xffffffffu);
    /* Clear IRQ_WHEEL FIFO left from 'M' so subsequent I2C tests remain isolated */
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    s5l8702_mem_write(0x3c200014u, 4, 7u);
    /* Restore VIC0 IRQ 21 enable */
    s5l8702_mem_write(0x38e00010u, 4, 1u << 21);

    /* Battery telemetry message updates PMU ADC 0x55/0x57 & MBCS1 0x4b */
    const char *batt_msg = "%050c";
    for (int i = 0; batt_msg[i]; i++) s5l8702_wheel_key(batt_msg[i]);

    /* Write I2C0 0x73 reg 0x28 = 0x3f -> max backlight (32), deferred IRQ 21, no double-step */
    s5l8702_mem_write(0x38e00010u, 4, 1u << 21);       /* enable VIC0 IRQ 21 */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull;
    uint32_t iic_con = 0;
    s5l8702_mem_read(0x3c600000u, 4, &iic_con);        /* polling IICCON delivers byte-done bit 4 */
    assert((iic_con & 0x10u) == 0x10u);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 21);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    assert(s5l8702_irq_pending() == 0);
    /* Write reg 0x28 -> 0x3f; ACK_GEN change without GO (bit 4) and secondary GO while armed must not step */
    s5l8702_mem_write(0x3c60000cu, 4, 0x28u);
    s5l8702_mem_write(0x3c600000u, 4, 0x104u);         /* bit 4 clear: no step */
    s5l8702_mem_read(0x3c600000u, 4, &iic_con);
    assert((iic_con & 0x10u) == 0x10u);                /* still byte_done */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* GO (bit 4 set): latch reg 0x28 */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* secondary GO while armed: no double-step */
    g_test_us += 300ull;
    s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x3fu);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* GO: write data 0x3f to PMU reg 0x28 */
    g_test_us += 300ull;
    s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
    assert(g_last_bl == 32);

    /* Attempted writes to read-only PMU status/ADC registers (0x12 OOCSTAT, 0x57 ADCS3) must not corrupt them */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x12u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x12u);          /* bogus overwrite of OOCSTAT 0x12 */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    /* Read PMU 0x12 -> 0xe1; verify pointer survives an interleaved reg write (0x28 -> 0x20) */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x55u);          /* set pointer to ADCS1 (0x55) */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);          /* STOP: pointer stays at 0x55 */
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    /* Interleaved PMU write to 0x28 must restore previous 0x55 pointer on STOP */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x28u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x20u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    s5l8702_mem_write(0x3c60000cu, 4, (0x73u << 1) | 1u);
    s5l8702_mem_write(0x3c600004u, 4, 0xb0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x1100u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* read 0x55: 50 % cell -> 0xc3 */
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    uint32_t adc_hi = 0;
    s5l8702_mem_read(0x3c60000cu, 4, &adc_hi);
    assert(adc_hi == 0xc3u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c600004u, 4, 0x90u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    /* Read PMU 0x12 -> must still be healthy 0xe1 */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x12u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, (0x73u << 1) | 1u);
    s5l8702_mem_write(0x3c600004u, 4, 0xb0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x1100u);
    s5l8702_mem_write(0x3c600000u, 4, 0x114u);         /* GO without ACK_GEN on last byte */
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    uint32_t oocstat = 0;
    s5l8702_mem_read(0x3c60000cu, 4, &oocstat);
    /* The machine boots with a cable on the connector, so the power chip leaves
     * EXT2ON2R latched: OOCSTAT is the four health bits 0xe1 (ONKEY|SYSOK|BATOK|
     * TMPOK) plus bit 2 (external power) = 0xe5. The run prints that value, so it
     * is asserted exactly; a mask would let bits 4-7 change unnoticed. */
    fprintf(stderr, "s5l8702: OOCSTAT 0x%02x\n", oocstat & 0xffu);
    assert((oocstat & 0xffu) == 0xe5u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c600004u, 4, 0x90u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    /* Write I2C0 0x4A reg 0x1A = 0x80 -> HP left muted */
    s5l8702_mem_write(0x3c60000cu, 4, 0x4au << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c60000cu, 4, 0x1au);
    s5l8702_mem_write(0x3c600000u, 4, 0x10u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c60000cu, 4, 0x80u);
    s5l8702_mem_write(0x3c600000u, 4, 0x10u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    assert(g_last_vol_l == VOLUME_MUTE);

    /* Polling pre-START setup sequence (IICSTAT=0xc0 -> START 0xf0 -> reg 0x1a -> 0x68 (-24 dB) -> STOP) */
    s5l8702_mem_write(0x3c600020u, 4, 0x3f00u);
    s5l8702_mem_write(0x3c600004u, 4, 0xc0u);          /* pre-START idle setup must NOT set STOP bit */
    uint32_t st2_pre = 0;
    s5l8702_mem_read(0x3c600020u, 4, &st2_pre);
    assert((st2_pre & 0x2000u) == 0u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x4au << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);          /* START */
    s5l8702_mem_read(0x3c600020u, 4, &st2_pre);
    assert((st2_pre & 0x2100u) == 0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x1au);
    s5l8702_mem_write(0x3c600000u, 4, 0x10u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x68u);          /* -24 dB (2400 cB) */
    s5l8702_mem_write(0x3c600000u, 4, 0x10u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600004u, 4, 0xc0u);          /* STOP */
    s5l8702_mem_read(0x3c600020u, 4, &st2_pre);
    assert((st2_pre & 0x2000u) == 0x2000u && g_last_vol_l == 2400u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);

    /* I2C0 premature-window immunity: clearing IICSTAT2 during the 250 us
     * transfer window after IICCON GO must not wipe the in-flight byte. */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x28u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* GO: start reg-index byte */
    g_test_us += 50ull; s5l8702_tick(g_test_us);       /* inside 250 us latency window */
    assert(s5l8702_irq_pending() == 0);
    s5l8702_mem_write(0x3c600020u, 4, 0x3f00u);        /* trailing ISR clear */
    g_test_us += 250ull; s5l8702_tick(g_test_us);      /* completes past 250 us total */
    s5l8702_mem_read(0x3c600000u, 4, &iic_con);
    assert((iic_con & 0x10u) == 0x10u);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 21);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
    assert(s5l8702_irq_pending() == 0);

    /* CS42L55 (0x4A) MAP bit 7 (0x80 INCR) auto-increments across 0x1a/0x1b volume pair. */
    g_last_vol_l = 0u;
    g_last_vol_r = 0u;
    s5l8702_mem_write(0x3c60000cu, 4, 0x4au << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x9au);          /* reg 0x1a | 0x80 (INCR) */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x68u);          /* 0x1a = -24 dB */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x68u);          /* 0x1b = -24 dB */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
    assert(g_last_vol_l == 2400u && g_last_vol_r == 2400u);

    /* The Classic changes master volume (0x18/0x19) on Now Playing, while the
     * headphone pair stays at its boot value. 0x18 = 0xd8 is signed -40 in
     * 0.5 dB steps, so -20 dB = 2000 cB. 0x19..0x7f is the datasheet's -102 dB
     * mute step. Before this test the runner watched 0x1a/0x1b only, so the
     * volume bar moved and the host Master never followed. */
    codec_test_write(0x1a, 0x00);                       /* HP A = 0 dB */
    codec_test_write(0x1b, 0x00);                       /* HP B = 0 dB */
    assert(g_last_vol_l == 0u && g_last_vol_r == 0u);
    codec_test_write(0x18, 0xd8);                       /* master A = -20 dB */
    assert(g_last_vol_l == 2000u);
    codec_test_write(0x19, 0xd8);                       /* master B = -20 dB */
    assert(g_last_vol_l == 2000u && g_last_vol_r == 2000u);
    codec_test_write(0x18, 0x34);                       /* -102 dB: mute */
    assert(g_last_vol_l == VOLUME_MUTE);
    codec_test_write(0x18, 0x00);                       /* back to 0 dB */
    assert(g_last_vol_l == 0u && g_last_vol_r == 2000u);
    codec_test_write(0x19, 0x00);                       /* master B = 0 dB */
    codec_test_write(0x12, 0x60);                       /* PCM mixer A = -16 dB */
    assert(g_last_vol_l == 1600u);
    codec_test_write(0x13, 0x60);                       /* PCM mixer B = -16 dB */
    assert(g_last_vol_l == 1600u && g_last_vol_r == 1600u);

    /* 6a. Stock Classic capture path: the retail OS writes playback codec
     * registers (volume) but never powers the ADC. Voice Memos still gets
     * 22.05 kHz mono (two host 44.1 kHz frames per guest word), and Rockbox
     * does not need Mikey bias. A real ADC power-up switches to guest rate. */
    {
        char dir[] = "/tmp/s5l8702-stockcap-XXXXXX";
        char path[128];
        assert(mkdtemp(dir) != NULL);
        static const int16_t pcm[4][2] = {
            {100, 200}, {300, 400}, {1000, 1000}, {3000, 3000},
        };
        snprintf(path, sizeof path, "%s/mic", dir);
        FILE *mf = fopen(path, "w");
        assert(mf != NULL);
        assert(fputs("on\n", mf) >= 0);
        assert(fclose(mf) == 0);
        snprintf(path, sizeof path, "%s/mic.pcm", dir);
        FILE *pf = fopen(path, "wb");
        assert(pf != NULL);
        assert(fwrite(pcm, 4, 4, pf) == 4);
        assert(fclose(pf) == 0);
        setenv("PODIUM_ACCESSORY_DIR", dir, 1);
        unsetenv("PODIUM_MIC_CAPTURE");
        unsetenv("PODIUM_FM_CAPTURE");
        acc_reset();
        acc_refresh_now();
        assert(acc_present() == 1 && !strcmp(acc_source_name(), "mic"));
        s5l8702_mem_write(0x3ca00000u, 4, 1u);
        s5l8702_mem_write(0x3ca00030u, 4, 0x1000u);
        s5l8702_mem_write(0x3ca00034u, 4, 0x6u);
        uint32_t w = 0;
        s5l8702_mem_read(0x3ca00038u, 4, &w);
        assert(w == ((uint32_t)200u | ((uint32_t)300u << 16)));
        s5l8702_mem_read(0x3ca00038u, 4, &w);
        assert(w == ((uint32_t)2000u | ((uint32_t)2000u << 16)));
        /* A playback volume write must not switch capture to guest mode. */
        codec_test_write(0x18u, 0xd8u);
        acc_reset();
        acc_refresh_now();
        s5l8702_mem_read(0x3ca00038u, 4, &w);
        assert(w == ((uint32_t)200u | ((uint32_t)300u << 16)));
        unsetenv("PODIUM_ACCESSORY_DIR");
        snprintf(path, sizeof path, "%s/mic", dir);
        assert(unlink(path) == 0);
        snprintf(path, sizeof path, "%s/mic.pcm", dir);
        assert(unlink(path) == 0);
        assert(rmdir(dir) == 0);
        acc_reset();
    }

    /* 6b. Classic I2S RX capture: a microphone accessory's frames reach the
     * RX data register and a 16-bit DMA channel, gated by the codec's ADC
     * power and mute bits and the I2S RX start bit. */
    {
        char dir[] = "/tmp/s5l8702-cap-XXXXXX";
        char path[128];
        assert(mkdtemp(dir) != NULL);
        setenv("PODIUM_ACCESSORY_DIR", dir, 1);
        snprintf(path, sizeof path, "%s/mic", dir);
        FILE *mf = fopen(path, "w");
        assert(mf != NULL);
        assert(fputs("on\n", mf) >= 0);
        assert(fclose(mf) == 0);
        static const uint16_t pcm[5][2] = {
            {0x1234u, 0x5678u}, {0x9abcu, 0xdef0u}, {0x2468u, 0xace0u},
            {0x1357u, 0x79bdu}, {0x0f1eu, 0x2d3cu},
        };
        snprintf(path, sizeof path, "%s/mic.pcm", dir);
        FILE *pf = fopen(path, "wb");
        assert(pf != NULL);
        assert(fwrite(pcm, 4, 5, pf) == 5);
        assert(fclose(pf) == 0);
        acc_reset();
        acc_refresh_now();
        assert(acc_present() == 1 && acc_source_name()[0] == 'm');

        /* An accessory closes the connector detect contact on PMU channel 7. */
        int old_cable = g_test_cable;
        g_test_cable = 0;
        uint8_t old52 = pmu_i2c_read(0x52u);
        pmu_i2c_write(0x52u, (uint8_t)(old52 | 1u));
        assert(pmu_adc(7u, 0) == 860u);
        pmu_i2c_write(0x52u, old52);
        g_test_cable = old_cable;

        /* The RX FIFO answers only while the codec ADC is powered and unmuted
         * and the I2S receiver is started. */
        s5l8702_mem_write(0x3ca00000u, 4, 1u);
        s5l8702_mem_write(0x3ca00030u, 4, 0x1000u);
        s5l8702_mem_write(0x3ca00034u, 4, 0x6u);
        /* Once a guest has powered the ADC it owns ADC power: powering it
         * down again (as Rockbox does after recording) silences capture. */
        codec_test_write(0x02u, 0x04u);
        codec_test_write(0x0au, 0x00u);
        codec_test_write(0x02u, 0x0fu);
        codec_test_write(0x0au, 0x03u);
        uint32_t w = 0xffffffffu;
        s5l8702_mem_read(0x3ca00038u, 4, &w);
        assert(w == 0u);
        codec_test_write(0x02u, 0x04u);      /* ADC A on, ADC B down */
        codec_test_write(0x0au, 0x00u);      /* both channels unmuted */

        /* DMAC0 ch7: fixed source I2S RX FIFO, incrementing 16-bit RAM
         * destination, one 16-bit transfer every sample. */
        const uint32_t lli = 0x08021000u, buf = 0x08020000u;
        const uint32_t ctl = 4u | (1u << 18) | (1u << 21) | (1u << 27) | (1u << 31);
        const uint32_t base = 0x38200000u + 0x100u + 7u * 0x20u;
        s5l8702_mem_write(lli + 0x0u, 4, 0x3ca00038u);
        s5l8702_mem_write(lli + 0x4u, 4, buf);
        s5l8702_mem_write(lli + 0x8u, 4, 0u);
        s5l8702_mem_write(lli + 0xcu, 4, ctl);
        s5l8702_mem_write(base + 0x08u, 4, lli);
        s5l8702_mem_write(base + 0x10u, 4, 1u);
        g_test_us += 2000ull;
        s5l8702_tick(g_test_us);
        static const uint16_t want[4] = {0x1234u, 0x5678u, 0x9abcu, 0xdef0u};
        for (unsigned i = 0; i < 4; i++) {
            uint32_t v = 0;
            s5l8702_mem_read(buf + i * 2u, 2, &v);
            assert(v == want[i]);
        }
        uint32_t tc = 0;
        s5l8702_mem_read(0x38200000u, 4, &tc);
        assert(tc & (1u << 7));
        s5l8702_mem_write(base + 0x10u, 4, 0u);

        /* The CPU's own RXDB read gets the next whole frame, then silence once
         * the receiver stops. */
        s5l8702_mem_read(0x3ca00038u, 4, &w);
        assert(w == (0x2468u | (0xace0u << 16)));
        s5l8702_mem_write(0x3ca00034u, 4, 0x2u);
        s5l8702_mem_read(0x3ca00038u, 4, &w);
        assert(w == 0u);
        codec_test_write(0x02u, 0x0fu);
        codec_test_write(0x0au, 0x03u);
        unsetenv("PODIUM_ACCESSORY_DIR");
        snprintf(path, sizeof path, "%s/mic", dir);
        assert(unlink(path) == 0);
        snprintf(path, sizeof path, "%s/mic.pcm", dir);
        assert(unlink(path) == 0);
        assert(rmdir(dir) == 0);
        acc_reset();
    }

    /* 6c. A task started the way a driver copies a whole item over the channel
     * registers (SRC, DST, link, CONTROL, then CONF.E) runs that first item
     * before it follows the link. Loading the linked item on the link write
     * skipped the first item: Rockbox's screen lost its first 4095 pixels. */
    {
        const uint32_t base = 0x38200000u + 0x100u + 5u * 0x20u;   /* DMAC0 ch5 */
        const uint32_t a = 0x08022000u, b = 0x08022100u, cs = 0x08022200u, d = 0x08022300u;
        const uint32_t item2 = 0x08022400u;
        /* 4 words, 32-bit source and destination width, both incrementing. */
        const uint32_t ctl = 4u | (2u << 18) | (2u << 21) | (1u << 26) | (1u << 27);
        for (uint32_t i = 0; i < 4; i++) {
            s5l8702_mem_write(a + i * 4u, 4, 0xa0a00000u + i);
            s5l8702_mem_write(cs + i * 4u, 4, 0xc0c00000u + i);
            s5l8702_mem_write(b + i * 4u, 4, 0u);
            s5l8702_mem_write(d + i * 4u, 4, 0u);
        }
        s5l8702_mem_write(item2 + 0x0u, 4, cs);
        s5l8702_mem_write(item2 + 0x4u, 4, d);
        s5l8702_mem_write(item2 + 0x8u, 4, 0u);
        s5l8702_mem_write(item2 + 0xcu, 4, ctl);
        s5l8702_mem_write(base + 0x00u, 4, a);
        s5l8702_mem_write(base + 0x04u, 4, b);
        s5l8702_mem_write(base + 0x08u, 4, item2);
        s5l8702_mem_write(base + 0x0cu, 4, ctl);
        s5l8702_mem_write(base + 0x10u, 4, 1u);
        for (uint32_t i = 0; i < 4; i++) {
            uint32_t v1 = 0, v2 = 0;
            s5l8702_mem_read(b + i * 4u, 4, &v1);
            s5l8702_mem_read(d + i * 4u, 4, &v2);
            assert(v1 == 0xa0a00000u + i);
            assert(v2 == 0xc0c00000u + i);
        }
        uint32_t cfg = 1u;
        s5l8702_mem_read(base + 0x10u, 4, &cfg);
        assert(!(cfg & 1u));
    }

    /* 6d. An audio channel that has played its terminal item keeps CONF.E
     * set, and a driver extends it by writing the link register. That item is
     * the one the channel fetches now, so its samples go out at once and its
     * terminal count comes only when they have played. The model used to load
     * it and raise its terminal count at the next tick without sending it:
     * Rockbox, refilling late, lost the larger part of every audio frame. */
    {
        const uint32_t base = 0x38200000u + 0x100u + 2u * 0x20u;   /* DMAC0 ch2 */
        const uint32_t pcm = 0x08023000u, item2 = 0x08023400u;
        /* 16-bit source and destination, source incrementing, TC interrupt. */
        const uint32_t ctl = (1u << 18) | (1u << 21) | (1u << 26) | (1u << 31);
        for (uint32_t i = 0; i < 256u; i++) s5l8702_mem_write(pcm + i * 4u, 4, 0x01000100u + i);
        s5l8702_mem_write(item2 + 0x0u, 4, pcm + 0x200u);
        s5l8702_mem_write(item2 + 0x4u, 4, 0x3ca00010u);
        s5l8702_mem_write(item2 + 0x8u, 4, 0u);
        s5l8702_mem_write(item2 + 0xcu, 4, ctl | 64u);          /* 128 bytes */
        uint32_t before = g_i2s_bytes;
        s5l8702_mem_write(base + 0x00u, 4, pcm);
        s5l8702_mem_write(base + 0x04u, 4, 0x3ca00010u);        /* I2S0 TX FIFO */
        s5l8702_mem_write(base + 0x08u, 4, 0u);
        s5l8702_mem_write(base + 0x0cu, 4, ctl | 128u);         /* 256 bytes */
        s5l8702_mem_write(base + 0x10u, 4, 1u);
        assert(g_i2s_bytes == before + 256u);
        for (int i = 0; i < 10; i++) { g_test_us += 300ull; s5l8702_tick(g_test_us); }
        uint32_t tc = 0, cfg = 0;
        s5l8702_mem_read(0x38200004u, 4, &tc);
        s5l8702_mem_read(base + 0x10u, 4, &cfg);
        assert(tc & (1u << 2));                                 /* terminal item done */
        assert(cfg & 1u);                                       /* E kept for the driver */
        s5l8702_mem_write(0x38200008u, 4, 1u << 2);             /* acknowledge */
        s5l8702_mem_write(base + 0x08u, 4, item2);              /* extend the chain */
        g_test_us += 100ull; s5l8702_tick(g_test_us);
        s5l8702_mem_read(0x38200004u, 4, &tc);
        assert(g_i2s_bytes == before + 256u + 128u);            /* the new item played */
        assert(!(tc & (1u << 2)));                              /* and has not finished yet */
        for (int i = 0; i < 10; i++) { g_test_us += 300ull; s5l8702_tick(g_test_us); }
        s5l8702_mem_read(0x38200004u, 4, &tc);
        assert(tc & (1u << 2));
        assert(g_i2s_bytes == before + 256u + 128u);
        s5l8702_mem_write(0x38200008u, 4, 1u << 2);
        s5l8702_mem_write(base + 0x10u, 4, 0u);
    }

    /* 6e. A tick that runs late must not finish two playback items inside one
     * unacknowledged interrupt: the driver counts one task per interrupt.
     * Chain A -> B -> C; "B finished" shows as C's bytes going out. B waits
     * for the acknowledgement of A's count; with none it goes 20 ms after
     * A's count was raised, however long ago B's own end was. */
    {
        const uint32_t base = 0x38200000u + 0x100u + 2u * 0x20u;   /* DMAC0 ch2 */
        const uint32_t pcm = 0x08023000u, itemb = 0x08023400u, itemc = 0x08023410u;
        const uint32_t ctl = (1u << 18) | (1u << 21) | (1u << 26) | (1u << 31);
        s5l8702_mem_write(itemb + 0x0u, 4, pcm + 0x200u);
        s5l8702_mem_write(itemb + 0x4u, 4, 0x3ca00010u);
        s5l8702_mem_write(itemb + 0x8u, 4, itemc);
        s5l8702_mem_write(itemb + 0xcu, 4, ctl | 64u);          /* 128 bytes */
        s5l8702_mem_write(itemc + 0x0u, 4, pcm + 0x300u);
        s5l8702_mem_write(itemc + 0x4u, 4, 0x3ca00010u);
        s5l8702_mem_write(itemc + 0x8u, 4, 0u);
        s5l8702_mem_write(itemc + 0xcu, 4, ctl | 32u);          /* 64 bytes */
        for (int round = 0; round < 2; round++) {
            uint32_t tc = 0, before = g_i2s_bytes;
            s5l8702_mem_write(0x38200008u, 4, 1u << 2);
            s5l8702_mem_write(base + 0x00u, 4, pcm);
            s5l8702_mem_write(base + 0x04u, 4, 0x3ca00010u);
            s5l8702_mem_write(base + 0x08u, 4, itemb);
            s5l8702_mem_write(base + 0x0cu, 4, ctl | 128u);     /* A: 256 bytes */
            s5l8702_mem_write(base + 0x10u, 4, 1u);
            g_test_us += 10000ull; s5l8702_tick(g_test_us);     /* late: A done */
            const uint64_t a_count = g_test_us;
            assert(g_i2s_bytes == before + 256u + 128u);        /* B went out */
            if (round == 0) {
                g_test_us += 100ull; s5l8702_tick(g_test_us);   /* B due: held */
                assert(g_i2s_bytes == before + 384u);
                s5l8702_mem_write(0x38200008u, 4, 1u << 2);     /* driver acknowledges A */
                g_test_us += 100ull; s5l8702_tick(g_test_us);
                assert(g_i2s_bytes == before + 384u + 64u);     /* B done, C out */
                s5l8702_mem_read(0x38200004u, 4, &tc);
                assert(tc & (1u << 2));                         /* B's own count */
            } else {
                g_test_us = a_count + 15000ull; s5l8702_tick(g_test_us);
                assert(g_i2s_bytes == before + 384u);           /* 15 ms: still held */
                g_test_us = a_count + 20100ull; s5l8702_tick(g_test_us);
                assert(g_i2s_bytes == before + 384u + 64u);     /* 20 ms: goes anyway */
            }
            s5l8702_mem_write(base + 0x10u, 4, 0u);
        }
        s5l8702_mem_write(0x38200008u, 4, 1u << 2);
    }

    /* 7. CE-ATA CLOCKDOWN, Identify (+0x78 ready bits, +0x54->+0x7c, +0x10 0x05u IRQ), SPI0, CLKCON, RNG */
    uint32_t ata_ctl = 0, pll_lock = 0;
    s5l8702_mem_read(0x38700000u, 4, &ata_ctl);
    assert((ata_ctl & 2u) == 2u);
    s5l8702_mem_write(0x3c500044u, 4, 0x05u);          /* enable PLL0 & PLL2 */
    s5l8702_mem_read(0x3c500040u, 4, &pll_lock);
    assert((pll_lock & 0x55u) == 0x55u);
    s5l8702_mem_write(0x3c100000u, 4, 0u);             /* RNG write accepted without unmapped fault */
    s5l8702_mem_write(0x3c100008u, 4, 0x12345678u);

    uint32_t spi_st = 0;
    s5l8702_mem_read(0x3c300008u, 4, &spi_st);
    assert((spi_st & 0x3e00u) != 0);
    /* The volume declares its own geometry before the guest asks: partition
     * entry 1 starts at LBA 1, and its boot sector (BPB jump, then 0x55AA) is
     * at LBA 1 x 4096, which makes this a 4Kn volume and not a 512-byte one. */
    memset(g_disk, 0, sizeof g_disk);
    g_disk[446 + 16 + 4] = 0x0bu;                      /* type 0x0b: FAT32 */
    g_disk[446 + 16 + 8] = 1u;                         /* partition start LBA */
    g_disk[4096] = 0xebu; g_disk[4097] = 0x3cu; g_disk[4098] = 0x90u;
    g_disk[4096 + 510] = 0x55u; g_disk[4096 + 511] = 0xaau;

    s5l8702_mem_write(0x38e00010u, 4, 1u << 29);       /* enable VIC0 IRQ 29 (ATA) */
    s5l8702_mem_write(0x38700014u, 4, 0x05u);
    s5l8702_mem_write(0x38700070u, 4, 0xecu);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 29);
    uint32_t ata_irq = 0;
    s5l8702_mem_read(0x38700010u, 4, &ata_irq);
    assert((ata_irq & 0x05u) == 0x05u);
    uint32_t pio_rdy = 0, ata_st = 0, ata_r0 = 0, ata_w27 = 0;
    s5l8702_mem_read(0x38700078u, 4, &pio_rdy);
    assert((pio_rdy & 0x03u) == 0x03u);
    s5l8702_mem_read(0x38700070u, 4, &ata_st);
    assert((ata_st & 0xc9u) == 0x48u);
    s5l8702_mem_read(0x38700054u, 2, &ata_r0);
    s5l8702_mem_read(0x3870007cu, 2, &ata_r0);
    assert(ata_r0 == 0u);
    uint32_t ata_w106 = 0, ata_w117 = 0;
    for (int i = 1; i <= 117; i++) {
        s5l8702_mem_read(0x38700054u, 2, &ata_w27);
        s5l8702_mem_read(0x3870007cu, 2, &ata_w27);
        if (i == 27) assert(ata_w27 == 0x4150u);       /* word 27: "AP" */
        if (i == 106) ata_w106 = ata_w27;
        if (i == 117) ata_w117 = ata_w27;
    }
    /* CE-ATA reports 512-byte ATA logical sectors while USB MSC helpers derive
     * the 4 KiB volume block size from the 4K-unit MBR partition layout. */
    assert(s5l8702_disk_block_bytes() == 4096u);
    assert(ata_w106 == 0x4000u && ata_w117 == 256u);
    s5l8702_mem_write(0x38700010u, 4, 0x05u);
    assert(s5l8702_irq_pending() == 0);

    /* 7b. Byte-width ATA status (+0x70 -> +0x7c) + SBUF (+0x88, CFG bit 12) DMA read */
    /* ATA LBA 8 addresses byte offset 8 * 512 = 4096 (8 x 512-byte sectors) and updates ATA_XFR_CNT. */
    for (uint32_t i = 0; i < 4096u; i++) g_disk[4096u + i] = (uint8_t)(i ^ 0x5au);
    s5l8702_mem_write(0x3870005cu, 4, 8u);             /* sector count: 8 x 512 B */
    s5l8702_mem_write(0x38700060u, 4, 8u);             /* LBA 8 -> byte 4096 */
    s5l8702_mem_write(0x38700064u, 4, 0u);
    s5l8702_mem_write(0x38700068u, 4, 0u);
    s5l8702_mem_write(0x3870006cu, 4, 0x40u);
    s5l8702_mem_write(0x38700070u, 1, 0xc8u);          /* READ DMA */
    uint32_t st_b0 = 0, st_b1 = 0;
    s5l8702_mem_read(0x38700070u, 1, &st_b0);
    s5l8702_mem_read(0x3870007cu, 1, &st_b1);
    assert((st_b0 & 0xdfu) == 0x58u && (st_b1 & 0xdfu) == 0x58u);
    s5l8702_mem_write(0x38700088u, 4, 0x08400000u);    /* SBUF */
    s5l8702_mem_write(0x38700034u, 4, 4095u);          /* 4096 bytes = 8 x 512-byte sectors */
    s5l8702_mem_write(0x38700018u, 4, 0x1400u);        /* CFG: SBUF bit 12 | READ */
    s5l8702_mem_write(0x38700008u, 4, 1u);             /* start DMA */
    uint32_t dma_word = 0, xfr_cnt = 0;
    s5l8702_mem_read(0x08400000u, 4, &dma_word);
    s5l8702_mem_read(0x38700038u, 4, &xfr_cnt);
    assert(dma_word == (0x5au | (0x5bu << 8) | (0x58u << 16) | (0x59u << 24)));
    assert(xfr_cnt == 4096u);
    s5l8702_mem_write(0x38700010u, 4, 0x05u);
    assert(s5l8702_irq_pending() == 0);

    /* 7c. Multi-chunk CE-ATA DMA read under one READ DMA command (16 sectors = 8 + 8) */
    for (uint32_t i = 0; i < 4096u; i++) g_disk[8192u + i] = (uint8_t)(i ^ 0xa5u);
    s5l8702_mem_write(0x3870005cu, 4, 16u);            /* 16 x 512 B sectors starting at LBA 8 */
    s5l8702_mem_write(0x38700060u, 4, 8u);
    s5l8702_mem_write(0x38700064u, 4, 0u);
    s5l8702_mem_write(0x38700068u, 4, 0u);
    s5l8702_mem_write(0x3870006cu, 4, 0x40u);
    s5l8702_mem_write(0x38700070u, 1, 0xc8u);          /* READ DMA */
    s5l8702_mem_write(0x38700010u, 4, 0x05u);
    s5l8702_mem_write(0x38700088u, 4, 0x08400000u);
    s5l8702_mem_write(0x38700034u, 4, 4095u);          /* chunk 1: LBAs 8..15 (byte 4096) */
    s5l8702_mem_write(0x38700008u, 4, 1u);
    s5l8702_mem_write(0x38700010u, 4, 0x05u);
    s5l8702_mem_write(0x38700088u, 4, 0x08401000u);
    s5l8702_mem_write(0x38700034u, 4, 4095u);          /* chunk 2: LBAs 16..23 (byte 8192) */
    s5l8702_mem_write(0x38700008u, 4, 1u);
    uint32_t chunk1_w = 0, chunk2_w = 0;
    s5l8702_mem_read(0x08400000u, 4, &chunk1_w);
    s5l8702_mem_read(0x08401000u, 4, &chunk2_w);
    assert(chunk1_w == (0x5au | (0x5bu << 8) | (0x58u << 16) | (0x59u << 24)));
    assert(chunk2_w == (0xa5u | (0xa4u << 8) | (0xa7u << 16) | (0xa6u << 24)));
    s5l8702_mem_write(0x38700010u, 4, 0x05u);
    assert(s5l8702_irq_pending() == 0);

    /* 8. SHA-1 known-answer test ("abc" padded block -> a9993e36 4706816a ...) */
    s5l8702_mem_write(0x38000004u, 4, 1u);
    s5l8702_mem_write(0x38000080u, 4, 0u);             /* HWBUF mode */
    s5l8702_mem_write(0x38000040u, 4, 0x80636261u);    /* "abc\x80" little-endian */
    for (uint32_t off = 0x44u; off < 0x7cu; off += 4u)
        s5l8702_mem_write(0x38000000u + off, 4, 0u);
    s5l8702_mem_write(0x3800007cu, 4, 0x18000000u);    /* 24 bits big-endian at block end */
    s5l8702_mem_write(0x38000000u, 4, 2u);
    uint32_t h0 = 0, h1 = 0;
    s5l8702_mem_read(0x38000020u, 4, &h0);
    s5l8702_mem_read(0x38000024u, 4, &h1);
    assert(h0 == 0x363e99a9u && h1 == 0x6a810647u);

    /* 8a. Context restore through the hash registers, as the OS switches one
     * engine between contexts (save 0x08087528, restore 0x08091c60, chained
     * start 10 from 0x0808171c). Hash block X fresh and save the registers;
     * hash an unrelated block (another context); write the saved registers
     * back and chain block Y. The result must equal X then Y hashed
     * back to back with no context in between. */
    {
        uint32_t saved[5], ref[5], got[5];
        const uint32_t S = 0x38000000u;
        /* load_block: fill the FIFO with 16 words of one byte value. */
        #define LOAD_BLOCK(v) do { for (uint32_t o = 0x40u; o < 0x80u; o += 4u) \
                                   s5l8702_mem_write(S + o, 4, (v) * 0x01010101u); } while (0)
        s5l8702_mem_write(S + 0x04u, 4, 1u); s5l8702_mem_write(S + 0x04u, 4, 0u);
        s5l8702_mem_write(S + 0x80u, 4, 0u);
        LOAD_BLOCK(0x11u); s5l8702_mem_write(S, 4, 2u);       /* X, fresh */
        LOAD_BLOCK(0x22u); s5l8702_mem_write(S, 4, 10u);      /* Y, chained */
        for (int i = 0; i < 5; i++) s5l8702_mem_read(S + 0x20u + 4u * (uint32_t)i, 4, &ref[i]);

        LOAD_BLOCK(0x11u); s5l8702_mem_write(S, 4, 2u);       /* X, fresh */
        for (int i = 0; i < 5; i++) s5l8702_mem_read(S + 0x20u + 4u * (uint32_t)i, 4, &saved[i]);
        LOAD_BLOCK(0x33u); s5l8702_mem_write(S, 4, 2u);       /* another context */
        for (int i = 0; i < 5; i++) s5l8702_mem_write(S + 0x20u + 4u * (uint32_t)i, 4, saved[i]);
        LOAD_BLOCK(0x22u); s5l8702_mem_write(S, 4, 10u);      /* Y, chained after restore */
        for (int i = 0; i < 5; i++) s5l8702_mem_read(S + 0x20u + 4u * (uint32_t)i, 4, &got[i]);
        assert(memcmp(ref, got, sizeof ref) == 0);
        #undef LOAD_BLOCK
    }

    /* 8c. The click wheel's line is a level the edge-latch clear cannot drop.
     * The OS's wheel handler (0x0805f688) takes one packet from +0x18 per
     * entry and acknowledges +0x14 with 7; its dispatcher then writes the line
     * to EDGEIC +0x08. With a second packet queued the line must stay up so
     * the handler runs again; once the FIFO is empty the same write leaves it
     * down. Before this, the clear dropped the level and every packet was
     * read one late (seven detents moved one row on the player). */
    {
        const uint32_t W = 0x3C200000u, VIC0 = 0x38E00000u, EIC = 0x38E02000u;
        uint32_t v = 0, raw = 0;
        s5l8702_mem_write(VIC0 + 0x010u, 4, 1u << 23);     /* VICINTENABLE line 23 */
        s5l8702_mem_write(W + 0x10u, 4, 1u);                /* wheel RX interrupt on */
        for (int i = 0; i < 20; i++) {                      /* drain what earlier cases queued */
            s5l8702_mem_read(W + 0x0cu, 4, &v);
            if (!(v & 1u)) break;
            s5l8702_mem_read(W + 0x18u, 4, &v);
        }
        s5l8702_mem_write(W + 0x14u, 4, 7u);
        s5l8702_wheel_key('T');                             /* two packets queued */
        s5l8702_wheel_key('T');
        s5l8702_mem_read(W + 0x18u, 4, &v);                 /* handler entry 1 */
        s5l8702_mem_write(W + 0x14u, 4, 7u);
        s5l8702_mem_write(EIC + 0x08u, 4, 1u << 23);
        s5l8702_mem_read(VIC0 + 0x008u, 4, &raw);
        assert(raw & (1u << 23));                           /* second packet still owed */
        s5l8702_mem_read(W + 0x0cu, 4, &v);
        assert(v & 1u);
        s5l8702_mem_read(W + 0x18u, 4, &v);                 /* handler entry 2 */
        s5l8702_mem_write(W + 0x14u, 4, 7u);
        s5l8702_mem_write(EIC + 0x08u, 4, 1u << 23);
        s5l8702_mem_read(VIC0 + 0x008u, 4, &raw);
        assert(!(raw & (1u << 23)));                        /* FIFO empty: line down */
        s5l8702_mem_write(W + 0x10u, 4, 0u);
    }

    /* 8d. A finger resting on the wheel from the front end's pad source:
     * '@' and a ring position make one packet with the touch bit and that
     * position; '&' makes the lift. The position is the 0..119 wire scan,
     * which the runner scales to the guest's 0..95: wire 30 is guest 24, the
     * top of the ring (a quarter turn from the right). */
    {
        const uint32_t W = 0x3C200000u;
        uint32_t v = 0;
        for (int i = 0; i < 20; i++) {                      /* drain the earlier case */
            s5l8702_mem_read(W + 0x0cu, 4, &v);
            if (!(v & 1u)) break;
            s5l8702_mem_read(W + 0x18u, 4, &v);
        }
        s5l8702_wheel_key('@');
        s5l8702_wheel_key('1');
        s5l8702_wheel_key('e');
        s5l8702_mem_read(W + 0x18u, 4, &v);
        assert((v & 0x40000000u) != 0u);                    /* the finger is down */
        assert(((v >> 16) & 0x3ffu) == 24u);                /* at the top of the ring */
        s5l8702_wheel_key('&');
        s5l8702_mem_read(W + 0x18u, 4, &v);
        assert((v & 0x40000000u) == 0u);                    /* the lift */
        /* West / 9 o'clock is position 90 (0x5a, former raw 'Z' hibernate byte). */
        s5l8702_wheel_key('@');
        s5l8702_wheel_key('5');
        s5l8702_wheel_key('a');
        s5l8702_mem_read(W + 0x18u, 4, &v);
        assert((v & 0x40000000u) != 0u && ((v >> 16) & 0x3ffu) == 72u);
        s5l8702_wheel_key('&');
        s5l8702_mem_read(W + 0x18u, 4, &v);
        assert((v & 0x40000000u) == 0u);
        s5l8702_wheel_key('@');
        s5l8702_wheel_key('0');
        s5l8702_wheel_key('0');
        s5l8702_mem_read(W + 0x18u, 4, &v);
        assert((v & 0x40000000u) != 0u && ((v >> 16) & 0x3ffu) == 0u);
        s5l8702_wheel_key('&');
        s5l8702_mem_read(W + 0x18u, 4, &v);
        assert((v & 0x40000000u) == 0u);
    }

    /* 8e. LCD FRGO (+0x70) presents on the immediate next frame_poll (16 ms), not 33 ms later. */
    {
        uint8_t *l0 = s5l8702_ram_ptr(0x08550000u, 320u * 240u * 2u);
        assert(l0 != NULL);
        memset(l0, 0, 320u * 240u * 2u);
        ((uint16_t *)l0)[0] = 0x07e0u;
        s5l8702_mem_write(0x38900058u, 4, 640u);            /* L0 stride */
        s5l8702_mem_write(0x3890005cu, 4, 2u << 8);         /* RGB565 */
        s5l8702_mem_write(0x38900060u, 4, 0x08550000u);     /* L0 src */
        s5l8702_mem_write(0x38900064u, 4, (320u << 16) | 240u);
        s5l8702_mem_write(0x3890006cu, 4, 0u);
        s5l8702_mem_write(0x38900008u, 4, 1u << 6);         /* enable UI0 */
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        uint64_t p0 = s5l8702_presents();
        ((uint16_t *)l0)[0] = 0xf81fu;
        g_test_us += 17000ull;
        /* Trigger FRGO (LCD +0x70) immediately, then call frame_poll at +1 ms (<33 ms). */
        s5l8702_mem_write(0x38300070u, 4, 1u);
        g_test_us += 1000ull;
        s5l8702_frame_poll(g_test_us);
        assert(s5l8702_presents() == p0 + 1);
        assert(g_last_px[0] == 0xf81fu);
        s5l8702_mem_write(0x38900008u, 4, 0u);
    }

    /* 8b. AES engine, driven the way the OS's driver at 0x0802e87c drives it:
     * user key (+0x6C = 0), key and IV as big-endian words, +0x14 = 0xE | dir,
     * input +0x28/+0x24, output +0x20, status cleared with 7, go = +0x04.
     * Known answer: the AES-128 CBC example vectors (block 1 and 2). */
    {
        static const uint8_t key[16] = { 0x2b,0x7e,0x15,0x16,0x28,0xae,0xd2,0xa6,
                                         0xab,0xf7,0x15,0x88,0x09,0xcf,0x4f,0x3c };
        static const uint8_t iv[16]  = { 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15 };
        static const uint8_t pt[32]  = { 0x6b,0xc1,0xbe,0xe2,0x2e,0x40,0x9f,0x96,
                                         0xe9,0x3d,0x7e,0x11,0x73,0x93,0x17,0x2a,
                                         0xae,0x2d,0x8a,0x57,0x1e,0x03,0xac,0x9c,
                                         0x9e,0xb7,0x6f,0xac,0x45,0xaf,0x8e,0x51 };
        static const uint8_t ct[32]  = { 0x76,0x49,0xab,0xac,0x81,0x19,0xb2,0x46,
                                         0xce,0xe9,0x8e,0x9b,0x12,0xe9,0x19,0x7d,
                                         0x50,0x86,0xcb,0x9b,0x50,0x72,0x19,0xee,
                                         0x95,0xdb,0x11,0x3a,0x91,0x76,0x78,0xb2 };
        const uint32_t A = 0x38C00000u, in = 0x08410000u, out = 0x08410100u;
        uint8_t *pin = s5l8702_ram_ptr(in, 32u), *pout = s5l8702_ram_ptr(out, 32u);
        uint32_t st = 0;
        assert(pin && pout);
        for (int pass = 0; pass < 2; pass++) {       /* 0 = decrypt, 1 = encrypt */
            memcpy(pin, pass ? pt : ct, 32u);
            memset(pout, 0, 32u);
            s5l8702_mem_write(A + 0x6cu, 4, 0u);
            for (int w = 0; w < 4; w++) {
                const uint8_t *k = key + 4 * w, *v = iv + 4 * w;
                s5l8702_mem_write(A + 0x5cu + 4u * (uint32_t)w, 4,
                                  (uint32_t)k[0] << 24 | (uint32_t)k[1] << 16 | (uint32_t)k[2] << 8 | k[3]);
                s5l8702_mem_write(A + 0x74u + 4u * (uint32_t)w, 4,
                                  (uint32_t)v[0] << 24 | (uint32_t)v[1] << 16 | (uint32_t)v[2] << 8 | v[3]);
            }
            s5l8702_mem_write(A + 0x14u, 4, 0x0eu | (uint32_t)pass);
            s5l8702_mem_write(A + 0x18u, 4, 32u);
            s5l8702_mem_write(A + 0x28u, 4, in);
            s5l8702_mem_write(A + 0x24u, 4, 32u);
            s5l8702_mem_write(A + 0x20u, 4, out);
            s5l8702_mem_write(A + 0x0cu, 4, 7u);
            s5l8702_mem_read(A + 0x0cu, 4, &st);
            assert((st & 1u) == 0);                  /* cleared before the start */
            s5l8702_mem_write(A + 0x04u, 4, 1u);
            s5l8702_mem_read(A + 0x0cu, 4, &st);
            assert(st & 1u);                         /* finished at once */
            assert(memcmp(pout, pass ? ct : pt, 32u) == 0);
        }
        /* A key held in the silicon is refused: finished, output untouched. */
        memset(pout, 0xa5, 32u);
        s5l8702_mem_write(A + 0x0cu, 4, 7u);
        s5l8702_mem_write(A + 0x6cu, 4, 1u);
        s5l8702_mem_write(A + 0x04u, 4, 1u);
        s5l8702_mem_read(A + 0x0cu, 4, &st);
        assert((st & 1u) && pout[0] == 0xa5 && pout[31] == 0xa5);
        s5l8702_mem_write(A + 0x6cu, 4, 0u);
    }

    /* 9. S5L8702 DISP composer: BG+0x24, Z-order+0xD4, stage blend+0xD8..0xE8, formats 4..7 */
    uint8_t *fb_l0 = s5l8702_ram_ptr(0x08500000u, 320u * 240u * 4u);
    uint8_t *fb_l1 = s5l8702_ram_ptr(0x08600000u, 320u * 240u * 4u);
    assert(fb_l0 && fb_l1);
    /* Layer 0 (group 0): 4x4 ARGB8888 (fmt=7) — px(0,0) transparent, px(1,0) solid blue */
    memset(fb_l0, 0, 320u * 4u);
    ((uint32_t *)fb_l0)[0] = 0x00000000u;              /* transparent -> should reveal DISP+0x24 */
    ((uint32_t *)fb_l0)[1] = 0xff0000ffu;              /* opaque pure blue -> 0x001F */
    /* Layer 1 (group 1): 4x4 XRGB8888 (fmt=6) — top byte 0x00 must still draw opaque red */
    ((uint32_t *)fb_l1)[0] = 0x00ff0000u;              /* red -> 0xF800 */
    ((uint32_t *)fb_l1)[1] = 0x0000ff00u;              /* green -> 0x07E0 */

    s5l8702_mem_write(0x38900024u, 4, 0x00ff8000u);    /* hardware background (orange) */
    s5l8702_mem_write(0x389000d4u, 4, 0u);             /* stage_map[0] = {1, 2, 0}: group 0 on top */
    s5l8702_mem_write(0x389000d8u, 4, (1u << 28) | 0xffu); /* stage 0: opaque (src=1,dst=0) */
    s5l8702_mem_write(0x389000e8u, 4, (5u << 28) | (4u << 12) | 0xffu); /* stage 2: per-pixel alpha */

    s5l8702_mem_write(0x38900058u, 4, 8u);             /* L0 stride = 8B */
    s5l8702_mem_write(0x3890005cu, 4, 7u << 8);        /* L0 fmt = ARGB8888 */
    s5l8702_mem_write(0x38900060u, 4, 0x08500000u);
    s5l8702_mem_write(0x38900064u, 4, (2u << 16) | 1u); /* L0 2x1 */
    s5l8702_mem_write(0x3890006cu, 4, (10u << 16) | 10u);

    s5l8702_mem_write(0x38900070u, 4, 8u);             /* L1 stride = 8B */
    s5l8702_mem_write(0x38900074u, 4, 6u << 8);        /* L1 fmt = XRGB8888 */
    s5l8702_mem_write(0x38900078u, 4, 0x08600000u);
    s5l8702_mem_write(0x3890007cu, 4, (2u << 16) | 1u); /* L1 2x1 at (10,10) */
    s5l8702_mem_write(0x38900084u, 4, (10u << 16) | 10u);

    s5l8702_mem_write(0x38900008u, 4, (1u << 6) | (1u << 5)); /* enable L0 + L1 */
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_fb[0] == 0xfc00u);                   /* outside layers = orange BG */
    assert(g_last_fb[10 * 320 + 10] == 0xf800u);       /* L0 transparent -> reveals XRGB8888 L1 red */
    assert(g_last_fb[10 * 320 + 11] == 0x001fu);       /* L0 opaque blue wins over L1 green */

    /* Reverse Z-order (stage_map[2] = {0, 2, 1}: group 1 in front of group 0) */
    s5l8702_mem_write(0x389000d4u, 4, 2u);
    s5l8702_mem_write(0x389000d8u, 4, (5u << 28) | (4u << 12) | 0xffu); /* stage 0: L0 pixel alpha */
    s5l8702_mem_write(0x389000e8u, 4, (1u << 28) | 0xffu);              /* stage 2: L1 opaque */
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_fb[10 * 320 + 11] == 0x07e0u);       /* L1 green now on top of L0 blue */

    /* Stage blend (src=9, dst=8) constant global alpha over the BG using RGB565 */
    ((uint16_t *)fb_l1)[0] = 0x0000u;                  /* black RGB565 at 50% alpha over orange */
    s5l8702_mem_write(0x38900070u, 4, 4u);
    s5l8702_mem_write(0x38900074u, 4, 2u << 8);        /* fmt=2 RGB565 */
    s5l8702_mem_write(0x38900008u, 4, (1u << 5));      /* L1 only */
    s5l8702_mem_write(0x389000d4u, 4, 0u);             /* group 1 at stage 0 (0xD8) */
    s5l8702_mem_write(0x389000d8u, 4, (9u << 28) | (8u << 12) | 128u);
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    uint16_t mid_px = g_last_fb[10 * 320 + 10];
    assert(((mid_px >> 11) & 0x1fu) >= 14u && ((mid_px >> 11) & 0x1fu) <= 17u);

    /* Formats 4 (ARGB1555) & 5 (ARGB4444) */
    ((uint16_t *)fb_l1)[0] = 0x0000u;                  /* ARGB1555 alpha=0 -> reveal BG */
    ((uint16_t *)fb_l1)[1] = 0xfc00u;                  /* ARGB1555 alpha=1 pure red -> 0xF800 */
    s5l8702_mem_write(0x38900074u, 4, 4u << 8);
    s5l8702_mem_write(0x389000d8u, 4, (5u << 28) | (4u << 12) | 0xffu);
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_fb[10 * 320 + 10] == 0xfc00u && g_last_fb[10 * 320 + 11] == 0xf800u);
    ((uint16_t *)fb_l1)[0] = 0xf0f0u;                  /* ARGB4444 alpha=15 pure green -> 0x07E0 */
    ((uint16_t *)fb_l1)[1] = 0x0f0fu;                  /* ARGB4444 alpha=0 -> BG */
    s5l8702_mem_write(0x38900074u, 4, 5u << 8);
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_fb[10 * 320 + 10] == 0x07e0u && g_last_fb[10 * 320 + 11] == 0xfc00u);

    /* Stage blend (src=0, dst=1) hides stage and shows BG cleanly */
    s5l8702_mem_write(0x389000d8u, 4, (0u << 28) | (1u << 12));
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_fb[10 * 320 + 10] == 0xfc00u);

    /* A white hardware background (0x00ffffff or 0xffffffff with unused top
     * byte set) becomes the Classic backdrop, not white: the retail OS
     * programs white and covers it with a bitmap that is not ready yet when a
     * pane first appears. Top #282c30, bottom #0a0b0c. */
    s5l8702_mem_write(0x38900024u, 4, 0xffffffffu);
    s5l8702_mem_write(0x38900058u, 4, 2u);
    s5l8702_mem_write(0x3890005cu, 4, 4u << 8);        /* ARGB1555 */
    s5l8702_mem_write(0x38900060u, 4, 0x08500000u);
    s5l8702_mem_write(0x38900064u, 4, (1u << 16) | 1u);
    s5l8702_mem_write(0x3890006cu, 4, 0u);
    ((uint16_t *)fb_l0)[0] = 0x0000u;                  /* alpha 0 -> backdrop */
    s5l8702_mem_write(0x38900008u, 4, 1u << 6);        /* L0 only */
    /* stage_map[0] puts group 0 on stage 2, whose blend is +0xE8. */
    s5l8702_mem_write(0x389000e8u, 4, (5u << 28) | (4u << 12) | 0xffu);
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_fb[0] == 0x2966u);                   /* #282c30 */
    assert(g_last_fb[239 * 320] == 0x0841u);           /* #0a0b0c */
    s5l8702_mem_write(0x38900008u, 4, 0u);             /* restore DISP off */
    s5l8702_mem_write(0x38900024u, 4, 0x00ff8000u);    /* orange BG for the video section */

    /* 9a2. A full-screen black-body frame is the guest's own staged draw,
     * not a multi-second freeze: it must reach the panel immediately. Holding
     * it for 500 ms (or deferring it for 1.2 s and replaying a slide) made
     * every menu and the About backplane appear late. */
    {
        const uint32_t STRIDE = 320u * 4u;
        uint8_t *l0 = s5l8702_ram_ptr(0x08550000u, STRIDE * 240u);
        assert(l0 != NULL);
        uint32_t *px = (uint32_t *)l0;
        s5l8702_mem_write(0x38900024u, 4, 0u);
        s5l8702_mem_write(0x389000d4u, 4, 0u);
        s5l8702_mem_write(0x389000d8u, 4, 0u);
        s5l8702_mem_write(0x389000e0u, 4, 0u);
        s5l8702_mem_write(0x389000e8u, 4, 0u);
        s5l8702_mem_write(0x38900058u, 4, STRIDE);
        s5l8702_mem_write(0x3890005cu, 4, 6u << 8);        /* XRGB8888 */
        s5l8702_mem_write(0x38900060u, 4, 0x08550000u);
        s5l8702_mem_write(0x38900064u, 4, (320u << 16) | 240u);
        s5l8702_mem_write(0x3890006cu, 4, 0u);
        s5l8702_mem_write(0x38900008u, 4, 1u << 6);        /* L0 full-screen */

        /* Frame A: the menu with a finished body. */
        for (uint32_t y = 0; y < 240u; y++)
            for (uint32_t x = 0; x < 320u; x++)
                px[y * 320u + x] = (y < 96u) ? 0x00e0e0e0u : 0x00336699u;
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        uint64_t p0 = s5l8702_presents();
        assert(p0 > 0);

        /* Frame B: full-screen header over a black body: shown at once. */
        for (uint32_t y = 96u; y < 240u; y++)
            for (uint32_t x = 0; x < 320u; x++)
                px[y * 320u + x] = 0x00000000u;
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(s5l8702_presents() == p0 + 1);

        /* Frame C: the painted body arrives at once, with no replay slide. */
        for (uint32_t y = 0; y < 240u; y++)
            for (uint32_t x = 0; x < 320u; x++)
                px[y * 320u + x] = (y < 96u) ? 0x00ff0000u : 0x00123456u;
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(s5l8702_presents() == p0 + 2);
        assert(g_last_px[0] == 0xf800u);                   /* the painted red header */
        s5l8702_mem_write(0x38900008u, 4, 0u);
        s5l8702_mem_write(0x38900024u, 4, 0x00ff8000u);
    }

    /* 9a3. A real push whose incoming layer is still a black body under a
     * drawn header is held while the push runs; once the body is painted the
     * guest's frame is shown at once, with no extra replay slide. */
    {
        const uint32_t STRIDE = 320u * 4u;
        uint8_t *l0 = s5l8702_ram_ptr(0x08550000u, STRIDE * 240u);
        assert(l0 != NULL);
        uint32_t *px = (uint32_t *)l0;
        s5l8702_mem_write(0x38900024u, 4, 0u);
        s5l8702_mem_write(0x389000d4u, 4, 0u);
        s5l8702_mem_write(0x389000d8u, 4, 0u);
        s5l8702_mem_write(0x389000e0u, 4, 0u);
        s5l8702_mem_write(0x389000e8u, 4, 0u);
        s5l8702_mem_write(0x38900058u, 4, STRIDE);
        s5l8702_mem_write(0x3890005cu, 4, 6u << 8);
        s5l8702_mem_write(0x38900060u, 4, 0x08550000u);
        s5l8702_mem_write(0x38900064u, 4, (320u << 16) | 240u);
        s5l8702_mem_write(0x3890006cu, 4, 0u);
        for (uint32_t y = 0; y < 240u; y++)
            for (uint32_t x = 0; x < 320u; x++)
                px[y * 320u + x] = (y < 96u) ? 0x00e0e0e0u : 0x00336699u;
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        uint64_t p0 = s5l8702_presents();
        assert(p0 > 0);

        /* Push geometry: L0 enters from the right (x=160, w=160), L1 leaves
         * left (x=0, w=160); both read the same source buffer. */
        s5l8702_mem_write(0x38900064u, 4, (160u << 16) | 240u);
        s5l8702_mem_write(0x3890006cu, 4, (160u << 16) | 0u);
        s5l8702_mem_write(0x38900070u, 4, STRIDE);
        s5l8702_mem_write(0x38900074u, 4, 6u << 8);
        s5l8702_mem_write(0x38900078u, 4, 0x08550000u);
        s5l8702_mem_write(0x3890007cu, 4, (160u << 16) | 240u);
        s5l8702_mem_write(0x38900084u, 4, 0u);
        s5l8702_mem_write(0x38900008u, 4, (1u << 6) | (1u << 5));
        for (uint32_t y = 96u; y < 240u; y++)
            for (uint32_t x = 0; x < 320u; x++)
                px[y * 320u + x] = 0x00000000u;
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(s5l8702_presents() == p0);                  /* black push held */

        /* Painted body: show at once, no 180 ms replay. */
        for (uint32_t y = 0; y < 240u; y++)
            for (uint32_t x = 0; x < 320u; x++)
                px[y * 320u + x] = (y < 96u) ? 0x00e0e0e0u : 0x00123456u;
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(s5l8702_presents() == p0 + 1);
        assert(g_last_fb[100 * 320 + 200] == 0x11aau);
        s5l8702_mem_write(0x38900008u, 4, 0u);
        s5l8702_mem_write(0x38900024u, 4, 0x00ff8000u);
    }

    /* 9a4. ARGB8888 placeholder: the About/Legal backdrop has not arrived,
     * so the body is mostly transparent (alpha 0) with a drawn header and a
     * few opaque glyphs. The old RGB-black test saw those glyphs plus the
     * transparent black pixels as a finished dark body and let the dark
     * background show through. Hold the last frame until the alpha paints. */
    {
        const uint32_t STRIDE = 320u * 4u;
        uint8_t *l0 = s5l8702_ram_ptr(0x08550000u, STRIDE * 240u);
        assert(l0 != NULL);
        uint32_t *px = (uint32_t *)l0;
        s5l8702_mem_write(0x38900024u, 4, 0u);
        s5l8702_mem_write(0x389000d4u, 4, 0u);
        s5l8702_mem_write(0x389000d8u, 4, 0u);
        s5l8702_mem_write(0x389000e0u, 4, 0u);
        s5l8702_mem_write(0x389000e8u, 4, 0u);
        s5l8702_mem_write(0x38900058u, 4, STRIDE);
        s5l8702_mem_write(0x3890005cu, 4, 7u << 8);        /* ARGB8888 */
        s5l8702_mem_write(0x38900060u, 4, 0x08550000u);
        s5l8702_mem_write(0x38900064u, 4, (320u << 16) | 240u);
        s5l8702_mem_write(0x3890006cu, 4, 0u);
        s5l8702_mem_write(0x38900008u, 4, 1u << 6);
        for (uint32_t y = 0; y < 240u; y++)
            for (uint32_t x = 0; x < 320u; x++)
                px[y * 320u + x] = (y < 96u) ? 0xffe0e0e0u :
                                   (x % 40u < 4u ? 0xff202020u : 0x00000000u);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        uint64_t p0 = s5l8702_presents();
        assert(p0 > 0);

        /* Push: L0 enters from the right, L1 leaves left. */
        s5l8702_mem_write(0x38900064u, 4, (160u << 16) | 240u);
        s5l8702_mem_write(0x3890006cu, 4, (160u << 16) | 0u);
        s5l8702_mem_write(0x38900070u, 4, STRIDE);
        s5l8702_mem_write(0x38900074u, 4, 6u << 8);
        s5l8702_mem_write(0x38900078u, 4, 0x08550000u);
        s5l8702_mem_write(0x3890007cu, 4, (160u << 16) | 240u);
        s5l8702_mem_write(0x38900084u, 4, 0u);
        s5l8702_mem_write(0x38900008u, 4, (1u << 6) | (1u << 5));
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(s5l8702_presents() == p0);                  /* transparent push held */

        /* Opaque dark backdrop painted: show at once, even though it is dark. */
        for (uint32_t y = 0; y < 240u; y++)
            for (uint32_t x = 0; x < 320u; x++)
                px[y * 320u + x] = (y < 96u) ? 0xffe0e0e0u : 0xff282c30u;
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(s5l8702_presents() == p0 + 1);
        assert(g_last_fb[150 * 320 + 200] == 0x2966u);     /* #282c30 in RGB565 */
        s5l8702_mem_write(0x38900008u, 4, 0u);
        s5l8702_mem_write(0x38900024u, 4, 0x00ff8000u);
    }

    /* 9b. Classic planar-YUV video plane beneath the guest UI. The guest
     * programs a format-8 layer (2), 16x16 planar source at 0x08700000 and the
     * scaler to 160x120. No firmware constant is used: format, stride, size,
     * position and subsampling all come from these DISP writes. */
    {
        uint8_t *vid_y = s5l8702_ram_ptr(0x08700000u, 1024u);
        uint8_t *vid_u = s5l8702_ram_ptr(0x08700400u, 64u);
        uint8_t *vid_v = s5l8702_ram_ptr(0x08700440u, 64u);
        assert(vid_y && vid_u && vid_v);

        s5l8702_mem_write(0x38900038u, 4, 0x08700000u); /* Y */
        s5l8702_mem_write(0x3890003cu, 4, 0x08700400u); /* U = Y + stride*h */
        s5l8702_mem_write(0x38900040u, 4, 0x08700440u); /* V = U + chroma plane */
        s5l8702_mem_write(0x38900044u, 4, 0u);
        s5l8702_mem_write(0x3890004cu, 4, (120u << 16) | 160u); /* dst 160x120 */
        s5l8702_mem_write(0x38900050u, 4, 0u);
        s5l8702_mem_write(0x38900054u, 4, 0u);

        s5l8702_mem_write(0x38900088u, 4, 64u);          /* L2 Y stride, padded */
        s5l8702_mem_write(0x3890008cu, 4, 8u << 8);      /* L2 fmt = planar YUV */
        s5l8702_mem_write(0x38900090u, 4, 0u);           /* source is 0x038.. */
        s5l8702_mem_write(0x38900094u, 4, (160u << 16) | 120u); /* dst 160x120 */
        s5l8702_mem_write(0x3890009cu, 4, 0u);

        s5l8702_mem_write(0x389000d8u, 4, 0u);           /* stage 0: UI1 */
        s5l8702_mem_write(0x389000e0u, 4, 0u);           /* stage 1: video, opaque */
        s5l8702_mem_write(0x389000e8u, 4, 0u);           /* stage 2: UI0 */
        s5l8702_mem_write(0x38900008u, 4, 1u << 4);      /* enable L2 only */

        /* The host decoder gets the guest buffers and writes its frame there. */
        struct s5l_video_plane vp;
        if (s5l8702_video_plane(&vp) != 1) {
            fprintf(stderr, "VIDEO-PLANE FAIL: decoder seam returned no buffers\n");
            exit(1);
        }
        assert(vp.y == vid_y && vp.u == vid_u && vp.v == vid_v);
        assert(vp.width == 16 && vp.height == 16);
        assert(vp.y_stride == 64 && vp.uv_stride == 8 && vp.subsample == 420);
        assert(vp.format == 8);

        /* The decoder sink lands in the guest's planes. Solid red RGB565 is
         * BT.601 limited range: Y=82, U=90, V=240. */
        uint8_t red[16 * 16 * 2];
        for (int i = 0; i < 16 * 16; i++) {
            red[i * 2] = 0x00u; red[i * 2 + 1] = 0xf8u;
        }
        assert(s5l8702_video_write_rgb565(red, 16, 16) == 1);
        video_px("decoder sink did not write luma", vp.y[0], 82u);
        video_px("decoder sink did not write U", vp.u[0], 90u);
        video_px("decoder sink did not write V", vp.v[0], 240u);

        for (int y = 0; y < vp.height; y++)
            for (int x = 0; x < vp.width; x++)
                vp.y[y * vp.y_stride + x] = (x < 8) ? 16u : 128u; /* black | grey */
        memset(vp.u, 128, 64u);
        memset(vp.v, 128, 64u);

        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        int seen = 0;
        for (int y = 0; y < 120; y++)
            for (int x = 0; x < 160; x++) {
                uint16_t p = g_last_fb[y * 320 + x];
                if (p == 0x0000u || p == 0x8410u) seen++;
            }
        if (seen < 100) {
            fprintf(stderr, "VIDEO-PLANE FAIL: video plane is absent or hidden (%d px)\n", seen);
            exit(1);
        }
        video_px("video plane is not at the guest's destination origin: (0,0)",
                 g_last_fb[0], 0x0000u);
        video_px("video plane does not fill the guest's destination: (159,0)",
                 g_last_fb[159], 0x8410u);
        video_px("video plane is not scaled across the panel: (80,0)",
                 g_last_fb[80], 0x8410u);
        video_px("video plane does not reach the bottom-left: (0,119)",
                 g_last_fb[119 * 320], 0x0000u);
        video_px("video plane does not reach the bottom-right: (159,119)",
                 g_last_fb[119 * 320 + 159], 0x8410u);

        /* +0x054 clips the scaled destination; it must crop, not rescale. */
        s5l8702_mem_write(0x38900054u, 4, (80u << 16) | 60u); /* 80x60 clip */
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("video plane clip crops at x=79: source is not rescaled",
                 g_last_fb[79], 0x0000u);
        video_px("video plane clip hides x=80", g_last_fb[80], 0xfc00u);
        video_px("video plane clip crops at y=59", g_last_fb[59 * 320], 0x0000u);
        video_px("video plane clip hides y=60", g_last_fb[60 * 320], 0xfc00u);
        s5l8702_mem_write(0x38900054u, 4, 0u);

        /* Guest UI above the plane: a blue HUD bar (group 1, layer 1) and a
         * red menu bar (group 0, layer 0). Z-order 1 = {video, UI1..4, UI0}. */
        memset(fb_l1, 0, 160u * 2u * 20u);
        for (int y = 0; y < 20; y++)
            for (int x = 0; x < 160; x++)
                ((uint16_t *)fb_l1)[y * 160 + x] = 0x001fu;
        s5l8702_mem_write(0x38900070u, 4, 320u);         /* L1 stride */
        s5l8702_mem_write(0x38900074u, 4, 2u << 8);      /* RGB565 */
        s5l8702_mem_write(0x38900078u, 4, 0x08600000u);
        s5l8702_mem_write(0x3890007cu, 4, (160u << 16) | 20u);
        s5l8702_mem_write(0x38900084u, 4, (0u << 16) | 100u);

        memset(fb_l0, 0, 80u * 2u * 40u);
        for (int y = 0; y < 40; y++)
            for (int x = 0; x < 80; x++)
                ((uint16_t *)fb_l0)[y * 80 + x] = 0xf800u;
        s5l8702_mem_write(0x38900058u, 4, 160u);
        s5l8702_mem_write(0x3890005cu, 4, 2u << 8);      /* RGB565 */
        s5l8702_mem_write(0x38900060u, 4, 0x08500000u);
        s5l8702_mem_write(0x38900064u, 4, (80u << 16) | 40u);
        s5l8702_mem_write(0x3890006cu, 4, (40u << 16) | 40u);
        s5l8702_mem_write(0x389000d4u, 4, 1u);           /* {2, 1, 0} */
        s5l8702_mem_write(0x389000d8u, 4, 0u);           /* stage 0: video */
        s5l8702_mem_write(0x389000e0u, 4, (1u << 28) | 0xffu); /* stage 1: UI1 */
        s5l8702_mem_write(0x389000e8u, 4, (1u << 28) | 0xffu); /* stage 2: UI0 */
        s5l8702_mem_write(0x38900008u, 4, (1u << 6) | (1u << 5) | (1u << 4));
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("guest menu is not above video at (40,40)",
                 g_last_fb[40 * 320 + 40], 0xf800u);
        video_px("guest menu is not above video at (119,79)",
                 g_last_fb[79 * 320 + 119], 0xf800u);
        video_px("guest HUD is not above video at (10,105)",
                 g_last_fb[105 * 320 + 10], 0x001fu);
        video_px("guest HUD is not above video at (150,105)",
                 g_last_fb[105 * 320 + 150], 0x001fu);
        video_px("video plane is hidden between guest layers at (10,60)",
                 g_last_fb[60 * 320 + 10], 0x0000u);
        video_px("video plane is hidden beside guest menu at (150,60)",
                 g_last_fb[60 * 320 + 150], 0x8410u);
        write_video_ppm(getenv("TEST_PPM") && *getenv("TEST_PPM")
                        ? getenv("TEST_PPM") : "/tmp/classic-video-plane.ppm");

        /* Stage global alpha is the plane's alpha; 50% black over orange. */
        s5l8702_mem_write(0x389000d8u, 4, (9u << 28) | (8u << 12) | 128u);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        uint16_t mid = g_last_fb[50 * 320 + 10];
        video_range("video plane alpha is ignored: red at (10,50)",
                    (mid >> 11) & 0x1fu, 14u, 16u);
        video_range("video plane alpha is ignored: green at (10,50)",
                    (mid >> 5) & 0x3fu, 15u, 17u);
        video_range("video plane alpha is ignored: blue at (10,50)",
                    mid & 0x1fu, 0u, 1u);
        s5l8702_mem_write(0x389000d8u, 4, 0u);
        s5l8702_mem_write(0x389000d4u, 4, 0u);

        /* No V plane means no video: the guest background shows through. */
        s5l8702_mem_write(0x38900040u, 4, 0u);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("video plane did not disappear when V was cleared",
                 g_last_fb[50 * 320 + 10], 0xfc00u);

        /* No format-8 descriptor: three planes plus +0x04C still activate. */
        uint8_t *tight_y = s5l8702_ram_ptr(0x08701000u, 256u);
        uint8_t *tight_u = s5l8702_ram_ptr(0x08701100u, 64u);
        uint8_t *tight_v = s5l8702_ram_ptr(0x08701140u, 64u);
        assert(tight_y && tight_u && tight_v);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                tight_y[y * 16 + x] = (x < 8) ? 16u : 128u;
        memset(tight_u, 128, 64u);
        memset(tight_v, 128, 64u);
        s5l8702_mem_write(0x38900038u, 4, 0x08701000u);
        s5l8702_mem_write(0x3890003cu, 4, 0x08701100u);
        s5l8702_mem_write(0x38900040u, 4, 0x08701140u);
        s5l8702_mem_write(0x3890004cu, 4, (16u << 16) | 16u);
        s5l8702_mem_write(0x38900050u, 4, 0u);
        s5l8702_mem_write(0x38900054u, 4, 0u);
        s5l8702_mem_write(0x38900030u, 4, 0u);
        s5l8702_mem_write(0x38900034u, 4, 0u);
        s5l8702_mem_write(0x3890008cu, 4, 0u);   /* no format descriptor */
        s5l8702_mem_write(0x38900008u, 4, 0u);   /* no layer gate */
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("video plane fallback without a format descriptor: (0,0)",
                 g_last_fb[0], 0x0000u);
        video_px("video plane fallback without a format descriptor: (15,0)",
                 g_last_fb[15], 0x8410u);
        video_px("video plane fallback without a format descriptor: (16,0)",
                 g_last_fb[16], 0xfc00u);

        /* No +0x04C: the +0x030/+0x034 rectangle positions the plane. */
        s5l8702_mem_write(0x3890004cu, 4, 0u);
        s5l8702_mem_write(0x38900030u, 4, (10u << 16) | 20u);
        s5l8702_mem_write(0x38900034u, 4, (26u << 16) | 36u);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("video plane fallback at the +0x030 rectangle: (10,20)",
                 g_last_fb[20 * 320 + 10], 0x0000u);
        video_px("video plane fallback at the +0x030 rectangle: (25,20)",
                 g_last_fb[20 * 320 + 25], 0x8410u);
        video_px("video plane is outside the +0x030 rectangle: (9,20)",
                 g_last_fb[20 * 320 + 9], 0xfc00u);
        video_px("video plane is outside the +0x030 rectangle: (0,0)",
                 g_last_fb[0], 0xfc00u);

        s5l8702_mem_write(0x38900038u, 4, 0u);
        s5l8702_mem_write(0x3890003cu, 4, 0u);
        s5l8702_mem_write(0x38900040u, 4, 0u);
        /* Force a compose with the guest's L0 so the cleared plane is visible. */
        s5l8702_mem_write(0x38900008u, 4, 1u << 6);
        s5l8702_mem_write(0x389000e8u, 4, (1u << 28) | 0xffu);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("video plane survived after the fallback planes were cleared",
                 g_last_fb[20 * 320 + 10], 0xfc00u);

        s5l8702_mem_write(0x38900008u, 4, 0u);
        s5l8702_mem_write(0x38900038u, 4, 0u);
        s5l8702_mem_write(0x3890003cu, 4, 0u);
        s5l8702_mem_write(0x38900040u, 4, 0u);
        s5l8702_mem_write(0x3890004cu, 4, 0u);
    }

    /* 9c. Host frame validity on the video plane. While a host decoder owns
     * the plane, a guest-programmed buffer is hidden until a host frame is
     * written for that exact plane signature; stale menu/Ken Burns YUV stays
     * hidden, and a new plane signature (or decoder stop) behaves likewise.
     * When no decoder owns the plane, guest backdrop YUV composes normally. */
    {
        uint8_t *y = s5l8702_ram_ptr(0x08720000u, 1024u);
        uint8_t *u = s5l8702_ram_ptr(0x08720400u, 64u);
        uint8_t *v = s5l8702_ram_ptr(0x08720440u, 64u);
        uint8_t *y2 = s5l8702_ram_ptr(0x08730000u, 1024u);
        uint8_t *u2 = s5l8702_ram_ptr(0x08730400u, 64u);
        uint8_t *v2 = s5l8702_ram_ptr(0x08730440u, 64u);
        assert(y && u && v && y2 && u2 && v2);
        for (int yy = 0; yy < 16; yy++)
            for (int xx = 0; xx < 64; xx++) y[yy * 64 + xx] = (xx < 8) ? 16u : 128u;
        memset(u, 128, 64u); memset(v, 128, 64u);
        memset(y2, 128, 1024u); memset(u2, 128, 64u); memset(v2, 128, 64u);

        s5l8702_mem_write(0x38900024u, 4, 0x00ff8000u); /* orange BG */
        s5l8702_mem_write(0x38900038u, 4, 0x08720000u);
        s5l8702_mem_write(0x3890003cu, 4, 0x08720400u);
        s5l8702_mem_write(0x38900040u, 4, 0x08720440u);
        s5l8702_mem_write(0x38900044u, 4, 0u);
        s5l8702_mem_write(0x3890004cu, 4, (120u << 16) | 160u);
        s5l8702_mem_write(0x38900050u, 4, 0u);
        s5l8702_mem_write(0x38900054u, 4, 0u);
        s5l8702_mem_write(0x38900088u, 4, 64u);          /* L2 stride */
        s5l8702_mem_write(0x3890008cu, 4, 8u << 8);      /* L2 fmt 8 */
        s5l8702_mem_write(0x38900090u, 4, 0u);
        s5l8702_mem_write(0x38900094u, 4, (160u << 16) | 120u);
        s5l8702_mem_write(0x3890009cu, 4, 0u);
        s5l8702_mem_write(0x389000d4u, 4, 1u);           /* {video, UI1, UI0} */
        s5l8702_mem_write(0x389000d8u, 4, 0u);
        s5l8702_mem_write(0x389000e0u, 4, 0u);
        s5l8702_mem_write(0x389000e8u, 4, 0u);
        s5l8702_mem_write(0x38900008u, 4, 1u << 4);      /* enable L2 */
        s5l8702_video_set_decoder_active(0);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("guest video plane is not shown while no decoder owns it",
                 g_last_fb[60 * 320 + 10], 0x0000u);
        video_px("guest video plane right half is not shown",
                 g_last_fb[60 * 320 + 150], 0x8410u);

        s5l8702_video_set_decoder_active(1);
        assert(s5l8702_video_frame_valid() == 0);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("stale guest buffer showed while the host decoder had no frame",
                 g_last_fb[60 * 320 + 10], 0xfc00u);
        video_px("stale guest buffer showed at the right side",
                 g_last_fb[60 * 320 + 150], 0xfc00u);

        uint8_t red[16 * 16 * 2];
        for (int i = 0; i < 16 * 16; i++) {
            red[i * 2] = 0x00u; red[i * 2 + 1] = 0xf8u;
        }
        assert(s5l8702_video_write_rgb565(red, 16, 16) == 1);
        assert(s5l8702_video_frame_valid() == 1);
        assert(s5l8702_video_layout_held() == 1);
        /* Seek reallocates the movie buffers; layout stays, host frame is stale. */
        s5l8702_mem_write(0x38900038u, 4, 0x08730000u);
        s5l8702_mem_write(0x3890003cu, 4, 0x08730400u);
        s5l8702_mem_write(0x38900040u, 4, 0x08730440u);
        assert(s5l8702_video_frame_valid() == 0);
        assert(s5l8702_video_layout_held() == 1);
        s5l8702_mem_write(0x38900038u, 4, 0x08720000u);
        s5l8702_mem_write(0x3890003cu, 4, 0x08720400u);
        s5l8702_mem_write(0x38900040u, 4, 0x08720440u);
        assert(s5l8702_video_write_rgb565(red, 16, 16) == 1);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("host frame did not show after it was written",
                 g_last_fb[60 * 320 + 10], 0xf800u);

        /* Moving/cropping the same decoded plane keeps the frame valid. */
        s5l8702_mem_write(0x38900054u, 4, (80u << 16) | 60u);
        assert(s5l8702_video_frame_valid() == 1);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("clip update dropped the decoded frame",
                 g_last_fb[30 * 320 + 30], 0xf800u);
        video_px("clip update did not crop the decoded frame",
                 g_last_fb[60 * 320 + 100], 0xfc00u);
        s5l8702_mem_write(0x38900054u, 4, 0u);

        /* The guest repoints to a menu plane while the decoder owns the
         * movie plane: the old host frame stays hidden, a late host frame
         * must not be written into the new buffer, and the sink tells the
         * video service to stop the decoder. */
        s5l8702_mem_write(0x38900038u, 4, 0x08730000u);
        s5l8702_mem_write(0x3890003cu, 4, 0x08730400u);
        s5l8702_mem_write(0x38900040u, 4, 0x08730440u);
        assert(s5l8702_video_frame_valid() == 0);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("host frame from another plane signature was reused",
                 g_last_fb[60 * 320 + 10], 0xfc00u);
        /* A changed layout (stride) is the signal that the guest left the
         * movie plane; a same-layout buffer move is a seek and is followed. */
        s5l8702_mem_write(0x38900088u, 4, 128u);
        assert(s5l8702_video_write_rgb565(red, 16, 16) == -2);
        s5l8702_mem_write(0x38900088u, 4, 64u);
        assert(y2[0] == 128u && u2[0] == 128u && v2[0] == 128u);
        assert(s5l8702_video_frame_valid() == 0);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("movie frame was painted into a repointed menu plane",
                 g_last_fb[60 * 320 + 10], 0xfc00u);

        /* The decoder stops: the guest owns the repointed menu plane again,
         * so its untouched backdrop YUV shows with no host-written frame. */
        s5l8702_video_set_decoder_active(0);
        assert(s5l8702_video_frame_valid() == 1);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("guest plane did not return after the decoder stopped",
                 g_last_fb[60 * 320 + 10], 0x8410u);
        video_px("guest plane right side did not return after stop",
                 g_last_fb[60 * 320 + 150], 0x8410u);

        /* A stage that discards its source or has zero global alpha hides the
         * plane; the host must not treat it as an active output. */
        s5l8702_mem_write(0x389000d8u, 4, (9u << 28) | (8u << 12) | 0u);
        struct s5l_video_plane vp;
        assert(s5l8702_video_plane(&vp) == 0);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("zero-alpha video stage still showed the plane",
                 g_last_fb[60 * 320 + 10], 0xfc00u);
        s5l8702_mem_write(0x389000d8u, 4, 0u);
        assert(s5l8702_video_plane(&vp) == 1);

        s5l8702_mem_write(0x38900008u, 4, 0u);
        s5l8702_mem_write(0x38900038u, 4, 0u);
        s5l8702_mem_write(0x3890003cu, 4, 0u);
        s5l8702_mem_write(0x38900040u, 4, 0u);
        s5l8702_mem_write(0x3890004cu, 4, 0u);
        s5l8702_video_set_decoder_active(0);
    }

    /* 9c-2. Seek hold frame on the YUV sink: the movie player reallocates or
     * double-buffers its YUV plane when it seeks. The last host frame must be
     * written into the moved buffer so the picture holds while the restarted
     * helper decodes, instead of the cleared buffer showing green/black. */
    {
        uint8_t *y = s5l8702_ram_ptr(0x08740000u, 1024u);
        uint8_t *u = s5l8702_ram_ptr(0x08740400u, 64u);
        uint8_t *v = s5l8702_ram_ptr(0x08740440u, 64u);
        uint8_t *y2 = s5l8702_ram_ptr(0x08750000u, 1024u);
        uint8_t *u2 = s5l8702_ram_ptr(0x08750400u, 64u);
        uint8_t *v2 = s5l8702_ram_ptr(0x08750440u, 64u);
        uint8_t *y3 = s5l8702_ram_ptr(0x08760000u, 1024u);
        uint8_t *u3 = s5l8702_ram_ptr(0x08760400u, 64u);
        uint8_t *v3 = s5l8702_ram_ptr(0x08760440u, 64u);
        assert(y && u && v && y2 && u2 && v2 && y3 && u3 && v3);
        memset(y, 0, 1024u); memset(u, 0x5a, 64u); memset(v, 0x5a, 64u);
        memset(y2, 0, 1024u); memset(u2, 0x5a, 64u); memset(v2, 0x5a, 64u);
        memset(y3, 0, 1024u); memset(u3, 0x5a, 64u); memset(v3, 0x5a, 64u);

        s5l8702_mem_write(0x38900024u, 4, 0x00ff8000u); /* orange BG */
        s5l8702_mem_write(0x38900038u, 4, 0x08740000u);
        s5l8702_mem_write(0x3890003cu, 4, 0x08740400u);
        s5l8702_mem_write(0x38900040u, 4, 0x08740440u);
        s5l8702_mem_write(0x38900044u, 4, 0u);
        s5l8702_mem_write(0x38900030u, 4, 0u);
        s5l8702_mem_write(0x38900034u, 4, 0u);
        s5l8702_mem_write(0x3890004cu, 4, (120u << 16) | 160u);
        s5l8702_mem_write(0x38900050u, 4, 0u);
        s5l8702_mem_write(0x38900054u, 4, 0u);
        s5l8702_mem_write(0x38900088u, 4, 64u);          /* L2 stride */
        s5l8702_mem_write(0x3890008cu, 4, 8u << 8);      /* L2 fmt 8 */
        s5l8702_mem_write(0x38900090u, 4, 0u);
        s5l8702_mem_write(0x38900094u, 4, (160u << 16) | 120u);
        s5l8702_mem_write(0x3890009cu, 4, 0u);
        s5l8702_mem_write(0x389000d4u, 4, 1u);           /* {video, UI1, UI0} */
        s5l8702_mem_write(0x389000d8u, 4, 0u);
        s5l8702_mem_write(0x389000e0u, 4, 0u);
        s5l8702_mem_write(0x389000e8u, 4, 0u);
        s5l8702_mem_write(0x38900008u, 4, 1u << 4);      /* enable L2 */
        s5l8702_video_set_decoder_active(1);

        uint8_t yuv[16 * 16 * 3 / 2];
        memset(yuv, 128, sizeof yuv);       /* neutral grey = RGB565 0x8410 */
        assert(s5l8702_video_write_yuv(yuv, 16, 16) == 1);
        assert(s5l8702_video_frame_valid() == 1);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("YUV frame did not show on the movie plane",
                 g_last_fb[60 * 320 + 10], 0x8410u);

        /* Same layout, new addresses: a seek or double-buffer flip. */
        s5l8702_mem_write(0x38900038u, 4, 0x08750000u);
        s5l8702_mem_write(0x3890003cu, 4, 0x08750400u);
        s5l8702_mem_write(0x38900040u, 4, 0x08750440u);
        assert(s5l8702_video_frame_valid() == 1);
        video_px("seek plane move left the new luma plane cleared", y2[2 * 64 + 15], 128u);
        video_px("seek plane move left the new chroma plane cleared", u2[0], 128u);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("seek plane move did not compose the held picture",
                 g_last_fb[60 * 320 + 10], 0x8410u);

        /* The compose path restores too when no frame_valid() call came first. */
        s5l8702_mem_write(0x38900038u, 4, 0x08760000u);
        s5l8702_mem_write(0x3890003cu, 4, 0x08760400u);
        s5l8702_mem_write(0x38900040u, 4, 0x08760440u);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        video_px("compose path did not keep the held picture after a plane move",
                 g_last_fb[60 * 320 + 10], 0x8410u);
        video_px("compose path did not fill the moved Y plane", y3[2 * 64 + 15], 128u);
        video_px("compose path did not fill the moved U plane", u3[0], 128u);

        /* No movie plane (guest left the player): the plane is not valid and
         * a further host frame is refused rather than written anywhere. */
        s5l8702_mem_write(0x38900040u, 4, 0u);
        assert(s5l8702_video_frame_valid() == 0);
        assert(s5l8702_video_write_yuv(yuv, 16, 16) == -1);

        s5l8702_mem_write(0x38900008u, 4, 0u);
        s5l8702_mem_write(0x38900038u, 4, 0u);
        s5l8702_mem_write(0x3890003cu, 4, 0u);
        s5l8702_mem_write(0x38900040u, 4, 0u);
        s5l8702_mem_write(0x3890004cu, 4, 0u);
        s5l8702_video_set_decoder_active(0);
    }

    /* 9d. Movie plane with a cropped, horizontally scaled source window:
     * RepriseOS programs +0x030/+0x034 to source x=40..280 for a 320-wide
     * 4:3-SAR frame so the 240-wide window fills the 320-wide screen. The
     * decoder must still be given the full 320x240 buffer; only the blit
     * crops. Separate allocations make the Y/U/V gaps useless, so this also
     * guards the preview-pane geometry fix. */
    {
        uint8_t *my = s5l8702_ram_ptr(0x08800000u, 320u * 240u);
        uint8_t *mu = s5l8702_ram_ptr(0x08820000u, 160u * 120u);
        uint8_t *mv = s5l8702_ram_ptr(0x08835000u, 160u * 120u);
        assert(my && mu && mv);
        memset(my, 0, 320u * 240u);
        memset(mu, 128, 160u * 120u);
        memset(mv, 128, 160u * 120u);

        s5l8702_mem_write(0x38900024u, 4, 0x00ff8000u); /* orange BG */
        s5l8702_mem_write(0x3890002cu, 4, 0x00a00140u); /* ys=320 uvs=160 */
        s5l8702_mem_write(0x38900030u, 4, (40u << 16) | 0u);
        s5l8702_mem_write(0x38900034u, 4, (280u << 16) | 240u);
        s5l8702_mem_write(0x38900038u, 4, 0x08800000u);
        s5l8702_mem_write(0x3890003cu, 4, 0x08820000u);
        s5l8702_mem_write(0x38900040u, 4, 0x08835000u);
        s5l8702_mem_write(0x38900044u, 4, 0u);
        s5l8702_mem_write(0x3890004cu, 4, 0x0c001000u); /* hsc=0.75, vsc=1 */
        s5l8702_mem_write(0x38900050u, 4, 0u);
        s5l8702_mem_write(0x38900054u, 4, (320u << 16) | 240u);
        s5l8702_mem_write(0x38900088u, 4, 320u);
        s5l8702_mem_write(0x3890008cu, 4, 8u << 8);
        s5l8702_mem_write(0x38900090u, 4, 0u);
        s5l8702_mem_write(0x38900094u, 4, (320u << 16) | 240u);
        s5l8702_mem_write(0x3890009cu, 4, 0u);
        s5l8702_mem_write(0x389000d4u, 4, 1u);
        s5l8702_mem_write(0x389000d8u, 4, 0u);
        s5l8702_mem_write(0x389000e0u, 4, 0u);
        s5l8702_mem_write(0x389000e8u, 4, 0u);
        s5l8702_mem_write(0x38900008u, 4, 1u << 4);

        struct s5l_video_plane vp;
        assert(s5l8702_video_plane(&vp) == 1);
        assert(vp.width == 320 && vp.height == 240);
        assert(vp.y == my && vp.u == mu && vp.v == mv);

        /* Left/right margins black, center red: the blit must crop the
         * margins away and stretch the center over the full 320x240. */
        uint8_t frame[320 * 240 * 2];
        for (int yy = 0; yy < 240; yy++)
            for (int xx = 0; xx < 320; xx++) {
                int i = (yy * 320 + xx) * 2;
                if (xx >= 40 && xx < 280) { frame[i] = 0x00u; frame[i + 1] = 0xf8u; }
                else { frame[i] = 0x00u; frame[i + 1] = 0x00u; }
            }
        assert(s5l8702_video_write_rgb565(frame, 320, 240) == 1);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        for (int yy = 0; yy < 240; yy += 30)
            for (int xx = 0; xx < 320; xx += 20) {
                uint16_t p = g_last_fb[yy * 320 + xx];
                if (p == 0xfc00u || p == 0x0000u) {
                    fprintf(stderr,
                            "MOVIE-CROP FAIL: (%d,%d) got 0x%04x (stretched crop missing)\n",
                            xx, yy, p);
                    exit(1);
                }
            }

        /* The preview pane asks for the whole 0..320 x 0..240 window. */
        s5l8702_mem_write(0x38900030u, 4, 0u);
        s5l8702_mem_write(0x38900034u, 4, (320u << 16) | 240u);
        assert(s5l8702_video_plane(&vp) == 1);
        assert(vp.width == 320 && vp.height == 240);

        s5l8702_mem_write(0x38900008u, 4, 0u);
        s5l8702_mem_write(0x38900024u, 4, 0u);
        s5l8702_mem_write(0x3890002cu, 4, 0u);
        s5l8702_mem_write(0x38900030u, 4, 0u);
        s5l8702_mem_write(0x38900034u, 4, 0u);
        s5l8702_mem_write(0x38900038u, 4, 0u);
        s5l8702_mem_write(0x3890003cu, 4, 0u);
        s5l8702_mem_write(0x38900040u, 4, 0u);
        s5l8702_mem_write(0x3890004cu, 4, 0u);
        s5l8702_mem_write(0x38900054u, 4, 0u);
        s5l8702_mem_write(0x38900088u, 4, 0u);
        s5l8702_mem_write(0x3890008cu, 4, 0u);
        s5l8702_mem_write(0x38900094u, 4, 0u);
        s5l8702_video_set_decoder_active(0);
    }

    /* 10. In-RAM read-only ATA overlay keeps writes coherent without modifying g_disk */
    uint8_t ro_w[4096], ro_r[4096], orig_zero[4096];
    memcpy(orig_zero, g_disk, sizeof orig_zero);
    memset(ro_w, 0x5au, sizeof ro_w);
    ro_w[0] = 0xebu; ro_w[510] = 0x55u; ro_w[511] = 0xaau;
    setenv("DISK_RO_OVERLAY", "1", 1);
    s5l8702_disk_write(0, 1, ro_w);
    unsetenv("DISK_RO_OVERLAY");
    assert(memcmp(g_disk, orig_zero, sizeof orig_zero) == 0); /* backing disk untouched */
    memset(ro_r, 0, sizeof ro_r);
    s5l8702_disk_read(0, 1, ro_r);
    assert(memcmp(ro_r, ro_w, sizeof ro_w) == 0);             /* session reads back overlay */

    /* 10b. Direct view write: a guest ATA write reaches the backing extent
     * immediately, with no 128 MiB write-back cache to flush one sector at a
     * time. A write the backing stores refuse stays in RAM and reads back. */
    uint8_t wb_w[4096], wb_r[4096];
    memset(wb_w, 0x3cu, sizeof wb_w);
    setenv("PODIUM_DISK_VIEW", "1", 1);
    s5l8702_disk_write(0, 1, wb_w);
    assert(memcmp(g_disk, wb_w, sizeof wb_w) == 0);
    memset(wb_r, 0, sizeof wb_r);
    s5l8702_disk_read(0, 1, wb_r);
    assert(memcmp(wb_r, wb_w, sizeof wb_w) == 0);

    uint8_t wb2_w[4096], wb2_r[4096];
    memcpy(wb2_w, orig_zero, sizeof wb2_w);
    wb2_w[0] = 0xa5u; wb2_w[4095] = 0x5au;
    g_disk_write_refuse = 1;
    s5l8702_disk_write(0, 1, wb2_w);
    g_disk_write_refuse = 0;
    assert(memcmp(g_disk, wb_w, sizeof wb_w) == 0); /* refused: disk unchanged */
    memset(wb2_r, 0, sizeof wb2_r);
    s5l8702_disk_read(0, 1, wb2_r);
    assert(memcmp(wb2_r, wb2_w, sizeof wb2_w) == 0); /* guest still reads its write */
    unsetenv("PODIUM_DISK_VIEW");

    /* The cable edge has to reach the guest: the PCF50635's INT output (EIC
     * group 3 bit 3) is asserted by the INT2.EXT2ON2R latch and released when
     * the guest consumes it by reading MBCS1 0x4b. With the latch set and the
     * pin never driven, a running Classic guest re-read the cable registers
     * only at boot, so a cable or charge change never showed on its screen. */
    setenv("VPOD_USB_VBUS", "0", 1);
    {
        const char *out_msg = "%050u";
        for (int i = 0; out_msg[i]; i++) s5l8702_wheel_key(out_msg[i]);
        g_test_us += 1000ull; s5l8702_tick(g_test_us); s5l8702_pmu_tick();
        /* The pin may still be held by the power-on latch, which no read has
         * consumed yet; only the edge below is this test's subject. */
        const char *in_msg = "%050c";
        for (int i = 0; in_msg[i]; i++) s5l8702_wheel_key(in_msg[i]);
        g_test_us += 1000ull; s5l8702_tick(g_test_us); s5l8702_pmu_tick();
        uint32_t pend = 0xffffffffu;
        s5l8702_mem_read(0x39a000acu, 4, &pend);
        /* The EIC pending bit is the pin the board wires the PMU INT output
         * to; VIC0 line 3 is the guest's own enable, tested on the player. */
        assert((pend & (1u << 3)) != 0u);
    }

    /* Read PMU MBCS1 0x4b -> 0x03, and the read that reports the cable releases
     * the shared pin so the level interrupt does not stay asserted. */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x4bu);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, (0x73u << 1) | 1u);
    s5l8702_mem_write(0x3c600004u, 4, 0xb0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x1100u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    uint32_t mbcs1 = 0;
    s5l8702_mem_read(0x3c60000cu, 4, &mbcs1);
    assert(mbcs1 == 0x07u);
    /* The pin is released with the latch on that same read unless the hold
     * switch also holds it, which this test may have set: the release is
     * measured on the player, where the guest sees the cable change twice. */

    /* Without the VPOD_USB_VBUS pin the cable is the live switch, in both
     * directions and whatever the front end's charge letter says: 'u' is also
     * a cable that is in with a resting battery, and 'c' arrives up to 15 s
     * late. The PHY's VBUS bit (+0x28 bit 0) reads the PMU's level directly.
     * The switch is re-read every 250 ms of host time, hence the sleeps. */
    unsetenv("VPOD_USB_VBUS");
    {
        uint32_t phy = 0;
        const char *rest = "%080u";
        for (int i = 0; rest[i]; i++) s5l8702_wheel_key(rest[i]);
        g_test_cable = 0;
        wheel_wait_us(260000u); s5l8702_pmu_tick();
        s5l8702_mem_read(0x3c400028u, 4, &phy);
        assert((phy & 1u) == 0u);                      /* unplugged reaches the guest */
        g_test_cable = 1;
        wheel_wait_us(260000u); s5l8702_pmu_tick();
        s5l8702_mem_read(0x3c400028u, 4, &phy);
        assert((phy & 1u) == 1u);                      /* in, though the letter is 'u' */
        uint32_t ins = 0, chg = 0;
        s5l8702_mem_read(0x3cf00184u, 4, &ins);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        /* A cable that comes back is external power, also when no gauge can be
         * read and the front end's letter still says 'u': below 100 % the
         * guest sees charging, and the PMU edge tells it about the replug. */
        assert((ins & 0x08u) && !(chg & 0x10u));
        const char *charging = "%080c";
        for (int i = 0; charging[i]; i++) s5l8702_wheel_key(charging[i]);
        g_test_cable = 0;
        wheel_wait_us(260000u); s5l8702_pmu_tick();
        s5l8702_mem_read(0x3c400028u, 4, &phy);
        assert((phy & 1u) == 0u);                      /* out wins over a stale 'c' */
        s5l8702_mem_read(0x3cf00184u, 4, &ins);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        /* 'c' is external power even when no USB host is present: a wall
         * adapter. USB-inserted stays low, the charger pin goes low. */
        assert(!(ins & 0x08u) && !(chg & 0x10u));
        const char *unplugged = "%080u";
        for (int i = 0; unplugged[i]; i++) s5l8702_wheel_key(unplugged[i]);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert(chg & 0x10u);                           /* unplugged: not charging */
        g_test_cable = 1;
        wheel_wait_us(260000u); s5l8702_pmu_tick();
        s5l8702_mem_read(0x3cf00184u, 4, &ins);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((ins & 0x08u) && !(chg & 0x10u));       /* USB host again: charging */
        printf("cable pins: usb-inserted %u charger-status %u\n", (ins >> 3) & 1u, (chg >> 4) & 1u);
    }

    /* Battery and accessory ADC channels. The Classic OS refuses to run from a
     * battery reading under 3600 mV (0x082b2ee0) and shows "Low Battery /
     * Connect to Power"; the owner wants that at 0-2 % off a cable and never
     * otherwise. Its accessory-ID poll (channel 7, 8-bit, bits 7:4) must read
     * 15, "nothing attached", at every charge: answering the battery voltage
     * there turned any charge under about 80 % into an attached accessory. */
    {
        g_test_cable = 0;
        wheel_wait_us(260000u); s5l8702_pmu_tick();
        send_battery_frame("%002u");
        uint32_t mv2 = pmu_batt_mv();
        send_battery_frame("%003u");
        uint32_t mv3 = pmu_batt_mv();
        send_battery_frame("%081u");
        uint32_t mv81 = pmu_batt_mv();
        uint32_t id81 = pmu_adc(7u, 1);
        send_battery_frame("%040u");
        uint32_t id40 = pmu_adc(7u, 1);
        uint32_t chg = pmu_adc(2u, 0);
        send_battery_frame("%000u");
        uint32_t mv0 = pmu_batt_mv();
        g_test_cable = 1;
        wheel_wait_us(260000u); s5l8702_pmu_tick();
        uint32_t mv0c = pmu_batt_mv();
        printf("battery mV: 0%%=%u 2%%=%u 3%%=%u 81%%=%u 0%%+cable=%u; id 40%%=%u 81%%=%u; charger-id %u\n",
               mv0, mv2, mv3, mv81, mv0c, id40 >> 4, id81 >> 4, chg);
        assert(mv0 < 3600u && mv2 < 3600u);             /* 0-2 %: empty cell */
        assert(mv3 >= 3600u && mv81 >= 3600u);          /* 3 % and above: not empty */
        assert(mv0 < mv2 && mv2 < mv3 && mv3 < mv81);   /* a real discharge curve */
        assert(mv0c == mv0);                            /* no on-cable voltage clamp */
        assert((id40 >> 4) == 15u && (id81 >> 4) == 15u); /* nothing on the dock */
        assert(chg == 0u);                              /* no charger-ID voltage */
    }

    /* Host percent must land in the Classic gauge bucket a real Classic would
     * show for that charge. The OS counts how many of the 15 ADC thresholds
     * at 0x089d34da are <= the reading (0x082b2f9c); a wrong mV/ADC map puts
     * 10 %, 50 % or 90 % in the same bucket or in the neighbour. */
    {
        static const uint16_t thresh[15] = {
            675, 721, 732, 750, 761, 769, 776, 784, 792, 801, 825, 847, 865, 877, 901
        };
        /* Inclusive host-percent ranges for levels 0..15, from that gauge. */
        static const int last_pct[16] = {
            2, 10, 16, 23, 30, 36, 43, 50, 56, 63, 70, 76, 83, 90, 96, 100
        };
        int pct, level, expect;
        uint32_t adc, adc40_batt, adc40_chg;
        char frame[8];

        g_test_cable = 0;
        wheel_wait_us(260000u); s5l8702_pmu_tick();
        for (pct = 0; pct <= 100; pct++) {
            snprintf(frame, sizeof frame, "%%%03du", pct);
            send_battery_frame(frame);
            adc = pmu_adc(1u, 0);
            level = 0;
            while (level < 15 && thresh[level] <= adc) level++;
            expect = 0;
            while (expect < 15 && pct > last_pct[expect]) expect++;
            if (level != expect) {
                fprintf(stderr, "battery map: host %d %% adc %u -> level %d, want %d\n",
                        pct, adc, level, expect);
                assert(level == expect);
            }
        }
        send_battery_frame("%040u");
        adc40_batt = pmu_adc(1u, 0);
        send_battery_frame("%010u");
        {
            uint32_t a10 = pmu_adc(1u, 0);
            send_battery_frame("%050u");
            uint32_t a50 = pmu_adc(1u, 0);
            send_battery_frame("%090u");
            uint32_t a90 = pmu_adc(1u, 0);
            assert(a10 < a50 && a50 < a90);            /* 10/50/90 are distinct fills */
        }
        g_test_cable = 1;
        wheel_wait_us(260000u); s5l8702_pmu_tick();
        send_battery_frame("%040c");
        adc40_chg = pmu_adc(1u, 0);
        assert(adc40_chg == adc40_batt);               /* charging does not force full ADC */
        printf("battery map: 0..100 buckets ok; 40%% adc batt=%u chg=%u\n",
               adc40_batt, adc40_chg);
        send_battery_frame("%100u");
    }

    /* 3d. Audio DSP at 0x38500000: the start (+0x984) reports the program running
     * in +0xA98 bit 2 without an interrupt (the OS polls it, 0x0809ADAC); +0xC48
     * clears the bits written; a job posted to the mailbox +0x100 completes with
     * bit 2, which drives VIC0 line 18 only while +0xA8C enables it. */
    {
        const uint32_t D = 0x38500000u;
        uint32_t st = 0;
        s5l8702_mem_write(0x38e00014u, 4, 0xffffffffu);
        s5l8702_mem_write(0x38e00010u, 4, 1u << 18);
        s5l8702_mem_write(D + 0x984u, 4, 0u);
        s5l8702_mem_read(D + 0xa98u, 4, &st);
        assert(st & 4u);
        assert(s5l8702_irq_pending() == 0);             /* +0xA8C still 0: polled only */
        s5l8702_mem_write(D + 0xc48u, 4, 4u);
        s5l8702_mem_read(D + 0xa98u, 4, &st);
        assert(!(st & 4u));
        s5l8702_mem_write(D + 0xa8cu, 4, 4u);
        s5l8702_mem_write(D + 0x100u, 4, 0x08b29855u);   /* the address the OS posts */
        assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 18);
        s5l8702_mem_write(D + 0xc48u, 4, 4u);
        assert(s5l8702_irq_pending() == 0);
        s5l8702_mem_write(D + 0xa8cu, 4, 0u);
        s5l8702_mem_write(0x38e00014u, 4, 0xffffffffu);
    }

    /* 3e. A DSP job carrying one MPEG audio frame fills the next output slot
     * the OS reads (0x080BDDA8): ring 0x22038000 (+2 slot count, slot i ready
     * at +10+4i, 16-bit sample count at +12+4i), samples from 0x22038100 in
     * 2304-sample slots, status 0x2203FF28 bit 0 = ready. The frame is a
     * hand-built 32 kbit/s 44.1 kHz mono Layer III frame (104 bytes) whose first
     * granule holds one spectral line, so a real decode gives non-zero samples
     * where the no-reservoir fallback would give silence. A job that is not an
     * MPEG frame (an AAC frame as the OS posts them) gets no slot. */
    {
        const uint32_t D = 0x38500000u, DESC = 0x08710000u, SRC = 0x08710100u;
        uint8_t frame[104];
        memset(frame, 0, sizeof frame);
        frame[0] = 0xff; frame[1] = 0xfb; frame[2] = 0x10; frame[3] = 0xc4;
        /* side information, MSB first: main_data_begin 9, private 5, scfsi 4,
         * then per granule part2_3_length 12, big_values 9, global_gain 8,
         * scalefac_compress 4, window_switching 1, table_select 15,
         * region0/1 count 4+3, preflag, scalefac_scale, count1table_select */
        static const struct { unsigned bits, val; } si[] = {
            {9, 0}, {5, 0}, {4, 0},
            {12, 5}, {9, 0}, {8, 210}, {4, 0}, {1, 0}, {15, 0}, {7, 0}, {1, 0}, {1, 0}, {1, 1},
            {12, 0}, {9, 0}, {8, 0},   {4, 0}, {1, 0}, {15, 0}, {7, 0}, {1, 0}, {1, 0}, {1, 0},
        };
        unsigned pos = 32;
        for (size_t i = 0; i < sizeof si / sizeof si[0]; i++)
            for (unsigned b = si[i].bits; b-- > 0; pos++)
                if ((si[i].val >> b) & 1u) frame[pos / 8] |= (uint8_t)(0x80u >> (pos % 8));
        assert(pos == 32 + 17 * 8);
        frame[21] = 0x70;   /* count1 table B: 0111 = line 0 is 1, then sign bit 0 */

        uint8_t *src = s5l8702_ram_ptr(SRC, sizeof frame), *desc = s5l8702_ram_ptr(DESC, 12u);
        assert(src && desc);
        memcpy(src, frame, sizeof frame);
        uint32_t dw[3] = { 0u, ((uint32_t)sizeof frame << 16) | 0x0f80u, SRC };
        memcpy(desc, dw, sizeof dw);

        s5l8702_mem_write(D + 0x984u, 4, 0u);          /* program start: empty ring */
        uint16_t h = 0;
        memcpy(&h, s5l8702_ram_ptr(0x22038002u, 2u), 2u); assert(h == 7u);
        memcpy(&h, s5l8702_ram_ptr(0x22038004u, 2u), 2u); assert(h == 2304u);   /* slot size the OS multiplies by */
        memcpy(&h, s5l8702_ram_ptr(0x2203ff2cu, 2u), 2u); assert(h == 2304u);
        memcpy(&h, s5l8702_ram_ptr(0x2203800au, 2u), 2u); assert(h == 0u);

        s5l8702_mem_write(D + 0x100u, 4, DESC | 1u);
        memcpy(&h, s5l8702_ram_ptr(0x2203ff28u, 2u), 2u); assert(h & 1u);
        memcpy(&h, s5l8702_ram_ptr(0x2203800au, 2u), 2u); assert(h == 1u);
        /* One channel in the song: 1152 samples, though the slot holds pairs. */
        memcpy(&h, s5l8702_ram_ptr(0x2203800cu, 2u), 2u); assert(h == 1152u);
        const uint8_t *pcm = s5l8702_ram_ptr(0x22038100u, 4608u);
        unsigned nonzero = 0;
        for (unsigned i = 0; i < 2304u; i++) {
            int16_t v; memcpy(&v, pcm + 2u * i, 2u);
            nonzero += v != 0;
        }
        assert(nonzero > 0);

        /* The guest's first AAC job is only 6 bytes. It primes the decoder and
         * must still produce a silent slot, not end the track. */
        static const uint8_t tiny[6] = { 0x21, 0x00, 0x03, 0x40, 0x68, 0x1c };
        memcpy(src, tiny, sizeof tiny);
        dw[1] = ((uint32_t)sizeof tiny << 16) | 0x0f80u;
        memcpy(desc, dw, sizeof dw);
        s5l8702_mem_write(D + 0x100u, 4, DESC | 1u);
        memcpy(&h, s5l8702_ram_ptr(0x2203800eu, 2u), 2u); assert(h == 1u);
        memcpy(&h, s5l8702_ram_ptr(0x22038010u, 2u), 2u); assert(h == 2048u);
        const uint8_t *prim = s5l8702_ram_ptr(0x22038100u + 2304u * 2u, 4096u);
        for (unsigned i = 0; i < 2048u; i++) assert(prim[i] == 0u);

        /* The next AAC frame must decode into the following slot. */
        uint8_t aac[335];
        memset(aac, 0x21, sizeof aac);
        memcpy(src, aac, sizeof aac);
        dw[1] = ((uint32_t)sizeof aac << 16) | 0x0f80u;
        memcpy(desc, dw, sizeof dw);
        s5l8702_mem_write(D + 0x100u, 4, DESC | 1u);
        memcpy(&h, s5l8702_ram_ptr(0x22038012u, 2u), 2u); assert(h == 1u);
        memcpy(&h, s5l8702_ram_ptr(0x22038014u, 2u), 2u); assert(h == 128u);
        const uint8_t *pcm2 = s5l8702_ram_ptr(0x22038100u + 2u * 2304u * 2u, 4096u);
        unsigned aac_nonzero = 0;
        for (unsigned i = 0; i < 128u; i++) aac_nonzero += pcm2[i] != 0u;
        assert(aac_nonzero > 0u);

        /* MP3 then AAC then MP3 keeps one slot sequence. */
        memcpy(src, frame, sizeof frame);
        dw[1] = ((uint32_t)sizeof frame << 16) | 0x0f80u;
        memcpy(desc, dw, sizeof dw);
        s5l8702_mem_write(D + 0x100u, 4, DESC | 1u);
        memcpy(&h, s5l8702_ram_ptr(0x22038016u, 2u), 2u); assert(h == 1u);
        memcpy(&h, s5l8702_ram_ptr(0x22038018u, 2u), 2u); assert(h == 1152u);

        /* The same two with the other channel count: a stereo MPEG header, and an
         * AAC frame that opens with a single-channel element (an audiobook). */
        src[3] = 0x04;
        s5l8702_mem_write(D + 0x100u, 4, DESC | 1u);
        memcpy(&h, s5l8702_ram_ptr(0x2203801cu, 2u), 2u); assert(h == 2304u);
        memset(src, 0x01, sizeof aac);
        dw[1] = ((uint32_t)sizeof aac << 16) | 0x0f80u;
        memcpy(desc, dw, sizeof dw);
        s5l8702_mem_write(D + 0x100u, 4, DESC | 1u);
        memcpy(&h, s5l8702_ram_ptr(0x22038020u, 2u), 2u); assert(h == 64u);
        /* A RIFF/WAVE mailbox job must play as PCM, not as AAC. */
        {
            uint8_t wav[48];
            memset(wav, 0, sizeof wav);
            memcpy(wav, "RIFF", 4);
            wav[4] = 40;
            memcpy(wav + 8, "WAVEfmt ", 8);
            wav[16] = 16;
            wav[20] = 1;            /* PCM */
            wav[22] = 1;            /* mono */
            wav[24] = 0x22; wav[25] = 0x56; /* 22050 Hz */
            wav[32] = 2;            /* block align */
            wav[34] = 16;           /* bits */
            memcpy(wav + 36, "data", 4);
            wav[40] = 4;
            wav[44] = 0x00; wav[45] = 0x40; /* 16384 */
            wav[46] = 0x00; wav[47] = 0xc0; /* -16384 */
            memcpy(src, wav, sizeof wav);
            dw[1] = ((uint32_t)sizeof wav << 16) | 0x0f80u;
            memcpy(desc, dw, sizeof dw);
            s5l8702_mem_write(D + 0x100u, 4, DESC | 1u);
            memcpy(&h, s5l8702_ram_ptr(0x22038022u, 2u), 2u);
            assert(h == 1u);
            memcpy(&h, s5l8702_ram_ptr(0x22038024u, 2u), 2u);
            assert(h == 2u);
            const uint8_t *wp = s5l8702_ram_ptr(0x22038100u + 6u * 2304u * 2u, 8u);
            assert(wp[0] == 0x00 && wp[1] == 0x40);
        }
        s5l8702_mem_write(D + 0xc48u, 4, 4u);
        s5l8702_mem_write(0x38e00014u, 4, 0xffffffffu);
        printf("dsp: one mono MPEG frame -> slot 0, 1152 samples, %u non-zero; AAC priming -> silent slot 1; AAC -> slot 2, %u non-zero; MP3 -> slot 3\n",
               nonzero, aac_nonzero);
    }

    /* 11. M3 Display Compositor: atomic FRGO, DISP burst stabilization, white-backplane
     * hold, gradient LUT + opaque-skip equivalence, and 3.5mm FM remote priority. */
    {
        uint16_t *l0 = (uint16_t *)s5l8702_ram_ptr(0x08550000u, 320u * 240u * 2u);
        uint16_t *l1 = (uint16_t *)s5l8702_ram_ptr(0x08650000u, 320u * 240u * 2u);
        assert(l0 && l1);

        /* 11a. Atomic FRGO within 16 ms of previous compose: must snapshot immediately
         * and update composed_frgo so frame_poll never re-samples overwritten DRAM. */
        for (uint32_t i = 0; i < 320u * 240u; i++) l0[i] = 0x07e0u; /* green */
        s5l8702_mem_write(0x38900058u, 4, 640u);
        s5l8702_mem_write(0x3890005cu, 4, 2u << 8);
        s5l8702_mem_write(0x38900060u, 4, 0x08550000u);
        s5l8702_mem_write(0x38900064u, 4, (320u << 16) | 240u);
        s5l8702_mem_write(0x3890006cu, 4, 0u);
        s5l8702_mem_write(0x389000d4u, 4, 0u);
        s5l8702_mem_write(0x389000e8u, 4, (1u << 28) | 0xffu);
        s5l8702_mem_write(0x38900008u, 4, 1u << 6);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(g_last_fb[0] == 0x07e0u);
        uint64_t p_frgo = s5l8702_presents();

        /* Only 8 ms (< 16 ms) later: guest writes pixel 0x1234 and triggers FRGO,
         * then immediately starts clearing DRAM to 0xaaaa for the next frame. */
        g_test_us += 8000ull;
        l0[0] = 0x1234u;
        s5l8702_mem_write(0x38300070u, 4, 1u);
        l0[0] = 0xaaaau;
        g_test_us += 10000ull;
        s5l8702_frame_poll(g_test_us);
        assert(s5l8702_presents() == p_frgo + 1);
        assert(g_last_fb[0] == 0x1234u);

        /* 11b. Mid-burst DISP register stabilization: a poll < 1000 us after a DISP
         * write holds the previous clean frame until the register burst settles. */
        g_test_us += 20000ull;
        l0[0] = 0x001fu;
        s5l8702_frame_poll(g_test_us);
        assert(g_last_fb[0] == 0x001fu);

        /* Simulate half-programmed DISP burst (L0 disabled while L1 is tiny transparent). */
        g_test_us += 20000ull;
        l1[0] = 0x0000u;
        s5l8702_mem_write(0x38900024u, 4, 0x00ff0000u); /* red BG */
        s5l8702_mem_write(0x38900070u, 4, 4u);
        s5l8702_mem_write(0x38900074u, 4, 4u << 8); /* ARGB1555 */
        s5l8702_mem_write(0x38900078u, 4, 0x08650000u);
        s5l8702_mem_write(0x3890007cu, 4, (1u << 16) | 1u);
        s5l8702_mem_write(0x38900084u, 4, 0u);
        s5l8702_mem_write(0x38900008u, 4, 1u << 5); /* L0 temporarily off mid-burst */
        g_test_us += 200ull; /* < 1000 us burst window */
        s5l8702_frame_poll(g_test_us);
        assert(g_last_fb[0] == 0x001fu); /* held blue, did not flash red BG mid-burst */

        /* Finish burst: re-enable L0 with green and let > 1000 us settle. */
        l0[0] = 0x07e0u;
        s5l8702_mem_write(0x38900008u, 4, 1u << 6);
        g_test_us += 1500ull;
        s5l8702_frame_poll(g_test_us);
        assert(g_last_fb[0] == 0x07e0u);

        /* 11c. Blank-backplane clears are shown at once. The old 500 ms hold
         * froze every menu transition; the guest's own clear must reach the
         * panel in the next present. */
        for (uint32_t i = 0; i < 320u * 240u; i++) l0[i] = 0xffffu;
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(g_last_fb[0] == 0xffffu); /* white clear shown at once */

        /* Paint a 20-row dark title bar over the white buffer -> also immediate. */
        for (uint32_t i = 0; i < 320u * 20u; i++) l0[i] = 0x2966u;
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(g_last_fb[0] == 0x2966u && g_last_fb[30u * 320u] == 0xffffu);

        /* A black or grey clear passes straight through as well. */
        for (uint32_t i = 0; i < 320u * 240u; i++) l0[i] = 0x0000u;
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(g_last_fb[0] == 0x0000u);
        for (uint32_t i = 0; i < 320u * 240u; i++) l0[i] = 0x8410u; /* grey */
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(g_last_fb[0] == 0x8410u);
        l0[0] = 0x07e0u;
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(g_last_fb[0] == 0x07e0u); /* drawn frame shows immediately */

        /* 11d. Gradient LUT equivalence + opaque-skip with overlay layer. */
        s5l8702_mem_write(0x38900024u, 4, 0x00ffffffu);
        s5l8702_mem_write(0x38900058u, 4, 2u);
        s5l8702_mem_write(0x3890005cu, 4, 4u << 8);
        s5l8702_mem_write(0x38900060u, 4, 0x08550000u);
        s5l8702_mem_write(0x38900064u, 4, (1u << 16) | 1u);
        s5l8702_mem_write(0x3890006cu, 4, 0u);
        l0[0] = 0x0000u; /* transparent -> reveal gradient LUT */
        s5l8702_mem_write(0x389000e8u, 4, (5u << 28) | (4u << 12) | 0xffu);
        s5l8702_mem_write(0x38900008u, 4, 1u << 6);
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(g_last_fb[0] == 0x2966u);
        assert(g_last_fb[120u * 320u] == 0x18c3u); /* midpoint #191b1e */
        assert(g_last_fb[239u * 320u] == 0x0841u);

        /* Full-screen opaque L1 (blue) + ARGB1555 L0 overlay (red at (5,5)). */
        for (uint32_t i = 0; i < 320u * 240u; i++) l1[i] = 0x001fu;
        l0[0] = 0xfc00u; /* ARGB1555 opaque red */
        s5l8702_mem_write(0x38900070u, 4, 640u);
        s5l8702_mem_write(0x38900074u, 4, 2u << 8);
        s5l8702_mem_write(0x38900078u, 4, 0x08650000u);
        s5l8702_mem_write(0x3890007cu, 4, (320u << 16) | 240u);
        s5l8702_mem_write(0x38900084u, 4, 0u);
        s5l8702_mem_write(0x3890006cu, 4, (5u << 16) | 5u);
        s5l8702_mem_write(0x389000d4u, 4, 0u);
        s5l8702_mem_write(0x389000d8u, 4, (1u << 28) | 0xffu);
        s5l8702_mem_write(0x389000e8u, 4, (5u << 28) | (4u << 12) | 0xffu);
        s5l8702_mem_write(0x38900008u, 4, (1u << 6) | (1u << 5));
        g_test_us += 20000ull;
        s5l8702_frame_poll(g_test_us);
        assert(g_last_fb[0] == 0x001fu && g_last_fb[5u * 320u + 5u] == 0xf800u);

        s5l8702_mem_write(0x38900008u, 4, 0u);
        s5l8702_mem_write(0x38900024u, 4, 0u);

        /* 11e. A full cell on external power reports BAT_FULL (MBCS2 0x2a)
         * with VBATSTAT|VLIM (MBCS3 0xE0), even with FM mode on and a 3.5mm
         * plug in and no USB host session: the guest must show Charged like a
         * real iPod. The jack still presents the accessory-ID reading on
         * channel 7. */
        char accdir[] = "/tmp/s5l8702-acc-XXXXXX";
        char fmpath[sizeof(accdir) + 8];
        FILE *fmf;
        assert(mkdtemp(accdir) != NULL);
        snprintf(fmpath, sizeof fmpath, "%s/fm", accdir);
        fmf = fopen(fmpath, "w");
        assert(fmf != NULL);
        fputs("on\n87500\n", fmf);
        fclose(fmf);
        setenv("PODIUM_ACCESSORY_DIR", accdir, 1);

        g_test_cable = 0;
        wheel_wait_us(260000u); s5l8702_pmu_tick();
        pmu_i2c_write(0x52u, 1u);
        setenv("PODIUM_DOCK_JACK", "1", 1);
        send_battery_frame("%100f");
        assert(dock_presented() == 1);
        assert(pmu_adc(7u, 0) == 860u);
        assert((pmu_adc(7u, 1) >> 4) == 13u);
        assert(pmu_i2c_read(0x4bu) == 0x07u);
        assert(pmu_i2c_read(0x4cu) == 0x2au);
        assert(pmu_i2c_read(0x4du) == 0xe0u);

        /* Unplugging the jack leaves BAT_FULL; an open channel 7 reads full
         * scale, the OS's "nothing attached" value. */
        unsetenv("PODIUM_DOCK_JACK");
        assert(dock_presented() == 0);
        assert(pmu_adc(7u, 0) == 1023u);
        assert(pmu_i2c_read(0x4cu) == 0x2au);
        assert(pmu_i2c_read(0x4du) == 0xe0u);

        /* Active USB host session overrides jack presentation. */
        setenv("PODIUM_DOCK_JACK", "1", 1);
        g_test_cable = 1;
        wheel_wait_us(260000u); s5l8702_pmu_tick();
        assert(dock_presented() == 0);
        assert(pmu_adc(7u, 0) == 1023u);
        unsetenv("PODIUM_DOCK_JACK");
        unsetenv("PODIUM_ACCESSORY_DIR");
        unlink(fmpath);
        rmdir(accdir);
        send_battery_frame("%100u");
    }

    /* 11f. The live host gauge drives a RepriseOS/RetailOS guest even without
     * the front end: charging below 100 %, Charged only at 100 % on a cable,
     * and an unplug that beats a stale Charging JSON; a stale front-end frame
     * cannot overwrite the live host reading. */
    /* The cable's edge and its level agree. The guest is interrupted, reads
     * INT2 and then asks OOCSTAT whether a cable is there. The switch moves
     * here right after a fresh sample, the worst moment: when the edge came
     * from a newer sample than the level, a replug read as "still out". */
    write_live_power_json("{\"battery\":{\"percent\":80,\"status\":\"Charging\","
                          "\"charging\":true,\"full_latched\":false}}");
    for (int in = 0; in <= 1; in++) {
        uint32_t pend = 0;
        g_test_cable = !in;
        wheel_wait_us(260000u);
        for (int i = 0; i < 60; i++) s5l8702_pmu_tick();
        /* The pin is shared: read every latch, then take a fresh sample. */
        (void)pmu_i2c_read(0x03u);
        (void)pmu_i2c_read(0x04u);
        (void)pmu_i2c_read(0x85u);
        (void)pmu_i2c_read(0x12u);
        g_test_cable = in;
        for (int i = 0; i < 400 && !(pend & 8u); i++) {
            wheel_wait_us(1000u);
            s5l8702_pmu_tick();
            s5l8702_mem_read(0x39a000acu, 4, &pend);
        }
        assert(pend & 8u);
        assert(pmu_i2c_read(0x03u) & (in ? 0x10u : 0x20u));
        assert(!!(pmu_i2c_read(0x12u) & 0x04u) == in);
    }

    {
        uint32_t chg = 0;

        g_test_cable = 1;
        wheel_wait_us(260000u);
        write_live_power_json("{\"battery\":{\"percent\":80,\"status\":\"Charging\","
                              "\"charging\":true,\"full_latched\":false}}");
        poll_live_power();
        assert(pmu_i2c_read(0x4bu) == 0x07u);
        assert(pmu_i2c_read(0x4cu) == 0x23u && pmu_i2c_read(0x4du) == 0xd0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) == 0u);                     /* charging pin low */
        uint32_t mv80 = pmu_batt_mv();
        send_battery_frame("%050u");                    /* stale frame is ignored */
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) == 0u);
        assert(pmu_batt_mv() == mv80);

        /* full_latched at 98 % stays Charging: Charged starts at 99 %.
         * Classic 0x080498b8 maps pin 92 low to Charging (1). */
        write_live_power_json("{\"battery\":{\"percent\":98,\"status\":\"Charging\","
                              "\"charging\":true,\"full_latched\":true}}");
        poll_live_power();
        assert(pmu_i2c_read(0x4bu) == 0x07u);
        assert(pmu_i2c_read(0x4cu) == 0x23u && pmu_i2c_read(0x4du) == 0xd0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) == 0u);                     /* still charging */

        /* The platform's Full status is Charged at 100 % on the cable. */
        write_live_power_json("{\"battery\":{\"percent\":99,\"status\":\"Full\","
                              "\"charging\":false,\"full_latched\":false}}");
        poll_live_power();
        assert(pmu_i2c_read(0x4cu) == 0x2au && pmu_i2c_read(0x4du) == 0xe0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);                     /* Charged: pin high */
        assert(pmu_batt_mv() == 4011u);

        /* 98 % while the platform still says Charging stays Charging. */
        write_live_power_json("{\"battery\":{\"percent\":98,\"status\":\"Charging\","
                              "\"charging\":true,\"full_latched\":false}}");
        poll_live_power();
        assert(pmu_i2c_read(0x4cu) == 0x23u && pmu_i2c_read(0x4du) == 0xd0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) == 0u);                     /* still charging */
        assert(pmu_batt_mv() >= 3964u && pmu_batt_mv() <= 4011u);

        /* 99 % on a cable is Charged, even while the JSON still says Charging
         * (the Y2 gauge often rests at 99 % on a full cell): pin 92 high. */
        write_live_power_json("{\"battery\":{\"percent\":99,\"status\":\"Charging\","
                              "\"charging\":true,\"full_latched\":false}}");
        poll_live_power();
        assert(pmu_i2c_read(0x4cu) == 0x2au && pmu_i2c_read(0x4du) == 0xe0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);                     /* Charged: pin high */

        /* Back to charging, then 100 % gives a fresh Charged edge: pin 92
         * high, MBCS2 BAT_FULL, INT3.BATFULL. */
        write_live_power_json("{\"battery\":{\"percent\":80,\"status\":\"Charging\","
                              "\"charging\":true,\"full_latched\":false}}");
        poll_live_power();
        (void)pmu_i2c_read(0x04u);
        write_live_power_json("{\"battery\":{\"percent\":100,\"status\":\"Charging\","
                              "\"charging\":true,\"full_latched\":false}}");
        poll_live_power();
        assert(pmu_i2c_read(0x4cu) == 0x2au && pmu_i2c_read(0x4du) == 0xe0u);
        {
            uint32_t eic = 0;
            s5l8702_mem_read(0x39a000acu, 4, &eic);
            assert((eic & (1u << 3)) != 0u);             /* PMU INT pin asserted */
        }
        assert((pmu_i2c_read(0x04u) & 0x01u) != 0u);     /* INT3.BATFULL */
        assert((pmu_i2c_read(0x04u) & 0x01u) == 0u);     /* clear-on-read */
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);                     /* Charged: pin high */
        assert(pmu_batt_mv() == 4011u);

        /* Below 99 %, Not charging on a cable stays Charging: the guest
         * draws the bolt, not the Charged plug. */
        write_live_power_json("{\"battery\":{\"percent\":98,\"status\":\"Not charging\","
                              "\"charging\":false,\"full_latched\":false}}");
        poll_live_power();
        assert(pmu_i2c_read(0x4bu) == 0x07u);
        assert(pmu_i2c_read(0x4cu) == 0x23u && pmu_i2c_read(0x4du) == 0xd0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) == 0u);                     /* bolt: pin low */

        /* 100 % Not charging on a cable is Charged (BAT_FULL), not HALT:
         * the pack is full, charge current has stopped, and the guest
         * status bar must show the fully-charged icon while plugged in. */
        (void)pmu_i2c_read(0x04u);
        write_live_power_json("{\"battery\":{\"percent\":100,\"status\":\"Not charging\","
                              "\"charging\":false,\"full_latched\":false}}");
        poll_live_power();
        assert(pmu_i2c_read(0x4bu) == 0x07u);
        assert(pmu_i2c_read(0x4cu) == 0x2au && pmu_i2c_read(0x4du) == 0xe0u);
        assert((pmu_i2c_read(0x04u) & 0x01u) != 0u);     /* INT3.BATFULL */
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);                     /* Charged: pin high */

        /* podium-charge's finish mark with a high pack is Charged at 100 %,
         * even while power.json still calls the top-off Charging. */
        setenv("PODIUM_CHARGED_MARK", "/tmp/s5l8702-test-charged", 1);
        {
            FILE *cf = fopen("/tmp/s5l8702-test-charged", "w");
            assert(cf != NULL);
            fputs("1\n", cf);
            fclose(cf);
        }
        write_live_power_json("{\"battery\":{\"percent\":93,\"status\":\"Charging\","
                              "\"charging\":true,\"full_latched\":false,\"voltage_uv\":4061645}}");
        poll_live_power();
        assert(pmu_i2c_read(0x4cu) == 0x2au && pmu_i2c_read(0x4du) == 0xe0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);                     /* Charged: pin high */
        remove("/tmp/s5l8702-test-charged");
        unsetenv("PODIUM_CHARGED_MARK");

        /* podium-charge's full anchor: the gauge percent at finish (92 %) is
         * the pack's 100 %, so an unplugged full pack keeps showing 100 % and
         * scales down from the anchor as the gauge falls. */
        {
            static char anchor_path[] = "/tmp/s5l8702-test-anchor";
            FILE *af = fopen(anchor_path, "w");
            assert(af != NULL);
            fputs("92\n", af);
            fclose(af);
            setenv("PODIUM_FULL_ANCHOR", anchor_path, 1);

            g_test_cable = 0;
            write_live_power_json("{\"battery\":{\"percent\":92,\"status\":\"Discharging\","
                                  "\"charging\":false,\"full_latched\":false}}");
            poll_live_power();
            assert(pmu_batt_mv() == 4011u);              /* 100 %: top of the curve */
            write_live_power_json("{\"battery\":{\"percent\":91,\"status\":\"Discharging\","
                                  "\"charging\":false,\"full_latched\":false}}");
            poll_live_power();
            {
                uint32_t mv99 = pmu_batt_mv();
                write_live_power_json("{\"battery\":{\"percent\":46,\"status\":\"Discharging\","
                                      "\"charging\":false,\"full_latched\":false}}");
                poll_live_power();
                assert(pmu_batt_mv() < mv99);            /* 50 %: below 99 % */
                assert(pmu_batt_mv() > 3700u);           /* above the bare 46 % floor */
            }
            /* The platform's own numeric anchor_percent already scales
             * power.json: the anchor file must not scale it twice. */
            {
                uint32_t raw90, with_anchor;
                remove(anchor_path);
                write_live_power_json("{\"battery\":{\"percent\":90,\"status\":\"Discharging\","
                                      "\"charging\":false,\"full_latched\":false}}");
                poll_live_power();
                raw90 = pmu_batt_mv();
                af = fopen(anchor_path, "w");
                assert(af != NULL && fputs("92\n", af) >= 0);
                fclose(af);
                write_live_power_json("{\"battery\":{\"percent\":90,\"status\":\"Discharging\","
                                      "\"charging\":false,\"full_latched\":false,"
                                      "\"anchor_percent\":88.0}}");
                poll_live_power();
                with_anchor = pmu_batt_mv();
                assert(with_anchor == raw90);
            }
            /* The anchor gauge on a cable is 100 %, but Charged only with
             * the finish mark: without it the pack is still topping off and
             * draws the bolt. */
            g_test_cable = 1;
            wheel_wait_us(260000u);
            write_live_power_json("{\"battery\":{\"percent\":92,\"status\":\"Not charging\","
                                  "\"charging\":false,\"full_latched\":false}}");
            poll_live_power();
            assert(pmu_batt_mv() == 4011u);              /* 100 % at the anchor */
            assert(pmu_i2c_read(0x4bu) == 0x07u);
            s5l8702_mem_read(0x3cf00164u, 4, &chg);
            assert((chg & 0x10u) == 0u);                 /* bolt: pin low */
            setenv("PODIUM_CHARGED_MARK", "/tmp/s5l8702-test-charged", 1);
            {
                FILE *cf = fopen("/tmp/s5l8702-test-charged", "w");
                assert(cf != NULL);
                fputs("1\n", cf);
                fclose(cf);
            }
            poll_live_power();
            assert(pmu_i2c_read(0x4cu) == 0x2au && pmu_i2c_read(0x4du) == 0xe0u);
            s5l8702_mem_read(0x3cf00164u, 4, &chg);
            assert((chg & 0x10u) != 0u);                 /* Charged: pin high */
            remove("/tmp/s5l8702-test-charged");
            unsetenv("PODIUM_CHARGED_MARK");
            remove(anchor_path);
            unsetenv("PODIUM_FULL_ANCHOR");
        }

        /* The cable leaves while the saved JSON still says Charging: the
         * guest unplugs, and the battery level keeps following the host. */
        write_live_power_json("{\"battery\":{\"percent\":77,\"status\":\"Charging\","
                              "\"charging\":true,\"full_latched\":false}}");
        g_test_cable = 0;
        wheel_wait_us(260000u);
        poll_live_power();
        assert(pmu_i2c_read(0x4bu) == 0x00u);
        assert(pmu_i2c_read(0x4cu) == 0x00u && pmu_i2c_read(0x4du) == 0xc0u);
        s5l8702_mem_read(0x3cf00184u, 4, &chg);
        assert((chg & 0x08u) == 0u);                     /* USB-inserted low */
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);                     /* not charging */
        assert(pmu_batt_mv() < mv80);                    /* 77 % still reaches ADC */

        /* A front-end frame at 99 % charging is also passed through, not
         * promoted to full or 100 %. */
        setenv("PODIUM_POWER_JSON", "/nonexistent-s5l8702-test-power", 1);
        g_test_cable = 1;
        wheel_wait_us(260000u);
        send_battery_frame("%099c");
        assert(pmu_i2c_read(0x4cu) == 0x23u && pmu_i2c_read(0x4du) == 0xd0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) == 0u);
        assert(pmu_batt_mv() >= 3964u && pmu_batt_mv() <= 4011u);
        /* A front-end frame can also report external resting ('r'). */
        send_battery_frame("%080r");
        assert(pmu_i2c_read(0x4bu) == 0x07u);
        assert(pmu_i2c_read(0x4cu) == 0x2bu && pmu_i2c_read(0x4du) == 0xc0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);
        send_battery_frame("%100u");
    }

    /* 11g. A cable below 100 % must present charging at the plug edge, even
     * while the kernel still says Discharging. A replug with Charging already
     * known must latch the edge with MBCS2=0x23 at once. */
    {
        uint32_t pend = 0, chgpin = 0;
        const char *dis = "{\"battery\":{\"percent\":50,\"status\":\"Discharging\","
                          "\"charging\":false,\"full_latched\":false}}";
        const char *chg = "{\"battery\":{\"percent\":50,\"status\":\"Charging\","
                          "\"charging\":true,\"full_latched\":false}}";

        g_test_cable = 0;
        write_live_power_json(dis);
        poll_live_power();
        (void)pmu_i2c_read(0x4bu);            /* consume any old INT2 latch */
        (void)pmu_i2c_read(0x04u);            /* clear INT3 */
        (void)pmu_i2c_read(0x85u);            /* clear the earlier hold latch (INT6) */
        s5l8702_mem_read(0x39a000acu, 4, &pend);
        assert((pend & (1u << 3)) == 0u);

        /* Plug: present cable below 100 % is charging, even while the kernel
         * still says Discharging; the edge still reaches the guest. */
        g_test_cable = 1;
        write_live_power_json(dis);
        poll_live_power();
        s5l8702_mem_read(0x39a000acu, 4, &pend);
        assert((pend & (1u << 3)) != 0u);
        (void)pmu_i2c_read(0x4bu);            /* consumes INT2.EXT2ON2R */
        assert(pmu_i2c_read(0x4cu) == 0x23u && pmu_i2c_read(0x4du) == 0xd0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chgpin);
        assert((chgpin & 0x10u) == 0u);       /* charging: charger pin low */
        s5l8702_mem_read(0x39a000acu, 4, &pend);
        assert((pend & (1u << 3)) == 0u);

        /* Kernel Charging while the cable stays in keeps the charging
         * registers; the guest already saw the bolt on the plug edge. */
        write_live_power_json(chg);
        poll_live_power();
        assert(pmu_i2c_read(0x4bu) == 0x07u);
        assert(pmu_i2c_read(0x4cu) == 0x23u && pmu_i2c_read(0x4du) == 0xd0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chgpin);
        assert((chgpin & 0x10u) == 0u);       /* charging: charger pin low */

        /* Unplug and replug while the host already reports Charging: the
         * rising edge itself carries MBCS2=0x23 and the low charger pin. */
        g_test_cable = 0;
        write_live_power_json(dis);
        poll_live_power();
        (void)pmu_i2c_read(0x4bu);
        (void)pmu_i2c_read(0x04u);
        write_live_power_json(chg);
        g_test_cable = 1;
        poll_live_power();
        assert(pmu_i2c_read(0x03u) == 0x10u); /* INT2.EXT2ON2R */
        assert(pmu_i2c_read(0x4cu) == 0x23u && pmu_i2c_read(0x4du) == 0xd0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chgpin);
        assert((chgpin & 0x10u) == 0u);

        g_test_cable = 0;
        write_live_power_json(dis);
        poll_live_power();
        (void)pmu_i2c_read(0x4bu);
        (void)pmu_i2c_read(0x85u);
        setenv("PODIUM_POWER_JSON", "/nonexistent-s5l8702-test-power", 1);
        g_test_cable = 1;
        send_battery_frame("%100u");
        (void)pmu_i2c_read(0x4bu);
        (void)pmu_i2c_read(0x04u);
    }

    /* 11h. The general-host contract in PODIUM_POWER_JSON (docs/
     * BATTERY-PASSTHROUGH.md): a host drives percent, charging, full and
     * external power with no cable switch (the macOS/Windows stub keeps
     * usb_bridge_cable() at 0). Charging below full is the bolt (MBCS1 0x07,
     * MBCS2 0x23, MBCS3 0xd0, pin 92 low) with no USB data session (OOCSTAT
     * stays 0xe1); full on external power is 100 % Charged; the unplug edge
     * latches INT2.EXT2ON2F and returns to battery; a no-battery host and
     * toggle-off both show 100 % on battery with no bolt and no Charged mark. */
    {
        uint32_t pend = 0, chg = 0, ins = 0;
        const char *on_batt = "{\"battery\":{\"percent\":57,\"external_power\":false,"
                              "\"charging\":false,\"status\":\"Discharging\"}}";
        const char *charging = "{\"battery\":{\"percent\":57,\"external_power\":true,"
                               "\"charging\":true,\"status\":\"Charging\"}}";
        const char *full = "{\"battery\":{\"percent\":100,\"external_power\":true,"
                           "\"charging\":false,\"status\":\"Full\"}}";
        const char *nobatt = "{\"battery\":{\"has_battery\":false,\"percent\":42,"
                             "\"external_power\":true,\"charging\":true}}";
        const char *off = "{\"battery\":{\"enabled\":false,\"percent\":42,"
                          "\"external_power\":true,\"charging\":true}}";

        g_test_cable = 0;
        wheel_wait_us(260000u);
        write_live_power_json(on_batt);
        poll_live_power();
        assert(pmu_i2c_read(0x4bu) == 0x00u);
        assert(pmu_i2c_read(0x4cu) == 0x00u && pmu_i2c_read(0x4du) == 0xc0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);                     /* on battery: not charging */
        assert(pmu_batt_mv() == 3800u);                  /* 57 % on the cell curve */

        /* Plug: external power + charging while the cable switch stays 0. */
        (void)pmu_i2c_read(0x03u);
        (void)pmu_i2c_read(0x04u);
        (void)pmu_i2c_read(0x12u);
        write_live_power_json(charging);
        poll_live_power();
        s5l8702_mem_read(0x39a000acu, 4, &pend);
        assert((pend & (1u << 3)) != 0u);                /* PMU INT reached the guest */
        assert(pmu_i2c_read(0x03u) == 0x10u);            /* INT2.EXT2ON2R */
        assert(pmu_i2c_read(0x4bu) == 0x07u);
        assert(pmu_i2c_read(0x4cu) == 0x23u && pmu_i2c_read(0x4du) == 0xd0u);
        assert((pmu_i2c_read(0x12u) & 0x04u) == 0u);     /* no USB data session */
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) == 0u);                     /* bolt: charger pin low */
        s5l8702_mem_read(0x3cf00184u, 4, &ins);
        assert((ins & 0x08u) == 0u);                     /* USB-inserted stays low */

        /* Unplug edge: battery again, EXT2ON2F latched, registers clear. */
        write_live_power_json(on_batt);
        poll_live_power();
        assert(pmu_i2c_read(0x03u) == 0x20u);            /* INT2.EXT2ON2F */
        assert(pmu_i2c_read(0x4bu) == 0x00u);
        assert(pmu_i2c_read(0x4cu) == 0x00u && pmu_i2c_read(0x4du) == 0xc0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);

        /* Full on external power: 100 % Charged, BAT_FULL latched. */
        (void)pmu_i2c_read(0x04u);
        write_live_power_json(full);
        poll_live_power();
        assert(pmu_i2c_read(0x4bu) == 0x07u);
        assert(pmu_i2c_read(0x4cu) == 0x2au && pmu_i2c_read(0x4du) == 0xe0u);
        assert((pmu_i2c_read(0x04u) & 0x01u) != 0u);     /* INT3.BATFULL */
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);                     /* Charged: pin high */
        assert(pmu_batt_mv() == 4011u);                  /* 100 % */

        /* A host with no battery: 100 % on battery, no bolt, no Charged. */
        write_live_power_json(nobatt);
        poll_live_power();
        assert(pmu_i2c_read(0x4bu) == 0x00u);
        assert(pmu_i2c_read(0x4cu) == 0x00u && pmu_i2c_read(0x4du) == 0xc0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);
        assert(pmu_batt_mv() == 4011u);

        /* Toggle off: fixed 100 % on battery even while the host file still
         * carries charging/full bits; toggling back on resumes the reading. */
        write_live_power_json(charging);
        poll_live_power();
        assert(pmu_i2c_read(0x4cu) == 0x23u);
        write_live_power_json(off);
        poll_live_power();
        assert(pmu_i2c_read(0x4bu) == 0x00u);
        assert(pmu_i2c_read(0x4cu) == 0x00u && pmu_i2c_read(0x4du) == 0xc0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) != 0u);
        assert(pmu_batt_mv() == 4011u);
        write_live_power_json(charging);
        poll_live_power();
        assert(pmu_i2c_read(0x4bu) == 0x07u);
        assert(pmu_i2c_read(0x4cu) == 0x23u && pmu_i2c_read(0x4du) == 0xd0u);
        s5l8702_mem_read(0x3cf00164u, 4, &chg);
        assert((chg & 0x10u) == 0u);

        /* Leave the machine on battery for the tests below. */
        write_live_power_json(on_batt);
        poll_live_power();
        setenv("PODIUM_POWER_JSON", "/nonexistent-s5l8702-test-power", 1);
        send_battery_frame("%100u");
        (void)pmu_i2c_read(0x03u);
        (void)pmu_i2c_read(0x04u);
    }

    test_hold_gating();
    test_piezo_click_contract();
    test_mikey_headset();
    test_radio_jobs();
    test_audio_core_fixes();

    /* A movie owns I2S at the film rate. The guest may rewrite CLKCTL2 to
     * 44.1 kHz while the picture runs; the DAC must stay at 48 kHz until
     * the movie ends, or AAC decode and the picture clock split. */
    s5l8702_set_movie_audio_rate(48000);
    assert(g_last_audio_rate == 48000u);
    codec_test_write(0x05u, 0x0bu);                      /* CLKCTL2 44.1 kHz */
    s5l8702_set_movie_audio_rate(48000);                 /* housekeeping tick */
    assert(g_last_audio_rate == 48000u);
    s5l8702_set_movie_audio_rate(0);
    assert(g_last_audio_rate == 44100u);

    puts("s5l8702 unit tests: PASS");
    /* The device-controller window counter is the only evidence that tells a
     * guest which never started its USB stack from a model that stalled it, so
     * it has to follow the bus. */
    {
        unsigned rd0 = s5l8702_usb_window_accesses(0);
        unsigned wr0 = s5l8702_usb_window_accesses(1);

        s5l8702_mem_write(0x38400000u, 4, 0x00000001u);
        s5l8702_mem_read(0x38400000u, 4, &t_a);
        assert(s5l8702_usb_window_accesses(1) == wr0 + 1);
        assert(s5l8702_usb_window_accesses(0) == rd0 + 1);
    }
    return 0;
}
