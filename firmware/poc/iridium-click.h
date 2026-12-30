/*
 * iridium-click.h: the click wheel's click, for every Iridium screen.
 *
 * An iPod clicks a small piezo speaker as the wheel turns. The Y2 has no
 * piezo but has a vibration motor ("regulator-haptic", a force-feedback input
 * device), so each click is a 5 ms pulse of the motor: felt in the hand where
 * the iPod's was heard, at the same moments.
 *
 * The iPod's own Settings > Clicker decides whether there are clicks at all.
 * While the vPod runs, the front end pulses the motor exactly when the
 * firmware pulses its piezo (click_pulse) and notes in CLICK_SETTING whether
 * it does ("on" or "off"). Iridium's own screens follow that note (click), so
 * one setting covers both; without a note they click, as a new iPod does.
 * Readers re-check the file at most once a second.
 *
 * Header-only, so the static front ends each get their own copy:
 *   click_init()   find the motor and upload the pulse (cheap to call again)
 *   click()        one click, if the vPod's clicker is on; never blocks
 *   click_pulse()  one click because the piezo fired
 *   click_note()   record whether the vPod clicks
 * Nothing is written while the motor is missing.
 */
#ifndef IRIDIUM_CLICK_H
#define IRIDIUM_CLICK_H

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include "../devices/device.h"

#define CLICK_SETTING   IR_DEV_STATE_DIR "/vpod-clicker"
/* Set while the vPod guest runs; Iridium menus must not rumble over it. */
#define CLICK_GUEST_ACTIVE IR_DEV_RUN_DIR "/guest-clicker-active"
#define CLICK_DEVICE    "regulator-haptic"
#define CLICK_PULSE_MS  5        /* a tick, not a buzz */
#define CLICK_GAP_MS    20       /* a fast turn sends steps closer than this: merge them */

static struct {
    int fd;                  /* the motor's event device, -1 when absent */
    int effect;              /* the uploaded effect id */
    int on;                  /* the setting, re-read once a second */
    long long checked_ms;    /* when the setting was last read */
    long long last_ms;       /* the last pulse, to merge steps */
} click_state = { -1, -1, 1, 0, 0 };

/* Milliseconds on the monotonic clock. */
static __attribute__((unused)) long long click_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Re-read the setting when it is older than a second. */
static __attribute__((unused)) void click_setting(void)
{
    long long t = click_now_ms();
    if (t - click_state.checked_ms < 1000 && click_state.checked_ms)
        return;
    click_state.checked_ms = t;
    char text[16] = "";
    int fd = open(CLICK_SETTING, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, text, sizeof text - 1);
        close(fd);
        text[n > 0 ? n : 0] = 0;
    }
    click_state.on = strncmp(text, "off", 3) != 0;
}

/* Find the vibration motor and upload a short full-strength rumble. */
static __attribute__((unused)) void click_init(void)
{
    if (click_state.fd >= 0)
        return;
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char path[300], name[64] = "";
        if (strncmp(e->d_name, "event", 5))
            continue;
        snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
        int fd = open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0)
            continue;
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        if (strcmp(name, CLICK_DEVICE)) {
            close(fd);
            continue;
        }
        struct ff_effect fx;
        memset(&fx, 0, sizeof fx);
        fx.type = FF_RUMBLE;
        fx.id = -1;
        fx.u.rumble.strong_magnitude = 0xffff;
        fx.u.rumble.weak_magnitude = 0xffff;
        fx.replay.length = CLICK_PULSE_MS;
        if (ioctl(fd, EVIOCSFF, &fx) < 0) {
            close(fd);
            continue;
        }
        click_state.fd = fd;
        click_state.effect = fx.id;
        break;
    }
    if (d)
        closedir(d);
}

/* Start one pulse (the motor stops by itself after it). */
static __attribute__((unused)) void click_pulse(void)
{
    click_init();
    if (click_state.fd < 0)
        return;
    long long t = click_now_ms();
    if (t - click_state.last_ms < CLICK_GAP_MS)
        return;
    click_state.last_ms = t;
    struct input_event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = EV_FF;
    ev.code = (unsigned short)click_state.effect;
    ev.value = 1;
    if (write(click_state.fd, &ev, sizeof ev) < 0) { /* a busy motor drops a click */ }
}

/* One click of an Iridium screen, if the vPod's clicker is on. */
static __attribute__((unused)) void click(void)
{
    if (access(CLICK_GUEST_ACTIVE, F_OK) == 0)
        return;
    click_setting();
    if (click_state.on)
        click_pulse();
}

/* Record whether the vPod's clicker is on; writes only when it changes. */
static __attribute__((unused)) void click_note(int on)
{
    static int noted = -1;
    if (on == noted)
        return;
    FILE *f = fopen(CLICK_SETTING ".new", "we");
    if (!f)
        return;
    fputs(on ? "on\n" : "off\n", f);
    if (fclose(f) == 0 && rename(CLICK_SETTING ".new", CLICK_SETTING) == 0)
        noted = on;
}

#endif
