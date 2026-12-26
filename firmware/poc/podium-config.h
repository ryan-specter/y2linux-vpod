/*
 * podium-config.h — one extension-state directory per foreground system.
 *
 * The guest firmware, Reborn and the Rockbox builds keep their own settings
 * where they always have: retailOS on its virtual disk, Reborn in /data/reborn,
 * Rockbox in .rockbox or .rockbox-<id> on the vPod drive. This header covers
 * the state we add around them (wireless receivers, the selected ALSA route,
 * extension caches), so two systems can never share a receiver list or an
 * audio route by accident.
 *
 * Layout, selected from /data/podium/mode (or PODIUM_MODE):
 *
 *   ipod                 /data/podium/config/ipod
 *   rockbox              /data/podium/config/rockbox
 *   rockbox:<id>         /data/podium/config/rockbox-<id>
 *   linux (Reborn)       /data/podium/config/reborn
 *   anything else        /data/podium/config/default
 *
 * PODIUM_CONFIG_DIR overrides the directory. Within it:
 *
 *   audio-route          the ALSA PCM the player's sink plays to
 *   wireless/            devices.tsv, state, log, start.log
 *   state/, cache/, share/   XDG homes for tools started in that fork
 *   home/                HOME for the same tools
 *
 * The function is safe to call more than once: an existing PODIUM_CONFIG_DIR
 * is respected, and every mkdir is idempotent. It deliberately does not stop
 * or start anything and does not touch the systems' own configuration.
 */
#ifndef PODIUM_CONFIG_H
#define PODIUM_CONFIG_H

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../devices/device.h"

#define PODIUM_CONFIG_ROOT IR_DEV_DATA_DIR "/config"

/* Copy the active mode name: PODIUM_MODE if set, else /data/podium/mode.
 * Newlines are stripped. Empty or missing becomes "default". */
static void podium_config_mode(char *out, size_t size)
{
    const char *env = getenv("PODIUM_MODE");
    FILE *f = NULL;

    if (env && *env) {
        snprintf(out, size, "%s", env);
    } else {
        f = fopen(IR_DEV_DATA_DIR "/mode", "re");
        if (f) {
            if (!fgets(out, (int)size, f))
                out[0] = 0;
            fclose(f);
        } else {
            out[0] = 0;
        }
    }
    out[strcspn(out, "\r\n")] = 0;
    if (!out[0])
        snprintf(out, size, "default");
}

/* Map a mode name to its config folder name. Rockbox build ids are restricted
 * to the same alphabet the front end accepts, so a mode file cannot escape
 * /data/podium/config. */
static void podium_config_name(const char *mode, char *out, size_t size)
{
    if (!mode[0] || !strcmp(mode, "linux") || !strcmp(mode, "reborn")) {
        snprintf(out, size, "reborn");
    } else if (!strcmp(mode, "ipod") || !strcmp(mode, "reprise") ||
               !strcmp(mode, "classic")) {
        /* One iPod experience, so the Classic guest keeps the settings an
         * older "ipod" selection already made instead of starting empty. */
        snprintf(out, size, "ipod");
    } else if (!strcmp(mode, "rockbox")) {
        snprintf(out, size, "rockbox");
    } else if (!strncmp(mode, "rockbox:", 8) && mode[8]) {
        const char *id = mode + 8;
        if (strlen(id) <= 32 && strspn(id, "abcdefghijklmnopqrstuvwxyz"
                                             "0123456789-") == strlen(id))
            snprintf(out, size, "rockbox-%s", id);
        else
            snprintf(out, size, "rockbox");
    } else {
        snprintf(out, size, "default");
    }
}

/* Create root and one directory; existing ones are left alone. */
static void podium_config_mkdir(const char *root, const char *leaf)
{
    char path[512];

    mkdir(PODIUM_CONFIG_ROOT, 0755);
    if (snprintf(path, sizeof(path), "%s/%s", root, leaf) < (int)sizeof(path))
        mkdir(path, 0755);
}

/* Select and export this fork's extension directories. `mode_override` wins
 * over the mode file when non-NULL (podium-reborn passes "reborn"). Returns 0
 * even when a directory could not be created: the caller still has a stable
 * environment, and the state writer reports its own error if it cannot save. */
static int podium_config_activate(const char *mode_override)
{
    char mode[64], name[96], dir[256], sub[320];
    const char *existing = getenv("PODIUM_CONFIG_DIR");

    if (mode_override && *mode_override)
        snprintf(mode, sizeof(mode), "%s", mode_override);
    else
        podium_config_mode(mode, sizeof(mode));
    podium_config_name(mode, name, sizeof(name));
    if (existing && *existing) {
        snprintf(dir, sizeof(dir), "%s", existing);
        snprintf(name, sizeof(name), "%s", strrchr(existing, '/')
                 ? strrchr(existing, '/') + 1 : existing);
    } else {
        snprintf(dir, sizeof(dir), "%s/%s", PODIUM_CONFIG_ROOT, name);
    }

    mkdir(PODIUM_CONFIG_ROOT, 0755);
    mkdir(dir, 0755);
    podium_config_mkdir(dir, "wireless");
    podium_config_mkdir(dir, "home");
    podium_config_mkdir(dir, "state");
    podium_config_mkdir(dir, "cache");
    podium_config_mkdir(dir, "share");

    setenv("PODIUM_CONFIG_DIR", dir, 1);
    setenv("PODIUM_CONFIG_MODE", name, 1);
    if (!getenv("PODIUM_WIRELESS_DIR")) {
        snprintf(sub, sizeof(sub), "%s/wireless", dir);
        setenv("PODIUM_WIRELESS_DIR", sub, 1);
    }
    if (!getenv("PODIUM_AUDIO_ROUTE")) {
        snprintf(sub, sizeof(sub), "%s/audio-route", dir);
        setenv("PODIUM_AUDIO_ROUTE", sub, 1);
    }
    setenv("HOME", dir, 1);              /* extension tools keep their own HOME */
    snprintf(sub, sizeof(sub), "%s/state", dir);
    setenv("XDG_STATE_HOME", sub, 1);
    snprintf(sub, sizeof(sub), "%s/cache", dir);
    setenv("XDG_CACHE_HOME", sub, 1);
    snprintf(sub, sizeof(sub), "%s/share", dir);
    setenv("XDG_DATA_HOME", sub, 1);
    snprintf(sub, sizeof(sub), "%s/home", dir);
    setenv("XDG_CONFIG_HOME", sub, 1);
    return 0;
}

#endif /* PODIUM_CONFIG_H */
