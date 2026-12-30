/*
 * iridium-power.h: lock, backlight timeout and brightness for every Iridium
 * screen that owns the panel (the selector and its pages, the radio and
 * YouTube menus, and the desktop).
 *
 * A guest firmware owns its own panel while it runs. The front end learns two
 * things from it and stores them for the host screens:
 *
 *   backlight-timeout  seconds the guest kept a lit screen lit before it
 *                      turned the light off; 0 means the guest never times
 *                      out. Absent: IR_PWR_DEFAULT_TIMEOUT_MS.
 *   backlight-level    the guest's brightness setting (1-32), never its idle
 *                      dim. Absent: 32.
 *
 * The guest's hold switch is /run/podium/guest-hold, shared with the runner
 * and the emulator, so a locked guest returns to a locked menu and Power in
 * the menu writes the same switch. All host screens read it live.
 *
 * The host's own light: ir_pwr_host_enter() lights the panel at the stored
 * level, ir_pwr_host_activity() wakes and restarts the idle timer (and says
 * when a key press was used up by that), and
 * ir_pwr_host_tick() turns the light off (level 0) after the inherited
 * timeout, locked or not. ir_pwr_host_power_press() is the Hold button: a
 * dark panel wakes without toggling; a lit panel toggles the lock.
 *
 * All paths can be overridden at compile time for host tests.
 */
#ifndef IRIDIUM_POWER_H
#define IRIDIUM_POWER_H

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../devices/device.h"

#ifndef IRIDIUM_BACKLIGHT_PATH
#define IRIDIUM_BACKLIGHT_PATH IR_DEV_BACKLIGHT_PATH
#endif
#ifndef IRIDIUM_POWER_STATE_DIR
#define IRIDIUM_POWER_STATE_DIR IR_DEV_STATE_DIR
#endif
#ifndef IRIDIUM_POWER_HOLD_FILE
#define IRIDIUM_POWER_HOLD_FILE IR_DEV_RUN_DIR "/guest-hold"
#endif

#define IR_PWR_LEVEL_MAX 32u
/* iPod classic, OSOS and RepriseOS default: 10 seconds. Rockbox defaults
 * to 5 seconds (firmware/backlight.c backlight_timeout_normal = 5*HZ), and
 * its setting accepts 1 to 90 seconds (up to 120 in some builds) or On.
 * One hour is the largest value worth storing; Never is stored as 0. */
#define IR_PWR_DEFAULT_TIMEOUT_MS 10000
#define IR_PWR_ROCKBOX_DEFAULT_TIMEOUT_MS 5000
#define IR_PWR_MIN_TIMEOUT_MS 1000
#define IR_PWR_MAX_TIMEOUT_MS 3600000
#define IR_PWR_DEBOUNCE_MS 300

#define IR_PWR_FN static __attribute__((unused))

/* Milliseconds on the monotonic clock. */
IR_PWR_FN long long ir_pwr_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Read a small text number from an absolute path. Returns 0 on success. */
IR_PWR_FN int ir_pwr_read_number(const char *path, int *out)
{
    char text[32] = "";
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, text, sizeof text - 1);
    close(fd);
    if (n <= 0)
        return -1;
    text[n] = 0;
    if (text[0] < '0' || text[0] > '9')
        return -1;
    *out = atoi(text);
    return 0;
}

/* Write a small number and a newline to path. Returns 0 on success. */
IR_PWR_FN int ir_pwr_write_number(const char *path, int value)
{
    char text[16];
    int n = snprintf(text, sizeof text, "%d\n", value);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    int ok = write(fd, text, (size_t)n) == n;
    close(fd);
    return ok ? 0 : -1;
}

/* The full path of one stored value. Returns snprintf's length. */
IR_PWR_FN int ir_pwr_state_path(char *path, size_t len, const char *name)
{
    return snprintf(path, len, "%s/%s", IRIDIUM_POWER_STATE_DIR, name);
}

/* Store one value for the host screens, making the folder when needed. */
IR_PWR_FN int ir_pwr_write_state(const char *name, int value)
{
    char path[160];
    mkdir(IRIDIUM_POWER_STATE_DIR, 0755);
    ir_pwr_state_path(path, sizeof path, name);
    return ir_pwr_write_number(path, value);
}

/* Stored guest timeout in ms: -1 absent/unreadable, 0 never, >0 ms. */
IR_PWR_FN int ir_pwr_stored_timeout_ms(void)
{
    char path[160];
    int sec;
    ir_pwr_state_path(path, sizeof path, "backlight-timeout");
    if (ir_pwr_read_number(path, &sec) != 0)
        return -1;
    if (sec <= 0)
        return 0;
    if (sec > IR_PWR_MAX_TIMEOUT_MS / 1000)
        sec = IR_PWR_MAX_TIMEOUT_MS / 1000;
    return sec * 1000;
}

/* The timeout a host screen uses: inherited, or 10 s before one is known.
 * Cached for a second: the tick runs at 60 Hz on the desktop and must not
 * open files on every pass. */
IR_PWR_FN int ir_pwr_timeout_ms(void)
{
    static long long checked = -1;
    static int cached = IR_PWR_DEFAULT_TIMEOUT_MS;
    long long now = ir_pwr_now_ms();
    if (checked < 0 || now - checked >= 1000 || now < checked) {
        int ms = ir_pwr_stored_timeout_ms();
        cached = ms < 0 ? IR_PWR_DEFAULT_TIMEOUT_MS : ms;
        checked = now;
    }
    return cached;
}

/* The firmware default a guest uses before its own timeout is known:
 * Rockbox 5 s, iPod classic / OSOS / RepriseOS 10 s. */
IR_PWR_FN int ir_pwr_default_timeout_ms(int rockbox)
{
    return rockbox ? IR_PWR_ROCKBOX_DEFAULT_TIMEOUT_MS : IR_PWR_DEFAULT_TIMEOUT_MS;
}

/* 1 when a measured guest light-off duration is a timeout to remember.
 * Rockbox allows 1..90 s (or more); OSOS allows 2..30 s; Never has no
 * light-off event. Durations below 1 s and above one hour are ignored. */
IR_PWR_FN int ir_pwr_timeout_learnable(long long ms)
{
    return ms >= IR_PWR_MIN_TIMEOUT_MS && ms <= IR_PWR_MAX_TIMEOUT_MS;
}

/* Remember the guest's timeout in whole seconds (0 = never). A small
 * positive value rounds up to 1 s and never turns into 0 (Always On). */
IR_PWR_FN void ir_pwr_save_timeout_ms(long long ms)
{
    if (ms > IR_PWR_MAX_TIMEOUT_MS)
        ms = IR_PWR_MAX_TIMEOUT_MS;
    int sec = ms <= 0 ? 0 : (int)((ms + 500) / 1000);
    if (ms > 0 && sec < 1)
        sec = 1;
    if (ir_pwr_stored_timeout_ms() == sec * 1000)
        return;
    (void)ir_pwr_write_state("backlight-timeout", sec);
}

/* Last guest brightness (1-32), or 0 when none has been stored. */
IR_PWR_FN int ir_pwr_stored_level(void)
{
    char path[160];
    int level;
    ir_pwr_state_path(path, sizeof path, "backlight-level");
    if (ir_pwr_read_number(path, &level) != 0 || level < 1)
        return 0;
    if (level > (int)IR_PWR_LEVEL_MAX)
        level = (int)IR_PWR_LEVEL_MAX;
    return level;
}

/* The level host screens light the panel at. */
IR_PWR_FN unsigned ir_pwr_host_level(void)
{
    int level = ir_pwr_stored_level();
    return level > 0 ? (unsigned)level : IR_PWR_LEVEL_MAX;
}

/* Remember the guest's panel level (clamped to 1-32). */
IR_PWR_FN void ir_pwr_save_level(unsigned level)
{
    if (level < 1)
        level = 1;
    if (level > IR_PWR_LEVEL_MAX)
        level = IR_PWR_LEVEL_MAX;
    if (ir_pwr_stored_level() == (int)level)
        return;
    (void)ir_pwr_write_state("backlight-level", (int)level);
}

/* Set the panel light, 0 (off) to 32 (scaled to device max). A missing control is ignored. */
IR_PWR_FN void ir_pwr_backlight_write(unsigned level)
{
    if (level > IR_PWR_LEVEL_MAX)
        level = IR_PWR_LEVEL_MAX;
    unsigned hw = level;
    if (IR_DEV_BACKLIGHT_MAX != IR_PWR_LEVEL_MAX) {
        hw = level ? ((level * IR_DEV_BACKLIGHT_MAX + (IR_PWR_LEVEL_MAX / 2)) / IR_PWR_LEVEL_MAX) : 0;
        if (level && hw == 0)
            hw = 1;
        if (hw > IR_DEV_BACKLIGHT_MAX)
            hw = IR_DEV_BACKLIGHT_MAX;
    }
    int fd = open(IRIDIUM_BACKLIGHT_PATH, O_WRONLY | O_CLOEXEC);
    if (fd < 0)
        return;
    char text[12];
    int n = snprintf(text, sizeof text, "%u\n", hw);
    if (write(fd, text, (size_t)n) != n) { /* best effort */ }
    close(fd);
}

/* The shared Hold switch, read from the same file the runner and emulator
 * use. A missing file is unlocked. Cached for 200 ms so a 60 Hz input loop
 * does not read the file on every pass. */
static struct {
    long long checked;
    int cached;
} ir_pwr_lock_cache = { -1, 0 };

IR_PWR_FN int ir_pwr_locked(void)
{
    long long now = ir_pwr_now_ms();
    if (ir_pwr_lock_cache.checked >= 0 && now >= ir_pwr_lock_cache.checked &&
        now - ir_pwr_lock_cache.checked < 200)
        return ir_pwr_lock_cache.cached;
    char c = 0;
    int locked = 0;
    int fd = open(IRIDIUM_POWER_HOLD_FILE, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, &c, 1);
        close(fd);
        locked = n == 1 && c == '1';
    }
    ir_pwr_lock_cache.cached = locked;
    ir_pwr_lock_cache.checked = now;
    return locked;
}

/* Set the shared Hold switch; the runner and every host screen read it. */
IR_PWR_FN void ir_pwr_set_locked(int on)
{
    int fd = open(IRIDIUM_POWER_HOLD_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        char text[2] = { on ? '1' : '0', '\n' };
        if (write(fd, text, sizeof text) != (ssize_t)sizeof text) { /* best effort */ }
        close(fd);
    }
    ir_pwr_lock_cache.checked = -1;   /* our next read sees this write */
}

/* ---- the host's own panel light and Hold toggle ---- */

static struct {
    int inited;
    int dark;
    long long last_activity_ms;
    long long last_power_ms;
} ir_pwr_host_state = { 0, 0, 0, -1000000 };

/* Light the panel now at the inherited brightness and restart the idle timer. */
IR_PWR_FN void ir_pwr_host_enter(void)
{
    ir_pwr_backlight_write(ir_pwr_host_level());
    ir_pwr_lock_cache.checked = -1;   /* a guest or menu may have changed it */
    ir_pwr_host_state.inited = 1;
    ir_pwr_host_state.dark = 0;
    ir_pwr_host_state.last_activity_ms = ir_pwr_now_ms();
}

/* 1 while the idle timer has the panel's light off. */
IR_PWR_FN int ir_pwr_host_dark(void)
{
    return ir_pwr_host_state.dark;
}

/* Any button or wheel input, or a page that is working on something: wake the
 * panel if dark and restart the timer. Returns 1 when the panel was dark. A
 * key press that did that is used up: the page could not be seen, so the
 * caller must not act on it (a press meant to light the menu would otherwise
 * choose the row it is on, Erase included). */
IR_PWR_FN int ir_pwr_host_activity(void)
{
    if (!ir_pwr_host_state.inited) {
        ir_pwr_host_enter();
        return 0;
    }
    int woke = ir_pwr_host_state.dark;
    if (woke) {
        ir_pwr_host_state.dark = 0;
        ir_pwr_backlight_write(ir_pwr_host_level());
    }
    ir_pwr_host_state.last_activity_ms = ir_pwr_now_ms();
    return woke;
}

/* Turn the light off at the inherited timeout. Call from every UI loop. */
IR_PWR_FN void ir_pwr_host_tick(void)
{
    if (!ir_pwr_host_state.inited) {
        ir_pwr_host_enter();
        return;
    }
    if (ir_pwr_host_state.dark)
        return;
    int timeout = ir_pwr_timeout_ms();
    if (timeout > 0 && ir_pwr_now_ms() - ir_pwr_host_state.last_activity_ms >= timeout) {
        ir_pwr_backlight_write(0);
        ir_pwr_host_state.dark = 1;
    }
}

/* A short press of Power in an Iridium menu. A dark panel wakes and stays in
 * its current lock state; a lit panel toggles Hold. Returns the new state. */
IR_PWR_FN int ir_pwr_host_power_press(void)
{
    long long now = ir_pwr_now_ms();
    if (now - ir_pwr_host_state.last_power_ms < IR_PWR_DEBOUNCE_MS)
        return ir_pwr_locked();
    ir_pwr_host_state.last_power_ms = now;
    if (ir_pwr_host_state.dark) {
        ir_pwr_host_activity();
        return ir_pwr_locked();
    }
    int held = !ir_pwr_locked();
    ir_pwr_set_locked(held);
    if (!ir_pwr_host_state.inited) {
        ir_pwr_host_state.inited = 1;
        ir_pwr_host_state.dark = 0;
    }
    ir_pwr_host_state.last_activity_ms = now;
    return held;
}

#endif
