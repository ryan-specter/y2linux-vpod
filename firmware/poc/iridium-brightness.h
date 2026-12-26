/*
 * iridium-brightness.h: the owner's panel brightness, for every Iridium screen.
 *
 * The panel's backlight takes levels 0-32. Each system asks for its own level
 * (the iPod software's Brightness slider, Rockbox's backlight setting, the
 * menu's full light); the owner's setting in Iridium > Settings > Brightness
 * scales all of them, so "half" means half of whatever the system asked for,
 * and a system's own slider keeps working underneath it.
 *
 * The setting is BRIGHTNESS_SETTING, a number 1-32 (absent: 32, full). It is
 * re-read at most once a second.
 *
 *   brightness_scale(level)   the level to write for a requested level
 *   brightness_setting()      the setting itself (1-32)
 *   brightness_set(value)     store a new setting (clamped to 1-32)
 */
#ifndef IRIDIUM_BRIGHTNESS_H
#define IRIDIUM_BRIGHTNESS_H

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../devices/device.h"

#define BRIGHTNESS_SETTING IR_DEV_STATE_DIR "/brightness"

/* The last value read and when; a write updates both so the change is
 * visible at once instead of waiting for the next one-second re-read. */
static int brightness_cached = 32;
static time_t brightness_checked;

/* The stored setting, 1-32 (32 when absent or unreadable). */
static __attribute__((unused)) int brightness_setting(void)
{
    time_t t = time(NULL);
    if (brightness_checked && t == brightness_checked)
        return brightness_cached;
    brightness_checked = t;
    char text[16] = "";
    int fd = open(BRIGHTNESS_SETTING, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, text, sizeof text - 1);
        close(fd);
        text[n > 0 ? n : 0] = 0;
    }
    int v = text[0] ? atoi(text) : 32;
    brightness_cached = v < 1 ? 1 : v > 32 ? 32 : v;
    return brightness_cached;
}

/* The level to write for a requested level (0 stays 0: dark is dark). */
static __attribute__((unused)) unsigned brightness_scale(unsigned level)
{
    if (!level)
        return 0;
    unsigned out = (level * (unsigned)brightness_setting() + 16) / 32;
    return out ? out : 1;
}

/* The panel level for a guest's requested level: the guest's own level,
 * capped at the owner's setting. A fresh guest asks full (32) and therefore
 * shows the owner's setting; a guest slider below it shows as asked. This is
 * monotone in level, and a saved guest level is a fixed point (setting ==
 * level shows level), so the next boot keeps the brightness the owner chose. */
static __attribute__((unused)) unsigned brightness_guest(unsigned level)
{
    int setting = brightness_setting();
    if (level > (unsigned)setting)
        return (unsigned)setting;
    return level;
}

/* Store a new setting (1-32). Returns 0 on success. */
static __attribute__((unused)) int brightness_set(int value)
{
    char text[8];
    value = value < 1 ? 1 : value > 32 ? 32 : value;
    mkdir(IR_DEV_STATE_DIR, 0755);
    int fd = open(BRIGHTNESS_SETTING ".new", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    int n = snprintf(text, sizeof text, "%d\n", value);
    int ok = write(fd, text, (size_t)n) == n;
    close(fd);
    if (!ok || rename(BRIGHTNESS_SETTING ".new", BRIGHTNESS_SETTING) < 0)
        return -1;
    brightness_cached = value;
    brightness_checked = time(NULL);
    return 0;
}

#endif
