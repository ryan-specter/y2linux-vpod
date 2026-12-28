/* SPDX-License-Identifier: GPL-2.0-only */
/* Iridium low-battery clock-only Connect to Power mode.
 *
 * At host battery <= 1% Iridium stops the guest/menu, radios, FM tuner,
 * audio and extra cores, and paints the Classic Connect to Power screen with
 * only the current time in the active light/dark theme. Charging back to 3%
 * above 3.6 V restores the services and restarts the Iridium selector. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "iridium-lowpower-logic.h"
#include "iridium-lowpower-render.h"
#include "iridium-power.h"
#include "iridium-scaler.h"
#include "iridium-theme.h"

#define POWER_JSON_DEFAULT "/run/y2/power.json"
#define BAT_DIR_DEFAULT "/sys/class/power_supply/BAT0"
#define USB_ONLINE_DEFAULT "/sys/class/power_supply/y2-usb-presence/online"
#define CHARGED_DEFAULT "/run/podium/charged"
#define LOCK_DEFAULT "/run/iridium-lowpower.lock"
#define CPU_POLICY_DEFAULT "/sys/devices/system/cpu/cpufreq/policy0"
#define LIGHT_MS 10000
#define MAX_INPUTS 32

static int fb = -1, tty = -1;
static struct fb_fix_screeninfo fix;
static struct fb_var_screeninfo var;
static unsigned char *pixels;
static struct surface lp_surface;
static uint32_t lp_src[IR_LP_W * IR_LP_H];
static uint32_t lp_out[480 * 360];
static struct input_fds {
    int fd[MAX_INPUTS];
    int n;
} g_in;
static int active, lit, parked_cpus, cpu_saved;
static int wifi_was_on, bt_was_on;
static char saved_governor[64], saved_max_freq[32];
static long long last_activity_ms;
static int last_dark = -1;
static char last_clock[8] = "";
static volatile sig_atomic_t stop_flag;

static const char *env_path(const char *name, const char *def)
{
    const char *v = getenv(name);
    return v && *v ? v : def;
}

static int read_text(const char *path, char *buf, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, buf, size - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = 0;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' '))
        buf[--n] = 0;
    return 0;
}

static int read_int_file(const char *path, int *out)
{
    char buf[64];
    if (read_text(path, buf, sizeof buf))
        return -1;
    char *end;
    errno = 0;
    long n = strtol(buf, &end, 10);
    if (errno || end == buf || *end)
        return -1;
    *out = (int)n;
    return 0;
}

static void write_sysfs(const char *path, const char *value)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0)
        return;
    size_t n = strlen(value);
    if (write(fd, value, n) != (ssize_t)n) { /* best effort */ }
    close(fd);
}

static int json_int(const char *text, const char *key, int *out)
{
    char pat[48];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(text, pat);
    if (!p)
        return -1;
    p = strchr(p + strlen(pat), ':');
    if (!p)
        return -1;
    *out = atoi(p + 1);
    return 0;
}

static int json_true(const char *text, const char *key)
{
    char pat[48];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(text, pat);
    if (!p)
        return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p)
        return 0;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\n')
        p++;
    return strncmp(p, "true", 4) == 0;
}

static int read_power(struct ir_lp_power *p)
{
    memset(p, 0, sizeof *p);
    p->pct = -1;
    char text[4096], path[512];
    if (read_text(env_path("IRIDIUM_POWER_JSON", POWER_JSON_DEFAULT), text, sizeof text) == 0) {
        const char *b = strstr(text, "\"battery\":{");
        if (!b)
            b = text;
        int pct;
        if (json_int(b, "percent", &pct) == 0) {
            p->pct = pct;
            p->valid = true;
        }
        if (json_true(b, "charging") || json_true(b, "full_latched") ||
            strstr(b, "\"status\":\"Charging\"") || strstr(b, "\"status\":\"Full\""))
            p->charging = true;
    }
    const char *bat = env_path("IRIDIUM_BAT_DIR", BAT_DIR_DEFAULT);
    if (!p->valid) {
        int pct;
        snprintf(path, sizeof path, "%s/capacity", bat);
        if (read_int_file(path, &pct) == 0 && pct >= 0 && pct <= 100) {
            p->pct = pct;
            p->valid = true;
        }
    }
    int uv;
    snprintf(path, sizeof path, "%s/voltage_now", bat);
    if (read_int_file(path, &uv) == 0 && uv > 0)
        p->uv = uv;
    int online;
    if (read_int_file(env_path("IRIDIUM_USB_ONLINE", USB_ONLINE_DEFAULT), &online) == 0 && online > 0)
        p->online = true;
    if (access(env_path("IRIDIUM_CHARGED_PATH", CHARGED_DEFAULT), F_OK) == 0)
        p->charging = true;
    if (p->charging)
        p->online = true;
    return p->valid ? 0 : -1;
}

static void logline(const char *msg)
{
    dprintf(STDERR_FILENO, "iridium-lowpower: %s\n", msg);
}

static void run_cmd(const char *cmd)
{
    int r = system(cmd);
    (void)r;
}

static void kill_name(const char *name)
{
    char cmd[128];
    snprintf(cmd, sizeof cmd, "kill $(pidof %s 2>/dev/null) 2>/dev/null || :", name);
    run_cmd(cmd);
}

static void cpu_low(void)
{
    const char *policy = env_path("IRIDIUM_CPUFREQ_POLICY", CPU_POLICY_DEFAULT);
    char path[512];
    snprintf(path, sizeof path, "%s/scaling_governor", policy);
    if (read_text(path, saved_governor, sizeof saved_governor) == 0)
        write_sysfs(path, "powersave\n");
    snprintf(path, sizeof path, "%s/scaling_max_freq", policy);
    (void)read_text(path, saved_max_freq, sizeof saved_max_freq);
    for (unsigned n = 1; n < 4; n++) {
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%u/online", n);
        int online = 0;
        if (read_int_file(path, &online) == 0 && online == 1) {
            write_sysfs(path, "0\n");
            parked_cpus |= 1 << n;
        }
    }
    cpu_saved = 1;
}

static void cpu_restore(void)
{
    if (!cpu_saved)
        return;
    char path[512], value[80];
    for (unsigned n = 1; n < 4; n++) {
        if (!(parked_cpus & (1 << n)))
            continue;
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%u/online", n);
        write_sysfs(path, "1\n");
    }
    parked_cpus = 0;
    const char *policy = env_path("IRIDIUM_CPUFREQ_POLICY", CPU_POLICY_DEFAULT);
    if (saved_governor[0]) {
        snprintf(path, sizeof path, "%s/scaling_governor", policy);
        snprintf(value, sizeof value, "%s\n", saved_governor);
        write_sysfs(path, value);
    }
    if (saved_max_freq[0]) {
        snprintf(path, sizeof path, "%s/scaling_max_freq", policy);
        snprintf(value, sizeof value, "%s\n", saved_max_freq);
        write_sysfs(path, value);
    }
    cpu_saved = 0;
}

static int display_open(void)
{
    if (pixels)
        return 0;
    fb = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fb < 0)
        return -1;
    if (ioctl(fb, FBIOGET_FSCREENINFO, &fix) || ioctl(fb, FBIOGET_VSCREENINFO, &var) ||
        var.xres != 480 || var.yres != 360 || (var.bits_per_pixel != 16 && var.bits_per_pixel != 32) ||
        fix.type != FB_TYPE_PACKED_PIXELS || fix.visual != FB_VISUAL_TRUECOLOR ||
        !fix.smem_len || fix.smem_len > 4 * 1024 * 1024)
        goto fail;
    pixels = mmap(NULL, fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    if (pixels == MAP_FAILED) {
        pixels = NULL;
        goto fail;
    }
    tty = open("/dev/tty0", O_RDWR | O_CLOEXEC);
    if (tty >= 0)
        ioctl(tty, KDSETMODE, KD_GRAPHICS);
    return 0;
fail:
    close(fb);
    fb = -1;
    return -1;
}

static unsigned component(unsigned v, struct fb_bitfield field)
{
    return field.length ? (v >> (8 - field.length)) << field.offset : 0;
}

static void rectangle(unsigned x, unsigned y, unsigned width, unsigned height, unsigned rgb)
{
    unsigned bytes = var.bits_per_pixel / 8;
    uint32_t pixel = component((rgb >> 16) & 255, var.red) |
                     component((rgb >> 8) & 255, var.green) |
                     component(rgb & 255, var.blue) | component(255, var.transp);
    if (!pixels || x + width > var.xres || y + height > var.yres)
        return;
    for (unsigned row = y; row < y + height; row++)
        for (unsigned col = x; col < x + width; col++) {
            size_t at = (row + var.yoffset) * fix.line_length + (col + var.xoffset) * bytes;
            for (unsigned k = 0; k < bytes; k++)
                pixels[at + k] = pixel >> (8 * k);
        }
}

static void blit_frame(void)
{
    for (unsigned y = 0; y < 360; y++)
        for (unsigned x = 0; x < 480; x++)
            rectangle(x, y, 1, 1, lp_out[y * 480 + x] & 0xffffffu);
}

static void draw_clock(int force)
{
    if (!pixels)
        return;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char clock[8];
    snprintf(clock, sizeof clock, "%02d:%02d", tm.tm_hour, tm.tm_min);
    int dark = iridium_theme_is_dark();
    if (!force && dark == last_dark && strcmp(clock, last_clock) == 0)
        return;
    snprintf(last_clock, sizeof last_clock, "%s", clock);
    last_dark = dark;
    ir_lowpower_screen(lp_src, clock, dark);
    struct ir_scale_out out = { lp_out, 480, 360, 480 * (int)sizeof(uint32_t) };
    ir_present_240p(&out, lp_src, &lp_surface, ir_upscale_setting(), ir_enhance_setting());
    blit_frame();
}

static void display_close(void)
{
    if (pixels) {
        rectangle(0, 0, 480, 360, 0);
        munmap(pixels, fix.smem_len);
        pixels = NULL;
    }
    if (tty >= 0) {
        ioctl(tty, KDSETMODE, KD_TEXT);
        close(tty);
        tty = -1;
    }
    if (fb >= 0) {
        close(fb);
        fb = -1;
    }
}

static void inputs_open(struct input_fds *in)
{
    in->n = 0;
    for (unsigned n = 0; n < MAX_INPUTS; n++) {
        char path[64];
        snprintf(path, sizeof path, "/dev/input/event%u", n);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0)
            in->fd[in->n++] = fd;
    }
}

static void inputs_close(struct input_fds *in)
{
    for (int i = 0; i < in->n; i++)
        close(in->fd[i]);
    in->n = 0;
}

static void enter_lowpower(void)
{
    logline("low battery: entering clock-only Connect to Power");
    run_cmd("/usr/bin/podium-radio-ctl fm-power off >/dev/null 2>&1 || :");
    run_cmd("/etc/init.d/S90conduit stop >/dev/null 2>&1 || :");
    kill_name("podium-radio");
    kill_name("podium-emulator");
    kill_name("runner-y2");
    kill_name("iridium-youtube");
    kill_name("podium-wireless");
    kill_name("podium-thermal");
    kill_name("podium-powerlink");
    kill_name("podium-radio-ctl");

    char buf[32];
    wifi_was_on = read_text("/sys/class/net/wlan0/operstate", buf, sizeof buf) == 0 &&
                  strcmp(buf, "up") == 0;
    bt_was_on = access("/sys/class/bluetooth/hci0", F_OK) == 0;
    run_cmd("/usr/sbin/y2-radio bluetooth off-runtime >/dev/null 2>&1 || :");
    run_cmd("/usr/sbin/y2-radio wifi off-runtime >/dev/null 2>&1 || :");

    cpu_low();
    usleep(400000);
    iridium_tz_apply();
    if (display_open() == 0) {
        ir_pwr_backlight_write(ir_pwr_host_level());
        lit = 1;
        last_activity_ms = ir_pwr_now_ms();
        last_dark = -1;
        last_clock[0] = 0;
        draw_clock(1);
    }
    inputs_open(&g_in);
    active = 1;
}

static void leave_lowpower(void)
{
    logline("charged to 3%: leaving clock-only mode");
    inputs_close(&g_in);
    if (fb >= 0)
        display_close();
    lit = 0;
    ir_pwr_backlight_write(ir_pwr_host_level());
    cpu_restore();
    if (wifi_was_on)
        run_cmd("/usr/sbin/y2-radio wifi on >/dev/null 2>&1 || :");
    if (bt_was_on)
        run_cmd("/usr/sbin/y2-radio bluetooth on >/dev/null 2>&1 || :");
    run_cmd("/etc/init.d/S90conduit start >/dev/null 2>&1 || :");
    last_clock[0] = 0;
    active = 0;
}

static void on_signal(int sig)
{
    (void)sig;
    stop_flag = 1;
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--check") == 0) {
        struct ir_lp_power p;
        if (read_power(&p))
            return 2;
        puts(ir_lp_should_enter(&p) ? "enter" : ir_lp_should_recover(&p) ? "recover" : "idle");
        return 0;
    }

    const char *lock_path = env_path("IRIDIUM_LOWPOWER_LOCK", LOCK_DEFAULT);
    int lock_fd = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC, 0644);
    if (lock_fd < 0)
        return 1;
    if (flock(lock_fd, LOCK_EX | LOCK_NB) < 0) {
        close(lock_fd);
        return 0;
    }
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    long long next_poll = 0, next_draw = 0;
    while (!stop_flag) {
        long long now = ir_pwr_now_ms();
        if (now >= next_poll) {
            struct ir_lp_power p;
            if (read_power(&p) == 0) {
                if (!active && ir_lp_should_enter(&p))
                    enter_lowpower();
                else if (active && ir_lp_should_recover(&p))
                    leave_lowpower();
            }
            next_poll = now + 1000;
        }
        if (!active) {
            poll(NULL, 0, 300);
            continue;
        }
        int timeout_ms = ir_pwr_timeout_ms();
        if (timeout_ms <= 0)
            timeout_ms = LIGHT_MS;      /* never keep the clock lit at 1% battery */
        if (lit && now - last_activity_ms >= timeout_ms) {
            ir_pwr_backlight_write(0);
            lit = 0;
        }
        if (lit && fb >= 0 && now >= next_draw) {
            draw_clock(0);
            next_draw = now + 1000;
        }
        struct pollfd pfds[MAX_INPUTS];
        int nf = g_in.n;
        for (int i = 0; i < nf; i++) {
            pfds[i].fd = g_in.fd[i];
            pfds[i].events = POLLIN;
            pfds[i].revents = 0;
        }
        int pr = poll(pfds, (nfds_t)nf, 200);
        if (pr > 0) {
            int woke = 0;
            for (int i = 0; i < nf; i++) {
                if (pfds[i].revents & (POLLIN | POLLERR | POLLHUP)) {
                    struct input_event ev[16];
                    while (read(g_in.fd[i], ev, sizeof ev) > 0) { /* drain */ }
                    woke = 1;
                }
            }
            if (woke) {
                last_activity_ms = ir_pwr_now_ms();
                if (!lit) {
                    ir_pwr_backlight_write(ir_pwr_host_level());
                    lit = 1;
                }
                next_draw = 0;
            }
        }
    }
    if (active)
        leave_lowpower();
    close(lock_fd);
    return 0;
}
