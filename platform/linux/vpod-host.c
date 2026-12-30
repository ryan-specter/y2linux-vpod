/* Standalone Linux desktop host for the shared vPod Classic machine.
 *
 * Renders the iPod Classic simulator shell around the guest's 320x240 RGB565
 * frames from FRAMES_FIFO (IPF1/IPE1), sends the shared key-byte contract to
 * the runner stdin pipe, handles audio output, folder-to-iTunesDB sync, and
 * capability-gated host extensions.
 *
 * The shell follows the desktop theme: GTK_THEME, GTK settings.ini and
 * gsettings on GTK desktops; kreadconfig/kdeglobals on Plasma desktops.
 * Light themes get light glass materials and dark themes get dark materials,
 * including the center Select button. VPOD_THEME=light|dark overrides auto.
 *
 * The drive defaults to a host folder (VDISK), so the guest's FAT32 volume is
 * backed by ~/Music/vPod (or VPOD_FOLDER) and its capacity matches that
 * filesystem. VPOD_DISK=<file.img> keeps the image-disk fallback.
 *
 * Build modes:
 *   Default (zero external dev headers): gcc -O2 -std=gnu99 vpod-host.c -lm -lpthread -o vpod-host
 *   With SDL2 window + audio:            make USE_SDL2=1
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifdef VPOD_USE_SDL2
#if defined(__has_include)
#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#else
#include <SDL.h>
#endif
#else
#include <SDL2/SDL.h>
#endif
#endif
#ifdef VPOD_USE_GTK4
#include <gtk/gtk.h>
#endif

#define PANEL_W 320
#define PANEL_H 240
#define WIN_W   460
#define WIN_H   760

#define FRAME_MAGIC 0x31465049u /* "IPF1" */
#define EVENT_MAGIC 0x31455049u /* "IPE1" */
#define EVENT_VOLUME     2u
#define EVENT_BACKLIGHT  3u
#define EVENT_AUDIO_RATE 5u

#ifndef VPOD_STORE_BUILD
#define VPOD_STORE_BUILD 0
#endif

#define PI_D     3.14159265358979323846

enum {
    VPOD_CAP_DISPLAY     = 1u << 0,
    VPOD_CAP_TOUCH_WHEEL = 1u << 1,
    VPOD_CAP_KEYBOARD    = 1u << 2,
    VPOD_CAP_AUDIO_OUT   = 1u << 3,
    VPOD_CAP_MIC         = 1u << 4,
    VPOD_CAP_STORAGE     = 1u << 5,
    VPOD_CAP_USB_ROLE    = 1u << 6,
    VPOD_CAP_CHARGING    = 1u << 7,
    VPOD_CAP_FM_RADIO    = 1u << 8,
    VPOD_CAP_BLUETOOTH   = 1u << 9,
    VPOD_CAP_WIFI        = 1u << 10
};

typedef enum {
    SYS_REPRISE = 0,
    SYS_OSOS,
    SYS_ROCKBOX,
    SYS_PODBOX,
    SYS_ROCKPOD,
    SYS_COUNT
} VpodSystem;

static const char *const SYS_NAMES[SYS_COUNT] = {
    "RepriseOS", "OSOS", "Rockbox", "PodBox", "RockPod"
};
static const char *const SYS_FILES[SYS_COUNT] = {
    "reprise.bin", "osos.bin", "rockbox.bin", "podbox.bin", "rockpod.bin"
};

typedef struct {
    int x, y, w, h;
} VRect;

/* Theme palette slots. The center Select button uses the same glass slots as
 * the toolbar and window material, so light/dark transitions stay coherent. */
enum {
    P_BG_TOP, P_BG_BOT,
    P_GLASS_TOP, P_GLASS_BOT, P_GLASS_EDGE,
    P_BODY_TOP, P_BODY_BOT, P_BODY_EDGE,
    P_BEZEL, P_BEZEL_EDGE,
    P_WHEEL_TOP, P_WHEEL_BOT, P_WHEEL_EDGE,
    P_PILL_TOP, P_PILL_BOT, P_PILL_EDGE, P_PILL_TEXT,
    P_TEXT, P_TEXT_DIM,
    P_HOLD_ON, P_HOLD_OFF, P_HOLD_KNOB, P_HOLD_EDGE,
    P_ACCENT, P_CENTER_PRESS,
    P_COUNT
};

typedef struct {
    uint32_t c[P_COUNT];
} Palette;

typedef struct {
    uint32_t       caps;
    VpodSystem     system;
    int            accurate_mode; /* 0 = Performance (default), 1 = Accurate */
    int            store_build;   /* 1 = Rockbox UI Simulator store flavour */
    int            dev_unlocked;  /* 1 = firmware zip installed via Developer Menu */
    int            hold_on;
    int            quick_menu_open;
    int            quick_menu_sel;
    int            backlight_level;
    int            running;
    int            has_frame;
    int            audio_rate_hz;
    float          audio_gain;

    pid_t          runner_pid;
    int            key_fd;
    int            audio_fd;
    FILE          *audio_pipe;
    pthread_t      frame_tid;
    pthread_t      audio_tid;
    pthread_mutex_t fb_lock;

    uint32_t       panel_argb[PANEL_W * PANEL_H];
    uint32_t       canvas[WIN_W * WIN_H];

    Palette        pal;
    int            theme_dark;
    int            theme_target;
    float          theme_mix;
    int            theme_checked_ms;

    VRect          toolbar_rect;
    VRect          btn_hold;
    VRect          btn_sys;
    VRect          btn_mode;
    VRect          btn_close;
    VRect          body_rect;
    VRect          screen_rect;
    int            wheel_cx, wheel_cy, wheel_r, center_r;

    int            dragging_wheel;
    int            dragging_window;
    int            wheel_moved;
    int            wheel_down_x, wheel_down_y;
    int            drag_off_x, drag_off_y;
    int            press_sector; /* 0 none, 1 menu, 2 next, 3 play, 4 prev, 5 center */
    int            wheel_down_pos;
    int            wheel_pos;
    int            show_touch;
    double         touch_angle;

    const char    *runner_bin;
    const char    *data_dir;
    const char    *body_override;
    const char    *disk_path;
    const char    *folder_path;
    const char    *fifo_path;
    const char    *youtube_ctl;
    const char    *catalog_tool;
    const char    *tools_dir;
} HostState;

static HostState g_host;

static int in_rect(VRect r, int x, int y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static int is_store_build(void) {
    const char *env = getenv("VPOD_STORE_BUILD");
    if (env && *env) return (strcmp(env, "1") == 0 || strcasecmp(env, "true") == 0);
    return VPOD_STORE_BUILD != 0;
}

static int system_allowed(const HostState *h, VpodSystem s) {
    if (!h->store_build || h->dev_unlocked) return 1;
    return s != SYS_REPRISE && s != SYS_OSOS;
}

static void cycle_system(HostState *h) {
    for (int step = 1; step <= SYS_COUNT; step++) {
        VpodSystem cand = (VpodSystem)((h->system + step) % SYS_COUNT);
        if (system_allowed(h, cand)) {
            h->system = cand;
            return;
        }
    }
}

static int is_safe_shell_arg(const char *s) {
    if (!s || !*s) return 0;
    for (size_t i = 0; s[i]; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7f || c == '"' || c == '\'' || c == '`' ||
            c == '$' || c == ';' || c == '|' || c == '&' || c == '<' || c == '>') {
            return 0;
        }
    }
    return 1;
}

static int quick_menu_count(const HostState *h) {
    return h->store_build ? 7 : 6;
}

static VRect quick_menu_rect(const HostState *h) {
    return (VRect){ h->screen_rect.x + 12, h->screen_rect.y + 10,
                    PANEL_W - 24, PANEL_H - 20 };
}

static VRect quick_menu_row_rect(const HostState *h, int idx) {
    VRect card = quick_menu_rect(h);
    int row_h = h->store_build ? 24 : 28;
    return (VRect){ card.x + 10, card.y + 32 + idx * row_h, card.w - 20, row_h - 4 };
}

static void quick_menu_label(const HostState *h, int idx, char *buf, size_t cap) {
    int quit_idx = quick_menu_count(h) - 1;
    if (idx == 0) {
        snprintf(buf, cap, "RESUME");
    } else if (idx == 1) {
        snprintf(buf, cap, "SYS: %s", SYS_NAMES[h->system]);
    } else if (idx == 2) {
        snprintf(buf, cap, "MODE: %s", h->accurate_mode ? "ACCURATE" : "PERF");
    } else if (idx == 3) {
        snprintf(buf, cap, "HOLD: %s", h->hold_on ? "ON" : "OFF");
    } else if (idx == 4) {
        snprintf(buf, cap, "THEME: %s", h->theme_target ? "DARK" : "LIGHT");
    } else if (h->store_build && idx == 5) {
        snprintf(buf, cap, "DEV: %s", h->dev_unlocked ? "UNLOCKED" : "INSTALL ZIP");
    } else if (idx == quit_idx) {
        snprintf(buf, cap, "QUIT");
    } else {
        buf[0] = '\0';
    }
}

static uint32_t argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

static void palette_set(Palette *p, int dark) {
    memset(p, 0, sizeof *p);
    if (!dark) {
        p->c[P_BG_TOP]      = argb(255, 240, 243, 248);
        p->c[P_BG_BOT]      = argb(255, 219, 225, 234);
        p->c[P_GLASS_TOP]   = argb(255, 255, 255, 255);
        p->c[P_GLASS_BOT]   = argb(255, 235, 239, 245);
        p->c[P_GLASS_EDGE]  = argb(255, 255, 255, 255);
        p->c[P_BODY_TOP]    = argb(255, 251, 252, 254);
        p->c[P_BODY_BOT]    = argb(255, 225, 230, 237);
        p->c[P_BODY_EDGE]   = argb(255, 166, 175, 187);
        p->c[P_BEZEL]       = argb(255, 31, 34, 39);
        p->c[P_BEZEL_EDGE]  = argb(255, 12, 14, 17);
        p->c[P_WHEEL_TOP]   = argb(255, 255, 255, 255);
        p->c[P_WHEEL_BOT]   = argb(255, 231, 235, 241);
        p->c[P_WHEEL_EDGE]  = argb(255, 188, 195, 205);
        p->c[P_PILL_TOP]    = argb(255, 255, 255, 255);
        p->c[P_PILL_BOT]    = argb(255, 235, 239, 245);
        p->c[P_PILL_EDGE]   = argb(255, 198, 205, 216);
        p->c[P_PILL_TEXT]   = argb(255, 28, 33, 40);
        p->c[P_TEXT]        = argb(255, 24, 28, 34);
        p->c[P_TEXT_DIM]    = argb(255, 86, 94, 104);
        p->c[P_HOLD_ON]     = argb(255, 255, 159, 10);
        p->c[P_HOLD_OFF]    = argb(255, 190, 197, 207);
        p->c[P_HOLD_KNOB]   = argb(255, 255, 255, 255);
        p->c[P_HOLD_EDGE]   = argb(255, 205, 212, 222);
        p->c[P_ACCENT]      = argb(255, 10, 132, 255);
        p->c[P_CENTER_PRESS] = argb(255, 210, 217, 227);
    } else {
        p->c[P_BG_TOP]      = argb(255, 20, 23, 29);
        p->c[P_BG_BOT]      = argb(255, 11, 13, 17);
        p->c[P_GLASS_TOP]   = argb(255, 66, 70, 79);
        p->c[P_GLASS_BOT]   = argb(255, 38, 41, 47);
        p->c[P_GLASS_EDGE]  = argb(255, 107, 113, 125);
        p->c[P_BODY_TOP]    = argb(255, 56, 60, 68);
        p->c[P_BODY_BOT]    = argb(255, 28, 31, 36);
        p->c[P_BODY_EDGE]   = argb(255, 96, 102, 113);
        p->c[P_BEZEL]       = argb(255, 20, 22, 26);
        p->c[P_BEZEL_EDGE]  = argb(255, 5, 6, 8);
        p->c[P_WHEEL_TOP]   = argb(255, 72, 76, 85);
        p->c[P_WHEEL_BOT]   = argb(255, 33, 36, 42);
        p->c[P_WHEEL_EDGE]  = argb(255, 112, 118, 130);
        p->c[P_PILL_TOP]    = argb(255, 57, 61, 70);
        p->c[P_PILL_BOT]    = argb(255, 40, 43, 50);
        p->c[P_PILL_EDGE]   = argb(255, 99, 105, 117);
        p->c[P_PILL_TEXT]   = argb(255, 244, 246, 249);
        p->c[P_TEXT]        = argb(255, 245, 247, 250);
        p->c[P_TEXT_DIM]    = argb(255, 190, 196, 207);
        p->c[P_HOLD_ON]     = argb(255, 255, 159, 10);
        p->c[P_HOLD_OFF]    = argb(255, 79, 85, 97);
        p->c[P_HOLD_KNOB]   = argb(255, 246, 247, 249);
        p->c[P_HOLD_EDGE]   = argb(255, 120, 127, 140);
        p->c[P_ACCENT]      = argb(255, 64, 156, 255);
        p->c[P_CENTER_PRESS] = argb(255, 85, 90, 101);
    }
}

static uint32_t color_mix(uint32_t a, uint32_t b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    int aa = (int)((a >> 24) & 0xff), ar = (int)((a >> 16) & 0xff);
    int ag = (int)((a >> 8) & 0xff), ab = (int)(a & 0xff);
    int ba = (int)((b >> 24) & 0xff), br = (int)((b >> 16) & 0xff);
    int bg = (int)((b >> 8) & 0xff), bb = (int)(b & 0xff);
    int A = (int)lrintf(aa + (ba - aa) * t);
    int R = (int)lrintf(ar + (br - ar) * t);
    int G = (int)lrintf(ag + (bg - ag) * t);
    int B = (int)lrintf(ab + (bb - ab) * t);
    return argb((uint8_t)A, (uint8_t)R, (uint8_t)G, (uint8_t)B);
}

static void palette_mix(Palette *out, int dark, float mix) {
    Palette light, night;
    palette_set(&light, 0);
    palette_set(&night, 1);
    (void)dark;
    for (int i = 0; i < P_COUNT; i++)
        out->c[i] = color_mix(light.c[i], night.c[i], mix);
}

/* ---------- Desktop theme detection (GTK + Plasma) ---------- */

static int dark_name(const char *s) {
    if (!s || !*s) return -1;
    char low[256];
    size_t n = strlen(s);
    if (n >= sizeof low) n = sizeof low - 1;
    for (size_t i = 0; i < n; i++) low[i] = (char)tolower((unsigned char)s[i]);
    low[n] = 0;
    if (strstr(low, "dark")) return 1;
    if (strstr(low, "black")) return 1;
    if (strstr(low, "midnight")) return 1;
    if (strstr(low, "nord")) return 1;
    if (strstr(low, "dracula")) return 1;
    if (strstr(low, "light")) return 0;
    return -1;
}

static int read_file_line_value(const char *path, const char *key, char *out, size_t cap) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[512];
    size_t klen = strlen(key);
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (strncasecmp(p, key, klen) != 0) continue;
        p += klen;
        while (*p && (isspace((unsigned char)*p) || *p == '=')) p++;
        char *e = p + strlen(p);
        while (e > p && isspace((unsigned char)e[-1])) *--e = 0;
        if (*p == '"' || *p == '\'') p++;
        if (e > p && (e[-1] == '"' || e[-1] == '\'')) e[-1] = 0;
        snprintf(out, cap, "%s", p);
        found = 1;
        break;
    }
    fclose(f);
    return found;
}

static int run_theme_cmd(const char *cmd, char *out, size_t cap) {
    out[0] = 0;
    FILE *fp = popen(cmd, "r");
    if (!fp) return 0;
    size_t n = fread(out, 1, cap - 1, fp);
    out[n] = 0;
    int rc = pclose(fp);
    char *e = out + strlen(out);
    while (e > out && isspace((unsigned char)e[-1])) *--e = 0;
    char *s = out;
    while (*s && isspace((unsigned char)*s)) s++;
    if (s != out) memmove(out, s, strlen(s) + 1);
    return rc == 0 && *out;
}

static int parse_rgb_value(const char *s, int *r, int *g, int *b) {
    if (!s) return 0;
    if (s[0] == '#') {
        unsigned rr, gg, bb;
        if (strlen(s) >= 7 && sscanf(s, "#%2x%2x%2x", &rr, &gg, &bb) == 3) {
            *r = (int)rr; *g = (int)gg; *b = (int)bb;
            return 1;
        }
        return 0;
    }
    int rr, gg, bb;
    if (sscanf(s, "%d,%d,%d", &rr, &gg, &bb) == 3 &&
        rr >= 0 && rr <= 255 && gg >= 0 && gg <= 255 && bb >= 0 && bb <= 255) {
        *r = rr; *g = gg; *b = bb;
        return 1;
    }
    return 0;
}

/* Returns 1 for dark, 0 for light. */
static int detect_desktop_dark(void) {
    const char *forced = getenv("VPOD_THEME");
    if (forced && *forced) {
        if (strcasecmp(forced, "dark") == 0) return 1;
        if (strcasecmp(forced, "light") == 0) return 0;
    }

    const char *home = getenv("HOME");
    if (!home) home = "";

    const char *gtk_env = getenv("GTK_THEME");
    int d = dark_name(gtk_env);
    if (d >= 0) return d;

    /* GTK3 / GTK4 settings.ini */
    const char *cfg = getenv("XDG_CONFIG_HOME");
    char path[512], val[256];
    if (cfg && *cfg) snprintf(path, sizeof path, "%s/gtk-3.0/settings.ini", cfg);
    else snprintf(path, sizeof path, "%s/.config/gtk-3.0/settings.ini", home);
    if (read_file_line_value(path, "gtk-theme-name", val, sizeof val)) {
        d = dark_name(val);
        if (d >= 0) return d;
    }
    if (cfg && *cfg) snprintf(path, sizeof path, "%s/gtk-4.0/settings.ini", cfg);
    else snprintf(path, sizeof path, "%s/.config/gtk-4.0/settings.ini", home);
    if (read_file_line_value(path, "gtk-theme-name", val, sizeof val)) {
        d = dark_name(val);
        if (d >= 0) return d;
    }
    if (read_file_line_value(path, "gtk-application-prefer-dark-theme", val, sizeof val)) {
        if (strcasecmp(val, "1") == 0 || strcasecmp(val, "true") == 0) return 1;
        if (strcasecmp(val, "0") == 0 || strcasecmp(val, "false") == 0) return 0;
    }

    /* GNOME / GTK desktop color-scheme preference. */
    if (run_theme_cmd("gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null", val, sizeof val)) {
        if (strstr(val, "prefer-dark")) return 1;
        if (strstr(val, "prefer-light")) return 0;
        if (strstr(val, "default")) {
            /* fall through to gtk-theme below */
        }
    }
    if (run_theme_cmd("gsettings get org.gnome.desktop.interface gtk-theme 2>/dev/null", val, sizeof val)) {
        d = dark_name(val);
        if (d >= 0) return d;
    }

    /* KDE Plasma: the active color scheme names the theme; kdeglobals also
     * carries the actual window background color on Plasma 5 and 6. */
    char scheme[256];
    snprintf(path, sizeof path, "%s/.config/kdeglobals", home);
    if (read_file_line_value(path, "ColorScheme", scheme, sizeof scheme)) {
        d = dark_name(scheme);
        if (d >= 0) return d;
    }
    if (run_theme_cmd("kreadconfig6 --file kdeglobals --group General --key ColorScheme 2>/dev/null || "
                      "kreadconfig5 --file kdeglobals --group General --key ColorScheme 2>/dev/null",
                      scheme, sizeof scheme)) {
        d = dark_name(scheme);
        if (d >= 0) return d;
    }
    /* Parse the [Colors:Window] BackgroundNormal value directly. */
    FILE *kf = fopen(path, "r");
    if (kf) {
        char line[512];
        int in_window = 0;
        while (fgets(line, sizeof line, kf)) {
            char *p = line;
            while (*p && isspace((unsigned char)*p)) p++;
            if (*p == '[') {
                in_window = strncmp(p, "[Colors:Window]", 15) == 0;
                continue;
            }
            if (!in_window) continue;
            if (strncasecmp(p, "BackgroundNormal", 16) == 0) {
                char *eq = strchr(p, '=');
                if (!eq) continue;
                int r, g, b;
                if (parse_rgb_value(eq + 1, &r, &g, &b)) {
                    double lum = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0;
                    fclose(kf);
                    return lum < 0.48;
                }
            }
        }
        fclose(kf);
    }
    if (getenv("KDE_FULL_SESSION") || getenv("PLASMA_VERSION")) return 0;
    return 0;
}

/* ---------- Raster helpers ---------- */

static void fill_round_rect_grad(uint32_t *buf, VRect r, int rad,
                                 uint32_t top, uint32_t bottom, uint32_t stroke) {
    if (r.w <= 0 || r.h <= 0) return;
    if (rad * 2 > r.w) rad = r.w / 2;
    if (rad * 2 > r.h) rad = r.h / 2;
    int denom = r.h > 1 ? r.h - 1 : 1;
    for (int y = r.y; y < r.y + r.h; y++) {
        if (y < 0 || y >= WIN_H) continue;
        float ty = (float)(y - r.y) / (float)denom;
        uint32_t row = color_mix(top, bottom, ty);
        for (int x = r.x; x < r.x + r.w; x++) {
            if (x < 0 || x >= WIN_W) continue;
            int dx = 0, dy = 0;
            if (x < r.x + rad) dx = (r.x + rad) - x;
            else if (x >= r.x + r.w - rad) dx = x - (r.x + r.w - rad - 1);
            if (y < r.y + rad) dy = (r.y + rad) - y;
            else if (y >= r.y + r.h - rad) dy = y - (r.y + r.h - rad - 1);
            int d2 = dx * dx + dy * dy;
            if (d2 > rad * rad) continue;
            int edge = (dx > 0 && dy > 0 && d2 >= (rad - 1) * (rad - 1)) ||
                       x == r.x || x == r.x + r.w - 1 || y == r.y || y == r.y + r.h - 1;
            buf[y * WIN_W + x] = edge ? stroke : row;
        }
    }
}

static void fill_round_rect(uint32_t *buf, VRect r, int rad, uint32_t fill, uint32_t stroke) {
    fill_round_rect_grad(buf, r, rad, fill, fill, stroke);
}

static void fill_circle_grad(uint32_t *buf, int cx, int cy, int rad,
                             uint32_t top, uint32_t bottom, uint32_t stroke) {
    if (rad <= 0) return;
    int r2 = rad * rad;
    int inner2 = (rad - 1) * (rad - 1);
    int denom = rad * 2 > 0 ? rad * 2 : 1;
    for (int y = cy - rad; y <= cy + rad; y++) {
        if (y < 0 || y >= WIN_H) continue;
        float ty = (float)(y - (cy - rad)) / (float)denom;
        uint32_t row = color_mix(top, bottom, ty);
        for (int x = cx - rad; x <= cx + rad; x++) {
            if (x < 0 || x >= WIN_W) continue;
            int dx = x - cx, dy = y - cy;
            int d2 = dx * dx + dy * dy;
            if (d2 <= r2) buf[y * WIN_W + x] = (d2 >= inner2) ? stroke : row;
        }
    }
}

static void fill_circle(uint32_t *buf, int cx, int cy, int rad, uint32_t fill, uint32_t stroke) {
    fill_circle_grad(buf, cx, cy, rad, fill, fill, stroke);
}

/* 5x7 bitmap font, uppercase and digits. Lowercase maps to uppercase. */
static const char *const GLYPHS[36] = {
    "01110/10001/10001/11111/10001/10001/10001", /* A */
    "11110/10001/10001/11110/10001/10001/11110", /* B */
    "01110/10001/10000/10000/10000/10001/01110", /* C */
    "11110/10001/10001/10001/10001/10001/11110", /* D */
    "11111/10000/10000/11110/10000/10000/11111", /* E */
    "11111/10000/10000/11110/10000/10000/10000", /* F */
    "01110/10001/10000/10111/10001/10001/01111", /* G */
    "10001/10001/10001/11111/10001/10001/10001", /* H */
    "11111/00100/00100/00100/00100/00100/11111", /* I */
    "00111/00010/00010/00010/00010/10010/01100", /* J */
    "10001/10010/10100/11000/10100/10010/10001", /* K */
    "10000/10000/10000/10000/10000/10000/11111", /* L */
    "10001/11011/10101/10101/10001/10001/10001", /* M */
    "10001/11001/10101/10011/10001/10001/10001", /* N */
    "01110/10001/10001/10001/10001/10001/01110", /* O */
    "11110/10001/10001/11110/10000/10000/10000", /* P */
    "01110/10001/10001/10001/10101/10010/01101", /* Q */
    "11110/10001/10001/11110/10100/10010/10001", /* R */
    "01111/10000/10000/01110/00001/00001/11110", /* S */
    "11111/00100/00100/00100/00100/00100/00100", /* T */
    "10001/10001/10001/10001/10001/10001/01110", /* U */
    "10001/10001/10001/10001/10001/01010/00100", /* V */
    "10001/10001/10001/10101/10101/10101/01010", /* W */
    "10001/10001/01010/00100/01010/10001/10001", /* X */
    "10001/10001/01010/00100/00100/00100/00100", /* Y */
    "11111/00001/00010/00100/01000/10000/11111", /* Z */
    "01110/10001/10011/10101/11001/10001/01110", /* 0 */
    "00100/01100/00100/00100/00100/00100/01110", /* 1 */
    "01110/10001/00001/00010/00100/01000/11111", /* 2 */
    "11110/00001/00001/01110/00001/00001/11110", /* 3 */
    "00010/00110/01010/10010/11111/00010/00010", /* 4 */
    "11111/10000/11110/00001/00001/10001/01110", /* 5 */
    "00110/01000/10000/11110/10001/10001/01110", /* 6 */
    "11111/00001/00010/00100/01000/01000/01000", /* 7 */
    "01110/10001/10001/01110/10001/10001/01110", /* 8 */
    "01110/10001/10001/01111/00001/00010/01100"  /* 9 */
};

static int glyph_index(char ch) {
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= '0' && ch <= '9') return 26 + ch - '0';
    if (ch == '-') return 36;
    if (ch == '.') return 37;
    if (ch == ':') return 38;
    return -1;
}

static int text_width(const char *s, int scale) {
    int n = 0;
    for (; *s; s++) if (*s != ' ') n++;
    if (n == 0) return 0;
    return n * 6 * scale - scale;
}

static void draw_text(uint32_t *buf, const char *s, int x, int y, int scale,
                      uint32_t color, int center_w) {
    if (!s) return;
    int w = text_width(s, scale);
    if (center_w > 0) x += (center_w - w) / 2;
    for (; *s; s++) {
        char ch = *s;
        if (ch == ' ') { x += 6 * scale; continue; }
        int gi = glyph_index(ch);
        if (gi < 0) { x += 6 * scale; continue; }
        if (gi >= 36) { /* simple dash/dot/colon glyphs */
            if (ch == '-' || gi == 36) {
                for (int px = 0; px < 5; px++)
                    for (int py = 3; py < 4; py++)
                        for (int sy = 0; sy < scale; sy++)
                            for (int sx = 0; sx < scale; sx++) {
                                int xx = x + px * scale + sx, yy = y + py * scale + sy;
                                if (xx >= 0 && xx < WIN_W && yy >= 0 && yy < WIN_H)
                                    buf[yy * WIN_W + xx] = color;
                            }
                x += 6 * scale; continue;
            }
            if (gi == 37) {
                for (int py = 5; py < 7; py++)
                    for (int px = 2; px < 4; px++)
                        for (int sy = 0; sy < scale; sy++)
                            for (int sx = 0; sx < scale; sx++) {
                                int xx = x + px * scale + sx, yy = y + py * scale + sy;
                                if (xx >= 0 && xx < WIN_W && yy >= 0 && yy < WIN_H)
                                    buf[yy * WIN_W + xx] = color;
                            }
                x += 6 * scale; continue;
            }
            if (gi == 38) {
                for (int py = 1; py < 2; py++)
                    for (int px = 2; px < 3; px++)
                        for (int sy = 0; sy < scale; sy++)
                            for (int sx = 0; sx < scale; sx++) {
                                int xx = x + px * scale + sx, yy = y + py * scale + sy;
                                if (xx >= 0 && xx < WIN_W && yy >= 0 && yy < WIN_H)
                                    buf[yy * WIN_W + xx] = color;
                            }
                for (int py = 5; py < 6; py++)
                    for (int px = 2; px < 3; px++)
                        for (int sy = 0; sy < scale; sy++)
                            for (int sx = 0; sx < scale; sx++) {
                                int xx = x + px * scale + sx, yy = y + py * scale + sy;
                                if (xx >= 0 && xx < WIN_W && yy >= 0 && yy < WIN_H)
                                    buf[yy * WIN_W + xx] = color;
                            }
                x += 6 * scale; continue;
            }
            x += 6 * scale;
            continue;
        }
        const char *g = GLYPHS[gi];
        int row = 0, col = 0;
        for (const char *p = g; *p; p++) {
            if (*p == '/') { row++; col = 0; continue; }
            if (*p == '1') {
                for (int sy = 0; sy < scale; sy++) {
                    int yy = y + row * scale + sy;
                    if (yy < 0 || yy >= WIN_H) continue;
                    for (int sx = 0; sx < scale; sx++) {
                        int xx = x + col * scale + sx;
                        if (xx >= 0 && xx < WIN_W) buf[yy * WIN_W + xx] = color;
                    }
                }
            }
            if (++col >= 5) col = 0;
        }
        x += 6 * scale;
    }
}

static double srgb_lum(uint32_t c) {
    double ch[3] = {
        (double)((c >> 16) & 0xff) / 255.0,
        (double)((c >> 8) & 0xff) / 255.0,
        (double)(c & 0xff) / 255.0
    };
    double lin[3];
    for (int i = 0; i < 3; i++)
        lin[i] = ch[i] <= 0.04045 ? ch[i] / 12.92 : pow((ch[i] + 0.055) / 1.055, 2.4);
    return 0.2126 * lin[0] + 7152.0 / 10000.0 * lin[1] + 0.0722 * lin[2];
}

static double contrast_ratio(uint32_t a, uint32_t b) {
    double la = srgb_lum(a), lb = srgb_lum(b);
    if (la < lb) { double t = la; la = lb; lb = t; }
    return (la + 0.05) / (lb + 0.05);
}

/* ---------- Initialization / drive / theme ---------- */

static void mkdir_p_simple(const char *path) {
    if (!path || !*path) return;
    char tmp[1024];
    snprintf(tmp, sizeof tmp, "%s", path);
    size_t n = strlen(tmp);
    while (n > 1 && tmp[n - 1] == '/') tmp[--n] = 0;
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static void init_state(HostState *h) {
    memset(h, 0, sizeof *h);
    pthread_mutex_init(&h->fb_lock, NULL);
    /* Absent hardware (FM radio, raw USB gadget) stays inactive on desktop */
    h->caps = VPOD_CAP_DISPLAY | VPOD_CAP_TOUCH_WHEEL | VPOD_CAP_KEYBOARD |
              VPOD_CAP_AUDIO_OUT | VPOD_CAP_STORAGE;
    h->store_build = is_store_build();
    h->system = h->store_build ? SYS_ROCKBOX : SYS_REPRISE;
    h->accurate_mode = 0;
    h->audio_rate_hz = 44100;
    h->audio_gain = 1.0f;
    h->backlight_level = 32;
    h->key_fd = -1;
    h->audio_fd = -1;

    h->toolbar_rect = (VRect){ 10, 8, WIN_W - 20, 40 };
    h->btn_hold    = (VRect){ 18, 13, 94, 30 };
    h->btn_sys     = (VRect){ 118, 13, 140, 30 };
    h->btn_mode    = (VRect){ 264, 13, 144, 30 };
    h->btn_close   = (VRect){ 414, 13, 28, 30 };
    h->body_rect   = (VRect){ 24, 58, WIN_W - 48, WIN_H - 72 };
    h->screen_rect = (VRect){ (WIN_W - PANEL_W) / 2, 100, PANEL_W, PANEL_H };
    h->wheel_cx    = WIN_W / 2;
    h->wheel_cy    = 566;
    h->wheel_r     = 128;
    h->center_r    = 46;

    h->runner_bin    = getenv("VPOD_RUNNER");
    h->body_override = getenv("VPOD_BODY");
    h->disk_path     = getenv("VPOD_DISK");
    h->data_dir      = getenv("VPOD_DATA_DIR");
    h->youtube_ctl   = getenv("VPOD_YOUTUBE_CTL");
    h->catalog_tool  = getenv("VPOD_EXTENSION_CATALOG");
    h->tools_dir     = getenv("VPOD_TOOLS_DIR");
    if (!h->runner_bin || !*h->runner_bin) h->runner_bin = "vpod-runner";
    if (!h->youtube_ctl || !*h->youtube_ctl) h->youtube_ctl = "iridium-youtube-ctl";
    if (!h->catalog_tool || !*h->catalog_tool) h->catalog_tool = "iridium-extension-catalog";
    if (!h->tools_dir || !*h->tools_dir)   h->tools_dir = "tools";

    h->theme_dark = detect_desktop_dark();
    h->theme_target = h->theme_dark;
    h->theme_mix = h->theme_dark ? 1.0f : 0.0f;
    palette_mix(&h->pal, h->theme_dark, h->theme_mix);
}

/* Resolve the drive folder. Explicit image disks keep the legacy fallback. */
static void resolve_drive(HostState *h) {
    const char *folder = getenv("VPOD_FOLDER");
    if (!folder || !*folder) {
        if (h->disk_path && *h->disk_path) {
            struct stat st;
            if (stat(h->disk_path, &st) == 0 && S_ISDIR(st.st_mode))
                folder = h->disk_path;
            else
                folder = NULL;
        }
    }
    if (!folder || !*folder) {
        const char *home = getenv("HOME");
        static char def[1024];
        if (home && *home) snprintf(def, sizeof def, "%s/Music/vPod", home);
        else snprintf(def, sizeof def, "vPodDrive");
        folder = def;
    }
    if (!h->disk_path || !*h->disk_path) {
        /* If an explicit image path is absent, folder mode is the default.
         * If VPOD_DISK is set to an existing regular file, keep image mode. */
        h->disk_path = NULL;
    } else {
        struct stat st;
        if (stat(h->disk_path, &st) != 0 || S_ISDIR(st.st_mode))
            h->disk_path = NULL;
    }
    if (folder) {
        mkdir_p_simple(folder);
        static char resolved[1024];
        snprintf(resolved, sizeof resolved, "%s", folder);
        h->folder_path = resolved;
    }
    if (h->disk_path && *h->disk_path) h->folder_path = NULL;
    if (!h->disk_path || !*h->disk_path)
        h->disk_path = "disk.img"; /* unused when folder_path is set */
}

/* ---------- Raster rendering ---------- */

static void rgb565_to_argb(const uint8_t *src, uint32_t *dst, size_t n) {
    for (size_t i = 0; i < n; i++) {
        uint16_t v = (uint16_t)src[i * 2] | ((uint16_t)src[i * 2 + 1] << 8);
        uint32_t r = (v >> 11) & 31u;
        uint32_t g = (v >> 5) & 63u;
        uint32_t b = v & 31u;
        r = (r << 3) | (r >> 2);
        g = (g << 2) | (g >> 4);
        b = (b << 3) | (b >> 2);
        dst[i] = 0xff000000u | (r << 16) | (g << 8) | b;
    }
}

static void draw_triangle(uint32_t *buf, int cx, int cy, int size, int dir, uint32_t color) {
    /* dir: -1 points left, +1 points right. */
    for (int row = -size; row <= size; row++) {
        int span = size - abs(row) / 2;
        if (span <= 0) continue;
        for (int col = 0; col < span; col++) {
            int x = cx + (dir < 0 ? -col : col);
            int y = cy + row;
            if (x >= 0 && x < WIN_W && y >= 0 && y < WIN_H)
                buf[y * WIN_W + x] = color;
        }
    }
}

static void draw_shell_icons(HostState *h, const Palette *p) {
    int c = h->wheel_cy, r = h->wheel_r;
    draw_text(h->canvas, "MENU", h->wheel_cx - 23, c - r + 24, 2, p->c[P_TEXT_DIM], 0);

    /* previous: bar + left triangle */
    int py = c;
    for (int x = h->wheel_cx - r + 34; x < h->wheel_cx - r + 38; x++)
        for (int y = py - 8; y <= py + 8; y++)
            if (x >= 0 && x < WIN_W && y >= 0 && y < WIN_H)
                h->canvas[y * WIN_W + x] = p->c[P_TEXT_DIM];
    draw_triangle(h->canvas, h->wheel_cx - r + 42, py, 9, -1, p->c[P_TEXT_DIM]);

    /* next: right triangle + bar */
    draw_triangle(h->canvas, h->wheel_cx + r - 42, py, 9, 1, p->c[P_TEXT_DIM]);
    for (int x = h->wheel_cx + r - 38; x < h->wheel_cx + r - 34; x++)
        for (int y = py - 8; y <= py + 8; y++)
            if (x >= 0 && x < WIN_W && y >= 0 && y < WIN_H)
                h->canvas[y * WIN_W + x] = p->c[P_TEXT_DIM];

    /* play / pause */
    draw_triangle(h->canvas, h->wheel_cx - 8, c + r - 34, 8, 1, p->c[P_TEXT_DIM]);
    for (int bx = 0; bx < 2; bx++)
        for (int x = h->wheel_cx + 3 + bx * 7; x < h->wheel_cx + 6 + bx * 7; x++)
            for (int y = c + r - 42; y <= c + r - 26; y++)
                if (x >= 0 && x < WIN_W && y >= 0 && y < WIN_H)
                    h->canvas[y * WIN_W + x] = p->c[P_TEXT_DIM];
}

static void render_shell(HostState *h) {
    Palette local;
    palette_mix(&local, h->theme_dark, h->theme_mix);
    h->pal = local;
    const Palette *p = &h->pal;

    /* Theme-aware desktop backdrop, slightly translucent-looking vertical wash */
    for (int y = 0; y < WIN_H; y++) {
        float ty = (float)y / (float)(WIN_H - 1);
        uint32_t row = color_mix(p->c[P_BG_TOP], p->c[P_BG_BOT], ty);
        uint32_t *dst = &h->canvas[y * WIN_W];
        for (int x = 0; x < WIN_W; x++) dst[x] = row;
    }

    /* Unified glass toolbar */
    fill_round_rect_grad(h->canvas, h->toolbar_rect, 20,
                         p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], p->c[P_GLASS_EDGE]);

    /* Pills sit on the glass toolbar and use the matching material */
    fill_round_rect_grad(h->canvas, h->btn_sys, 15,
                         p->c[P_PILL_TOP], p->c[P_PILL_BOT], p->c[P_PILL_EDGE]);
    fill_round_rect_grad(h->canvas, h->btn_mode, 15,
                         p->c[P_PILL_TOP], p->c[P_PILL_BOT], p->c[P_PILL_EDGE]);
    fill_round_rect_grad(h->canvas, h->btn_close, 15,
                         p->c[P_PILL_TOP], p->c[P_PILL_BOT], p->c[P_PILL_EDGE]);

    draw_text(h->canvas, SYS_NAMES[h->system], h->btn_sys.x, h->btn_sys.y + 8,
              2, p->c[P_PILL_TEXT], h->btn_sys.w);
    draw_text(h->canvas, h->accurate_mode ? "ACCURATE" : "PERFORMANCE",
              h->btn_mode.x, h->btn_mode.y + 8, 2, p->c[P_PILL_TEXT], h->btn_mode.w);
    draw_text(h->canvas, "X", h->btn_close.x, h->btn_close.y + 8,
              2, p->c[P_PILL_TEXT], h->btn_close.w);

    /* Hold switch stays on the left of the toolbar, in both themes. */
    {
        VRect hr = h->btn_hold;
        draw_text(h->canvas, "HOLD", hr.x + 8, hr.y + 8, 2, p->c[P_TEXT], 0);
        VRect track = { hr.x + 58, hr.y + 7, 28, 16 };
        uint32_t track_fill = h->hold_on ? p->c[P_HOLD_ON] : p->c[P_HOLD_OFF];
        fill_round_rect(h->canvas, track, 8, track_fill, p->c[P_HOLD_EDGE]);
        int knob_x = h->hold_on ? track.x + track.w - 8 : track.x + 8;
        fill_circle(h->canvas, knob_x, track.y + 8, 6,
                    p->c[P_HOLD_KNOB], p->c[P_HOLD_EDGE]);
    }

    /* Anodized iPod Classic body using the current light/dark material */
    fill_round_rect_grad(h->canvas, h->body_rect, 46,
                         p->c[P_BODY_TOP], p->c[P_BODY_BOT], p->c[P_BODY_EDGE]);
    VRect inner = { h->body_rect.x + 3, h->body_rect.y + 3,
                    h->body_rect.w - 6, h->body_rect.h - 6 };
    fill_round_rect_grad(h->canvas, inner, 43,
                         p->c[P_BODY_TOP], p->c[P_BODY_BOT], p->c[P_BODY_EDGE]);

    /* Glossy screen bezel */
    VRect bezel = { h->screen_rect.x - 7, h->screen_rect.y - 7,
                    PANEL_W + 14, PANEL_H + 14 };
    fill_round_rect(h->canvas, bezel, 8, p->c[P_BEZEL], p->c[P_BEZEL_EDGE]);

    /* Sharp non-smoothed 320x240 guest panel */
    pthread_mutex_lock(&h->fb_lock);
    for (int y = 0; y < PANEL_H; y++) {
        uint32_t *dst = &h->canvas[(h->screen_rect.y + y) * WIN_W + h->screen_rect.x];
        if (h->has_frame) memcpy(dst, &h->panel_argb[y * PANEL_W], PANEL_W * sizeof(uint32_t));
        else for (int x = 0; x < PANEL_W; x++) dst[x] = argb(255, 0, 0, 0);
    }
    pthread_mutex_unlock(&h->fb_lock);

    /* Backlight hint on desktop hosts when guest backlight is low. */
    if (h->backlight_level > 0 && h->backlight_level <= 8) {
        draw_text(h->canvas, "BACKLIGHT LOW", h->screen_rect.x, h->screen_rect.y + PANEL_H - 14,
                  1, argb(255, 255, 220, 120), PANEL_W);
    }

    /* Right-click Quick Menu overlay rendered inside the display frame */
    if (h->quick_menu_open) {
        VRect card = quick_menu_rect(h);
        fill_round_rect_grad(h->canvas, card, 10,
                             p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], p->c[P_ACCENT]);
        draw_text(h->canvas, h->store_build ? "ROCKBOX QUICK MENU" : "QUICK MENU",
                  card.x, card.y + 10, 1, p->c[P_TEXT], card.w);
        int count = quick_menu_count(h);
        for (int i = 0; i < count; i++) {
            VRect row = quick_menu_row_rect(h, i);
            int sel = (i == h->quick_menu_sel);
            uint32_t bg_top = sel ? p->c[P_ACCENT] : p->c[P_PILL_TOP];
            uint32_t bg_bot = sel ? p->c[P_ACCENT] : p->c[P_PILL_BOT];
            uint32_t fg = sel ? argb(255, 255, 255, 255) : p->c[P_PILL_TEXT];
            fill_round_rect_grad(h->canvas, row, 6, bg_top, bg_bot, p->c[P_PILL_EDGE]);
            char lbl[48];
            quick_menu_label(h, i, lbl, sizeof lbl);
            draw_text(h->canvas, lbl, row.x + 8, row.y + (row.h - 7) / 2, 1, fg, 0);
        }
    }

    /* Click wheel with the native material look of the active theme */
    fill_circle_grad(h->canvas, h->wheel_cx, h->wheel_cy, h->wheel_r,
                     p->c[P_WHEEL_TOP], p->c[P_WHEEL_BOT], p->c[P_WHEEL_EDGE]);

    /* Center Select matches the window/toolbar glass material, not a fixed
     * dark or light color. It switches with the theme transition. */
    uint32_t ctop = h->press_sector == 5 ? p->c[P_CENTER_PRESS] : p->c[P_GLASS_TOP];
    uint32_t cbot = h->press_sector == 5 ? p->c[P_CENTER_PRESS] : p->c[P_GLASS_BOT];
    fill_circle_grad(h->canvas, h->wheel_cx, h->wheel_cy, h->center_r,
                     ctop, cbot, p->c[P_GLASS_EDGE]);
    draw_shell_icons(h, p);

    if (h->show_touch) {
        int tr = h->wheel_r - 38;
        int tx = h->wheel_cx + (int)lrint(cos(h->touch_angle) * tr);
        int ty = h->wheel_cy + (int)lrint(sin(h->touch_angle) * tr);
        fill_circle(h->canvas, tx, ty, 7, p->c[P_ACCENT],
                    color_mix(p->c[P_ACCENT], 0xff000000u, 0.25f));
    }
}

/* Position 0..119 clockwise from 12 o'clock, matching the runner's capacitive
 * touch-wheel pad contract. */
static int touch_pos_from_xy(const HostState *h, int x, int y) {
    double dx = (double)(x - h->wheel_cx);
    double dy = (double)(y - h->wheel_cy);
    double a = atan2(dx, -dy) * 180.0 / PI_D;
    if (a < 0) a += 360.0;
    int pos = (int)lrint(a / 3.0);
    if (pos >= 120) pos -= 120;
    if (pos < 0) pos += 120;
    return pos;
}

static int hit_sector(const HostState *h, int x, int y) {
    double dx = (double)(x - h->wheel_cx);
    double dy = (double)(y - h->wheel_cy);
    double d = hypot(dx, dy);
    if (d <= h->center_r) return 5;
    if (d > h->wheel_r)   return 0;
    double deg = atan2(dy, dx) * 180.0 / PI_D;
    if (deg >= -135.0 && deg < -45.0) return 1; /* Menu */
    if (deg >= -45.0  && deg < 45.0)  return 2; /* Next */
    if (deg >= 45.0   && deg < 135.0) return 3; /* Play */
    return 4;                                   /* Prev */
}

static void send_key(HostState *h, unsigned char b) {
    if (h->key_fd < 0) return;
    ssize_t n = write(h->key_fd, &b, 1);
    (void)n;
}

#ifdef VPOD_USE_SDL2
static void send_touch_pos(HostState *h, int pos) {
    if (h->key_fd < 0) return;
    char msg[4];
    snprintf(msg, sizeof msg, "@%02x", pos & 0x7f);
    ssize_t n = write(h->key_fd, msg, 3);
    (void)n;
}
#endif

static int has_cap(const HostState *h, uint32_t cap) {
    return (h->caps & cap) == cap;
}

static int ext_run(const char *tool, const char *verb, const char *arg, char *out, size_t cap) {
    if (!tool || !verb || !out || cap == 0) return -1;
    out[0] = '\0';
    if (!is_safe_shell_arg(tool) || !is_safe_shell_arg(verb)) return -1;
    if (arg && *arg && !is_safe_shell_arg(arg)) return -1;
    char cmd[1024];
    if (arg && *arg) snprintf(cmd, sizeof cmd, "\"%s\" %s \"%s\" 2>/dev/null", tool, verb, arg);
    else             snprintf(cmd, sizeof cmd, "\"%s\" %s 2>/dev/null", tool, verb);
    FILE *fp = popen(cmd, "r");
    if (!fp) return -1;
    size_t n = fread(out, 1, cap - 1, fp);
    out[n] = '\0';
    return pclose(fp);
}

static int sync_folder_to_itunesdb(const HostState *h, const char *src_dir, const char *mount_dir) {
    if (!is_safe_shell_arg(src_dir) || !is_safe_shell_arg(mount_dir) ||
        !is_safe_shell_arg(h->tools_dir)) {
        return -1;
    }
    char cmd[1536];
    snprintf(cmd, sizeof cmd,
             "mkdir -p \"%s/iPod_Control/Music/F00\" \"%s/iPod_Control/iTunes\" && "
             "for f in \"%s\"/*.mp3 \"%s\"/*.m4a; do "
             "[ -f \"$f\" ] || continue; b=$(basename \"$f\"); "
             "cp \"$f\" \"%s/iPod_Control/Music/F00/$b\" && "
             "python3 \"%s/itunesdb-add-track.py\" \"%s/iPod_Control/iTunes/iTunesDB\" "
             "\"%s/iPod_Control/Music/F00/$b\" \"$b\" \"Synced\" \":iPod_Control:Music:F00:$b\"; "
             "done",
             mount_dir, mount_dir, src_dir, src_dir, mount_dir, h->tools_dir, mount_dir, mount_dir);
    return system(cmd);
}

static void open_audio_pipe(HostState *h) {
    if (h->audio_pipe) { pclose(h->audio_pipe); h->audio_pipe = NULL; }
    if (!has_cap(h, VPOD_CAP_AUDIO_OUT)) return;
    int rate = (h->audio_rate_hz >= 8000 && h->audio_rate_hz <= 96000) ? h->audio_rate_hz : 44100;
    char cmd[256];
    const char *custom = getenv("VPOD_AUDIO_CMD");
    if (custom && *custom) snprintf(cmd, sizeof cmd, custom, rate);
    else if (access("/usr/bin/pw-cat", X_OK) == 0)
        snprintf(cmd, sizeof cmd, "pw-cat --playback --format s16 --rate %d --channels 2 -", rate);
    else if (access("/usr/bin/aplay", X_OK) == 0)
        snprintf(cmd, sizeof cmd, "aplay -q -f S16_LE -c 2 -r %d", rate);
    else
        return;
    h->audio_pipe = popen(cmd, "w");
}

static int read_exact(int fd, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t n = read(fd, p + off, len - off);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return 0;
        }
        off += (size_t)n;
    }
    return 1;
}

static void *frame_thread_fn(void *arg) {
    HostState *h = (HostState *)arg;
    while (h->running && access(h->fifo_path, F_OK) != 0) usleep(50000);
    if (!h->running) return NULL;
    int fd = open(h->fifo_path, O_RDONLY);
    if (fd < 0) return NULL;
    uint8_t hdr[16];
    uint8_t payload[PANEL_W * PANEL_H * 2];
    while (h->running && read_exact(fd, hdr, 16)) {
        uint32_t magic = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8)
                       | ((uint32_t)hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
        if (magic == EVENT_MAGIC) {
            uint16_t kind = (uint16_t)hdr[4] | ((uint16_t)hdr[5] << 8);
            uint32_t val  = (uint32_t)hdr[8] | ((uint32_t)hdr[9] << 8)
                          | ((uint32_t)hdr[10] << 16) | ((uint32_t)hdr[11] << 24);
            if (kind == EVENT_AUDIO_RATE && val >= 8000u && val <= 96000u) {
                h->audio_rate_hz = (int)val;
                open_audio_pipe(h);
            } else if (kind == EVENT_VOLUME) {
                uint32_t cb = val & 0xffffu;
                h->audio_gain = (cb == 0xffffu) ? 0.0f : powf(10.0f, -((float)cb / 200.0f));
            } else if (kind == EVENT_BACKLIGHT) {
                h->backlight_level = (int)(val & 0xffu);
            }
            continue;
        }
        if (magic != FRAME_MAGIC) continue;
        if (!read_exact(fd, payload, sizeof payload)) break;
        pthread_mutex_lock(&h->fb_lock);
        rgb565_to_argb(payload, h->panel_argb, PANEL_W * PANEL_H);
        h->has_frame = 1;
        pthread_mutex_unlock(&h->fb_lock);
    }
    close(fd);
    return NULL;
}

static void *audio_thread_fn(void *arg) {
    HostState *h = (HostState *)arg;
    open_audio_pipe(h);
    int16_t buf[1024 * 2];
    while (h->running && h->audio_fd >= 0) {
        ssize_t n = read(h->audio_fd, buf, sizeof buf);
        if (n <= 0) break;
        int samples = (int)(n / 2);
        if (h->audio_gain < 0.999f) {
            for (int i = 0; i < samples; i++)
                buf[i] = (int16_t)((float)buf[i] * h->audio_gain);
        }
        if (h->audio_pipe) {
            fwrite(buf, 1, (size_t)n, h->audio_pipe);
            fflush(h->audio_pipe);
        }
    }
    if (h->audio_pipe) { pclose(h->audio_pipe); h->audio_pipe = NULL; }
    return NULL;
}

static void stop_runner(HostState *h) {
    h->running = 0;
    if (h->key_fd >= 0) { send_key(h, 'Z'); close(h->key_fd); h->key_fd = -1; }
    if (h->audio_fd >= 0) { close(h->audio_fd); h->audio_fd = -1; }
    if (h->runner_pid > 0) {
        waitpid(h->runner_pid, NULL, 0);
        h->runner_pid = 0;
    }
}

static int start_runner(HostState *h) {
    stop_runner(h);
    resolve_drive(h);
    char body[512];
    if (h->body_override && *h->body_override && h->system == SYS_REPRISE)
        snprintf(body, sizeof body, "%s", h->body_override);
    else if (h->data_dir && *h->data_dir)
        snprintf(body, sizeof body, "%s/%s", h->data_dir, SYS_FILES[h->system]);
    else
        snprintf(body, sizeof body, "%s", SYS_FILES[h->system]);

    static char fifo_buf[512];
    snprintf(fifo_buf, sizeof fifo_buf, "/tmp/vpod-frames-%ld.fifo", (long)getpid());
    unlink(fifo_buf);
    mkfifo(fifo_buf, 0666);
    h->fifo_path = fifo_buf;

    int in_p[2], out_p[2];
    if (pipe(in_p) != 0 || pipe(out_p) != 0) return -1;

    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        dup2(in_p[0], STDIN_FILENO);
        dup2(out_p[1], STDOUT_FILENO);
        close(in_p[0]); close(in_p[1]);
        close(out_p[0]); close(out_p[1]);
        const char *mode_str = h->accurate_mode ? "accurate" : "performance";
        setenv("VPOD_MACHINE", "classic", 1);
        setenv("VPOD_EMU_MODE", mode_str, 1);
        setenv("VPOD_MODE", mode_str, 1);
        setenv("VPOD_CLASSIC_RAM_MB", h->accurate_mode ? "64" : "96", 1);
        setenv("FRAMES_FIFO", fifo_buf, 1);
        setenv("AUDIO_OUT", "-", 1);
        if (h->folder_path && *h->folder_path) {
            setenv("VDISK", h->folder_path, 1);
            execl(h->runner_bin, h->runner_bin, body, (char *)NULL);
        } else {
            execl(h->runner_bin, h->runner_bin, body, h->disk_path, (char *)NULL);
        }
        _exit(127);
    }
    close(in_p[0]);
    close(out_p[1]);
    h->runner_pid = pid;
    h->key_fd = in_p[1];
    h->audio_fd = out_p[0];
    h->running = 1;
    if (h->hold_on) send_key(h, 'H');
    pthread_create(&h->frame_tid, NULL, frame_thread_fn, h);
    pthread_create(&h->audio_tid, NULL, audio_thread_fn, h);
    return 0;
}

/* Execute the selected Quick Menu row. Returns 1 when Quit is requested. */
static int quick_menu_activate(HostState *h, int idx, int restart_runner) {
    int quit_idx = quick_menu_count(h) - 1;
    if (idx == 0) {
        h->quick_menu_open = 0;
    } else if (idx == 1) {
        cycle_system(h);
        if (restart_runner) start_runner(h);
    } else if (idx == 2) {
        h->accurate_mode = !h->accurate_mode;
        if (restart_runner) start_runner(h);
    } else if (idx == 3) {
        h->hold_on = !h->hold_on;
        send_key(h, 'H');
    } else if (idx == 4) {
        h->theme_target = !h->theme_target;
        h->theme_dark = h->theme_target;
    } else if (h->store_build && idx == 5) {
        const char *zip = getenv("VPOD_FIRMWARE_ZIP");
        if (zip && *zip) {
            char out[512];
            if (ext_run(h->catalog_tool, "install-firmware", zip, out, sizeof out) == 0)
                h->dev_unlocked = 1;
        }
    } else if (idx == quit_idx) {
        h->quick_menu_open = 0;
        return 1;
    }
    return 0;
}

static int run_self_test(void) {
    init_state(&g_host);
    /* Verify IPF1 RGB565 decode (pure red 0xF800) */
    uint8_t px[PANEL_W * PANEL_H * 2];
    for (int i = 0; i < PANEL_W * PANEL_H; i++) { px[i * 2] = 0x00; px[i * 2 + 1] = 0xF8; }
    rgb565_to_argb(px, g_host.panel_argb, PANEL_W * PANEL_H);
    g_host.has_frame = 1;
    if ((g_host.panel_argb[0] & 0x00ff0000u) != 0x00ff0000u) return 1;

    /* Verify simulator shell render */
    render_shell(&g_host);
    if (g_host.canvas[g_host.screen_rect.y * WIN_W + g_host.screen_rect.x] != g_host.panel_argb[0]) return 2;

    /* Verify sector hit testing & absent hardware capabilities */
    if (hit_sector(&g_host, g_host.wheel_cx, g_host.wheel_cy) != 5) return 3;
    if (hit_sector(&g_host, g_host.wheel_cx, g_host.wheel_cy - 80) != 1) return 4;
    if (has_cap(&g_host, VPOD_CAP_FM_RADIO)) return 5;
    if (has_cap(&g_host, VPOD_CAP_USB_ROLE)) return 6;

    /* Verify mode toggle default = Performance and store vs direct default system */
    if (g_host.accurate_mode != 0) return 7;
    if (g_host.system != (g_host.store_build ? SYS_ROCKBOX : SYS_REPRISE)) return 8;

    /* Theme legibility and material consistency in both modes. */
    for (int dark = 0; dark <= 1; dark++) {
        Palette p;
        palette_set(&p, dark);
        if (contrast_ratio(p.c[P_PILL_TEXT], p.c[P_PILL_TOP]) < 4.5) return 9;
        if (contrast_ratio(p.c[P_PILL_TEXT], p.c[P_PILL_BOT]) < 4.5) return 10;
        if (contrast_ratio(p.c[P_TEXT], p.c[P_BODY_TOP]) < 4.5) return 11;
        if (contrast_ratio(p.c[P_TEXT], p.c[P_GLASS_TOP]) < 4.5) return 12;
        if (contrast_ratio(p.c[P_TEXT_DIM], p.c[P_WHEEL_TOP]) < 3.0) return 13;
        if (dark) {
            if (srgb_lum(p.c[P_GLASS_TOP]) > 0.25) return 14; /* dark material */
            if (srgb_lum(p.c[P_BODY_TOP]) > 0.18) return 15;
        } else {
            if (srgb_lum(p.c[P_GLASS_TOP]) < 0.75) return 16; /* light material */
            if (srgb_lum(p.c[P_BODY_TOP]) < 0.75) return 17;
        }
    }

    /* Hold switch sits in the left toolbar, before the system selector. */
    if (g_host.btn_hold.x >= g_host.btn_sys.x) return 18;
    if (g_host.btn_hold.y != g_host.btn_sys.y) return 19;
    if (g_host.btn_hold.x + g_host.btn_hold.w > g_host.btn_sys.x) return 20;

    /* Absolute capacitive wheel positions: 0 top, 30 right, 60 bottom, 90 left. */
    if (touch_pos_from_xy(&g_host, g_host.wheel_cx, g_host.wheel_cy - 80) != 0) return 21;
    if (touch_pos_from_xy(&g_host, g_host.wheel_cx + 80, g_host.wheel_cy) != 30) return 22;
    if (touch_pos_from_xy(&g_host, g_host.wheel_cx, g_host.wheel_cy + 80) != 60) return 23;
    if (touch_pos_from_xy(&g_host, g_host.wheel_cx - 80, g_host.wheel_cy) != 90) return 24;

    /* Folder drive default resolves to a folder, not a disk image. */
    const char *saved_folder_env = getenv("VPOD_FOLDER");
    char saved_folder[512] = "";
    if (saved_folder_env) snprintf(saved_folder, sizeof saved_folder, "%s", saved_folder_env);
    setenv("VPOD_FOLDER", "/tmp/vpod-host-selftest-drive", 1);
    g_host.disk_path = NULL;
    g_host.folder_path = NULL;
    resolve_drive(&g_host);
    int drive_ok = g_host.folder_path && strcmp(g_host.folder_path, "/tmp/vpod-host-selftest-drive") == 0;
    if (saved_folder[0]) setenv("VPOD_FOLDER", saved_folder, 1);
    else unsetenv("VPOD_FOLDER");
    rmdir("/tmp/vpod-host-selftest-drive");
    if (!drive_ok) return 25;

    /* Quick Menu overlay geometry, rendering, and action toggling */
    g_host.quick_menu_open = 1;
    g_host.quick_menu_sel = 2; /* MODE row */
    render_shell(&g_host);
    VRect qm_card = quick_menu_rect(&g_host);
    VRect qm_row2 = quick_menu_row_rect(&g_host, 2);
    if (!in_rect(qm_card, qm_row2.x + 2, qm_row2.y + 2)) return 26;
    if (quick_menu_activate(&g_host, 2, 0) != 0 || g_host.accurate_mode != 1) return 27;
    if (quick_menu_activate(&g_host, 2, 0) != 0 || g_host.accurate_mode != 0) return 28;
    if (quick_menu_activate(&g_host, quick_menu_count(&g_host) - 1, 0) != 1) return 29;
    if (g_host.quick_menu_open != 0) return 30;

    /* Store build filtering skips proprietary Apple firmware targets */
    if (g_host.store_build && !g_host.dev_unlocked) {
        VpodSystem first = g_host.system;
        for (int k = 0; k < SYS_COUNT; k++) {
            cycle_system(&g_host);
            if (g_host.system == SYS_REPRISE || g_host.system == SYS_OSOS) return 31;
        }
        g_host.system = first;
    }

    /* Shell safety check for sync/extension paths */
    if (!is_safe_shell_arg("/home/user/Music/vPod") || is_safe_shell_arg("bad;rm -rf /") ||
        is_safe_shell_arg("bad$(id)")) {
        return 32;
    }

    printf("vpod-host self-test: PASS (shell=%dx%d, system=%s, mode=%s, store=%d, theme=%s, hold=left, wheel=absolute, quickmenu=ok, drive=folder)\n",
           WIN_W, WIN_H, SYS_NAMES[g_host.system],
           g_host.accurate_mode ? "accurate" : "performance",
           g_host.store_build,
           g_host.theme_dark ? "dark" : "light");
    return 0;
}

static void print_usage(void) {
    printf("vpod-host (Linux desktop host)\n"
           "  --self-test             verify shell rasterizer, theme, input and caps\n"
           "  --system NAME           select reprise (default), osos, rockbox, podbox, rockpod\n"
           "  --mode performance|accurate\n"
           "  --sync SRC MNT          sync audio folder into iTunesDB\n"
           "  --youtube VERB [ARG]    invoke YouTube Music host bridge\n"
           "  --get-more VERB [ARG]   invoke extension catalog host bridge\n"
           "Environment:\n"
           "  VPOD_FOLDER=DIR         host folder used as the FAT32 iPod drive\n"
           "  VPOD_DISK=FILE.img      legacy disk image fallback\n"
           "  VPOD_THEME=light|dark   override automatic GTK/Plasma detection\n"
           "  VPOD_STORE_BUILD=1      Rockbox UI Simulator store flavour\n");
}

#ifdef VPOD_USE_SDL2
static void refresh_theme(HostState *h, int now_ms) {
    if (now_ms - h->theme_checked_ms < 2000) return;
    h->theme_checked_ms = now_ms;
    int target = detect_desktop_dark();
    if (target != h->theme_target) h->theme_target = target;
}

static int run_sdl2_ui(HostState *h) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "vpod-host: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    const char *win_title = h->store_build ? "Rockbox UI Simulator" : "vPod";
    SDL_Window *win = SDL_CreateWindow(win_title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       WIN_W, WIN_H, SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, WIN_W, WIN_H);
    SDL_EventState(SDL_SYSWMEVENT, SDL_IGNORE);
    start_runner(h);
    uint32_t last_tick = SDL_GetTicks();

    int quit = 0;
    while (!quit) {
        uint32_t now = SDL_GetTicks();
        refresh_theme(h, (int)now);
        float dt = (float)(now - last_tick) / 1000.0f;
        last_tick = now;
        if (dt > 0.1f) dt = 0.1f;
        float target = h->theme_target ? 1.0f : 0.0f;
        float step = dt / 0.22f; /* 220 ms material cross-fade */
        if (h->theme_mix < target) {
            h->theme_mix += step;
            if (h->theme_mix > target) h->theme_mix = target;
        } else if (h->theme_mix > target) {
            h->theme_mix -= step;
            if (h->theme_mix < target) h->theme_mix = target;
        }

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) { quit = 1; break; }
            if (ev.type == SDL_KEYDOWN) {
                if (ev.key.repeat) continue; /* one key press = one step */
                if (h->quick_menu_open) {
                    int n = quick_menu_count(h);
                    switch (ev.key.keysym.sym) {
                    case SDLK_w: case SDLK_UP:
                        h->quick_menu_sel = (h->quick_menu_sel + n - 1) % n;
                        break;
                    case SDLK_s: case SDLK_DOWN:
                        h->quick_menu_sel = (h->quick_menu_sel + 1) % n;
                        break;
                    case SDLK_RETURN: case SDLK_SPACE:
                        if (quick_menu_activate(h, h->quick_menu_sel, 1)) quit = 1;
                        break;
                    case SDLK_ESCAPE: case SDLK_BACKSPACE: case SDLK_F10:
                        h->quick_menu_open = 0;
                        break;
                    case SDLK_q: quit = 1; break;
                    default: break;
                    }
                    continue;
                }
                switch (ev.key.keysym.sym) {
                case SDLK_w: case SDLK_UP:    send_key(h, 'q'); break;
                case SDLK_s: case SDLK_DOWN:  send_key(h, 'e'); break;
                case SDLK_a: case SDLK_LEFT:  send_key(h, 'B'); break;
                case SDLK_d: case SDLK_RIGHT: send_key(h, 'F'); break;
                case SDLK_RETURN:             send_key(h, '\n'); break;
                case SDLK_SPACE:              send_key(h, 'P'); break;
                case SDLK_BACKSPACE: case SDLK_ESCAPE: send_key(h, 'M'); break;
                case SDLK_h:                  h->hold_on = !h->hold_on; send_key(h, 'H'); break;
                case SDLK_F10:                h->quick_menu_open = 1; h->quick_menu_sel = 0; break;
                case SDLK_q: quit = 1; break;
                default: break;
                }
            } else if (ev.type == SDL_KEYUP) {
                if (h->quick_menu_open) continue;
                switch (ev.key.keysym.sym) {
                case SDLK_a: case SDLK_LEFT:  send_key(h, 'b'); break;
                case SDLK_d: case SDLK_RIGHT: send_key(h, 'f'); break;
                case SDLK_RETURN:             send_key(h, 0); break;
                case SDLK_SPACE:              send_key(h, 'p'); break;
                case SDLK_BACKSPACE: case SDLK_ESCAPE: send_key(h, 'm'); break;
                default: break;
                }
            } else if (ev.type == SDL_MOUSEWHEEL) {
                int dir = ev.wheel.y > 0 ? 'q' : (ev.wheel.y < 0 ? 'e' : 0);
                if (!dir && ev.wheel.preciseY != 0.0f)
                    dir = ev.wheel.preciseY > 0 ? 'q' : 'e';
                if (h->quick_menu_open && dir) {
                    int n = quick_menu_count(h);
                    h->quick_menu_sel = (dir == 'q') ? (h->quick_menu_sel + n - 1) % n
                                                     : (h->quick_menu_sel + 1) % n;
                    continue;
                }
                if (dir) send_key(h, (unsigned char)dir);
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_RIGHT) {
                h->quick_menu_open = !h->quick_menu_open;
                h->quick_menu_sel = 0;
                if (h->dragging_wheel && h->wheel_moved) send_key(h, '&');
                h->dragging_wheel = 0; h->wheel_moved = 0; h->show_touch = 0; h->press_sector = 0;
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                int x = ev.button.x, y = ev.button.y;
                if (h->quick_menu_open) {
                    VRect card = quick_menu_rect(h);
                    if (!in_rect(card, x, y)) {
                        h->quick_menu_open = 0;
                    } else {
                        int n = quick_menu_count(h);
                        for (int r = 0; r < n; r++) {
                            if (in_rect(quick_menu_row_rect(h, r), x, y)) {
                                h->quick_menu_sel = r;
                                if (quick_menu_activate(h, r, 1)) quit = 1;
                                break;
                            }
                        }
                    }
                    continue;
                }
                if (in_rect(h->btn_close, x, y)) { quit = 1; break; }
                if (in_rect(h->btn_hold, x, y)) {
                    h->hold_on = !h->hold_on;
                    send_key(h, 'H');
                    if (h->hold_on) {
                        if (h->dragging_wheel) send_key(h, '&');
                        h->dragging_wheel = 0; h->show_touch = 0; h->press_sector = 0;
                    }
                    continue;
                }
                if (in_rect(h->btn_sys, x, y)) {
                    cycle_system(h);
                    start_runner(h);
                    continue;
                }
                if (in_rect(h->btn_mode, x, y)) {
                    h->accurate_mode = !h->accurate_mode;
                    start_runner(h);
                    continue;
                }
                if (in_rect(h->toolbar_rect, x, y)) {
                    int wx, wy, gx, gy;
                    SDL_GetWindowPosition(win, &wx, &wy);
                    SDL_GetGlobalMouseState(&gx, &gy);
                    h->dragging_window = 1;
                    h->drag_off_x = gx - wx;
                    h->drag_off_y = gy - wy;
                    continue;
                }
                int s = hit_sector(h, x, y);
                if (s == 5) {
                    h->press_sector = 5;
                    send_key(h, '\n');
                } else if (s >= 1 && s <= 4) {
                    /* Ring buttons are distinct from wheel drag: only send a
                     * touch after the pointer actually moves, so a click still
                     * presses Menu/Next/Play/Prev as on the stock wheel. */
                    h->press_sector = s;
                    h->dragging_wheel = 1;
                    h->wheel_moved = 0;
                    h->wheel_down_x = x;
                    h->wheel_down_y = y;
                    h->wheel_down_pos = touch_pos_from_xy(h, x, y);
                    h->wheel_pos = h->wheel_down_pos;
                    h->touch_angle = atan2((double)(y - h->wheel_cy),
                                           (double)(x - h->wheel_cx));
                    h->show_touch = 1;
                } else if (s == 0) {
                    /* Circling anywhere on the surface drives the wheel (trackpad
                     * mode): origin is the wheel center, angle from center. */
                    h->press_sector = 0;
                    h->dragging_wheel = 1;
                    h->wheel_moved = 0;
                    h->wheel_down_x = x;
                    h->wheel_down_y = y;
                    h->wheel_down_pos = touch_pos_from_xy(h, x, y);
                    h->wheel_pos = h->wheel_down_pos;
                    h->touch_angle = atan2((double)(y - h->wheel_cy),
                                           (double)(x - h->wheel_cx));
                    h->show_touch = 1;
                }
            } else if (ev.type == SDL_MOUSEMOTION) {
                int x = ev.motion.x, y = ev.motion.y;
                if (h->dragging_window) {
                    int gx, gy;
                    SDL_GetGlobalMouseState(&gx, &gy);
                    SDL_SetWindowPosition(win, gx - h->drag_off_x, gy - h->drag_off_y);
                    continue;
                }
                if (h->dragging_wheel) {
                    if (!h->wheel_moved &&
                        abs(x - h->wheel_down_x) + abs(y - h->wheel_down_y) >= 3) {
                        h->wheel_moved = 1;
                        h->touch_angle = atan2((double)(y - h->wheel_cy),
                                               (double)(x - h->wheel_cx));
                        send_touch_pos(h, h->wheel_down_pos);
                        h->wheel_pos = h->wheel_down_pos;
                    }
                    if (h->wheel_moved) {
                        int pos = touch_pos_from_xy(h, x, y);
                        h->touch_angle = atan2((double)(y - h->wheel_cy),
                                               (double)(x - h->wheel_cx));
                        if (pos != h->wheel_pos) {
                            h->wheel_pos = pos;
                            send_touch_pos(h, pos);
                        }
                    }
                }
            } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                static const unsigned char dn[5] = { 0, 'M', 'F', 'P', 'B' };
                static const unsigned char up[5] = { 0, 'm', 'f', 'p', 'b' };
                if (h->dragging_window) {
                    h->dragging_window = 0;
                } else if (h->press_sector == 5) {
                    send_key(h, 0);
                    h->press_sector = 0;
                } else if (h->dragging_wheel) {
                    if (h->wheel_moved) {
                        send_key(h, '&');
                    } else if (h->press_sector >= 1 && h->press_sector <= 4) {
                        send_key(h, dn[h->press_sector]);
                        usleep(40000);
                        send_key(h, up[h->press_sector]);
                    }
                    h->press_sector = 0;
                    h->dragging_wheel = 0;
                    h->wheel_moved = 0;
                    h->show_touch = 0;
                }
            }
        }

        render_shell(h);
        SDL_UpdateTexture(tex, NULL, h->canvas, WIN_W * (int)sizeof(uint32_t));
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
        SDL_Delay(8);
    }
    stop_runner(h);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
#endif

int main(int argc, char **argv) {
    init_state(&g_host);
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--self-test") == 0) return run_self_test();
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) { print_usage(); return 0; }
        if (strcmp(argv[i], "--system") == 0 && i + 1 < argc) {
            const char *s = argv[++i];
            for (int k = 0; k < SYS_COUNT; k++)
                if (strcasecmp(s, SYS_NAMES[k]) == 0) g_host.system = (VpodSystem)k;
        } else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            g_host.accurate_mode = (strcmp(argv[++i], "accurate") == 0);
        } else if (strcmp(argv[i], "--sync") == 0 && i + 2 < argc) {
            return sync_folder_to_itunesdb(&g_host, argv[i + 1], argv[i + 2]);
        } else if (strcmp(argv[i], "--youtube") == 0 && i + 1 < argc) {
            char out[4096];
            int rc = ext_run(g_host.youtube_ctl, argv[i + 1], (i + 2 < argc) ? argv[i + 2] : NULL, out, sizeof out);
            fputs(out, stdout);
            return rc;
        } else if (strcmp(argv[i], "--get-more") == 0 && i + 1 < argc) {
            char out[4096];
            int rc = ext_run(g_host.catalog_tool, argv[i + 1], (i + 2 < argc) ? argv[i + 2] : NULL, out, sizeof out);
            fputs(out, stdout);
            return rc;
        } else if (strcmp(argv[i], "--folder") == 0 && i + 1 < argc) {
            setenv("VPOD_FOLDER", argv[++i], 1);
        }
    }

#ifdef VPOD_USE_SDL2
    return run_sdl2_ui(&g_host);
#else
    if (start_runner(&g_host) != 0) {
        fprintf(stderr, "vpod-host: built without SDL2 window backend (use make USE_SDL2=1 for GUI).\n"
                        "Use --self-test, --sync, --youtube, or --get-more in headless builds.\n");
        return 1;
    }
    fprintf(stderr, "vpod-host: headless runner started (system=%s mode=%s)\n",
            SYS_NAMES[g_host.system], g_host.accurate_mode ? "accurate" : "performance");
    waitpid(g_host.runner_pid, NULL, 0);
    return 0;
#endif
}
