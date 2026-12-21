/*
 * iridium-theme.h: shared Light / Dark UI palette and auto-sundown scheduler
 * for every Iridium handheld screen (podium-conduit, podium-radio,
 * iridium-youtube).
 *
 * Colours follow OSOS 2.0.5 / RepriseOS Classic: white ground, black ink,
 * #3185D0 accent values, the real StatusBarWhite gradient (drawn from the
 * bitmap by iridium-osos.h), and the Classic glossy blue selection bar.
 * Dark mode is Classic Dark (#181818 ground, #E8E8E8 ink, #00A1FF accent).
 *
 * Mode setting (/data/iridium/theme, overridden by IRIDIUM_THEME env):
 *   "auto" (default when absent)  Light during local daylight, Dark after sunset
 *                                 and before sunrise in the configured timezone.
 *   "dark"                        Always dark.
 *   "light"                       Always light.
 *
 * Timezone configuration:
 *   /data/iridium/timezone        POSIX TZ string (fallback /etc/TZ, else UK GMT/BST)
 *   /data/iridium/tz-lat          Decimal latitude in degrees for solar twilight
 *
 * Host testing overrides:
 *   IRIDIUM_STATE_DIR             Override /data/iridium base path
 *   IRIDIUM_THEME                 Override mode ("auto", "dark", "light")
 *   IRIDIUM_NOW_MIN               Local minute of day (0..1439)
 *   IRIDIUM_YDAY                  Day of year (0..365)
 *   IRIDIUM_LAT                   Latitude in degrees (-90..90)
 */
#ifndef IRIDIUM_THEME_H
#define IRIDIUM_THEME_H

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define IRIDIUM_THEME_STATE_DEFAULT "/data/iridium"

struct iridium_palette {
    unsigned int ground;
    unsigned int ink;
    unsigned int ink_soft;
    unsigned int ink_off;
    unsigned int bar_top;
    unsigned int bar_bottom;
    unsigned int bar_rule;
    unsigned int sel_top;
    unsigned int sel_bottom;
    unsigned int on_sel;
    unsigned int foot;
    unsigned int field;
    unsigned int row_div;
    unsigned int accent;
};

/* Preset timezone + representative latitude for sundown calculation. */
struct iridium_tz_preset {
    const char *label;
    const char *posix_tz;
    const char *lat;
};

static const struct iridium_tz_preset IRIDIUM_TZ_PRESETS[] = {
    { "London (UK)",          "GMT0BST,M3.5.0/1,M10.5.0",     "51.5"  },
    { "Paris / Berlin",       "CET-1CEST,M3.5.0,M10.5.0/3",   "48.9"  },
    { "New York (Eastern)",   "EST5EDT,M3.2.0,M11.1.0",       "40.7"  },
    { "Chicago (Central)",    "CST6CDT,M3.2.0,M11.1.0",       "41.9"  },
    { "Denver (Mountain)",    "MST7MDT,M3.2.0,M11.1.0",       "39.7"  },
    { "Los Angeles (Pacific)","PST8PDT,M3.2.0,M11.1.0",       "34.1"  },
    { "Tokyo",                "JST-9",                        "35.7"  },
    { "Sydney",               "AEST-10AEDT,M10.1.0,M4.1.0/3", "-33.9" },
    { "India (IST)",          "IST-5:30",                     "28.6"  },
    { "UTC",                  "UTC0",                         "0.0"   },
};
#define IRIDIUM_TZ_COUNT (int)(sizeof(IRIDIUM_TZ_PRESETS) / sizeof(IRIDIUM_TZ_PRESETS[0]))

static const struct iridium_palette IRIDIUM_LIGHT_PALETTE = {
    0xFFFFFFu, /* ground */
    0x000000u, /* ink */
    0x3F3F3Fu, /* ink_soft */
    0x8A8A8Au, /* ink_off */
    0xF7F3F7u, /* bar_top (StatusBarWhite bitmap is drawn over this) */
    0x8F8F8Fu, /* bar_bottom */
    0x6E6E6Eu, /* bar_rule */
    0x08A2E7u, /* sel_top */
    0x0065D6u, /* sel_bottom */
    0xFFFFFFu, /* on_sel */
    0xF2F2F2u, /* foot */
    0xFFFFFFu, /* field */
    0xC8C8C8u, /* row_div */
    0x3185D0u, /* accent */
};

/* OSOS / RepriseOS Classic Dark. */
static const struct iridium_palette IRIDIUM_DARK_PALETTE = {
    0x181818u, /* ground */
    0xE8E8E8u, /* ink */
    0xB0B0B0u, /* ink_soft */
    0x707070u, /* ink_off */
    0x3A3A3Au, /* bar_top */
    0x151515u, /* bar_bottom */
    0x000000u, /* bar_rule */
    0x22AAFFu, /* sel_top */
    0x0070E0u, /* sel_bottom */
    0xFFFFFFu, /* on_sel */
    0x202020u, /* foot */
    0x202020u, /* field */
    0x303030u, /* row_div */
    0x00A1FFu, /* accent */
};

static struct {
    time_t checked_at;
    int valid;
    int dark;
    char mode[16];
} iridium_theme_cache;

static const char *iridium_theme_state_dir(void)
{
    const char *e = getenv("IRIDIUM_STATE_DIR");
    return (e && *e) ? e : IRIDIUM_THEME_STATE_DEFAULT;
}

static void iridium_theme_read_line(const char *path, char *out, size_t sz)
{
    out[0] = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return;
    ssize_t n = read(fd, out, sz - 1);
    close(fd);
    if (n <= 0)
        return;
    out[n] = 0;
    out[strcspn(out, "\r\n \t")] = 0;
}

/* Sine approximation (accuracy < 1e-6) avoids linking libm in static binaries. */
static double iridium_theme_sin(double x)
{
    const double pi = 3.14159265358979323846;
    const double two_pi = 2.0 * pi;
    while (x > pi) x -= two_pi;
    while (x < -pi) x += two_pi;
    double x2 = x * x;
    double term = x;
    double sum = x;
    for (int i = 1; i <= 7; i++) {
        term *= -x2 / (double)((2 * i) * (2 * i + 1));
        sum += term;
    }
    return sum;
}

static double iridium_theme_cos(double x)
{
    return iridium_theme_sin(x + 1.57079632679489661923);
}

/* Monotonic bisection solver for arccos on [-1, 1] with zero libm deps. */
static double iridium_theme_acos(double target)
{
    double lo = 0.0, hi = 3.14159265358979323846;
    if (target >= 1.0) return 0.0;
    if (target <= -1.0) return hi;
    for (int i = 0; i < 30; i++) {
        double mid = 0.5 * (lo + hi);
        if (iridium_theme_cos(mid) > target)
            lo = mid;
        else
            hi = mid;
    }
    return 0.5 * (lo + hi);
}

/* Apply persisted POSIX timezone (/data/iridium/timezone or /etc/TZ) to libc. */
static __attribute__((unused)) void iridium_tz_apply(void)
{
    char path[256], tz[96] = "";
    snprintf(path, sizeof(path), "%s/timezone", iridium_theme_state_dir());
    iridium_theme_read_line(path, tz, sizeof(tz));
    if (!tz[0])
        iridium_theme_read_line("/etc/TZ", tz, sizeof(tz));
    if (tz[0])
        setenv("TZ", tz, 1);
    else if (!getenv("TZ"))
        setenv("TZ", IRIDIUM_TZ_PRESETS[0].posix_tz, 1);
    tzset();
}

/* Force re-evaluation of theme & TZ on next draw (call after user edits). */
static __attribute__((unused)) void iridium_theme_invalidate(void)
{
    iridium_theme_cache.valid = 0;
    iridium_theme_cache.checked_at = 0;
}

/* Compute approximate local sunrise & sunset minutes from midnight.
 * Returns 1 during dark hours (at/after sunset or before sunrise). */
static __attribute__((unused)) int iridium_sun_is_dark(
    int yday, int now_min, double lat_deg, int is_dst,
    int *out_sunrise_min, int *out_sunset_min)
{
    const double deg2rad = 3.14159265358979323846 / 180.0;
    const double two_pi = 6.28318530717958647692;
    if (lat_deg > 85.0) lat_deg = 85.0;
    if (lat_deg < -85.0) lat_deg = -85.0;
    double decl = 0.4091 * iridium_theme_sin(two_pi * (double)((yday + 1) - 81) / 365.0);
    double lat = lat_deg * deg2rad;
    double sin_lat = iridium_theme_sin(lat);
    double cos_lat = iridium_theme_cos(lat);
    double sin_dec = iridium_theme_sin(decl);
    double cos_dec = iridium_theme_cos(decl);
    double cos_ha = (-0.01454 - sin_lat * sin_dec) / (cos_lat * cos_dec);

    int noon = 12 * 60 + (is_dst > 0 ? 60 : 0);
    int sr = noon, ss = noon;
    if (cos_ha <= -1.0) {
        sr = 0; ss = 1440;
    } else if (cos_ha < 1.0) {
        double ha_deg = iridium_theme_acos(cos_ha) / deg2rad;
        int half_day_min = (int)(ha_deg * 4.0 + 0.5);
        sr = noon - half_day_min;
        ss = noon + half_day_min;
    }
    if (out_sunrise_min) *out_sunrise_min = sr;
    if (out_sunset_min) *out_sunset_min = ss;
    if (sr == ss) return 1;
    if (sr == 0 && ss == 1440) return 0;
    return now_min >= ss || now_min < sr;
}

static void iridium_theme_refresh(void)
{
    time_t now = time(NULL);
    const char *env_mode = getenv("IRIDIUM_THEME");
    const char *env_now = getenv("IRIDIUM_NOW_MIN");
    const char *env_yday = getenv("IRIDIUM_YDAY");
    const char *env_lat = getenv("IRIDIUM_LAT");
    if (!env_mode && !env_now && !env_yday && !env_lat &&
        iridium_theme_cache.valid && (now - iridium_theme_cache.checked_at) < 5)
        return;

    iridium_theme_cache.checked_at = now;
    iridium_theme_cache.valid = 1;

    char mode[16] = "auto";
    if (env_mode && *env_mode) {
        snprintf(mode, sizeof(mode), "%.15s", env_mode);
    } else {
        char path[256], buf[32];
        snprintf(path, sizeof(path), "%s/theme", iridium_theme_state_dir());
        iridium_theme_read_line(path, buf, sizeof(buf));
        if (!strcmp(buf, "dark") || !strcmp(buf, "light") || !strcmp(buf, "auto"))
            snprintf(mode, sizeof(mode), "%.15s", buf);
    }
    snprintf(iridium_theme_cache.mode, sizeof(iridium_theme_cache.mode), "%s", mode);

    if (!strcmp(mode, "dark")) {
        iridium_theme_cache.dark = 1;
        return;
    }
    if (!strcmp(mode, "light")) {
        iridium_theme_cache.dark = 0;
        return;
    }

    iridium_tz_apply();
    struct tm tm;
    memset(&tm, 0, sizeof(tm));
    localtime_r(&now, &tm);
    int yday = (env_yday && *env_yday) ? atoi(env_yday) : tm.tm_yday;
    int now_min = (env_now && *env_now) ? atoi(env_now) : (tm.tm_hour * 60 + tm.tm_min);
    double lat = 51.5;
    if (env_lat && *env_lat) {
        lat = atof(env_lat);
    } else {
        char lpath[256], lbuf[32];
        snprintf(lpath, sizeof(lpath), "%s/tz-lat", iridium_theme_state_dir());
        iridium_theme_read_line(lpath, lbuf, sizeof(lbuf));
        if (lbuf[0])
            lat = atof(lbuf);
    }
    iridium_theme_cache.dark = iridium_sun_is_dark(yday, now_min, lat, tm.tm_isdst, NULL, NULL);
}

static __attribute__((unused)) int iridium_theme_is_dark(void)
{
    iridium_theme_refresh();
    return iridium_theme_cache.dark;
}

static __attribute__((unused)) const struct iridium_palette *iridium_theme_current(void)
{
    iridium_theme_refresh();
    return iridium_theme_cache.dark ? &IRIDIUM_DARK_PALETTE : &IRIDIUM_LIGHT_PALETTE;
}

static __attribute__((unused)) const char *iridium_theme_mode(void)
{
    iridium_theme_refresh();
    return iridium_theme_cache.mode;
}

static __attribute__((unused)) void iridium_theme_label(char *out, size_t sz)
{
    iridium_theme_refresh();
    if (!strcmp(iridium_theme_cache.mode, "dark"))
        snprintf(out, sz, "Dark");
    else if (!strcmp(iridium_theme_cache.mode, "light"))
        snprintf(out, sz, "Light");
    else
        snprintf(out, sz, "Auto (%s)", iridium_theme_cache.dark ? "Dark" : "Light");
}

static __attribute__((unused)) int iridium_theme_set(const char *mode)
{
    if (!mode || (strcmp(mode, "auto") && strcmp(mode, "dark") && strcmp(mode, "light")))
        return -1;
    const char *dir = iridium_theme_state_dir();
    char path[256], tmp[272];
    mkdir(dir, 0755);
    snprintf(path, sizeof(path), "%s/theme", dir);
    snprintf(tmp, sizeof(tmp), "%s/theme.new", dir);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    char line[24];
    int n = snprintf(line, sizeof(line), "%s\n", mode);
    int ok = write(fd, line, (size_t)n) == n;
    close(fd);
    if (!ok || rename(tmp, path) != 0)
        return -1;
    iridium_theme_invalidate();
    return 0;
}

/* Return current display label for configured TZ preset, or raw POSIX TZ. */
static __attribute__((unused)) void iridium_tz_label(char *out, size_t sz)
{
    char path[256], tz[96] = "";
    snprintf(path, sizeof(path), "%s/timezone", iridium_theme_state_dir());
    iridium_theme_read_line(path, tz, sizeof(tz));
    if (!tz[0])
        iridium_theme_read_line("/etc/TZ", tz, sizeof(tz));
    if (!tz[0])
        snprintf(tz, sizeof(tz), "%s", IRIDIUM_TZ_PRESETS[0].posix_tz);
    for (int i = 0; i < IRIDIUM_TZ_COUNT; i++) {
        if (!strcmp(tz, IRIDIUM_TZ_PRESETS[i].posix_tz)) {
            snprintf(out, sz, "%s", IRIDIUM_TZ_PRESETS[i].label);
            return;
        }
    }
    snprintf(out, sz, "%s", tz);
}

#endif
