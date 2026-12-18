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
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define main podium_emulator_main
#include "../podium-emulator.c"
#undef main

/* ---- redirected files and fake monotonic time ---- */

static const char *T_BACKLIGHT = "/tmp/podium-test-backlight";
static const char *T_GUEST_POWER = "/tmp/podium-test-guest-power";
static const char *T_BRIGHTNESS = "/tmp/podium-test-brightness";
static const char *T_CLICK = "/tmp/podium-test-click";

static long long g_fake_ms = 1000000;

extern int __real_open(const char *path, int flags, ...);
extern FILE *__real_fopen(const char *path, const char *mode);
extern int __real_clock_gettime(clockid_t clk, struct timespec *ts);

int __wrap_open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (strcmp(path, "/sys/class/backlight/y2-backlight/brightness") == 0)
        path = T_BACKLIGHT;
    else if (strcmp(path, "/run/podium/guest-power") == 0)
        path = T_GUEST_POWER;
    else if (strcmp(path, "/data/iridium/brightness") == 0)
        path = T_BRIGHTNESS;
    else if (strcmp(path, "/data/iridium/click") == 0)
        path = T_CLICK;
    return __real_open(path, flags, mode);
}

FILE *__wrap_fopen(const char *path, const char *mode)
{
    if (strcmp(path, "/data/podium/logs/emulator.log") == 0)
        return __real_fopen("/dev/null", mode);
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
static pthread_t g_wheel_thread;

static void advance_ms(long long ms) { g_fake_ms += ms; }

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
    wheel_pad_compass = IWP_COMPASS_NONE;
    wheel_pad_last_ms = 0;
    swallow_wake_release = 0;
    swallow_wake_code = 0;
    menu_down_ms = 0;
    menu_is_down = 0;
    leave_armed = 0;
    g_last_input_s = 0;
    g_key_synthetic = 0;
    iwp_prepare(&wheel_follow);
    set_guest_power("active\n");
    set_backlight(0);
    drain_guest(tmp, sizeof tmp);
}

/* ---- tests ---- */

static void test_power_only_toggles_hold(void)
{
    reset_state();
    hal.held = 0;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);

    send_key(KEY_POWER, 1);
    expect_guest("L", 1, "power locks and sends only L");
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
    if (hal.held || hal.dark || hal.wake_until_ms != 0) {
        printf("FAIL: power unlock changed panel state: held=%d dark=%d wake=%lld\n",
               hal.held, hal.dark, hal.wake_until_ms);
        exit(1);
    }
    expect_backlight(20, "power unlock leaves backlight unchanged");

    /* Power is never blocked by hold, and never changes a dark panel. */
    reset_state();
    hal.held = 1;
    hal.dark = 1;
    hal.last_level = 20;
    advance_ms(400);
    send_key(KEY_POWER, 1);
    expect_guest("U", 1, "power unlocks from dark hold");
    if (hal.held || !hal.dark || hal.wake_until_ms != 0) {
        printf("FAIL: dark unlock changed panel: held=%d dark=%d wake=%lld\n",
               hal.held, hal.dark, hal.wake_until_ms);
        exit(1);
    }
    expect_backlight(0, "dark unlock leaves backlight off");

    advance_ms(400);
    send_key(KEY_POWER, 1);
    expect_guest("L", 1, "power locks from dark unlocked");
    if (!hal.held || !hal.dark || hal.wake_until_ms != 0) {
        printf("FAIL: dark lock changed panel: held=%d dark=%d wake=%lld\n",
               hal.held, hal.dark, hal.wake_until_ms);
        exit(1);
    }
    expect_backlight(0, "dark lock leaves backlight off");
    printf("PASS: power only toggles hold\n");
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
    send_key(KEY_BACK, 1);
    expect_guest_empty("fallback wake press is swallowed");
    hal_poll(&g_rt);
    expect_backlight(9, "fallback wake uses last brightness");
    if (hal.wake_until_ms != t2 + 5000) {
        printf("FAIL: fallback wake %lld expected %lld\n",
               hal.wake_until_ms, t2 + 5000);
        exit(1);
    }
    send_key(KEY_BACK, 0);
    expect_guest_empty("fallback wake release is swallowed");
    advance_ms(4999);
    hal_poll(&g_rt);
    expect_backlight(9, "fallback wake stays lit before 5 s");
    advance_ms(1);
    hal_poll(&g_rt);
    expect_backlight(0, "fallback wake darkens at 5 s");
    printf("PASS: locked dark button wake\n");
}

static void test_locked_dark_wheel_ignored(void)
{
    reset_state();
    hal.held = 1;
    hal.dark = 1;
    hal.last_level = 17;
    hal.guest_lit = 1;
    hal.guest_timeout_ms = 3000;
    set_backlight(0);

    send_key(KEY_DOWN, 1);
    expect_guest_empty("locked dark step wheel is swallowed");
    if (!hal.dark || hal.wake_until_ms != 0) {
        printf("FAIL: locked dark step wheel woke panel\n");
        exit(1);
    }
    send_key(KEY_DOWN, 0);
    expect_guest_empty("locked dark step wheel release is swallowed");
    expect_backlight(0, "locked dark step wheel leaves backlight off");

    pad_enable();
    pad_touch(1 << 4);
    expect_guest_empty("locked dark pad touch is swallowed");
    if (!hal.dark || hal.wake_until_ms != 0) {
        printf("FAIL: locked dark pad touch woke panel\n");
        exit(1);
    }
    expect_backlight(0, "locked dark pad touch leaves backlight off");
    pad_lift();
    expect_guest_empty("locked dark pad lift is swallowed");
    printf("PASS: locked dark wheel ignored\n");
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

static void test_suppression_only_held_dark(void)
{
    /* held=1, dark=0: input flows through untouched. */
    reset_state();
    hal.held = 1;
    hal.dark = 0;
    hal.guest_level = 20;
    hal.last_level = 20;
    hal.guest_lit = 1;
    set_backlight(20);

    send_key(KEY_ENTER, 1);
    expect_guest("\n", 1, "held lit button reaches guest");
    send_key(KEY_ENTER, 0);
    expect_guest("\0", 1, "held lit button release reaches guest");
    send_key(KEY_BACK, 1);
    expect_guest("M", 1, "held lit menu reaches guest");
    send_key(KEY_BACK, 0);
    expect_guest("m", 1, "held lit menu release reaches guest");
    send_key(KEY_VOLUMEUP, 1);
    expect_guest("V", 1, "held lit volume reaches guest");
    send_key(KEY_VOLUMEUP, 0);
    expect_guest("v", 1, "held lit volume release reaches guest");
    send_key(KEY_DOWN, 1);
    expect_guest("e", 1, "held lit step wheel reaches guest");
    send_key(KEY_DOWN, 0);
    expect_guest_empty("held lit step wheel release sends nothing");
    expect_backlight(20, "held lit input leaves backlight unchanged");
    if (hal.dark || hal.wake_until_ms != 0) {
        printf("FAIL: held lit input changed panel state\n");
        exit(1);
    }

    pad_enable();
    pad_touch(1 << 4);
    expect_guest_has('@', "held lit pad touch reaches guest");
    pad_lift();
    expect_guest_has('&', "held lit pad lift reaches guest");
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
    printf("PASS: suppression only held and dark\n");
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

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    unsetenv("PODIUM_KEEP_AWAKE");
    write_text_file(T_BRIGHTNESS, "32\n");
    write_text_file(T_CLICK, "off\n");
    write_text_file(T_GUEST_POWER, "active\n");
    write_text_file(T_BACKLIGHT, "0\n");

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

    test_power_only_toggles_hold();
    test_locked_dark_button_wake();
    test_locked_dark_wheel_ignored();
    test_unlocked_wake_and_delivery();
    test_suppression_only_held_dark();
    test_stale_guest_power_and_immediate_level();
    test_guest_timeout_and_redarken();

    printf("test-emulator-hal: all tests passed\n");
    return 0;
}
