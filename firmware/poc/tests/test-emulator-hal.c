/*
 * Host test for the real podium-emulator.c hold, backlight and input paths.
 *
 * The emulator source is included with main renamed, so handle_event(),
 * wheel_pad_poll(), hal_event(), hal_poll(), hal_power_pressed() and the HAL
 * state are the production code, not a copy. The test redirects the backlight,
 * guest-power, brightness and click files to temp files, fakes CLOCK_MONOTONIC,
 * and drives synthetic evdev events and a fake I2C wheel controller through
 * the real functions.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define main podium_emulator_main
#include "../podium-emulator.c"
#undef main
#include "../snapshot_guard.c"

/* The test's panel has no graphics chip (panel.gpu stays NULL): these are only
 * here to link. */
int iridium_gpu_present_565(struct iridium_gpu *g, const uint16_t *p, int w, int h) { (void)g; (void)p; return w < h; }
int iridium_gpu_present_565_native(struct iridium_gpu *g, const uint16_t *p, int w, int h) { (void)g; (void)p; return w < h; }
int iridium_gpu_present_xrgb(struct iridium_gpu *g, const uint32_t *p, int w, int h) { (void)g; (void)p; return w < h; }
int iridium_gpu_present_xrgb_native(struct iridium_gpu *g, const uint32_t *p, int w, int h) { (void)g; (void)p; return w < h; }
void iridium_gpu_close(struct iridium_gpu *g) { (void)g; }

/* ---- redirected files and fake monotonic time ---- */

static const char *T_BACKLIGHT = "/tmp/podium-test-backlight";
static const char *T_GUEST_POWER = "/tmp/podium-test-guest-power";
static const char *T_GUEST_HOLD = "/tmp/podium-test-guest-hold";
static const char *T_BRIGHTNESS = "/tmp/podium-test-brightness";
static const char *T_CLICK = "/tmp/podium-test-click";
static const char *T_GPU_FLAG = "/tmp/podium-test-gpu-flag";
static const char *T_RAM_FLAG = "/tmp/podium-test-ram-flag";
static const char *T_DRIVE_BOOT = "/tmp/podium-test-drive-boot";
static const char *T_CARD = "/tmp/podium-test-card";
static const char *T_TIMEOUT = "/tmp/podium-test-backlight-timeout";
static const char *T_LEVEL = "/tmp/podium-test-backlight-level";
static const char *T_HEADPHONES = "/tmp/podium-test-headphones";
static const char *T_AUDIO_ROUTE = "/tmp/podium-test-audio-route";
static const char *T_AMIXER_LOG = "/tmp/podium-test-amixer.log";
static const char *T_BT_LOG = "/tmp/podium-test-bluetoothctl.log";
static const char *T_AUDIO_BIN = "/tmp/podium-test-audio-bin";
static const char *T_POWER_QUICK_MENU = "/tmp/podium-test-power-quick-menu";
static const char *T_KEYS_FIFO = "/tmp/podium-test-keys.fifo";
static const char *T_UPSCALE = "/tmp/podium-test-upscale";
static const char *T_UPSCALE_TMP = "/tmp/podium-test-upscale.tmp";

static long long g_fake_ms = 1000000;

/* What a panel pixel shows at the moment the light is switched on. */
static const uint32_t *g_pixel;
static uint32_t g_pixel_when_lit;

extern int __real_open(const char *path, int flags, ...);
extern FILE *__real_fopen(const char *path, const char *mode);
extern int __real_clock_gettime(clockid_t clk, struct timespec *ts);
extern int __real_rename(const char *oldpath, const char *newpath);

int __wrap_open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (strcmp(path, "/sys/class/backlight/y2-backlight/brightness") == 0) {
        path = T_BACKLIGHT;
        if (g_pixel)
            g_pixel_when_lit = *g_pixel;
    }
    else if (strcmp(path, "/run/podium/guest-power") == 0)
        path = T_GUEST_POWER;
    else if (strcmp(path, "/run/podium/guest-hold") == 0)
        path = T_GUEST_HOLD;
    else if (strcmp(path, "/data/iridium/brightness") == 0)
        path = T_BRIGHTNESS;
    else if (strcmp(path, "/data/iridium/backlight-timeout") == 0)
        path = T_TIMEOUT;
    else if (strcmp(path, "/data/iridium/backlight-level") == 0)
        path = T_LEVEL;
    else if (strcmp(path, "/data/iridium/click") == 0)
        path = T_CLICK;
    else if (strcmp(path, "/data/iridium/gpu-presenter") == 0)
        path = T_GPU_FLAG;
    else if (strcmp(path, "/data/iridium/extra-ram") == 0)
        path = T_RAM_FLAG;
    else if (strcmp(path, "/data/podium/drive-boot") == 0)
        path = T_DRIVE_BOOT;
    else if (strcmp(path, "/data/podium/run/keys.fifo") == 0)
        path = T_KEYS_FIFO;
    else if (strcmp(path, "/data/iridium/upscale") == 0)
        path = T_UPSCALE;
    else if (strcmp(path, "/data/iridium/upscale.tmp") == 0)
        path = T_UPSCALE_TMP;
    return __real_open(path, flags, mode);
}

int __wrap_rename(const char *oldpath, const char *newpath)
{
    if (strcmp(oldpath, "/data/iridium/upscale.tmp") == 0)
        oldpath = T_UPSCALE_TMP;
    if (strcmp(newpath, "/data/iridium/upscale") == 0)
        newpath = T_UPSCALE;
    return __real_rename(oldpath, newpath);
}

FILE *__wrap_fopen(const char *path, const char *mode)
{
    if (strcmp(path, "/data/podium/logs/emulator.log") == 0)
        return __real_fopen("/dev/null", mode);
    if (strcmp(path, "/run/podium/headphones") == 0)
        return __real_fopen(T_HEADPHONES, mode);
    if (strcmp(path, "/data/iridium/power-quick-menu") == 0)
        return __real_fopen(T_POWER_QUICK_MENU, mode);
    if (strcmp(path, "/data/iridium/upscale") == 0)
        return __real_fopen(T_UPSCALE, mode);
    if (strcmp(path, "/data/iridium/upscale.tmp") == 0)
        return __real_fopen(T_UPSCALE_TMP, mode);
    return __real_fopen(path, mode);
}

int __wrap_clock_gettime(clockid_t clk, struct timespec *ts)
{
    if (clk == CLOCK_MONOTONIC) {
        ts->tv_sec = (time_t)(g_fake_ms / 1000);
        ts->tv_nsec = (long)((g_fake_ms % 1000) * 1000000);
        return 0;
    }
    return __real_clock_gettime(clk, ts);
}

/* ---- test state ---- */

static int g_in[2] = { -1, -1 };
static struct runtime g_rt;
static int g_wheel_sv[2] = { -1, -1 };
static volatile int g_wheel_mask;
static volatile int g_wheel_mode_writes;   /* test-mode (5=2) writes seen */
static pthread_t g_wheel_thread;

static void advance_ms(long long ms) { g_fake_ms += ms; }

static void write_bytes(const char *path, const unsigned char *buf, size_t len)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, buf, len) != (ssize_t)len) {
        printf("FAIL: write %s\n", path);
        exit(2);
    }
    if (fd >= 0)
        close(fd);
}

static void write_text_file(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        printf("FAIL: open %s: %s\n", path, strerror(errno));
        exit(2);
    }
    size_t len = strlen(text);
    if (write(fd, text, len) != (ssize_t)len) {
        printf("FAIL: write %s: %s\n", path, strerror(errno));
        exit(2);
    }
    close(fd);
}

static int read_int_file(const char *path)
{
    char buf[32] = {0};
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0)
        return -1;
    return atoi(buf);
}

static void set_backlight(int level)
{
    char buf[16];
    snprintf(buf, sizeof buf, "%d\n", level);
    write_text_file(T_BACKLIGHT, buf);
    backlight_write((unsigned)level);
}

static void expect_backlight(int level, const char *what)
{
    int got = read_int_file(T_BACKLIGHT);
    if (got != level) {
        printf("FAIL: %s: backlight %d, expected %d\n", what, got, level);
        exit(1);
    }
}

static void set_guest_power(const char *state)
{
    write_text_file(T_GUEST_POWER, state);
}

static int guest_power_has(const char *needle)
{
    char buf[128] = {0};
    int fd = open(T_GUEST_POWER, O_RDONLY);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    return n > 0 && strstr(buf, needle) != NULL;
}

static size_t drain_guest(char *out, size_t max)
{
    size_t used = 0;
    for (;;) {
        ssize_t n = read(g_in[0], out + used, max - 1 - used);
        if (n > 0) {
            used += (size_t)n;
            if (used >= max - 1)
                break;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            break;
        break;
    }
    out[used] = 0;
    return used;
}

static void expect_guest(const char *expected, size_t len, const char *what)
{
    char buf[256];
    size_t n = drain_guest(buf, sizeof buf);
    if (n != len || (len && memcmp(buf, expected, len) != 0)) {
        printf("FAIL: %s: guest got %zu bytes [", what, n);
        for (size_t i = 0; i < n; i++)
            printf("%02x ", (unsigned char)buf[i]);
        printf("], expected %zu bytes [", len);
        for (size_t i = 0; i < len; i++)
            printf("%02x ", (unsigned char)expected[i]);
        printf("]\n");
        exit(1);
    }
}

static void expect_guest_empty(const char *what)
{
    expect_guest("", 0, what);
}

static void expect_guest_has(char c, const char *what)
{
    char buf[256];
    size_t n = drain_guest(buf, sizeof buf);
    if (!memchr(buf, c, n)) {
        printf("FAIL: %s: guest got %zu bytes without '%c'\n", what, n, c);
        exit(1);
    }
}

static void send_key(int code, int value)
{
    struct input_event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = EV_KEY;
    ev.code = (unsigned short)code;
    ev.value = value;
    handle_event(&g_rt, &ev);
}

static void *wheel_controller_thread(void *arg)
{
    (void)arg;
    unsigned char buf[64];
    size_t len = 0;
    for (;;) {
        ssize_t n = read(g_wheel_sv[1], buf + len, sizeof buf - len);
        if (n <= 0)
            break;
        len += (size_t)n;
        size_t i = 0;
        while (i < len) {
            if (buf[i] == 0) {
                unsigned char frame[9] = { 0xaa, 0x55, 0, 0, 0, 0, 0, 0, 0 };
                int mask = g_wheel_mask;
                frame[7] = (unsigned char)(mask & 0xff);
                frame[8] = (unsigned char)((mask >> 8) & 0xff);
                if (write(g_wheel_sv[1], frame, sizeof frame) != (ssize_t)sizeof frame)
                    return NULL;
                i += 1;
            } else if (buf[i] == 5) {
                if (i + 1 >= len)
                    break;       /* wait for the mode byte */
                if (buf[i + 1] == 2)
                    g_wheel_mode_writes++;
                i += 2;          /* test-mode write: no response */
            } else {
                i += 1;
            }
        }
        if (i > 0) {
            memmove(buf, buf + i, len - i);
            len -= i;
        }
    }
    return NULL;
}

static void pad_enable(void)
{
    wheel_pad_on = 1;
    wheel_pad.fd = g_wheel_sv[0];
    wheel_pad_live = 1;
    wheel_pad_live_ms = g_fake_ms;
    g_wheel_mask = 0;
    advance_ms(100);
    wheel_pad_poll(&g_rt);
    {
        char tmp[256];
        drain_guest(tmp, sizeof tmp);
    }
    iwp_prepare(&wheel_follow);
    wheel_pad_live = 1;
    wheel_pad_live_ms = g_fake_ms;
}

static void pad_touch(int mask)
{
    g_wheel_mask = mask;
    advance_ms(10);
    wheel_pad_poll(&g_rt);
}

static void pad_lift(void)
{
    g_wheel_mask = 0;
    advance_ms(100);
    wheel_pad_poll(&g_rt);
}

static void reset_state(void)
{
    char tmp[256];
    unlink(T_GUEST_HOLD);
    memset(&hal, 0, sizeof hal);
    hal.guest_level = 0;
    hal.last_level = 32;
    hal.route_dirty = 0;
    hal.volume_dirty = 0;
    radio.pid = 0;
    radio.requested = 0;
    memset(&radio.chord, 0, sizeof radio.chord);
    game.requested = 0;
    wheel_pad_on = 0;
    wheel_pad_live = 0;
    wheel_pad_live_ms = 0;
    wheel_touch = 0;
    wheel_pad_last_ms = 0;
    swallow_wake_release = 0;
    swallow_wake_code = 0;
    hal_last_power_ms = -1000000;
    hal_input_ms = 0;
    g_last_input_s = 0;
    g_key_synthetic = 0;
    g_rt.started = 1;
    g_rt.frame_seen = 1;
    g_rt.visible_seen = 1;
    g_rt.first_frame_at = time(NULL) - 10;
    route_retries = 0;
    route_retry_at_ms = 0;
    route_fallback_pin = 0;
    hal_route_sent = hal_route_now();
    iwp_prepare(&wheel_follow);
    set_guest_power("active\n");
    set_backlight(0);
    drain_guest(tmp, sizeof tmp);
}

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: not so: %s\n", what);
        exit(1);
    }
}

/* The runner sends one picture, all of it in one colour. */
static void guest_draws(struct panel *panel, struct surface *surface, uint16_t colour)
{
    static uint16_t row[320];
    uint32_t head[FRAME_HEADER / 4] = { FRAME_MAGIC, 320u | 240u << 16 };
    FILE *f = tmpfile();
    for (int x = 0; x < 320; x++)
        row[x] = colour;
    if (!f || fwrite(head, 1, sizeof head, f) != sizeof head) {
        printf("FAIL: no picture file\n");
        exit(2);
    }
    for (int y = 0; y < 240; y++)
        fwrite(row, sizeof row, 1, f);
    fflush(f);
    lseek(fileno(f), 0, SEEK_SET);
    g_rt.fifo_fd = fileno(f);
    if (fifo_message(panel, surface, &g_rt) != 1) {
        printf("FAIL: the picture was not taken\n");
        exit(1);
    }
    g_rt.fifo_fd = -1;
    fclose(f);
}

/* ---- tests ---- */

/* An iPod draws its lock screen's clock after its light went off. That picture,
 * not the one from before, has to be on the panel when the light comes back. */
static void test_dark_picture_shown_with_the_light(void)
{
    static uint32_t pixels[480 * 360];
    static struct surface surface;
    struct panel panel = { .fd = -1, .headless = 1, .pixels = pixels, .width = 480, .height = 360, .stride = 480 * 4 };
    const uint32_t *middle = &pixels[180 * 480 + 240];
    int upscale = g_guest_upscale;

    reset_state();
    g_guest_upscale = 0;
    g_pixel = middle;
    guest_draws(&panel, &surface, 0xf800);
    expect((*middle & 0xffffff) == 0xff0000, "a lit screen shows the picture at once");

    /* Locked, the light goes off, then the clock is drawn, and drawn again. */
    hal.held = 1;
    guest_hold_write(1);
    hal.guest_lit = 1;
    hal_event(FRAMEOUT_EVENT_BACKLIGHT, 0);
    guest_draws(&panel, &surface, 0x07e0);
    guest_draws(&panel, &surface, 0x001f);
    expect((*middle & 0xffffff) == 0xff0000, "nothing is scaled while the light is off");

    send_key(KEY_ENTER, 1);
    hal_poll(&g_rt);
    expect(read_int_file(T_BACKLIGHT) > 0, "a press lights a locked screen");
    expect((g_pixel_when_lit & 0xffffff) == 0x0000ff, "the newest picture is there before the light");
    send_key(KEY_ENTER, 0);
    expect_guest_empty("a locked press stays out of the iPod");

    /* Iridium's own page takes the screen: the iPod's picture must not return. */
    advance_ms(60000);
    hal_poll(&g_rt);
    guest_draws(&panel, &surface, 0x07e0);
    memset(ui_back, 0, sizeof ui_back);
    panel_present_ui(&panel);
    backlight_write(32);
    expect((*middle & 0xffffff) == 0, "a page of Iridium's stays when the light comes on");

    g_pixel = NULL;
    g_guest_upscale = upscale;
    reset_state();
    printf("PASS: the picture drawn in the dark is lit\n");
}

/* An iPod that restarts itself, after an update for example, has turned its light
 * off. The start screen has to be lit at once: files may be copied behind it. */
static void test_restart_screen_is_lit(void)
{
    static uint32_t pixels[480 * 360], start[480 * 360];
    struct panel panel = { .fd = -1, .headless = 1, .pixels = pixels, .width = 480, .height = 360, .stride = 480 * 4 };
    char err[160];

    reset_state();
    hal.dark = 1;
    set_backlight(0);
    setenv("PODIUM_RUNNER", "/nonexistent/runner", 1);
    g_pixel = &pixels[340 * 480 + 240];
    g_pixel_when_lit = 0;
    guest_start(&g_rt, &panel, "Restarting");
    expect_backlight(32, "the start screen of an iPod that restarted itself");
    expect(g_pixel_when_lit != 0, "the start screen is drawn before the light comes on");
    g_pixel = NULL;
    unsetenv("PODIUM_RUNNER");

    /* A step that says how far it is gets a page, and the start screen returns
     * after it. One that has nothing to do changes nothing. */
    splash_render(&panel, "Restarting");
    memcpy(start, pixels, sizeof start);
    expect(run_progress_cmd(&panel, "Rockbox", "test", "true", "", err, sizeof err) == 1, "a quick step works");
    expect(!memcmp(start, pixels, sizeof start), "a quick step shows no page");
    last_screen.valid = 0;
    run_progress_cmd(&panel, "Rockbox", "test", "echo '@progress 40 Copying'; sleep 0.3", "", err, sizeof err);
    expect(memcmp(start, pixels, sizeof start) != 0, "a step with news shows its page");
    splash_render(&panel, "Restarting");
    expect(run_progress_cmd(&panel, "Rockbox", "test", "echo '@progress 40 Copying'; sleep 0.3; echo no; exit 1", "",
                            err, sizeof err) == 0 && !strcmp(err, "no"), "a failed step gives its reason");
    expect(!memcmp(start, pixels, sizeof start), "the start screen comes back after the page");
    last_screen.valid = 0;
    printf("PASS: the start screen is lit, and long steps show a page\n");
}

static void set_power_quick_menu(int on)
{
    write_text_file(T_POWER_QUICK_MENU, on ? "1\n" : "0\n");
    advance_ms(600);
}

static void test_power_only_toggles_hold(void)
{
    set_power_quick_menu(0);
    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);

    send_key(KEY_POWER, 1);
    expect_guest("L", 1, "power locks and sends only L");
    if (read_int_file(T_GUEST_HOLD) != 1) {
        printf("FAIL: power lock did not publish guest-hold 1\n");
        exit(1);
    }
    if (!hal.held || hal.dark || hal.wake_until_ms != 0) {
        printf("FAIL: power lock changed panel state: held=%d dark=%d wake=%lld\n",
               hal.held, hal.dark, hal.wake_until_ms);
        exit(1);
    }
    expect_backlight(20, "power lock leaves backlight unchanged");
    send_key(KEY_POWER, 0);
    expect_guest_empty("power release sends nothing");

    advance_ms(400);
    send_key(KEY_POWER, 1);
    expect_guest("U", 1, "power unlocks and sends only U");
    if (read_int_file(T_GUEST_HOLD) != 0) {
        printf("FAIL: power unlock did not publish guest-hold 0\n");
        exit(1);
    }
    if (hal.held || hal.dark || hal.wake_until_ms != 0) {
        printf("FAIL: power unlock changed panel state: held=%d dark=%d wake=%lld\n",
               hal.held, hal.dark, hal.wake_until_ms);
        exit(1);
    }
    expect_backlight(20, "power unlock leaves backlight unchanged");

    /* Dark + locked: Power only wakes the panel and keeps hold on. The next
     * press, now lit, unlocks and sends U. */
    reset_state();
    hal.held = 1;
    hal.dark = 1;
    hal.last_level = 20;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);
    advance_ms(400);
    long long t0 = g_fake_ms;
    send_key(KEY_POWER, 1);
    expect_guest_empty("dark locked power wakes without guest input");
    if (!hal.held || hal.dark || hal.wake_until_ms != t0 + 3000) {
        printf("FAIL: dark locked power wake held=%d dark=%d wake=%lld expected %lld\n",
               hal.held, hal.dark, hal.wake_until_ms, t0 + 3000);
        exit(1);
    }
    expect_backlight(0, "dark locked power applies light on poll");
    hal_poll(&g_rt);
    expect_backlight(20, "dark locked power lights last brightness");
    send_key(KEY_POWER, 0);
    expect_guest_empty("power wake release sends nothing");

    advance_ms(400);
    send_key(KEY_POWER, 1);
    expect_guest("U", 1, "next lit power unlocks and sends U");
    if (hal.held || read_int_file(T_GUEST_HOLD) != 0) {
        printf("FAIL: lit power after wake did not unlock\n");
        exit(1);
    }
    send_key(KEY_POWER, 0);
    expect_guest_empty("power unlock release sends nothing");

    /* Dark + unlocked: Power wakes the panel, keeps hold off and sends the
     * non-destructive touch wake 'T' to the guest. */
    reset_state();
    hal.held = 0;
    hal.dark = 1;
    hal.last_level = 20;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);
    advance_ms(400);
    t0 = g_fake_ms;
    send_key(KEY_POWER, 1);
    expect_guest("T", 1, "dark unlocked power wakes guest touch without toggling hold");
    if (hal.held || hal.dark || hal.wake_until_ms != t0 + 3000) {
        printf("FAIL: dark unlocked power held=%d dark=%d wake=%lld\n",
               hal.held, hal.dark, hal.wake_until_ms);
        exit(1);
    }
    expect_backlight(0, "dark unlocked power applies light on poll");
    hal_poll(&g_rt);
    expect_backlight(20, "dark unlocked power lights last brightness");
    send_key(KEY_POWER, 0);
    expect_guest_empty("dark unlocked power release sends nothing");
    printf("PASS: power hold and wake policy\n");
}

static void test_locked_dark_button_wake(void)
{
    reset_state();
    hal.held = 1;
    hal.dark = 1;
    hal.guest_level = 0;
    hal.last_level = 17;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);
    long long t0 = g_fake_ms;

    send_key(KEY_ENTER, 1);
    expect_guest_empty("locked wake press is swallowed");
    if (hal.dark || hal.wake_until_ms != t0 + 3000) {
        printf("FAIL: locked wake state dark=%d wake=%lld expected %lld\n",
               hal.dark, hal.wake_until_ms, t0 + 3000);
        exit(1);
    }
    /* The wake is applied on the first hal_poll, with no settle delay. */
    hal_poll(&g_rt);
    expect_backlight(17, "locked wake uses last nonzero brightness");
    expect_guest_empty("locked wake poll sends nothing");

    send_key(KEY_ENTER, 2);
    expect_guest_empty("locked wake repeat is swallowed");
    send_key(KEY_ENTER, 0);
    expect_guest_empty("locked wake release is swallowed");

    advance_ms(2999);
    hal_poll(&g_rt);
    expect_backlight(17, "locked wake stays lit before timeout");
    if (hal.dark) {
        printf("FAIL: locked wake darkened early\n");
        exit(1);
    }

    advance_ms(1);
    hal_poll(&g_rt);
    expect_backlight(0, "locked wake darkens on guest timeout");
    if (!hal.dark) {
        printf("FAIL: locked wake did not darken at timeout\n");
        exit(1);
    }

    /* A later press views the screensaver again. */
    advance_ms(1000);
    long long t1 = g_fake_ms;
    send_key(KEY_ENTER, 1);
    expect_guest_empty("second locked wake press is swallowed");
    hal_poll(&g_rt);
    expect_backlight(17, "second locked wake lights again");
    if (hal.dark || hal.wake_until_ms != t1 + 3000) {
        printf("FAIL: second locked wake state dark=%d wake=%lld expected %lld\n",
               hal.dark, hal.wake_until_ms, t1 + 3000);
        exit(1);
    }
    send_key(KEY_ENTER, 0);
    expect_guest_empty("second locked wake release is swallowed");

    /* No learned timeout: 5 s fallback. */
    reset_state();
    hal.held = 1;
    hal.dark = 1;
    hal.last_level = 9;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 0;
    set_backlight(0);
    long long t2 = g_fake_ms;
    send_key(KEY_ENTER, 1);          /* locked: Select wakes; other keys stay dark */
    expect_guest_empty("fallback wake press is swallowed");
    hal_poll(&g_rt);
    expect_backlight(9, "fallback wake uses last brightness");
    if (hal.wake_until_ms != t2 + 5000) {
        printf("FAIL: fallback wake %lld expected %lld\n",
               hal.wake_until_ms, t2 + 5000);
        exit(1);
    }
    send_key(KEY_ENTER, 0);
    expect_guest_empty("fallback wake release is swallowed");
    advance_ms(4999);
    hal_poll(&g_rt);
    expect_backlight(9, "fallback wake stays lit before 5 s");
    advance_ms(1);
    hal_poll(&g_rt);
    expect_backlight(0, "fallback wake darkens at 5 s");
    printf("PASS: locked dark button wake\n");
}

static void test_locked_dark_wheel_wakes_and_swallows(void)
{
    /* A locked guest ignores the wheel, and a locked wheel touch does not
     * wake the dark panel either (d28a9c90); no input reaches the guest. */
    reset_state();
    hal.held = 1;
    hal.dark = 1;
    hal.last_level = 17;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);

    send_key(KEY_DOWN, 1);
    expect_guest_empty("locked dark step wheel is swallowed");
    if (!hal.held || !hal.dark || hal.wake_until_ms != 0) {
        printf("FAIL: locked dark step wheel changed wake state held=%d dark=%d wake=%lld\n",
               hal.held, hal.dark, hal.wake_until_ms);
        exit(1);
    }
    hal_poll(&g_rt);
    expect_backlight(0, "locked dark step wheel stays dark");
    send_key(KEY_DOWN, 0);
    expect_guest_empty("locked dark step wheel release is swallowed");

    /* Pad touch stays dark too while hold is on. */
    reset_state();
    hal.held = 1;
    hal.dark = 1;
    hal.last_level = 17;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);
    pad_enable();
    pad_touch(1 << 4);
    expect_guest_empty("locked dark pad touch is swallowed");
    if (!hal.held || !hal.dark || hal.wake_until_ms != 0) {
        printf("FAIL: locked dark pad touch changed wake state held=%d dark=%d wake=%lld\n",
               hal.held, hal.dark, hal.wake_until_ms);
        exit(1);
    }
    hal_poll(&g_rt);
    expect_backlight(0, "locked dark pad touch stays dark");
    pad_lift();
    expect_guest_empty("locked dark pad lift is swallowed");

    /* Select still wakes a locked dark panel for a glance; hold stays on. */
    send_key(KEY_ENTER, 1);
    expect_guest_empty("locked dark Select wake is swallowed");
    if (!hal.held || hal.dark) {
        printf("FAIL: locked dark Select did not wake held=%d dark=%d\n", hal.held, hal.dark);
        exit(1);
    }
    hal_poll(&g_rt);
    expect_backlight(17, "locked dark Select lights last level");
    send_key(KEY_ENTER, 0);
    expect_guest_empty("locked dark Select release is swallowed");
    printf("PASS: locked dark wheel stays dark and swallowed\n");
}

static void test_wheel_one_packet_per_change(void)
{
    /* One physical pad change produces exactly one @ packet; a large jump
     * must not queue catch-up packets on later polls. */
    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);
    pad_enable();

    for (int i = 0; i < 2; i++) {
        int mask = i == 0 ? (1 << 4) : (1 << 6);
        g_wheel_mask = mask;
        advance_ms(10);
        wheel_pad_poll(&g_rt);
        char buf[32];
        size_t n = drain_guest(buf, sizeof buf);
        size_t want = i == 0 ? 4 : 3;   /* touch-down also sends & once */
        if (n != want || buf[0] != (i == 0 ? '&' : '@') ||
            buf[want - 3] != '@') {
            printf("FAIL: wheel move %d sent %zu bytes [%.*s], expected one @ packet\n",
                   i, n, (int)n, buf);
            exit(1);
        }
        advance_ms(4);
        wheel_pad_poll(&g_rt);
        expect_guest_empty("wheel move does not catch up on next poll");
    }
    pad_lift();
    expect_guest("&", 1, "pad lift sends one release");
    printf("PASS: wheel one packet per pad change\n");
}

static void test_unlocked_wake_and_delivery(void)
{
    reset_state();
    hal.held = 0;
    hal.dark = 1;
    hal.last_level = 17;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);

    send_key(KEY_ENTER, 1);
    expect_guest("\n", 1, "unlocked dark button reaches guest immediately");
    if (hal.dark || hal.wake_until_ms == 0) {
        printf("FAIL: unlocked dark button did not mark wake\n");
        exit(1);
    }
    hal_poll(&g_rt);
    expect_backlight(17, "unlocked dark button wakes panel on first poll");
    send_key(KEY_ENTER, 0);
    expect_guest("\0", 1, "unlocked button release reaches guest");

    /* Step-key wheel while unlocked and dark. */
    reset_state();
    hal.held = 0;
    hal.dark = 1;
    hal.last_level = 17;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);
    send_key(KEY_DOWN, 1);
    expect_guest("e", 1, "unlocked dark step wheel reaches guest immediately");
    if (hal.dark || hal.wake_until_ms == 0) {
        printf("FAIL: unlocked dark step wheel did not mark wake\n");
        exit(1);
    }
    hal_poll(&g_rt);
    expect_backlight(17, "unlocked dark step wheel wakes panel");
    send_key(KEY_DOWN, 0);
    expect_guest_empty("step wheel release sends nothing");

    /* Pad wheel while unlocked and dark. */
    reset_state();
    hal.held = 0;
    hal.dark = 1;
    hal.last_level = 17;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);
    pad_enable();
    pad_touch(1 << 4);
    expect_guest_has('@', "unlocked dark pad touch reaches guest immediately");
    if (hal.dark || hal.wake_until_ms == 0) {
        printf("FAIL: unlocked dark pad touch did not mark wake\n");
        exit(1);
    }
    hal_poll(&g_rt);
    expect_backlight(17, "unlocked dark pad touch wakes panel");
    pad_lift();
    expect_guest_has('&', "unlocked pad lift reaches guest");
    printf("PASS: unlocked wake and delivery\n");
}

static void test_hold_blocks_lit_input(void)
{
    /* held=1, dark=0: all guest input is swallowed; the panel is untouched. */
    reset_state();
    hal.held = 1;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);

    send_key(KEY_ENTER, 1);
    expect_guest_empty("held lit button is swallowed");
    send_key(KEY_ENTER, 2);
    expect_guest_empty("held lit button repeat is swallowed");
    send_key(KEY_ENTER, 0);
    expect_guest_empty("held lit button release is swallowed");
    send_key(KEY_BACK, 1);
    expect_guest_empty("held lit menu is swallowed");
    send_key(KEY_BACK, 0);
    expect_guest_empty("held lit menu release is swallowed");
    send_key(KEY_VOLUMEUP, 1);
    expect_guest_empty("held lit volume is swallowed");
    send_key(KEY_VOLUMEUP, 0);
    expect_guest_empty("held lit volume release is swallowed");
    send_key(KEY_DOWN, 1);
    expect_guest_empty("held lit step wheel is swallowed");
    send_key(KEY_DOWN, 0);
    expect_guest_empty("held lit step wheel release is swallowed");
    expect_backlight(20, "held lit input leaves backlight unchanged");
    if (hal.dark || hal.wake_until_ms != 0 || hal.wake_pending) {
        printf("FAIL: held lit input changed panel state\n");
        exit(1);
    }

    pad_enable();
    pad_touch(1 << 4);
    expect_guest_empty("held lit pad touch is swallowed");
    pad_lift();
    expect_guest_empty("held lit pad lift is swallowed");
    expect_backlight(20, "held lit pad touch leaves backlight unchanged");

    /* held=0, dark=0: input flows through untouched. */
    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);
    send_key(KEY_ENTER, 1);
    expect_guest("\n", 1, "unlocked lit button reaches guest");
    send_key(KEY_ENTER, 0);
    expect_guest("\0", 1, "unlocked lit button release reaches guest");
    send_key(KEY_UP, 1);
    expect_guest("q", 1, "unlocked lit step wheel reaches guest");
    send_key(KEY_UP, 0);
    expect_guest_empty("unlocked lit step wheel release sends nothing");
    expect_backlight(20, "unlocked lit input leaves backlight unchanged");
    printf("PASS: hold blocks lit input\n");
}

static void test_guest_hold_sync(void)
{
    /* The runner's exported hold blocks input here too, lit or dark. */
    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);
    write_text_file(T_GUEST_HOLD, "1\n");
    hal_poll(&g_rt);
    if (!hal.held || hal.dark || hal.wake_until_ms != 0 || hal.wake_pending) {
        printf("FAIL: guest hold sync state held=%d dark=%d wake=%lld pending=%d\n",
               hal.held, hal.dark, hal.wake_until_ms, hal.wake_pending);
        exit(1);
    }
    expect_backlight(20, "guest hold on leaves lit panel unchanged");
    send_key(KEY_ENTER, 1);
    expect_guest_empty("guest hold on blocks input");
    send_key(KEY_ENTER, 0);
    expect_guest_empty("guest hold on blocks release");

    /* Releasing hold in the runner wakes a dark panel and input resumes. */
    reset_state();
    hal.held = 1;
    hal.dark = 1;
    hal.last_level = 17;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);
    write_text_file(T_GUEST_HOLD, "0\n");
    hal_poll(&g_rt);
    expect_backlight(17, "guest hold off wakes dark panel");
    if (hal.held || hal.dark || hal.wake_until_ms != g_fake_ms + 3000) {
        printf("FAIL: guest hold off state held=%d dark=%d wake=%lld expected %lld\n",
               hal.held, hal.dark, hal.wake_until_ms, g_fake_ms + 3000);
        exit(1);
    }
    send_key(KEY_ENTER, 1);
    expect_guest("\n", 1, "input resumes after guest hold off");
    send_key(KEY_ENTER, 0);
    expect_guest("\0", 1, "release resumes after guest hold off");
    printf("PASS: guest hold sync\n");
}

static void test_stale_guest_power_and_immediate_level(void)
{
    reset_state();
    hal.held = 0;
    hal.dark = 1;
    hal.last_level = 17;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);
    set_guest_power("screen-off-playing\n");

    long long t0 = g_fake_ms;
    send_key(KEY_ENTER, 1);
    expect_guest("\n", 1, "unlocked dark button reaches guest");
    hal_poll(&g_rt);
    expect_backlight(17, "host wake lights panel despite stale guest-power");
    if (hal.dark) {
        printf("FAIL: stale guest-power darkened host wake\n");
        exit(1);
    }
    send_key(KEY_ENTER, 0);
    expect_guest("\0", 1, "unlocked button release reaches guest");

    /* Guest rising level applies immediately, with no settle delay. */
    advance_ms(100);
    hal_event(FRAMEOUT_EVENT_BACKLIGHT, 23);
    expect_backlight(23, "rising guest level applies immediately");
    if (hal.dark || hal.wake_until_ms != 0 || hal.guest_level != 23 ||
        hal.last_level != 23 || hal.guest_lit_at_ms != t0 + 100) {
        printf("FAIL: rising level state dark=%d wake=%lld level=%u last=%u lit_at=%lld\n",
               hal.dark, hal.wake_until_ms, hal.guest_level, hal.last_level,
               hal.guest_lit_at_ms);
        exit(1);
    }

    /* Stale guest-power cannot darken the just-lit panel inside the grace. */
    advance_ms(100);
    hal_poll(&g_rt);
    expect_backlight(23, "stale guest-power does not darken just-lit panel");
    if (hal.dark) {
        printf("FAIL: stale guest-power darkened just-lit panel\n");
        exit(1);
    }

    /* After the grace, the stale state is still honoured. */
    advance_ms(GUEST_POWER_GRACE_MS);
    hal_poll(&g_rt);
    expect_backlight(0, "stale guest-power darkens after grace");
    if (!hal.dark) {
        printf("FAIL: guest-power fallback did not darken after grace\n");
        exit(1);
    }

    /* Guest 0 during a host wake window is remembered, not obeyed at once. */
    reset_state();
    hal.held = 0;
    hal.dark = 1;
    hal.last_level = 17;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);
    send_key(KEY_ENTER, 1);
    expect_guest("\n", 1, "wake button reaches guest");
    hal_poll(&g_rt);
    expect_backlight(17, "wake lights panel");
    hal_event(FRAMEOUT_EVENT_BACKLIGHT, 0);
    if (hal.dark || hal.guest_level != 0) {
        printf("FAIL: guest 0 during wake window was not remembered\n");
        exit(1);
    }
    expect_backlight(17, "guest 0 during wake window leaves panel lit");
    advance_ms(3000);
    hal_poll(&g_rt);
    expect_backlight(0, "remembered guest 0 applies at wake expiry");
    if (!hal.dark) {
        printf("FAIL: remembered guest 0 did not darken at expiry\n");
        exit(1);
    }
    printf("PASS: stale guest-power and immediate level\n");
}

static void test_startup_hold_and_quick_menu(void)
{
    /* The previous guest left "screen off" in the shared guest-power file.
     * Starting a new guest must keep its boot screen lit: the stale state is
     * applied only after this guest has lit the panel and the grace passed. */
    reset_state();
    unlink(T_LEVEL);                 /* no stored brightness: boot at full */
    unlink(T_TIMEOUT);
    set_guest_power("screen-off-playing\n");
    hal_hold_reset();
    if (hal.dark || hal.held || hal.guest_lit_at_ms != 0) {
        printf("FAIL: guest start state dark=%d held=%d lit_at=%lld\n",
               hal.dark, hal.held, hal.guest_lit_at_ms);
        exit(1);
    }
    if (!guest_power_has("booting")) {
        printf("FAIL: guest start did not replace stale guest-power\n");
        exit(1);
    }
    expect_backlight(32, "guest start lights the boot screen");
    /* Even if an export claiming screen-off arrives before the new guest
     * lights the panel, the boot screen stays lit. */
    set_guest_power("screen-off-playing\n");
    advance_ms(500);
    hal_poll(&g_rt);
    expect_backlight(32, "stale guest-power does not darken the boot screen");
    if (hal.dark) {
        printf("FAIL: stale guest-power darkened the boot screen\n");
        exit(1);
    }
    /* Once the guest has lit and gone quiet, the runner's screen-off state
     * still applies after the grace. */
    advance_ms(100);
    hal_event(FRAMEOUT_EVENT_BACKLIGHT, 20);
    if (hal.dark || hal.guest_lit_at_ms == 0) {
        printf("FAIL: guest light was not recorded dark=%d lit_at=%lld\n",
               hal.dark, hal.guest_lit_at_ms);
        exit(1);
    }
    advance_ms(GUEST_POWER_GRACE_MS);
    hal_poll(&g_rt);
    expect_backlight(0, "guest-power screen-off applies after the guest lit");
    if (!hal.dark) {
        printf("FAIL: guest-power screen-off did not apply after grace\n");
        exit(1);
    }

    /* Power during startup must not turn hold on: the guest is still booting
     * and has presented no frame. An unlock still works. */
    reset_state();
    set_guest_power("active\n");
    set_backlight(20);
    hal.held = 0;
    hal.dark = 0;
    hal.guest_lit = 1;
    hal.guest_level = 20;
    g_rt.started = 1;
    g_rt.frame_seen = 0;
    g_rt.visible_seen = 0;
    advance_ms(400);
    send_key(KEY_POWER, 1);
    send_key(KEY_POWER, 0);
    expect_guest_empty("Power during startup is ignored");
    if (hal.held || read_int_file(T_GUEST_HOLD) == 1) {
        printf("FAIL: Power during startup locked the guest\n");
        exit(1);
    }
    expect_backlight(20, "Power during startup leaves backlight unchanged");

    /* A hidden black frame sets frame_seen but not visible_seen; Power must
     * still be ignored until the guest has shown something. */
    g_rt.started = 1;
    g_rt.frame_seen = 1;
    g_rt.visible_seen = 0;
    advance_ms(400);
    send_key(KEY_POWER, 1);
    send_key(KEY_POWER, 0);
    expect_guest_empty("Power after a hidden black frame is ignored");
    if (hal.held) {
        printf("FAIL: Power after a hidden black frame locked the screen\n");
        exit(1);
    }

    /* With no started guest (status/error screen), Power must not turn hold
     * on either: the host must not lock the owner out of that screen. */
    g_rt.started = 0;
    g_rt.frame_seen = 0;
    g_rt.visible_seen = 0;
    advance_ms(400);
    send_key(KEY_POWER, 1);
    send_key(KEY_POWER, 0);
    expect_guest_empty("Power with no running guest is ignored");
    if (hal.held) {
        printf("FAIL: Power with no running guest locked the screen\n");
        exit(1);
    }

    /* A guest that stopped after drawing leaves visible_seen set. With no
     * runner it does not own the panel: Power must not lock, and a Menu hold
     * must not leave the screen (the Quick Menu's Shut down iPod does). */
    reset_state();
    set_guest_power("active\n");
    set_backlight(20);
    hal.held = 0;
    hal.dark = 0;
    hal.guest_lit = 1;
    g_rt.started = 0;
    g_rt.frame_seen = 1;
    g_rt.visible_seen = 1;
    advance_ms(400);
    send_key(KEY_POWER, 1);
    send_key(KEY_POWER, 0);
    expect_guest_empty("Power with a stopped guest is ignored");
    if (hal.held || read_int_file(T_GUEST_HOLD) == 1) {
        printf("FAIL: Power with a stopped guest locked the screen\n");
        exit(1);
    }
    {
        int saved_in_fd = g_rt.in_fd;
        g_rt.in_fd = -1;            /* the runner pipe is closed on a stop screen */
        send_key(KEY_BACK, 1);
        expect_guest_empty("Menu with no runner sends nothing");
        advance_ms(60000);
        send_key(KEY_ENTER, 1);
        send_key(KEY_ENTER, 0);
        send_key(KEY_BACK, 0);
        expect_guest_empty("Menu chord with no runner sends nothing");
        if (radio.requested != 1) {
            printf("FAIL: Menu+Select on a stopped screen did not open the Quick Menu\n");
            exit(1);
        }
        radio.requested = 0;
        g_rt.in_fd = saved_in_fd;
    }

    /* After the first visible guest frame, Power toggles hold again. */
    g_rt.started = 1;
    g_rt.frame_seen = 1;
    g_rt.visible_seen = 1;
    advance_ms(400);
    send_key(KEY_POWER, 1);
    expect_guest("L", 1, "Power locks after the first visible guest frame");
    if (!hal.held || read_int_file(T_GUEST_HOLD) != 1) {
        printf("FAIL: Power after first visible frame did not lock\n");
        exit(1);
    }
    send_key(KEY_POWER, 0);
    expect_guest_empty("Power release sends nothing");
    advance_ms(400);
    send_key(KEY_POWER, 1);
    expect_guest("U", 1, "Power unlocks after the first visible guest frame");
    if (hal.held || read_int_file(T_GUEST_HOLD) != 0) {
        printf("FAIL: Power after first visible frame did not unlock\n");
        exit(1);
    }
    send_key(KEY_POWER, 0);

    /* Menu holds during boot belong to the guest: no host leave. */
    reset_state();
    set_guest_power("active\n");
    set_backlight(20);
    hal.held = 0;
    hal.dark = 0;
    hal.guest_lit = 1;
    g_rt.started = 1;
    g_rt.frame_seen = 0;
    g_rt.visible_seen = 0;
    send_key(KEY_BACK, 1);
    expect_guest("M", 1, "Menu press reaches the guest during boot");
    advance_ms(5000);
    send_key(KEY_BACK, 0);
    expect_guest("m", 1, "Menu release reaches the guest during boot");
    if (radio.requested || stop_requested || hal.held) {
        printf("FAIL: boot Menu hold started a host action\n");
        exit(1);
    }

    /* Menu + Select opens the Quick Menu once and releases the keys the guest
     * saw; later releases are swallowed so the guest is not left with a stuck
     * key. Left + Right alone stays guest navigation. */
    reset_state();
    set_guest_power("active\n");
    g_rt.visible_seen = 1;
    send_key(KEY_BACK, 1);
    expect_guest("M", 1, "Menu reaches a running guest");
    send_key(KEY_ENTER, 1);
    expect_guest("m\0bfp", 5, "Menu+Select opens the Quick Menu and releases the chord");
    if (radio.requested != 1) {
        printf("FAIL: Menu+Select did not request the Quick Menu\n");
        exit(1);
    }
    radio.requested = 0;
    send_key(KEY_ENTER, 0);
    send_key(KEY_BACK, 0);
    expect_guest_empty("chord releases after Menu+Select send nothing");
    reset_state();
    set_guest_power("active\n");
    g_rt.visible_seen = 1;
    send_key(KEY_LEFT, 1);
    expect_guest("B", 1, "Left reaches a running guest");
    send_key(KEY_RIGHT, 1);
    expect_guest("F", 1, "Right reaches a running guest");
    if (radio.requested != 0) {
        printf("FAIL: Left+Right alone opened the Quick Menu\n");
        exit(1);
    }
    send_key(KEY_LEFT, 0);
    send_key(KEY_RIGHT, 0);
    expect_guest("bf", 2, "Left/Right releases reach a running guest");
    printf("PASS: startup hold and Quick Menu\n");
}

static void test_power_quick_menu_default(void)
{
    set_power_quick_menu(1);
    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    g_rt.started = 1;
    g_rt.frame_seen = 1;
    g_rt.visible_seen = 1;
    set_backlight(20);
    power_hold.down = 0;
    power_hold.acted = 0;

    /* Short tap acts on release, not press. */
    send_key(KEY_POWER, 1);
    expect_guest_empty("power-quick-menu short press waits for release");
    advance_ms(200);
    send_key(KEY_POWER, 0);
    expect_guest("L", 1, "power-quick-menu short tap locks on release");
    if (!hal.held || read_int_file(T_GUEST_HOLD) != 1) {
        printf("FAIL: power-quick-menu short tap did not lock\n");
        exit(1);
    }

    /* Hold >= 500 ms while locked opens Quick Menu (with by_power_hold=1 so
     * Unlock row is reachable), without sending L/U. */
    advance_ms(400);
    send_key(KEY_POWER, 1);
    advance_ms(600);
    power_hold_poll(&g_rt, &(struct panel){0}, NULL);
    if (radio.requested != 1 || !radio.by_power_hold || !hal.held) {
        printf("FAIL: hold power 0.5s while locked did not open Quick Menu (req=%d by_pw=%d held=%d)\n",
               radio.requested, radio.by_power_hold, hal.held);
        exit(1);
    }
    radio.requested = 0;
    radio.by_power_hold = 0;
    send_key(KEY_POWER, 0);
    expect_guest_empty("hold power locked release sends nothing");

    /* Unlock on release, then hold >= 500 ms opens Quick Menu without sending L/U. */
    advance_ms(400);
    send_key(KEY_POWER, 1);
    send_key(KEY_POWER, 0);
    expect_guest("U", 1, "power-quick-menu second short tap unlocks on release");

    advance_ms(400);
    send_key(KEY_POWER, 1);
    advance_ms(600);
    power_hold_poll(&g_rt, &(struct panel){0}, NULL);
    if (radio.requested != 1 || hal.held) {
        printf("FAIL: hold power 0.5s did not open Quick Menu (req=%d held=%d)\n",
               radio.requested, hal.held);
        exit(1);
    }
    radio.requested = 0;
    radio.by_power_hold = 0;
    send_key(KEY_POWER, 0);
    expect_guest_empty("hold power release sends nothing");

    /* Menu+Select does not open Quick Menu and passes both keys cleanly. */
    radio.chord.fired = 0;
    send_key(KEY_BACK, 1);
    send_key(KEY_ENTER, 1);
    if (radio.requested != 0) {
        printf("FAIL: Menu+Select opened Quick Menu while Hold Power is on\n");
        exit(1);
    }
    send_key(KEY_ENTER, 0);
    send_key(KEY_BACK, 0);
    expect_guest("M\n\0m", 4, "Menu+Select passes cleanly without stuck chord");

    /* Menu/Back + Play/Pause opens Quick Menu instantly on both Y1 and Y2
     * even while Hold Power (0.5 s) is enabled, and releases all chord keys. */
    radio.requested = 0;
    iridium_overlay_chord_reset(&radio.chord);
    send_key(KEY_BACK, 1);
    send_key(KEY_PLAYPAUSE, 1);
    if (radio.requested != 1) {
        printf("FAIL: Menu+Play/Pause did not open Quick Menu\n");
        exit(1);
    }
    radio.requested = 0;
    send_key(KEY_PLAYPAUSE, 0);
    send_key(KEY_BACK, 0);
    if (radio.chord.fired || radio.chord.menu_down || radio.chord.play_down) {
        printf("FAIL: Menu+Play/Pause chord did not reset on release\n");
        exit(1);
    }
    { char _d[64]; drain_guest(_d, sizeof _d); }

    set_power_quick_menu(0);
    printf("PASS: hold power quick menu default and opt-out\n");
}

static void test_guest_timeout_and_redarken(void)
{
    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    hal.guest_lit_at_ms = g_fake_ms;
    hal.guest_timeout_ms = 0;
    set_backlight(20);

    advance_ms(4000);
    hal_event(FRAMEOUT_EVENT_BACKLIGHT, 0);
    if (hal.guest_timeout_ms != 4000 || !hal.dark || hal.guest_level != 0) {
        printf("FAIL: timeout learning timeout=%lld dark=%d level=%u\n",
               hal.guest_timeout_ms, hal.dark, hal.guest_level);
        exit(1);
    }
    expect_backlight(0, "guest timeout turns backlight off");

    /* Hold on: a host wake uses the learned timeout and darkens again. */
    hal.held = 1;
    hal.dark = 1;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(0);
    long long t0 = g_fake_ms;
    send_key(KEY_ENTER, 1);
    expect_guest_empty("locked wake press is swallowed");
    hal_poll(&g_rt);
    expect_backlight(20, "locked wake uses learned brightness");
    if (hal.wake_until_ms != t0 + 4000) {
        printf("FAIL: locked wake timeout %lld expected %lld\n",
               hal.wake_until_ms, t0 + 4000);
        exit(1);
    }
    send_key(KEY_ENTER, 0);
    expect_guest_empty("locked wake release is swallowed");
    advance_ms(3999);
    hal_poll(&g_rt);
    expect_backlight(20, "locked wake stays lit before learned timeout");
    advance_ms(1);
    hal_poll(&g_rt);
    expect_backlight(0, "locked wake darkens on learned timeout");
    if (!hal.dark) {
        printf("FAIL: locked wake did not darken on learned timeout\n");
        exit(1);
    }

    /* A later press views the locked screensaver again. */
    advance_ms(500);
    send_key(KEY_ENTER, 1);
    expect_guest_empty("later locked wake press is swallowed");
    hal_poll(&g_rt);
    expect_backlight(20, "later locked wake lights again");
    send_key(KEY_ENTER, 0);
    expect_guest_empty("later locked wake release is swallowed");

    /* Guest 0 while hold is on darkens the panel and does not overwrite the
     * learned timeout. */
    reset_state();
    hal.held = 1;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    hal.guest_lit_at_ms = g_fake_ms;
    hal.guest_timeout_ms = 4000;
    set_backlight(20);
    advance_ms(5000);
    hal_event(FRAMEOUT_EVENT_BACKLIGHT, 0);
    if (!hal.dark || hal.guest_timeout_ms != 4000) {
        printf("FAIL: held guest 0 dark=%d timeout=%lld\n",
               hal.dark, hal.guest_timeout_ms);
        exit(1);
    }
    expect_backlight(0, "held guest 0 turns backlight off");
    printf("PASS: guest timeout and re-darken\n");
}

static void test_host_power_inheritance(void)
{
    /* A guest timeout and its brightness are stored, then next guest start and
     * the host menus use them. */
    unlink(T_TIMEOUT);
    unlink(T_LEVEL);
    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 14;
    hal.last_level = 14;
    hal.guest_lit = 1;
    hal.guest_lit_at_ms = g_fake_ms;
    hal.guest_timeout_ms = 0;
    set_backlight(14);
    advance_ms(5000);
    hal_event(FRAMEOUT_EVENT_BACKLIGHT, 0);
    if (hal.guest_timeout_ms != 5000 || read_int_file(T_TIMEOUT) != 5) {
        printf("FAIL: guest timeout was not stored (%lld, file %d)\n",
               hal.guest_timeout_ms, read_int_file(T_TIMEOUT));
        exit(1);
    }

    /* A settled change after the owner's own input is the new brightness
     * setting. The guest's idle dim (3) arrives with no input and must not
     * replace it, and a host wake must light the setting, not the dim. */
    reset_state();
    unlink(T_LEVEL);
    set_backlight(16);
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 16;
    hal.last_level = 16;
    hal.guest_lit = 1;
    hal.guest_lit_at_ms = g_fake_ms;
    hal.bl_lit_ms = g_fake_ms;
    advance_ms(BL_SESSION_BOOT_MS + 100);
    hal_poll(&g_rt);                        /* boot session baselined at 16 */
    if (read_int_file(T_LEVEL) != -1) {
        printf("FAIL: boot brightness was stored as a change (%d)\n", read_int_file(T_LEVEL));
        exit(1);
    }
    send_key(KEY_PLAYPAUSE, 1);             /* the owner moves the brightness slider */
    send_key(KEY_PLAYPAUSE, 0);
    hal_event(FRAMEOUT_EVENT_BACKLIGHT, 19);
    advance_ms(BL_SETTLE_MS + 100);
    hal_poll(&g_rt);
    if (read_int_file(T_LEVEL) != 19) {
        printf("FAIL: guest brightness was not stored (%d)\n", read_int_file(T_LEVEL));
        exit(1);
    }
    /* Idle dim to 3 with no input: the panel dims, the setting does not. */
    advance_ms(BL_INPUT_MS + 100);
    hal_event(FRAMEOUT_EVENT_BACKLIGHT, 3);
    advance_ms(BL_SETTLE_MS + 100);
    hal_poll(&g_rt);
    if (read_int_file(T_LEVEL) != 19 || hal.last_level != 19) {
        printf("FAIL: idle dim replaced the brightness setting (%d, last %u)\n",
               read_int_file(T_LEVEL), hal.last_level);
        exit(1);
    }
    expect_backlight(3, "the guest idle dim is shown");
    hal.dark = 1;
    hal.guest_level = 0;
    hal.held = 1;
    set_backlight(0);
    send_key(KEY_ENTER, 1);
    hal_poll(&g_rt);
    expect_backlight(19, "dark wake uses the brightness setting, not the dim");
    send_key(KEY_ENTER, 0);

    /* A new guest start loads both inherited values. */
    hal_hold_reset();
    if (hal.guest_timeout_ms != 5000 || hal.last_level != 19) {
        printf("FAIL: new guest did not inherit timeout/level (%lld, %u)\n",
               hal.guest_timeout_ms, hal.last_level);
        exit(1);
    }

    /* A setting of 1 or 2 is lower than the idle dim (3): the dim must not
     * raise it and a dark wake must use the setting. */
    reset_state();
    unlink(T_LEVEL);
    set_backlight(2);
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 2;
    hal.last_level = 2;
    hal.guest_lit = 1;
    hal.guest_lit_at_ms = g_fake_ms;
    hal.bl_lit_ms = g_fake_ms;
    advance_ms(BL_SESSION_BOOT_MS + 100);
    hal_poll(&g_rt);
    advance_ms(BL_INPUT_MS + 100);
    hal_event(FRAMEOUT_EVENT_BACKLIGHT, 3);
    advance_ms(BL_SETTLE_MS + 100);
    hal_poll(&g_rt);
    if (hal.last_level != 2 || read_int_file(T_LEVEL) != -1) {
        printf("FAIL: idle dim raised a setting of 2 (%d, last %u)\n",
               read_int_file(T_LEVEL), hal.last_level);
        exit(1);
    }
    hal.dark = 1;
    hal.guest_level = 0;
    hal.held = 1;
    set_backlight(0);
    send_key(KEY_ENTER, 1);
    hal_poll(&g_rt);
    expect_backlight(2, "dark wake uses a setting of 2, not the dim of 3");
    send_key(KEY_ENTER, 0);

    /* A light-off within one second of a Power press is not a timeout. */
    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    hal.guest_lit_at_ms = g_fake_ms;
    hal.guest_timeout_ms = 0;
    set_backlight(20);
    hal_last_power_ms = g_fake_ms - 500;
    advance_ms(500);
    hal_event(FRAMEOUT_EVENT_BACKLIGHT, 0);
    if (hal.guest_timeout_ms != 0) {
        printf("FAIL: light-off right after Power was learned as timeout\n");
        exit(1);
    }

    /* The host screens inherit the stored timeout and brightness, time the
     * light out, toggle Hold, and show a dark locked screen again on wake. */
    write_text_file(T_TIMEOUT, "5\n");
    write_text_file(T_LEVEL, "19\n");
    unlink(T_GUEST_HOLD);
    ir_pwr_host_state.inited = 0;
    ir_pwr_host_state.dark = 0;
    ir_pwr_host_state.last_power_ms = -1000000;
    ir_pwr_host_enter();
    expect_backlight(19, "host menu uses inherited brightness");
    advance_ms(4999);
    ir_pwr_host_tick();
    expect_backlight(19, "host light stays on before inherited timeout");
    advance_ms(1);
    ir_pwr_host_tick();
    expect_backlight(0, "host light turns off at inherited timeout");
    if (!ir_pwr_host_dark() || ir_pwr_locked()) {
        printf("FAIL: host timeout state dark=%d locked=%d\n",
               ir_pwr_host_dark(), ir_pwr_locked());
        exit(1);
    }
    if (ir_pwr_host_power_press() != 0) {
        printf("FAIL: Power on a dark host screen toggled Hold\n");
        exit(1);
    }
    expect_backlight(19, "Power wakes a dark host screen at inherited level");
    advance_ms(400);
    if (ir_pwr_host_power_press() != 1 || !ir_pwr_locked()) {
        printf("FAIL: Power on a lit host screen did not lock\n");
        exit(1);
    }
    advance_ms(4999);
    ir_pwr_host_tick();
    expect_backlight(19, "locked host screen stays lit until timeout");
    advance_ms(1);
    ir_pwr_host_tick();
    expect_backlight(0, "locked host screen times out too");
    ir_pwr_host_activity();
    expect_backlight(19, "key wake lights the locked host screen");
    if (!ir_pwr_locked()) {
        printf("FAIL: waking a locked host screen unlocked it\n");
        exit(1);
    }
    advance_ms(400);
    if (ir_pwr_host_power_press() != 0 || ir_pwr_locked()) {
        printf("FAIL: Power did not unlock the host screen\n");
        exit(1);
    }
    printf("PASS: host power, timeout and brightness inheritance\n");
    unlink(T_TIMEOUT);
    unlink(T_LEVEL);
    unlink(T_GUEST_HOLD);
}

static void test_persistent_performance_flags(void)
{
    unlink(T_GPU_FLAG);
    unlink(T_RAM_FLAG);
    if (flag_enabled(T_GPU_FLAG, 0) || !flag_enabled(T_RAM_FLAG, 1)) {
        printf("FAIL: performance defaults wrong (GPU off, RAM on)\n");
        exit(1);
    }
    write_text_file(T_GPU_FLAG, "1\n");
    write_text_file(T_RAM_FLAG, "off\n");
    if (!flag_enabled(T_GPU_FLAG, 0) || flag_enabled(T_RAM_FLAG, 1)) {
        printf("FAIL: GPU/RAM flag parse wrong\n");
        exit(1);
    }
    write_text_file(T_GPU_FLAG, "0\n");
    write_text_file(T_RAM_FLAG, "on\n");
    if (flag_enabled(T_GPU_FLAG, 0) || !flag_enabled(T_RAM_FLAG, 1)) {
        printf("FAIL: GPU/RAM flag off/on parse wrong\n");
        exit(1);
    }
    printf("PASS: persistent GPU and RAM flags\n");
}

static void test_card_boot_sector_fingerprint(void)
{
    unsigned char sec[512];
    memset(sec, 0x5a, sizeof sec);
    sec[510] = 0x55;
    sec[511] = 0xaa;
    unlink(T_CARD);
    unlink(T_DRIVE_BOOT);
    if (drive_boot_matches(T_CARD)) {
        printf("FAIL: missing fingerprint matched\n");
        exit(1);
    }
    write_bytes(T_CARD, sec, sizeof sec);
    write_bytes(T_DRIVE_BOOT, sec, sizeof sec);
    if (!drive_boot_matches(T_CARD)) {
        printf("FAIL: identical boot sector did not match\n");
        exit(1);
    }
    sec[3] ^= 0xff;
    write_bytes(T_CARD, sec, sizeof sec);
    if (drive_boot_matches(T_CARD)) {
        printf("FAIL: changed boot sector still matched\n");
        exit(1);
    }
    printf("PASS: card boot-sector fingerprint\n");
}

/* The prewarm walk must pull a regular file into the page cache and skip a
 * file larger than the 64 MiB cap, without writing either file. */
static void test_classic_media_prewarm(void)
{
    const char *root = "/tmp/podium-test-prewarm";
    const char *rock = "/tmp/podium-test-prewarm/.rockbox";
    const char *small = "/tmp/podium-test-prewarm/.rockbox/rockbox.ipod";
    char cmd[256];
    int fd;
    void *map;
    unsigned char vec = 0;
    struct stat st;

    snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s", root, rock);
    if (system(cmd) != 0) {
        printf("FAIL: could not make prewarm fixture\n");
        exit(1);
    }
    fd = open(small, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || write(fd, "prewarm-bytes-0123456789", 24) != 24) {
        printf("FAIL: could not write prewarm fixture\n");
        exit(1);
    }
    close(fd);
    classic_media_prewarm(root);
    fd = open(small, O_RDONLY);
    if (fd < 0 || fstat(fd, &st) != 0 || st.st_size != 24) {
        printf("FAIL: prewarm fixture missing after walk\n");
        exit(1);
    }
    map = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED || mincore(map, (size_t)st.st_size, &vec) != 0 ||
        (vec & 1) == 0) {
        printf("FAIL: prewarm did not leave the fixture page resident\n");
        exit(1);
    }
    munmap(map, (size_t)st.st_size);
    close(fd);
    printf("PASS: classic media prewarm fills the page cache\n");
}

/* A removed evdev node reports POLLHUP forever. inputs_poll must close and
 * drop it instead of returning at once on every pass (the busy loop that
 * froze the interface and stuttered audio on the Y2). */
static void test_dead_input_is_removed(void)
{
    struct inputs in;
    struct runtime rt;
    int p[2];

    memset(&in, 0, sizeof in);
    memset(in.fd, -1, sizeof in.fd);
    memset(&rt, 0, sizeof rt);
    if (pipe(p) < 0) {
        printf("FAIL: dead input pipe: %s\n", strerror(errno));
        exit(1);
    }
    int fl = fcntl(p[0], F_GETFL, 0);
    if (fl >= 0)
        fcntl(p[0], F_SETFL, fl | O_NONBLOCK);
    in.fd[0] = p[0];
    snprintf(in.name[0], sizeof in.name[0], "dead-node");
    in.count = 1;
    close(p[1]);
    inputs_poll(&in, &rt, 0);
    if (in.count != 0) {
        printf("FAIL: dead input node was not removed\n");
        exit(1);
    }
    if (fcntl(p[0], F_GETFD) >= 0) {
        printf("FAIL: dead input fd was not closed\n");
        exit(1);
    }
    inputs_poll(&in, &rt, 0);
    if (in.count != 0) {
        printf("FAIL: empty input set changed\n");
        exit(1);
    }
    printf("PASS: dead input node is closed and removed\n");
}

/* Drain the queued amixer children and return once all have run. */
static void drain_amixer(void)
{
    for (int i = 0; i < 500 && (amixer_pid > 0 || amixer_qn > 0); i++) {
        amixer_pump();
        usleep(2000);
    }
    amixer_pump();
}

static int log_has(const char *path, const char *needle)
{
    char line[512];
    FILE *f = __real_fopen(path, "r");
    if (!f)
        return 0;
    int found = 0;
    while (fgets(line, sizeof line, f))
        if (strstr(line, needle)) { found = 1; break; }
    fclose(f);
    return found;
}

/* The Y2 mixer exposes the output pins as DAPM controls reached by name with
 * `cset`; `sset` cannot find them (confirmed on the Y2 2026-12-28). The route
 * must switch the old pin off first, and keep the headphone pin when the jack
 * is in even if the owner chose Speaker. */
static void test_audio_pin_route(void)
{
    char script[256], cmd[512];
    const char *saved_path = getenv("PATH");
    char old_path[1024] = {0};
    if (saved_path)
        snprintf(old_path, sizeof old_path, "%s", saved_path);

    snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s", T_AUDIO_BIN, T_AUDIO_BIN);
    expect(system(cmd) == 0, "make fake audio bin dir");
    snprintf(script, sizeof script, "%s/amixer", T_AUDIO_BIN);
    write_text_file(script,
        "#!/bin/sh\n"
        "printf '%s\\n' \"$*\" >> \"$PODIUM_AMIXER_LOG\"\n"
        "exit 0\n");
    snprintf(cmd, sizeof cmd, "chmod +x %s", script);
    expect(system(cmd) == 0, "chmod fake amixer");
    snprintf(cmd, sizeof cmd, "%s:%s", T_AUDIO_BIN, old_path);
    setenv("PATH", cmd, 1);
    setenv("PODIUM_AMIXER", script, 1);
    setenv("PODIUM_AMIXER_LOG", T_AMIXER_LOG, 1);
    setenv("PODIUM_INPUT_DIR", "/tmp/podium-test-no-input", 1);

    reset_state();
    hal.headphones = 1;
    hal.force_route = 0;
    hal.route_dirty = 1;
    unlink(T_AMIXER_LOG);
    hal_poll(&g_rt);
    drain_amixer();
    expect(log_has(T_AMIXER_LOG, "cset name=Speaker Switch off"),
           "jack in: speaker pin switches off first");
    expect(log_has(T_AMIXER_LOG, "cset name=Headphone Switch on"),
           "jack in: headphone pin switches on");
    expect(!log_has(T_AMIXER_LOG, "sset Speaker Switch") &&
           !log_has(T_AMIXER_LOG, "sset Headphone Switch"),
           "pin switches never use sset");
    {
        char line[512];
        FILE *f = __real_fopen(T_AMIXER_LOG, "r");
        int spk = -1, hp = -1, n = 0;
        while (f && fgets(line, sizeof line, f)) {
            if (strstr(line, "cset name=Speaker Switch off")) spk = n;
            if (strstr(line, "cset name=Headphone Switch on")) hp = n;
            n++;
        }
        if (f) fclose(f);
        expect(spk >= 0 && hp > spk, "speaker off runs before headphone on");
    }

    /* Unplug: the jack file follows the switch and the speaker becomes the pin. */
    hal_set_headphones(0);
    unlink(T_AMIXER_LOG);
    hal_poll(&g_rt);
    drain_amixer();
    expect(read_int_file(T_HEADPHONES) == 0, "unplug publishes headphones=0");
    expect(log_has(T_AMIXER_LOG, "cset name=Headphone Switch off"),
           "unplug: headphone pin switches off");
    expect(log_has(T_AMIXER_LOG, "cset name=Speaker Switch on"),
           "unplug: speaker pin switches on");

    /* Forced speaker with the plug still inserted keeps the headphone pin. */
    hal_set_headphones(1);
    hal.force_route = 1;
    hal.route_dirty = 1;
    unlink(T_AMIXER_LOG);
    hal_poll(&g_rt);
    drain_amixer();
    expect(log_has(T_AMIXER_LOG, "cset name=Headphone Switch on") &&
           log_has(T_AMIXER_LOG, "cset name=Speaker Switch off"),
           "forced speaker with jack in keeps the headphone pin");

    /* Forced headphones with no jack chooses the headphone pin. */
    hal_set_headphones(0);
    hal.force_route = 2;
    hal.route_dirty = 1;
    unlink(T_AMIXER_LOG);
    hal_poll(&g_rt);
    drain_amixer();
    expect(log_has(T_AMIXER_LOG, "cset name=Headphone Switch on") &&
           !log_has(T_AMIXER_LOG, "cset name=Speaker Switch on"),
           "forced headphones with no jack chooses headphones");

    if (old_path[0]) setenv("PATH", old_path, 1);
    unsetenv("PODIUM_AMIXER");
    unsetenv("PODIUM_AMIXER_LOG");
    unsetenv("PODIUM_INPUT_DIR");
    reset_state();
    printf("PASS: output pins use cset by name and follow the jack\n");
}

/* A refused pin switch is retried; if it stays refused, restore the other pin
 * instead of leaving both outputs off and the music silent. */
static void test_audio_pin_retry(void)
{
    char script[256], cmd[512];
    const char *saved_path = getenv("PATH");
    char old_path[1024] = {0};
    const char *fail_once = "/tmp/podium-test-amixer-fail-once";
    const char *fail_always = "/tmp/podium-test-amixer-fail-always";

    if (saved_path)
        snprintf(old_path, sizeof old_path, "%s", saved_path);
    snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s", T_AUDIO_BIN, T_AUDIO_BIN);
    expect(system(cmd) == 0, "make fake audio bin dir");
    snprintf(script, sizeof script, "%s/amixer", T_AUDIO_BIN);
    write_text_file(script,
        "#!/bin/sh\n"
        "printf '%s\\n' \"$*\" >> \"$PODIUM_AMIXER_LOG\"\n"
        "case \"$*\" in\n"
        "*'Speaker Switch on'*)\n"
        "    if [ -f \"$PODIUM_AMIXER_FAIL_ONCE\" ]; then rm -f \"$PODIUM_AMIXER_FAIL_ONCE\"; exit 1; fi\n"
        "    [ -f \"$PODIUM_AMIXER_FAIL_ALWAYS\" ] && exit 1\n"
        "    ;;\n"
        "esac\n"
        "exit 0\n");
    snprintf(cmd, sizeof cmd, "chmod +x %s", script);
    expect(system(cmd) == 0, "chmod fake amixer");
    snprintf(cmd, sizeof cmd, "%s:%s", T_AUDIO_BIN, old_path);
    setenv("PATH", cmd, 1);
    setenv("PODIUM_AMIXER", script, 1);
    setenv("PODIUM_AMIXER_LOG", T_AMIXER_LOG, 1);
    setenv("PODIUM_AMIXER_FAIL_ONCE", fail_once, 1);
    setenv("PODIUM_AMIXER_FAIL_ALWAYS", fail_always, 1);
    unlink(fail_once);
    unlink(fail_always);
    setenv("PODIUM_INPUT_DIR", "/tmp/podium-test-no-input", 1);

    /* One refused Speaker Switch on is retried after 150 ms and succeeds. */
    reset_state();
    hal.headphones = 1;
    hal.route_dirty = 1;
    hal_poll(&g_rt);
    drain_amixer();
    hal_set_headphones(0);
    write_text_file(fail_once, "1\n");
    unlink(T_AMIXER_LOG);
    hal_poll(&g_rt);
    drain_amixer();
    expect(hal.route_dirty == 1 && route_retries == 1 &&
           route_retry_at_ms == g_fake_ms + 150,
           "refused output pin waits 150 ms before the next try");
    advance_ms(150);
    hal_poll(&g_rt);
    drain_amixer();
    expect(hal.route_dirty == 0 && route_retries == 1,
           "retried output pin succeeds without another retry");
    {
        int n = 0;
        char line[512];
        FILE *f = __real_fopen(T_AMIXER_LOG, "r");
        while (f && fgets(line, sizeof line, f))
            if (strstr(line, "cset name=Speaker Switch on")) n++;
        if (f) fclose(f);
        expect(n == 2, "speaker pin retried once after its refusal");
    }

    /* A driver that keeps refusing Speaker on restores headphones once. */
    reset_state();
    hal.headphones = 1;
    hal.route_dirty = 1;
    hal_poll(&g_rt);
    drain_amixer();
    hal_set_headphones(0);
    write_text_file(fail_always, "1\n");
    unlink(T_AMIXER_LOG);
    route_retries = 40;
    hal_poll(&g_rt);
    drain_amixer();
    expect(route_retries == 41 && route_fallback_pin == 2 && hal.route_dirty == 1,
           "exhausted retries schedule the last valid pin");
    advance_ms(50);
    hal_poll(&g_rt);
    drain_amixer();
    expect(log_has(T_AMIXER_LOG, "cset name=Headphone Switch on") &&
           log_has(T_AMIXER_LOG, "cset name=Speaker Switch off"),
           "fallback re-enables the headphone pin");
    expect(route_fallback_pin == 0 && hal.route_dirty == 0,
           "fallback pin runs only once");

    unlink(fail_once);
    unlink(fail_always);
    if (old_path[0]) setenv("PATH", old_path, 1);
    unsetenv("PODIUM_AMIXER");
    unsetenv("PODIUM_AMIXER_LOG");
    unsetenv("PODIUM_AMIXER_FAIL_ONCE");
    unsetenv("PODIUM_AMIXER_FAIL_ALWAYS");
    unsetenv("PODIUM_INPUT_DIR");
    reset_state();
    printf("PASS: refused output pin retries and falls back\n");
}

/* The route file chooses an ALSA PCM or forces one of the Y2's pins. */
static void test_audio_route_file(void)
{
    char out[160];
    setenv("PODIUM_AUDIO_ROUTE", T_AUDIO_ROUTE, 1);
    unsetenv("PODIUM_AUDIO_DEVICE");

    write_text_file(T_AUDIO_ROUTE, "speaker\n");
    hal.force_route = 0;
    hal.route_dirty = 0;
    audio_route_wanted(out, sizeof out);
    expect(!strcmp(out, "default") && hal.force_route == 1 && hal.route_dirty,
           "route file speaker forces the speaker pin");

    write_text_file(T_AUDIO_ROUTE, "headphones\n");
    audio_route_wanted(out, sizeof out);
    expect(!strcmp(out, "default") && hal.force_route == 2,
           "route file headphones forces the headphone pin");

    write_text_file(T_AUDIO_ROUTE, "bluealsa:DEV=AA:BB:CC:DD:EE:FF,PROFILE=a2dp\n");
    audio_route_wanted(out, sizeof out);
    expect(!strcmp(out, "bluealsa:DEV=AA:BB:CC:DD:EE:FF,PROFILE=a2dp") &&
           hal.force_route == 0, "route file selects a Bluetooth PCM");

    unlink(T_AUDIO_ROUTE);
    hal.force_route = 1;
    audio_route_wanted(out, sizeof out);
    expect(!strcmp(out, "default") && hal.force_route == 0,
           "absent route file returns to the jack");
    unsetenv("PODIUM_AUDIO_ROUTE");
    reset_state();
    printf("PASS: audio route file selects PCMs and forced pins\n");
}

/* Bluetooth readiness: only a completed query that says the device is not
 * connected blocks the route; a timeout must not lock a reconnecting headset
 * out or take the working sink down. */
static void test_audio_route_ready(void)
{
    char script[256], cmd[512], old_path[1024] = {0};
    const char *saved_path = getenv("PATH");
    if (saved_path)
        snprintf(old_path, sizeof old_path, "%s", saved_path);
    snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s", T_AUDIO_BIN, T_AUDIO_BIN);
    expect(system(cmd) == 0, "make fake bluetooth bin dir");
    snprintf(script, sizeof script, "%s/bluetoothctl", T_AUDIO_BIN);
    write_text_file(script,
        "#!/bin/sh\n"
        "printf '%s\\n' \"$*\" >> \"$PODIUM_BT_LOG\"\n"
        "case \"$FAKE_BT_MODE\" in\n"
        "connected) echo 'Device AA'; echo 'Connected: yes' ;;\n"
        "no) echo 'Device AA'; echo 'Connected: no' ;;\n"
        "missing) echo 'Device AA not available'; exit 1 ;;\n"
        "hang) sleep 5 ;;\n"
        "esac\n");
    snprintf(cmd, sizeof cmd, "chmod +x %s", script);
    expect(system(cmd) == 0, "chmod fake bluetoothctl");
    snprintf(cmd, sizeof cmd, "%s:%s", T_AUDIO_BIN, old_path);
    setenv("PATH", cmd, 1);
    setenv("PODIUM_BT_LOG", T_BT_LOG, 1);
    unlink(T_BT_LOG);

    const char *dev = "bluealsa:DEV=AA:BB:CC:DD:EE:FF,PROFILE=a2dp";
    setenv("FAKE_BT_MODE", "connected", 1);
    expect(audio_route_ready(dev) == 1, "connected Bluetooth device is ready");
    expect(log_has(T_BT_LOG, "info AA:BB:CC:DD:EE:FF"),
           "the full Bluetooth address reaches bluetoothctl");
    setenv("FAKE_BT_MODE", "no", 1);
    expect(audio_route_ready(dev) == 0, "disconnected Bluetooth device is not ready");
    setenv("FAKE_BT_MODE", "missing", 1);
    expect(audio_route_ready(dev) == 0, "an unavailable Bluetooth device is not ready");
    setenv("FAKE_BT_MODE", "hang", 1);
    long long t0 = g_fake_ms;
    expect(audio_route_ready(dev) == 1, "a timed-out Bluetooth probe keeps the sink eligible");
    expect((int)(g_fake_ms - t0) == 0, "fake clock did not move");

    if (old_path[0]) setenv("PATH", old_path, 1);
    unsetenv("PODIUM_BT_LOG");
    unsetenv("FAKE_BT_MODE");
    printf("PASS: Bluetooth readiness distinguishes not-connected from timeout\n");
}

/* Battery status sent to the guest: the platform gauge holds at 92-97 % at
 * the end of a charge while podium-charge's finish mark is set.  That mark or
 * full_latched is Charged at 100 %, never a bolt or an external-resting state;
 * a stale mark on a low or unplugged pack must not show Charged. */
static void test_platform_battery_full(void)
{
    static const char *P = "/tmp/podium-test-power.json";
    static const char *C = "/tmp/podium-test-charged";
    static const char *A = "/tmp/podium-test-full-anchor";
    int pct = -1;
    char state = '?';

    setenv("PODIUM_POWER_JSON", P, 1);
    setenv("PODIUM_USB_CABLE", "1", 1);
    setenv("IRIDIUM_CHARGED_PATH", C, 1);
    setenv("IRIDIUM_FULL_ANCHOR", A, 1);
    unlink(C);
    unlink(A);

    write_text_file(P, "{\"battery\":{\"percent\":92,\"status\":\"Not charging\","
                      "\"charging\":false,\"full_latched\":false,\"voltage_uv\":4020000}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 92 && state == 'r',
           "Not charging below finish is external resting");

    write_text_file(C, "1\n");
    expect(platform_battery(&pct, &state) == 0 && pct == 100 && state == 'f',
           "finish mark at 92 % is Charged at 100 %");

    write_text_file(P, "{\"battery\":{\"percent\":80,\"status\":\"Not charging\","
                      "\"charging\":false,\"full_latched\":false,\"voltage_uv\":3900000}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 80 && state == 'r',
           "stale finish mark on a low pack stays resting");

    unlink(C);
    write_text_file(P, "{\"battery\":{\"percent\":97,\"status\":\"Full\","
                      "\"charging\":false,\"full_latched\":true,\"voltage_uv\":4080000}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 100 && state == 'f',
           "full_latched is Charged at 100 %");

    write_text_file(C, "1\n");
    write_text_file(P, "{\"battery\":{\"percent\":92,\"status\":\"Charging\","
                      "\"charging\":true,\"full_latched\":false,\"voltage_uv\":4050000}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 100 && state == 'f',
           "finish mark on a high pack shows Charged during top-off");

    setenv("PODIUM_USB_CABLE", "0", 1);
    write_text_file(P, "{\"battery\":{\"percent\":80,\"status\":\"Discharging\","
                      "\"charging\":false,\"full_latched\":false,\"voltage_uv\":3900000}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 80 && state == 'u',
           "unplugged ignores the finish mark");

    /* podium-charge's full anchor: the gauge percent at finish (92 %) is the
     * pack's 100 %, so an unplugged full pack keeps showing 100 % and scales
     * down from the anchor as the gauge falls. */
    write_text_file(A, "92\n");
    write_text_file(P, "{\"battery\":{\"percent\":92,\"status\":\"Discharging\","
                      "\"charging\":false,\"full_latched\":false,\"voltage_uv\":4130000}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 100 && state == 'u',
           "unplugged at the finish anchor stays 100 %");
    write_text_file(P, "{\"battery\":{\"percent\":91,\"status\":\"Discharging\","
                      "\"charging\":false,\"full_latched\":false,\"voltage_uv\":4110000}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 99 && state == 'u',
           "one gauge point below the anchor shows 99 %");
    write_text_file(P, "{\"battery\":{\"percent\":46,\"status\":\"Discharging\","
                      "\"charging\":false,\"full_latched\":false,\"voltage_uv\":3900000}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 50 && state == 'u',
           "half the anchor gauge shows 50 %");
    setenv("PODIUM_USB_CABLE", "1", 1);
    unlink(C);
    write_text_file(P, "{\"battery\":{\"percent\":92,\"status\":\"Not charging\","
                      "\"charging\":false,\"full_latched\":false,\"voltage_uv\":4100000}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 100 && state == 'r',
           "the anchor gauge on a cable without the finish mark is not Charged");
    write_text_file(P, "{\"battery\":{\"percent\":92,\"status\":\"Charging\","
                      "\"charging\":true,\"full_latched\":false,\"voltage_uv\":4100000}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 100 && state == 'c',
           "charging up to the anchor shows 100 % and stays Charging");
    write_text_file(C, "1\n");
    write_text_file(P, "{\"battery\":{\"percent\":92,\"status\":\"Not charging\","
                      "\"charging\":false,\"full_latched\":false,\"voltage_uv\":4100000}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 100 && state == 'f',
           "the anchor gauge with the finish mark is Charged");
    unlink(C);
    setenv("PODIUM_USB_CABLE", "0", 1);
    write_text_file(P, "{\"battery\":{\"percent\":90,\"status\":\"Discharging\","
                      "\"charging\":false,\"full_latched\":false,\"anchor_percent\":88.0}}");
    expect(platform_battery(&pct, &state) == 0 && pct == 90 && state == 'u',
           "a platform anchor_percent already scales power.json");
    unlink(A);

    unsetenv("PODIUM_POWER_JSON");
    unsetenv("PODIUM_USB_CABLE");
    unsetenv("IRIDIUM_CHARGED_PATH");
    unsetenv("IRIDIUM_FULL_ANCHOR");
    unlink(P);
    unlink(C);
    printf("PASS: platform battery maps finish and full_latched to Charged 100 %%\n");
}

/* Every physical wheel key and button maps to the host-contract bytes in
 * docs/PLATFORMS.md: e/q wheel, Select \n+0, Menu M/m, Prev B/b, Next F/f,
 * Play P/p, and the Y2 volume keys as Mikey remote V/v N/n. */
static void test_physical_button_contract(void)
{
    static const struct { int code; const char *down; const char *up; const char *name; } cases[] = {
        { KEY_BACK, "M", "m", "Back -> Menu M/m" },
        { KEY_MENU, "M", "m", "Menu -> M/m" },
        { KEY_ESC, "M", "m", "Esc -> Menu M/m" },
        { KEY_LEFT, "B", "b", "Left -> Prev B/b" },
        { KEY_PREVIOUSSONG, "B", "b", "PreviousSong -> Prev B/b" },
        { KEY_RIGHT, "F", "f", "Right -> Next F/f" },
        { KEY_NEXTSONG, "F", "f", "NextSong -> Next F/f" },
        { KEY_PLAYPAUSE, "P", "p", "Play/Pause -> P/p" },
        { KEY_ENTER, "\n", "\0", "Select -> newline press then NUL release" },
        { KEY_VOLUMEUP, "V", "v", "Volume up -> Mikey V/v" },
        { KEY_VOLUMEDOWN, "N", "n", "Volume down -> Mikey N/n" },
    };

    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        send_key(cases[i].code, 1);
        expect_guest(cases[i].down, 1, cases[i].name);
        send_key(cases[i].code, 0);
        expect_guest(cases[i].up, 1, cases[i].name);
        advance_ms(40);
    }

    /* Wheel step keys: up/anticlockwise q, down/clockwise e; a release sends
     * nothing. Page detents are one row each with a 25 ms debounce. */
    send_key(KEY_UP, 1);
    expect_guest("q", 1, "KEY_UP -> q");
    send_key(KEY_UP, 0);
    expect_guest_empty("KEY_UP release sends nothing");
    send_key(KEY_DOWN, 1);
    expect_guest("e", 1, "KEY_DOWN -> e");
    send_key(KEY_DOWN, 0);
    expect_guest_empty("KEY_DOWN release sends nothing");
    send_key(KEY_PAGEUP, 1);
    expect_guest("q", 1, "KEY_PAGEUP -> q");
    send_key(KEY_PAGEUP, 0);
    expect_guest_empty("KEY_PAGEUP release sends nothing");
    advance_ms(30);
    send_key(KEY_PAGEDOWN, 1);
    expect_guest("e", 1, "KEY_PAGEDOWN -> e");
    send_key(KEY_PAGEDOWN, 0);
    expect_guest_empty("KEY_PAGEDOWN release sends nothing");
    advance_ms(30);
    send_key(KEY_PAGEUP, 1);
    expect_guest("q", 1, "KEY_PAGEUP -> q after the debounce");
    advance_ms(5);
    send_key(KEY_PAGEDOWN, 1);
    expect_guest_empty("page detent inside the 25 ms debounce is dropped");
    advance_ms(30);
    printf("PASS: physical button and wheel contract bytes\n");
}

/* The chords: Menu+Select (with Hold Power opted out) and Menu+Play open the
 * Quick Menu; Left+Right+Play toggles upscaling; the guest gets the chord
 * keys that were forwarded and every chord key is released, with the rest of
 * the chord swallowed until all keys are up. Hold blocks every chord. */
static void test_chord_contract(void)
{
    set_power_quick_menu(0);
    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);
    radio.requested = 0;
    iridium_overlay_chord_reset(&radio.chord);

    send_key(KEY_BACK, 1);
    expect_guest("M", 1, "Menu press reaches the guest before Menu+Select");
    send_key(KEY_ENTER, 1);
    expect_guest("m\0bfp", 5, "Menu+Select chord releases every chord key");
    if (radio.requested != 1) {
        printf("FAIL: Menu+Select did not open the Quick Menu\n");
        exit(1);
    }
    radio.requested = 0;
    send_key(KEY_ENTER, 0);
    send_key(KEY_BACK, 0);
    expect_guest_empty("Menu+Select releases after the chord are swallowed");
    if (radio.chord.fired || radio.chord.menu_down || radio.chord.select_down) {
        printf("FAIL: Menu+Select chord state did not reset\n");
        exit(1);
    }

    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);
    iridium_overlay_chord_reset(&radio.chord);
    write_text_file(T_UPSCALE, "1\n");
    g_guest_upscale = 1;
    int before = g_guest_upscale;
    send_key(KEY_LEFT, 1);
    expect_guest("B", 1, "Left press reaches the guest before Left+Right+Play");
    send_key(KEY_RIGHT, 1);
    expect_guest("F", 1, "Right press reaches the guest before Left+Right+Play");
    send_key(KEY_PLAYPAUSE, 1);
    expect_guest("m\0bfp", 5, "Left+Right+Play chord releases every chord key");
    if (g_guest_upscale == before) {
        printf("FAIL: Left+Right+Play did not toggle upscaling\n");
        exit(1);
    }
    send_key(KEY_PLAYPAUSE, 0);
    send_key(KEY_RIGHT, 0);
    send_key(KEY_LEFT, 0);
    expect_guest_empty("Left+Right+Play releases after the chord are swallowed");
    g_guest_upscale = before;
    write_text_file(T_UPSCALE, "1\n");

    set_power_quick_menu(1);
    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);
    radio.requested = 0;
    iridium_overlay_chord_reset(&radio.chord);
    send_key(KEY_BACK, 1);
    expect_guest("M", 1, "Menu press reaches the guest before Menu+Play");
    send_key(KEY_PLAYPAUSE, 1);
    expect_guest("m\0bfp", 5, "Menu+Play chord releases every chord key");
    if (radio.requested != 1) {
        printf("FAIL: Menu+Play did not open the Quick Menu\n");
        exit(1);
    }
    radio.requested = 0;
    send_key(KEY_PLAYPAUSE, 0);
    send_key(KEY_BACK, 0);
    expect_guest_empty("Menu+Play releases after the chord are swallowed");

    reset_state();
    hal.held = 1;
    hal.dark = 0;
    set_backlight(20);
    radio.requested = 0;
    iridium_overlay_chord_reset(&radio.chord);
    send_key(KEY_BACK, 1);
    send_key(KEY_PLAYPAUSE, 1);
    send_key(KEY_PLAYPAUSE, 0);
    send_key(KEY_BACK, 0);
    expect_guest_empty("held guest receives no chord keys");
    if (radio.requested != 0) {
        printf("FAIL: hold did not block the chord\n");
        exit(1);
    }
    set_power_quick_menu(0);
    printf("PASS: chord contract bytes\n");
}

static void fifo_feed(const char *bytes, size_t len)
{
    int fd = open(T_KEYS_FIFO, O_WRONLY | O_NONBLOCK);
    if (fd < 0) {
        printf("FAIL: open keys fifo: %s\n", strerror(errno));
        exit(2);
    }
    if (write(fd, bytes, len) != (ssize_t)len) {
        printf("FAIL: write keys fifo\n");
        exit(2);
    }
    close(fd);
}

/* The front end's test-key FIFO is the emulated input path the e2e tools
 * drive: wheel detents e/q, raw touch frames @xx, lifts &, Select C/c and the
 * button letters reach the guest exactly as physical keys do. */
static void test_emulated_input_fifo(void)
{
    static const struct { const char *in; const char *out; const char *name; } cases[] = {
        { "e", "e", "fifo wheel down -> e" },
        { "q", "q", "fifo wheel up -> q" },
        { "C", "\n", "fifo C -> Select press" },
        { "c", "\0", "fifo c -> Select release" },
        { "M", "M", "fifo M -> Menu press" },
        { "m", "m", "fifo m -> Menu release" },
        { "B", "B", "fifo B -> Left press" },
        { "b", "b", "fifo b -> Left release" },
        { "F", "F", "fifo F -> Right press" },
        { "f", "f", "fifo f -> Right release" },
        { "P", "P", "fifo P -> Play press" },
        { "p", "p", "fifo p -> Play release" },
        { "@1c", "@1c", "fifo @xx touch frame" },
        { "&", "&", "fifo & lift" },
        { "~s", "~s", "fifo ~ route frame" },
        { "L", "L", "fifo L hold on" },
        { "U", "U", "fifo U hold off" },
    };

    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);
    (void)test_keys_open();
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        fifo_feed(cases[i].in, strlen(cases[i].in));
        test_keys_poll(&g_rt);
        expect_guest(cases[i].out, strlen(cases[i].in), cases[i].name);
    }
    fifo_feed("@", 1);
    test_keys_poll(&g_rt);
    expect_guest("@", 1, "fifo split frame first byte");
    fifo_feed("3c", 2);
    test_keys_poll(&g_rt);
    expect_guest("3c", 2, "fifo split frame completes");
    fifo_feed("X", 1);
    test_keys_poll(&g_rt);
    expect_guest_empty("fifo unsupported byte is ignored");
    printf("PASS: emulated input FIFO contract bytes\n");
}

/* The pad source: each zone mask becomes the guest's @xx touch position with
 * a fresh down edge, a sweep sends one @ packet per change and never e/q,
 * step keys are suppressed while the pad is live, and an idle poll re-asserts
 * the controller's test mode so the pad source can recover after a kernel
 * resume that put the controller back to normal mode. */
static void test_pad_zones_and_idle_recovery(void)
{
    static const struct { int mask; const char *frame; const char *name; } zones[] = {
        { (1 << 4), "&@00", "pad 4 (Menu/top) -> @00" },
        { (1 << 7) | (1 << 8), "&@1c", "pads 7+8 (Next/right) -> @1c" },
        { (1 << 11) | (1 << 12), "&@3c", "pads 11+12 (Play/bottom) -> @3c" },
        { (1 << 0) | (1 << 1), "&@5c", "pads 0+1 (Prev/left) -> @5c" },
    };

    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);
    pad_enable();
    for (size_t i = 0; i < sizeof zones / sizeof zones[0]; i++) {
        pad_touch(zones[i].mask);
        expect_guest(zones[i].frame, 4, zones[i].name);
        pad_lift();
        expect_guest("&", 1, "pad lift sends &");
        advance_ms(700);
        wheel_pad_poll(&g_rt);
        expect_guest_empty("idle pad poll sends nothing");
    }

    pad_touch(1 << 4);
    expect_guest("&@00", 4, "sweep starts at the top");
    int last = 0;
    for (int pad = 5; pad <= 10; pad++) {
        pad_touch(1 << pad);
        char buf[32];
        size_t n = drain_guest(buf, sizeof buf);
        if (n != 3 || buf[0] != '@' || memchr(buf, 'e', n) || memchr(buf, 'q', n)) {
            printf("FAIL: pad sweep step %d sent %zu bytes [%.*s], expected one @ packet\n",
                   pad, n, (int)n, buf);
            exit(1);
        }
        char hex[3] = { buf[1], buf[2], 0 };
        int pos = (int)strtol(hex, NULL, 16);
        if (pos <= last) {
            printf("FAIL: pad sweep pos %d is not after %d\n", pos, last);
            exit(1);
        }
        last = pos;
    }
    pad_lift();
    expect_guest("&", 1, "sweep lift sends &");

    pad_touch(1 << 4);
    {
        char tmp[64];
        drain_guest(tmp, sizeof tmp);
    }
    send_key(KEY_DOWN, 1);
    expect_guest_empty("step wheel is suppressed while the pad source is live");
    send_key(KEY_DOWN, 0);
    pad_lift();
    expect_guest("&", 1, "lift before idle");
    advance_ms(700);
    wheel_pad_poll(&g_rt);
    if (wheel_pad_live) {
        printf("FAIL: pad source did not go idle\n");
        exit(1);
    }
    send_key(KEY_DOWN, 1);
    expect_guest("e", 1, "step wheel returns when the pad source is idle");
    send_key(KEY_DOWN, 0);

    int before = g_wheel_mode_writes;
    advance_ms(1100);
    wheel_pad_poll(&g_rt);
    for (int i = 0; i < 200 && g_wheel_mode_writes == before; i++)
        usleep(5000);
    if (g_wheel_mode_writes == before) {
        printf("FAIL: idle pad poll did not re-assert test mode\n");
        exit(1);
    }
    int after = g_wheel_mode_writes;
    advance_ms(100);
    wheel_pad_poll(&g_rt);
    usleep(30000);
    if (g_wheel_mode_writes != after) {
        printf("FAIL: idle test-mode re-assert is not rate limited\n");
        exit(1);
    }
    printf("PASS: pad zones, suppression and idle test-mode re-assert\n");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    unsetenv("PODIUM_KEEP_AWAKE");
    write_text_file(T_BRIGHTNESS, "32\n");
    write_text_file(T_CLICK, "off\n");
    write_text_file(T_GUEST_POWER, "active\n");
    write_text_file(T_BACKLIGHT, "0\n");
    unlink(T_TIMEOUT);
    unlink(T_LEVEL);
    unlink(T_GUEST_HOLD);
    write_text_file(T_UPSCALE, "1\n");
    unlink(T_KEYS_FIFO);
    if (mkfifo(T_KEYS_FIFO, 0600) != 0) {
        printf("FAIL: mkfifo %s: %s\n", T_KEYS_FIFO, strerror(errno));
        return 2;
    }

    if (pipe(g_in) < 0) {
        printf("FAIL: pipe: %s\n", strerror(errno));
        return 2;
    }
    int fl = fcntl(g_in[0], F_GETFL, 0);
    if (fl >= 0)
        fcntl(g_in[0], F_SETFL, fl | O_NONBLOCK);
    memset(&g_rt, 0, sizeof g_rt);
    g_rt.in_fd = g_in[1];
    g_rt.first_frame_at = time(NULL) - 10;
    g_rt.started = 0;

    if (socketpair(AF_UNIX, SOCK_STREAM, 0, g_wheel_sv) < 0) {
        printf("FAIL: socketpair: %s\n", strerror(errno));
        return 2;
    }
    if (pthread_create(&g_wheel_thread, NULL, wheel_controller_thread, NULL) != 0) {
        printf("FAIL: pthread_create\n");
        return 2;
    }

    /* Keep the emulator's per-event log lines out of the test output. */
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
        dup2(devnull, STDERR_FILENO);
        close(devnull);
    }

    if (keep_awake_forced()) {
        printf("FAIL: keep-awake override is active\n");
        return 1;
    }

    test_dead_input_is_removed();
    test_audio_pin_route();
    test_audio_pin_retry();
    test_audio_route_file();
    test_audio_route_ready();
    test_platform_battery_full();
    test_card_boot_sector_fingerprint();
    test_classic_media_prewarm();
    test_persistent_performance_flags();
    test_power_only_toggles_hold();
    test_power_quick_menu_default();
    test_locked_dark_button_wake();
    test_locked_dark_wheel_wakes_and_swallows();
    test_wheel_one_packet_per_change();
    test_unlocked_wake_and_delivery();
    test_hold_blocks_lit_input();
    test_guest_hold_sync();
    test_physical_button_contract();
    test_chord_contract();
    test_emulated_input_fifo();
    test_pad_zones_and_idle_recovery();
    test_stale_guest_power_and_immediate_level();
    test_startup_hold_and_quick_menu();
    test_guest_timeout_and_redarken();
    test_host_power_inheritance();
    test_dark_picture_shown_with_the_light();
    test_restart_screen_is_lit();

    printf("test-emulator-hal: all tests passed\n");
    return 0;
}
