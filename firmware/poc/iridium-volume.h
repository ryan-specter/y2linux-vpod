/*
 * iridium-volume.h: shared persistent Master volume helper for Y2Linux screens.
 *
 * Manages a 0-100% linear-dB volume setting persisted in IRIDIUM_VOL_FILE so
 * the hardware volume buttons keep a consistent level across the Iridium home
 * menu and the desktop session without linking libasound into static binaries.
 *
 * Output routing safety:
 *   - Speaker output maps 5-100% onto [-54 dB, -12 dB] (comfortable Y2 speaker top).
 *   - Headphone output maps 5-100% onto [-54 dB, -24 dB] so full-scale DAC
 *     gain on CS43131 cannot surprise the listener's ears.
 *   - 0% sets ALSA Master to 0 (muted, -127.5 dB on this codec).
 *
 * Deliberately does not modify speaker/headphone jack routing switches or
 * control vPod guest codec attenuation (podium-emulator owns guest audio).
 */
#ifndef IRIDIUM_VOLUME_H
#define IRIDIUM_VOLUME_H

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* Persistent owner volume percentage (0-100) across menu and desktop sessions. */
#define IRIDIUM_VOL_FILE            "/data/iridium/volume"
#define IRIDIUM_VOL_DEFAULT         65      /* Safe mid-level default (%) when unset */
#define IRIDIUM_VOL_STEP            5       /* Percent per hardware volume button step */

/* ALSA Master dB endpoints (integers, dB): -54 dB is barely audible floor. */
#define IRIDIUM_VOL_MIN_DB          (-54)
#define IRIDIUM_VOL_SPEAKER_MAX_DB  (-12)   /* Matches desktop SPEAKER_DB safe top */
#define IRIDIUM_VOL_HP_MAX_DB       (-24)   /* Matches HAL headphone safe ceiling */

/* Clamp percentage v to [0, 100]. */
static __attribute__((unused)) int iridium_vol_clamp(int v)
{
    return v < 0 ? 0 : (v > 100 ? 100 : v);
}

/*
 * Load the persisted volume percentage (0-100) from IRIDIUM_VOL_FILE.
 * Returns IRIDIUM_VOL_DEFAULT if the file is absent or unreadable.
 * No side effects.
 */
static __attribute__((unused)) int iridium_vol_load(void)
{
    char buf[16] = "";
    int fd = open(IRIDIUM_VOL_FILE, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return IRIDIUM_VOL_DEFAULT;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return IRIDIUM_VOL_DEFAULT;
    buf[n] = '\0';
    char *end = NULL;
    long v = strtol(buf, &end, 10);
    if (end == buf)
        return IRIDIUM_VOL_DEFAULT;
    return iridium_vol_clamp((int)v);
}

/*
 * Atomically persist volume percentage (0-100) to IRIDIUM_VOL_FILE.
 * Creates /data/iridium if missing; writes to a temporary file and renames.
 * Returns 0 on success, -1 on I/O error.
 */
static __attribute__((unused)) int iridium_vol_save(int pct)
{
    char buf[16];
    pct = iridium_vol_clamp(pct);
    mkdir("/data/iridium", 0755);
    int fd = open(IRIDIUM_VOL_FILE ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    int n = snprintf(buf, sizeof(buf), "%d\n", pct);
    int ok = (n > 0 && write(fd, buf, (size_t)n) == n);
    close(fd);
    if (!ok || rename(IRIDIUM_VOL_FILE ".tmp", IRIDIUM_VOL_FILE) < 0)
        return -1;
    return 0;
}

/*
 * Map volume percentage (0-100) and output mode (headphones != 0) to the
 * ALSA Master value string passed to amixer ("0" for mute, else "<N>dB").
 * Exposed as a pure helper so host unit tests can verify dB curves directly.
 */
static __attribute__((unused)) void iridium_vol_format_db(int pct, int headphones,
                                                          char *out, size_t len)
{
    pct = iridium_vol_clamp(pct);
    if (pct == 0) {
        snprintf(out, len, "0");
        return;
    }
    int max_db = headphones ? IRIDIUM_VOL_HP_MAX_DB : IRIDIUM_VOL_SPEAKER_MAX_DB;
    int min_db = IRIDIUM_VOL_MIN_DB;
    /* Scale [5..100] -> [min_db..max_db] linearly in dB; clamp sub-5% to floor. */
    int db = min_db + ((pct - IRIDIUM_VOL_STEP) * (max_db - min_db)) / (100 - IRIDIUM_VOL_STEP);
    if (db < min_db)
        db = min_db;
    if (db > max_db)
        db = max_db;
    snprintf(out, len, "%ddB", db);
}

/*
 * Apply pct (0-100) to ALSA card 0 Master via /usr/bin/amixer without shell
 * interpolation. Returns 0 on amixer exit 0, -1 on fork/exec/mixer error.
 * Audio hardware absence is tolerated cleanly by callers.
 */
static __attribute__((unused)) int iridium_vol_apply(int pct, int headphones)
{
    char val[24];
    iridium_vol_format_db(pct, headphones, val, sizeof(val));

    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2)
                close(devnull);
        }
        /* "--" prevents amixer from parsing negative dB strings as CLI flags. */
        execl("/usr/bin/amixer", "amixer", "-q", "-c", "0", "sset", "Master", "--",
              val, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) != pid)
        return -1;
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

/*
 * Adjust volume by delta * IRIDIUM_VOL_STEP (e.g. +1 or -1), persist the new
 * level to IRIDIUM_VOL_FILE, apply it to card 0 Master, and return the clamped
 * percentage (0-100).
 */
static __attribute__((unused)) int iridium_vol_step(int delta, int headphones)
{
    int pct = iridium_vol_clamp(iridium_vol_load() + delta * IRIDIUM_VOL_STEP);
    iridium_vol_save(pct);
    iridium_vol_apply(pct, headphones);
    return pct;
}

#endif /* IRIDIUM_VOLUME_H */
