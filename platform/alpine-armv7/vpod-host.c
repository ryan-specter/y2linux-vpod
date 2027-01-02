/* vPod host for Alpine Linux armv7 — the Alpine front-end around the shared
 * vPod Classic machine.
 *
 * The shell is Alpine's own: the Alpine Ice / Alpine Night materials with the
 * Alpine blue accent and a three-peak wordmark, a status dock under the guest
 * panel (system, mode, Now Playing, Gaming Extras state) and no desktop-theme
 * queries — the host carries its own alpine palette and never copies another
 * desktop's (GTK/Plasma) chrome. VPOD_THEME=light|dark picks the material;
 * Alpine Night is the default.
 *
 * It renders the guest's 320x240 RGB565 frames from FRAMES_FIFO (IPF1/IPE1)
 * unmodified, sends the shared key-byte contract to the runner stdin pipe,
 * handles audio output, folder-to-iTunesDB sync, the vPod Play shelf, Gaming
 * Extras (save states, pause, rewind), Now Playing state + media keys, and
 * the capability-gated host extensions.
 *
 * The drive defaults to a host folder (VDISK), so the guest's FAT32 volume is
 * backed by $XDG_DATA_HOME/vpod/drive (or VPOD_FOLDER) and its capacity
 * matches that filesystem. VPOD_DISK=<file.img> keeps the image-disk fallback.
 *
 * Build modes:
 *   Headless (zero external dev headers): cc -O2 -std=gnu99 vpod-host.c -lm -lpthread
 *   With the SDL2 window + audio:        cc -DVPOD_USE_SDL2 ... $(pkg-config --cflags --libs sdl2)
 */
#define _GNU_SOURCE
#include "vpod-calendar.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* Shared .vpod-store contract helpers (same header the runner and
 * podium-library include, so every side finds the same names). */
#include "../../firmware/runner/vpod-store.h"

/* Game artwork in the vPod Play shelf (iTunesArtwork PNG/JPEG). */
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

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
#define EVENT_GAME_LIFE  7u   /* 1 a click-wheel game window is up, 0 it dropped */
#define EVENT_CLICKER    8u   /* 1 the guest's piezo clicker is on, 0 it is Off */
#define EVENT_TRACK      9u   /* state: serial of the track the guest opened */
#define EVENT_PLAYSTATE  10u  /* state: 1 guest audio is playing, 0 paused/stopped */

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
    "iPod Classic", "OSOS", "Rockbox", "PodBox", "RockPod"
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

#define PLAY_MAX 64
#define PLAY_VISIBLE 8
#define PLAY_CAT_VISIBLE 9
struct play_game {
    char id[80];
    char name[80];
    char version[32];
    char publisher[80];
    char released[16];
    char description[240];
    char icon_path[1024];
    char folder[1024];
    unsigned char *icon;
    int icon_w, icon_h;
};
struct play_cat_row {
    char kind[16];
    char id[48];
    char name[64];
    char version[32];
    char state[16];
};

typedef struct {
    uint32_t       caps;
    VpodSystem     system;
    int            accurate_mode; /* 0 = Performance (default), 1 = Accurate */
    int            store_build;   /* 1 = Rockbox UI Simulator store flavour */
    int            dev_unlocked;  /* 1 = firmware zip installed via Developer Menu */
    int            hold_on;
    int            battery_passthrough; /* 1 = pass host battery/charging (default) */
    int            repriseos;     /* 1 = iPod Classic boots RepriseOS (default), 0 = stock firmware */
    char           settings_path[1024];
    char           storage_location[1024]; /* user-chosen store location, "" = app-owned */
    int            storage_claim_failed;   /* last claim failed; row shows the default */
    char           power_json_path[1280];
    char           power_supply_dir[1280];
    int            quick_menu_open;
    int            quick_menu_sel;
    int            self_test;
    int            play_mode;
    int            play_running;
    int            game_life;
    int            clicker_on;
    char           gm_progress_path[1100];
    int            gm_percent;
    long           gm_bytes_done;
    long           gm_bytes_total;
    int            gm_eta;
    char           gm_phase[48];
    int            play_sel;
    int            play_top;
    int            play_count;
    char           play_status[160];
    struct play_game play_games[PLAY_MAX];
    int            play_cat_open;
    int            play_cat_sel;
    int            play_cat_top;
    int            play_cat_count;
    char           play_cat_status[160];
    struct play_cat_row play_cat[160];
    int            backlight_level;
    int            running;
    int            has_frame;
    int            audio_rate_hz;
    float          audio_gain;

    /* Now Playing: the runner's TRACK / PLAYSTATE state events + $RUNNER_TMP/nowplaying. */
    int            now_track_serial;
    int            now_playing;
    char           now_track[160];

    /* Gaming Extras (docs/GAMING-EXTRAS.md): setting + the runner's gx.state mirror. */
    int            gaming_extras;
    int            gx_enabled;
    int            gx_paused;
    int            gx_rewind_frames;
    int            gx_seq_n;
    char           gx_last[128];
    char           gx_slots[96];
    char           running_tag[80];   /* Play game id while a game runs */
    int            play_visible;      /* the launcher reported the game running */
    int            play_expose;       /* Expose full firmware: paint the boot */
    char           runtime_dir[512];   /* RUNNER_TMP: gx.cmd, gx.state, nowplaying */
    char           gaming_dir[640];    /* VPOD_GAMING_DIR for the running guest */

    pid_t          runner_pid;
    int            key_fd;
    int            audio_fd;
    FILE          *audio_pipe;
    pthread_t      frame_tid;
    pthread_t      audio_tid;
    int            drive_watch_active;     /* drive watcher still explaining on stderr */
    pthread_mutex_t fb_lock;
    pthread_mutex_t audio_lock;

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

/* The stock firmware is not a selector row: the RepriseOS toggle decides
 * what iPod Classic boots, so cycling never lands on SYS_OSOS. */
static int selector_allowed(VpodSystem s) {
    return s != SYS_OSOS;
}

static void cycle_system(HostState *h) {
    for (int step = 1; step <= SYS_COUNT; step++) {
        VpodSystem cand = (VpodSystem)((h->system + step) % SYS_COUNT);
        if (system_allowed(h, cand) && selector_allowed(cand)) {
            h->system = cand;
            return;
        }
    }
}

/* The RepriseOS toggle row shows for the iPod Classic guest on non-store
 * builds (or unlocked store builds), like the other guest settings. */
static int repriseos_row_visible(const HostState *h) {
    return h->system == SYS_REPRISE && (!h->store_build || h->dev_unlocked);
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

static int gx_toggle_row(const HostState *h) { (void)h; return 5; }
static int gx_pause_row(const HostState *h) { (void)h; return 6; }
static int gx_save_row(const HostState *h) { (void)h; return 7; }
static int gx_load_row(const HostState *h) { (void)h; return 8; }
static int gx_rewind_row(const HostState *h) { (void)h; return 9; }
/* vPod Play is its own variety (--play / VPOD_PLAY=1), so the regular vPod
 * Quick Menu has no Play row; in Play mode the row stays as the Play
 * variety's own control. */
static int play_row_visible(const HostState *h) { return h->play_mode; }
static int play_row_index(const HostState *h) { (void)h; return 10; }
static int after_play_row(const HostState *h) {
    return play_row_index(h) + (play_row_visible(h) ? 1 : 0);
}
static int store_dev_row_index(const HostState *h) { return after_play_row(h); }
static int update_row_visible(const HostState *h) { return !h->store_build; }
static int storage_row_index(const HostState *h) {
    return after_play_row(h) + (h->store_build ? 1 : 0);
}
static int calendar_row_index(const HostState *h) {
    return storage_row_index(h) + 1;
}
static int update_row_index(const HostState *h) {
    return calendar_row_index(h) + 1;
}
static int battery_row_index(const HostState *h) {
    return calendar_row_index(h) + 1 + (update_row_visible(h) ? 1 : 0);
}
static int quick_menu_count(const HostState *h) {
    int n = battery_row_index(h) + 1;
    if (repriseos_row_visible(h)) n++;
    return n + 1;
}

static VRect quick_menu_rect(const HostState *h) {
    return (VRect){ h->screen_rect.x + 4, h->screen_rect.y + 4,
                    PANEL_W - 8, PANEL_H - 8 };
}

/* The Alpine Quick Menu fills the guest panel and derives the row height from
 * the row count, so the Gaming Extras, Play, storage and update rows all fit
 * on the 320x240 panel without hiding one. */
static VRect quick_menu_row_rect(const HostState *h, int idx) {
    VRect card = quick_menu_rect(h);
    int n = quick_menu_count(h);
    int row_h = (card.h - 28) / (n > 0 ? n : 1);
    if (row_h > 19) row_h = 19;
    if (row_h < 10) row_h = 10;
    return (VRect){ card.x + 8, card.y + 24 + idx * row_h, card.w - 16, row_h - 3 };
}

static int start_runner(HostState *h);
static void storage_label(const char *location, char *buf, size_t cap);
static void play_load_games(HostState *h);
static void play_render_shelf(HostState *h, const Palette *p);
static void play_render_catalog(HostState *h, const Palette *p);
static int play_move(HostState *h, int delta);
static int play_shelf_shown(const HostState *h);
static int play_activate(HostState *h);
static void host_update_reprise(HostState *h, int restart_runner);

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
    } else if (idx == gx_toggle_row(h)) {
        snprintf(buf, cap, "GAMING EXTRAS: %s", h->gaming_extras ? "ON" : "OFF");
    } else if (idx == gx_pause_row(h)) {
        if (!h->gaming_extras) snprintf(buf, cap, "PAUSE: GAMING EXTRAS OFF");
        else if (!h->running) snprintf(buf, cap, "PAUSE: NO GUEST");
        else snprintf(buf, cap, "%s", h->gx_paused ? "RESUME" : "PAUSE");
    } else if (idx == gx_save_row(h)) {
        snprintf(buf, cap, "SAVE STATE (QUICK)");
    } else if (idx == gx_load_row(h)) {
        snprintf(buf, cap, "LOAD STATE (QUICK)");
    } else if (idx == gx_rewind_row(h)) {
        if (h->gx_rewind_frames > 0)
            snprintf(buf, cap, "REWIND BACK (%d)", h->gx_rewind_frames);
        else
            snprintf(buf, cap, "REWIND BACK");
    } else if (play_row_visible(h) && idx == play_row_index(h)) {
        const char *state = !h->play_mode ? "OFF" : (h->play_running ? "SHELF" : "ON");
        snprintf(buf, cap, "PLAY: %s", state);
    } else if (h->store_build && idx == store_dev_row_index(h)) {
        snprintf(buf, cap, "DEV: %s", h->dev_unlocked ? "UNLOCKED" : "INSTALL ZIP");
    } else if (idx == calendar_row_index(h)) {
        snprintf(buf, cap, "CALENDAR: IMPORT");
    } else if (update_row_visible(h) && idx == update_row_index(h)) {
        snprintf(buf, cap, "UPDATE: REPRISEO");
    } else if (idx == storage_row_index(h)) {
        char where[48];
        if (h->storage_claim_failed) {
            snprintf(where, sizeof where, "NOT FOUND");
        } else {
            storage_label(h->storage_location, where, sizeof where);
        }
        snprintf(buf, cap, "STORAGE: %s", where);
    } else if (repriseos_row_visible(h) && idx == quit_idx - 1) {
        snprintf(buf, cap, "REPRISEOS: %s", h->repriseos ? "ON" : "OFF");
    } else if (idx == battery_row_index(h)) {
        snprintf(buf, cap, "BATTERY: %s", h->battery_passthrough ? "ON" : "OFF");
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
        /* Alpine Ice: glacier whites with the Alpine blue accent. */
        p->c[P_BG_TOP]      = argb(255, 238, 244, 248);
        p->c[P_BG_BOT]      = argb(255, 216, 230, 239);
        p->c[P_GLASS_TOP]   = argb(255, 255, 255, 255);
        p->c[P_GLASS_BOT]   = argb(255, 236, 244, 249);
        p->c[P_GLASS_EDGE]  = argb(255, 255, 255, 255);
        p->c[P_BODY_TOP]    = argb(255, 246, 250, 253);
        p->c[P_BODY_BOT]    = argb(255, 220, 232, 240);
        p->c[P_BODY_EDGE]   = argb(255, 157, 183, 199);
        p->c[P_BEZEL]       = argb(255, 10, 27, 38);
        p->c[P_BEZEL_EDGE]  = argb(255, 4, 16, 26);
        p->c[P_WHEEL_TOP]   = argb(255, 255, 255, 255);
        p->c[P_WHEEL_BOT]   = argb(255, 228, 238, 244);
        p->c[P_WHEEL_EDGE]  = argb(255, 174, 196, 211);
        p->c[P_PILL_TOP]    = argb(255, 255, 255, 255);
        p->c[P_PILL_BOT]    = argb(255, 234, 243, 248);
        p->c[P_PILL_EDGE]   = argb(255, 182, 203, 217);
        p->c[P_PILL_TEXT]   = argb(255, 16, 41, 58);
        p->c[P_TEXT]        = argb(255, 14, 37, 52);
        p->c[P_TEXT_DIM]    = argb(255, 78, 108, 128);
        p->c[P_HOLD_ON]     = argb(255, 242, 155, 46);
        p->c[P_HOLD_OFF]    = argb(255, 185, 201, 213);
        p->c[P_HOLD_KNOB]   = argb(255, 255, 255, 255);
        p->c[P_HOLD_EDGE]   = argb(255, 195, 212, 224);
        p->c[P_ACCENT]      = argb(255, 13, 89, 127);
        p->c[P_CENTER_PRESS] = argb(255, 211, 226, 236);
    } else {
        /* Alpine Night: deep slate with the Alpine blue accent lifted. */
        p->c[P_BG_TOP]      = argb(255, 13, 36, 49);
        p->c[P_BG_BOT]      = argb(255, 7, 22, 32);
        p->c[P_GLASS_TOP]   = argb(255, 22, 57, 75);
        p->c[P_GLASS_BOT]   = argb(255, 14, 40, 54);
        p->c[P_GLASS_EDGE]  = argb(255, 44, 93, 119);
        p->c[P_BODY_TOP]    = argb(255, 23, 52, 68);
        p->c[P_BODY_BOT]    = argb(255, 11, 34, 48);
        p->c[P_BODY_EDGE]   = argb(255, 59, 109, 134);
        p->c[P_BEZEL]       = argb(255, 4, 16, 26);
        p->c[P_BEZEL_EDGE]  = argb(255, 1, 7, 12);
        p->c[P_WHEEL_TOP]   = argb(255, 28, 67, 88);
        p->c[P_WHEEL_BOT]   = argb(255, 13, 38, 52);
        p->c[P_WHEEL_EDGE]  = argb(255, 62, 114, 144);
        p->c[P_PILL_TOP]    = argb(255, 26, 66, 88);
        p->c[P_PILL_BOT]    = argb(255, 16, 48, 63);
        p->c[P_PILL_EDGE]   = argb(255, 58, 111, 139);
        p->c[P_PILL_TEXT]   = argb(255, 244, 250, 254);
        p->c[P_TEXT]        = argb(255, 243, 249, 253);
        p->c[P_TEXT_DIM]    = argb(255, 169, 198, 216);
        p->c[P_HOLD_ON]     = argb(255, 255, 162, 46);
        p->c[P_HOLD_OFF]    = argb(255, 61, 90, 107);
        p->c[P_HOLD_KNOB]   = argb(255, 245, 250, 253);
        p->c[P_HOLD_EDGE]   = argb(255, 78, 114, 136);
        p->c[P_ACCENT]      = argb(255, 59, 167, 214);
        p->c[P_CENTER_PRESS] = argb(255, 30, 78, 102);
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

/* ---------- Alpine material: Alpine Night / Alpine Ice ---------- */

/* The host's own theme, not the desktop's: Alpine Night by default on the
 * armv7 device, VPOD_THEME=light picks Alpine Ice. There is no GTK/Plasma
 * query here — the Alpine front-end carries its own look. */
static int detect_alpine_dark(void) {
    const char *forced = getenv("VPOD_THEME");
    if (forced && *forced) {
        if (strcasecmp(forced, "light") == 0) return 0;
        if (strcasecmp(forced, "dark") == 0) return 1;
    }
    return 1;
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

/* ---------- Host battery passthrough ----------
 * The host publishes the laptop's real battery/charger state in the shared
 * battery contract (firmware/runner/host_battery.h, docs/BATTERY-PASSTHROUGH.md)
 * through PODIUM_POWER_JSON, and points PODIUM_POWER_SUPPLY_DIR at an offline
 * AC supply so the runner's USB cable switch stays off (no USB passthrough on
 * desktop hosts). A host with no battery, or the user's toggle off, publishes
 * has_battery:false / enabled:false: 100 % on battery, no bolt, no Charged. */

typedef struct {
    int  present;
    int  percent;
    int  charging;
    int  full;
    int  external;
    char status[16];
} HostPower;

static int read_small_text(const char *path, char *buf, size_t cap) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, cap - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' '))
        buf[--n] = 0;
    return (int)n;
}

static int write_file_atomic(const char *path, const char *text) {
    char tmp[1500];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    size_t len = strlen(text);
    ssize_t n = write(fd, text, len);
    int ok = (n == (ssize_t)len);
    if (close(fd) != 0) ok = 0;
    if (!ok) { unlink(tmp); return -1; }
    return rename(tmp, path);
}

static int write_bytes_atomic(const char *path, const void *data, size_t len) {
    char tmp[1500];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    int ok = (write(fd, data, len) == (ssize_t)len);
    if (close(fd) != 0) ok = 0;
    if (!ok) { unlink(tmp); return -1; }
    return rename(tmp, path);
}

/* ---------- Alpine runtime: RUNNER_TMP, Now Playing, Gaming Extras ---------- */

/* The runner writes its scratch beside the frames: RUNNER_TMP. The host owns
 * it (one per host process, or $XDG_RUNTIME_DIR/vpod) so gx.cmd, gx.state and
 * nowplaying never touch the runner's Android default. */
static void runtime_dir_ensure(HostState *h) {
    if (!h->runtime_dir[0]) {
        const char *xrd = getenv("XDG_RUNTIME_DIR");
        if (xrd && *xrd)
            snprintf(h->runtime_dir, sizeof h->runtime_dir, "%s/vpod/", xrd);
        else
            snprintf(h->runtime_dir, sizeof h->runtime_dir, "/tmp/vpod-%ld/", (long)getuid());
    }
    mkdir_p_simple(h->runtime_dir);
}

/* Gaming Extras commands: one line per file, written to gx.cmd through the
 * runner's atomic .tmp -> gx.cmd rename (docs/GAMING-EXTRAS.md). */
static int gx_send(HostState *h, const char *verb, const char *arg) {
    if (!h->runtime_dir[0]) return -1;
    char path[1300], line[256];
    snprintf(path, sizeof path, "%sgx.cmd", h->runtime_dir);
    h->gx_seq_n++;
    if (arg && *arg) snprintf(line, sizeof line, "%d %s %s\n", h->gx_seq_n, verb, arg);
    else snprintf(line, sizeof line, "%d %s\n", h->gx_seq_n, verb);
    return write_file_atomic(path, line);
}

/* gx.state mirror: enabled, paused, seq, last, game, rewind_frames, slots. */
static void gx_state_read(HostState *h) {
    char path[1300], buf[4096];
    if (!h->runtime_dir[0]) return;
    snprintf(path, sizeof path, "%sgx.state", h->runtime_dir);
    if (read_small_text(path, buf, sizeof buf) <= 0) return;
    for (char *p = buf; p && *p; ) {
        char *nl = strchr(p, '\n');
        if (nl) { *nl = 0; if (nl > p && nl[-1] == '\r') nl[-1] = 0; }
        char *eq = strchr(p, '=');
        if (eq) {
            *eq = 0;
            const char *k = p, *v = eq + 1;
            if (strcmp(k, "enabled") == 0) h->gx_enabled = atoi(v);
            else if (strcmp(k, "paused") == 0) h->gx_paused = atoi(v);
            else if (strcmp(k, "rewind_frames") == 0) h->gx_rewind_frames = atoi(v);
            else if (strcmp(k, "last") == 0) snprintf(h->gx_last, sizeof h->gx_last, "%s", v);
            else if (strcmp(k, "slots") == 0) snprintf(h->gx_slots, sizeof h->gx_slots, "%s", v);
        }
        p = nl ? nl + 1 : NULL;
    }
}

/* Now Playing: the runner writes $RUNNER_TMP/nowplaying (line 1 path, line 2
 * serial) and sends FRAMEOUT_EVENT_TRACK/PLAYSTATE. Show the track's name. */
static void nowplaying_read(HostState *h) {
    char path[1300], buf[1024];
    if (!h->runtime_dir[0]) { h->now_track[0] = 0; return; }
    snprintf(path, sizeof path, "%snowplaying", h->runtime_dir);
    if (read_small_text(path, buf, sizeof buf) <= 0) { h->now_track[0] = 0; return; }
    char *nl = strchr(buf, '\n');
    if (nl) *nl = 0;
    const char *base = strrchr(buf, '/');
    base = base ? base + 1 : buf;
    snprintf(h->now_track, sizeof h->now_track, "%s", base);
    char *dot = strrchr(h->now_track, '.');
    if (dot && dot != h->now_track) *dot = 0;
    if (strcmp(h->now_track, "(none)") == 0) h->now_track[0] = 0;
}

/* One-line Now Playing summary shared by the status dock and --now-playing. */
static void nowplaying_summary(const HostState *h, char *out, size_t cap) {
    if (!h->now_track[0]) { out[0] = 0; return; }
    snprintf(out, cap, "%s  %s", h->now_playing ? "PLAYING" : "PAUSED", h->now_track);
}

/* Read /sys/class/power_supply (VPOD_HOST_POWER_DIR overrides it for tests):
 * the BAT* battery with a capacity (fallback: any Battery supply, never a
 * peripheral's battery while BAT* exists) and the online state of any AC
 * supply. */
static void host_power_read(HostPower *p) {
    const char *dir = getenv("VPOD_HOST_POWER_DIR");
    if (!dir || !*dir) dir = "/sys/class/power_supply";
    HostPower fallback;
    int have_fallback = 0;
    memset(p, 0, sizeof *p);
    memset(&fallback, 0, sizeof fallback);
    p->percent = 100;
    snprintf(p->status, sizeof p->status, "Discharging");
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char path[1200], val[64], type[32] = "";
        snprintf(path, sizeof path, "%s/%s/type", dir, e->d_name);
        read_small_text(path, type, sizeof type);
        int is_bat = strcasecmp(type, "Battery") == 0 || strncasecmp(e->d_name, "BAT", 3) == 0;
        if (is_bat) {
            int named_bat = strncasecmp(e->d_name, "BAT", 3) == 0;
            if (named_bat ? p->present : (p->present || have_fallback)) continue;
            if (!named_bat) {
                /* A peripheral's battery (mouse, gamepad) is not the host's. */
                char scope[32] = "";
                snprintf(path, sizeof path, "%s/%s/scope", dir, e->d_name);
                if (read_small_text(path, scope, sizeof scope) > 0 &&
                    strcasecmp(scope, "Device") == 0)
                    continue;
            }
            snprintf(path, sizeof path, "%s/%s/capacity", dir, e->d_name);
            if (read_small_text(path, val, sizeof val) <= 0) continue;
            char *end = NULL;
            long pct = strtol(val, &end, 10);
            if (end == val || pct < 0 || pct > 100) continue;
            HostPower *dst = named_bat ? p : &fallback;
            dst->present = 1;
            dst->percent = (int)pct;
            snprintf(path, sizeof path, "%s/%s/status", dir, e->d_name);
            if (read_small_text(path, val, sizeof val) > 0)
                snprintf(dst->status, sizeof dst->status, "%.15s", val);
            if (!named_bat) have_fallback = 1;
        } else {
            snprintf(path, sizeof path, "%s/%s/online", dir, e->d_name);
            if (read_small_text(path, val, sizeof val) > 0 && atoi(val) != 0)
                p->external = 1;
        }
    }
    closedir(d);
    if (!p->present && have_fallback) {
        p->present = 1;
        p->percent = fallback.percent;
        snprintf(p->status, sizeof p->status, "%s", fallback.status);
    }
    if (!p->present) {
        p->percent = 100;
        p->external = 0;
        snprintf(p->status, sizeof p->status, "Discharging");
        return;
    }
    if (!strcasecmp(p->status, "Charging")) { p->charging = 1; p->external = 1; }
    else if (!strcasecmp(p->status, "Full")) { p->full = 1; p->external = 1; }
    else if (!strcasecmp(p->status, "Not charging")) p->external = 1;
    if (!p->external) {
        p->charging = 0;
        p->full = 0;
        snprintf(p->status, sizeof p->status, "Discharging");
    } else if (p->charging) {
        snprintf(p->status, sizeof p->status, "Charging");
    } else if (p->full) {
        snprintf(p->status, sizeof p->status, "Full");
    } else {
        snprintf(p->status, sizeof p->status, "Not charging");
    }
}

static void resolve_settings_path(HostState *h) {
    const char *env = getenv("VPOD_SETTINGS_FILE");
    if (env && *env) { snprintf(h->settings_path, sizeof h->settings_path, "%s", env); return; }
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    if (xdg && *xdg) snprintf(h->settings_path, sizeof h->settings_path, "%s/vpod/settings.conf", xdg);
    else snprintf(h->settings_path, sizeof h->settings_path, "%s/.config/vpod/settings.conf",
                  (home && *home) ? home : ".");
}

static int settings_get_bool(const char *path, const char *key, int def) {
    FILE *f = fopen(path, "r");
    if (!f) return def;
    char line[256];
    size_t kl = strlen(key);
    int val = def;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, key, kl) == 0 && line[kl] == '=') {
            const char *v = line + kl + 1;
            while (*v == ' ' || *v == '\t') v++;
            if (*v == '0' || *v == 'f' || *v == 'F' || *v == 'n' || *v == 'N') val = 0;
            else if (*v == '1' || *v == 't' || *v == 'T' || *v == 'y' || *v == 'Y') val = 1;
        }
    }
    fclose(f);
    return val;
}

static int settings_set_bool(const char *path, const char *key, int val) {
    char dir[1024], tmp[1300];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = 0; mkdir_p_simple(dir); }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *out = fopen(tmp, "w");
    if (!out) return -1;
    FILE *in = fopen(path, "r");
    size_t kl = strlen(key);
    char line[512];
    if (in) {
        while (fgets(line, sizeof line, in)) {
            if (strncmp(line, key, kl) == 0 && line[kl] == '=') continue;
            fputs(line, out);
        }
        fclose(in);
    }
    fprintf(out, "%s=%d\n", key, val ? 1 : 0);
    int ok = (fclose(out) == 0);
    if (!ok) { unlink(tmp); return -1; }
    return rename(tmp, path);
}

static int settings_get_str(const char *path, const char *key, char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[1200];
    size_t kl = strlen(key);
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, key, kl) == 0 && line[kl] == '=') {
            const char *v = line + kl + 1;
            while (*v == ' ' || *v == '\t') v++;
            size_t n = strlen(v);
            while (n && (v[n - 1] == '\n' || v[n - 1] == '\r')) n--;
            if (n >= cap) n = cap - 1;
            memcpy(out, v, n);
            out[n] = '\0';
            found = 1;
        }
    }
    fclose(f);
    return found ? 0 : -1;
}

static int settings_set_str(const char *path, const char *key, const char *val) {
    char dir[1024], tmp[1300];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = 0; mkdir_p_simple(dir); }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *out = fopen(tmp, "w");
    if (!out) return -1;
    FILE *in = fopen(path, "r");
    size_t kl = strlen(key);
    char line[512];
    if (in) {
        while (fgets(line, sizeof line, in)) {
            if (strncmp(line, key, kl) == 0 && line[kl] == '=') continue;
            fputs(line, out);
        }
        fclose(in);
    }
    fprintf(out, "%s=%s\n", key, val ? val : "");
    int ok = (fclose(out) == 0);
    if (!ok) { unlink(tmp); return -1; }
    return rename(tmp, path);
}

/* ---------- Unified storage location (.vpod-store contract) ----------
 *
 * The user picks a drive (a microSD card included, whatever filesystem the
 * host mounts it as) or a folder on it. The chosen folder itself is the
 * iPod drive; vPod keeps its metadata in <location>/.vpod-store behind the
 * vpod-owned marker. Older <location>/.vpod-store/drive installs keep their
 * nested drive. A fresh start is never automatic; erasing stays a
 * clearly-asked choice in setup (Iridium), never a host side effect here.
 * See comms/20261230T1216Z-grok-storage-choice-contract.md. */

/* Claim (or reuse) the store at `location`; the drive path goes in `drive`.
 * Never writes outside .vpod-store. Returns 0, or -1 and explains on stderr
 * when the location is unusable (unowned .vpod-store, link, not a folder). */
static int storage_claim(const char *location, char *drive, size_t cap) {
    if (store_claim(location, drive, cap) == 0) return 0;
    char why[256] = "";
    if (errno == EEXIST) snprintf(why, sizeof why, "holds a .vpod-store that vPod did not create (refusing to touch it)");
    else if (errno == ENOTDIR) snprintf(why, sizeof why, "is not a folder");
    else snprintf(why, sizeof why, "%s", strerror(errno));
    fprintf(stderr, "vpod-host: storage: %s %s; keeping the app-owned drive\n", location, why);
    return -1;
}

/* Short row label for a storage location: "VPOD FOLDER" for the app-owned
 * default, "SD CARD" for the card mount, else the folder's name. */
static void storage_label(const char *location, char *buf, size_t cap) {
    if (!location || !*location) { snprintf(buf, cap, "VPOD FOLDER"); return; }
    if (!strcmp(location, "/media/sd")) { snprintf(buf, cap, "SD CARD"); return; }
    char base[STORE_PATH];
    snprintf(base, sizeof base, "%s", location);
    size_t n = strlen(base);
    while (n > 1 && base[n - 1] == '/') base[--n] = '\0';
    const char *slash = strrchr(base, '/');
    snprintf(buf, cap, "%s", slash ? slash + 1 : base);
}

/* One candidate storage mount the user could switch to. */
struct storage_choice {
    char path[1024];
    char label[40];
};

/* 1 when `path` can take a store: a real writable folder with no
 * .vpod-store, or one vPod made. */
static int storage_takeable(const char *path) {
    struct stat st;
    if (store_lstat(path, &st) != 0 || !S_ISDIR(st.st_mode)) return 0;
    if (access(path, W_OK) != 0) return 0;
    char store[STORE_PATH];
    if (store_join(store, sizeof store, path, STORE_DIR) != 0) return 0;
    struct stat ss;
    if (store_lstat(store, &ss) == 0 && !store_owned(store)) return 0;
    return 1;
}

/* Add one candidate if new. */
static void storage_add(struct storage_choice *out, int *count, int max,
                        const char *path, const char *label) {
    if (*count >= max) return;
    for (int i = 0; i < *count; i++)
        if (!strcmp(out[i].path, path)) return;
    snprintf(out[*count].path, sizeof out[0].path, "%s", path);
    snprintf(out[*count].label, sizeof out[0].label, "%.36s", label);
    (*count)++;
}

/* Find mounted storage the user could pick: the card mount (/media/sd)
 * first, then user-mounted volumes under /media and /run/media/<user>. Only
 * real, writable folders; a folder whose .vpod-store is not vPod's is
 * skipped, so the menu never offers a choice that claim would refuse.
 * Returns the count found, at most `max`. */
static int storage_scan_mounts(struct storage_choice *out, int max) {
    int count = 0;
    const char *user = getenv("USER");
    if (storage_takeable("/media/sd"))
        storage_add(out, &count, max, "/media/sd", "SD CARD");

    const char *roots[2] = { "/media", NULL };
    char user_root[STORE_PATH];
    if (user && *user) {
        snprintf(user_root, sizeof user_root, "/run/media/%s", user);
        roots[1] = user_root;
    }
    for (int r = 0; r < 2 && count < max; r++) {
        if (!roots[r]) continue;
        DIR *d = opendir(roots[r]);
        if (!d) continue;
        struct dirent *e;
        char path[STORE_PATH];
        while ((e = readdir(d)) && count < max) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            if (snprintf(path, sizeof path, "%s/%s", roots[r], e->d_name) >= (int)sizeof path) continue;
            struct stat st;
            if (store_lstat(path, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
            /* /run/media/<user>/<volume>: the user level holds volumes. */
            if (r == 1) {
                DIR *d2 = opendir(path);
                if (!d2) continue;
                struct dirent *e2;
                char sub[STORE_PATH];
                while ((e2 = readdir(d2)) && count < max) {
                    if (!strcmp(e2->d_name, ".") || !strcmp(e2->d_name, "..")) continue;
                    if (snprintf(sub, sizeof sub, "%s/%s", path, e2->d_name) >= (int)sizeof sub) continue;
                    if (!storage_takeable(sub)) continue;
                    storage_add(out, &count, max, sub, e2->d_name);
                }
                closedir(d2);
                continue;
            }
            if (!storage_takeable(path)) continue;
            storage_add(out, &count, max, path, e->d_name);
        }
        closedir(d);
    }
    return count;
}

/* Every choice the STORAGE row can cycle to: the app-owned default first,
 * then the mounts found. (The desktop host adds a folder picker; this ARMv7
 * build keeps to mounts and the VPOD_DRIVE_LOCATION override.) */
static int storage_choices(const HostState *h, struct storage_choice *out, int max) {
    int count = 0;
    out[count].path[0] = '\0';
    snprintf(out[count].label, sizeof out[0].label, "VPOD FOLDER");
    count++;
    count += storage_scan_mounts(out + count, max - count);
    (void)h;
    return count;
}

/* Persist a storage choice and restart the runner so the guest mounts the
 * chosen drive. `path` is "" for the app-owned default, or a location that
 * store_claim can take. */
static void storage_select(HostState *h, const char *path, int restart_runner) {
    snprintf(h->storage_location, sizeof h->storage_location, "%s", path ? path : "");
    settings_set_str(h->settings_path, "storage_location", h->storage_location);
    if (restart_runner) start_runner(h);
}

/* Activate the STORAGE row: move to the next choice and apply it. */
static void cycle_storage(HostState *h, int restart_runner) {
    struct storage_choice choices[8];
    int n = storage_choices(h, choices, 8);
    if (n <= 0) return;
    int cur = 0;
    for (int i = 1; i < n; i++)
        if (!strcmp(choices[i].path, h->storage_location)) cur = i;
    storage_select(h, choices[(cur + 1) % n].path, restart_runner);
}

static void resolve_power_paths(HostState *h) {
    char base[1024];
    if (h->data_dir && *h->data_dir) {
        snprintf(base, sizeof base, "%s", h->data_dir);
    } else {
        const char *xdg = getenv("XDG_DATA_HOME");
        const char *home = getenv("HOME");
        if (xdg && *xdg) snprintf(base, sizeof base, "%s/vpod", xdg);
        else snprintf(base, sizeof base, "%s/.local/share/vpod", (home && *home) ? home : ".");
    }
    snprintf(h->power_json_path, sizeof h->power_json_path, "%s/power/power.json", base);
    snprintf(h->power_supply_dir, sizeof h->power_supply_dir, "%s/power/power_supply", base);
}

static void host_power_publish(HostState *h) {
    HostPower p;
    char acdir[1400], acpath[1420], json[512];
    /* Desktop hosts have no USB passthrough: keep the runner's USB cable
     * switch off so charging comes from external_power alone. */
    snprintf(acdir, sizeof acdir, "%s/AC", h->power_supply_dir);
    mkdir_p_simple(acdir);
    snprintf(acpath, sizeof acpath, "%s/online", acdir);
    write_file_atomic(acpath, "0\n");
    if (!h->battery_passthrough) {
        write_file_atomic(h->power_json_path, "{\"battery\":{\"enabled\":false}}\n");
        return;
    }
    host_power_read(&p);
    if (!p.present) {
        write_file_atomic(h->power_json_path, "{\"battery\":{\"has_battery\":false}}\n");
        return;
    }
    snprintf(json, sizeof json,
             "{\"battery\":{\"has_battery\":true,\"external_power\":%s,\"charging\":%s,"
             "\"percent\":%d,\"status\":\"%s\",\"full_latched\":%s}}\n",
             p.external ? "true" : "false", p.charging ? "true" : "false",
             p.percent, p.status, p.full ? "true" : "false");
    write_file_atomic(h->power_json_path, json);
}

static void init_state(HostState *h) {
    memset(h, 0, sizeof *h);
    pthread_mutex_init(&h->fb_lock, NULL);
    pthread_mutex_init(&h->audio_lock, NULL);
    /* Absent hardware (FM radio, raw USB gadget) stays inactive on desktop */
    h->caps = VPOD_CAP_DISPLAY | VPOD_CAP_TOUCH_WHEEL | VPOD_CAP_KEYBOARD |
              VPOD_CAP_AUDIO_OUT | VPOD_CAP_STORAGE | VPOD_CAP_CHARGING;
    h->clicker_on = 1;
    h->gm_bytes_done = -1;
    h->gm_bytes_total = -1;
    h->gm_eta = -1;
    h->store_build = is_store_build();
    h->system = h->store_build ? SYS_ROCKBOX : SYS_REPRISE;
    {
        const char *play_env = getenv("VPOD_PLAY");
        if (play_env && *play_env && !(play_env[0] == '0' || play_env[0] == 'f' ||
                                       play_env[0] == 'F' || play_env[0] == 'n' ||
                                       play_env[0] == 'N'))
            h->play_mode = 1;
    }
    h->accurate_mode = 0;
    h->audio_rate_hz = 44100;
    h->audio_gain = 1.0f;
    h->backlight_level = 32;
    h->key_fd = -1;
    h->audio_fd = -1;

    h->toolbar_rect = (VRect){ 10, 8, WIN_W - 20, 40 };
    h->btn_hold    = (VRect){ 18, 13, 104, 30 };
    h->btn_sys     = (VRect){ 130, 13, 108, 30 };
    h->btn_mode    = (VRect){ 246, 13, 156, 30 };
    h->btn_close   = (VRect){ 410, 13, 32, 30 };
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
    if (!h->runner_bin || !*h->runner_bin) h->runner_bin = "vpod-runner";
    if (!h->youtube_ctl || !*h->youtube_ctl) h->youtube_ctl = "iridium-youtube-ctl";
    if (!h->catalog_tool || !*h->catalog_tool) h->catalog_tool = "vpod-install-ctl";

    h->theme_dark = detect_alpine_dark();
    h->theme_target = h->theme_dark;
    h->theme_mix = h->theme_dark ? 1.0f : 0.0f;
    palette_mix(&h->pal, h->theme_dark, h->theme_mix);

    resolve_settings_path(h);
    resolve_power_paths(h);
    const char *bp = getenv("VPOD_BATTERY_PASSTHROUGH");
    if (bp && *bp)
        h->battery_passthrough = !(bp[0] == '0' || bp[0] == 'f' || bp[0] == 'F' ||
                                   bp[0] == 'n' || bp[0] == 'N');
    else
        h->battery_passthrough = settings_get_bool(h->settings_path, "battery_passthrough", 1);
    /* The RepriseOS toggle: iPod Classic boots RepriseOS (default) or the
     * stock firmware. VPOD_REPRISEOS overrides the saved setting. */
    const char *rp = getenv("VPOD_REPRISEOS");
    if (rp && *rp)
        h->repriseos = !(rp[0] == '0' || rp[0] == 'f' || rp[0] == 'F' ||
                         rp[0] == 'n' || rp[0] == 'N');
    else
        h->repriseos = settings_get_bool(h->settings_path, "repriseos", 1);
    /* Storage choice: VPOD_DRIVE_LOCATION (explicit) then the saved one. */
    const char *loc = getenv("VPOD_DRIVE_LOCATION");
    if (loc && *loc)
        snprintf(h->storage_location, sizeof h->storage_location, "%s", loc);
    else
        settings_get_str(h->settings_path, "storage_location", h->storage_location,
                         sizeof h->storage_location);
    /* Gaming Extras: ON by default in vPod Play, OFF in regular vPod until the
     * person enables it. The setting persists; VPOD_GAMING_EXTRAS overrides. */
    {
        const char *ge = getenv("VPOD_GAMING_EXTRAS");
        if (ge && *ge)
            h->gaming_extras = !(ge[0] == '0' || ge[0] == 'f' || ge[0] == 'F' ||
                                 ge[0] == 'n' || ge[0] == 'N');
        else
            h->gaming_extras = settings_get_bool(h->settings_path, "gaming_extras",
                                                 h->play_mode ? 1 : 0);
    }
    /* RUNNER_TMP: the runner's scratch (gx.cmd, gx.state, nowplaying). */
    {
        const char *rt = getenv("RUNNER_TMP");
        if (rt && *rt) {
            snprintf(h->runtime_dir, sizeof h->runtime_dir, "%s", rt);
            size_t n = strlen(h->runtime_dir);
            if (n + 1 < sizeof h->runtime_dir && h->runtime_dir[n - 1] != '/')
                strncat(h->runtime_dir, "/", sizeof h->runtime_dir - n - 1);
        }
    }
}

/* Resolve the drive folder. The default is app-owned
 * ($XDG_DATA_HOME/vpod/drive) because the live folder drive can rewrite host
 * files; point VPOD_FOLDER at another folder only when the guest may change
 * it. Explicit image disks keep the legacy fallback. */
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
    /* The user's storage choice comes before the app-owned default: the
     * chosen folder is the drive and metadata stays in .vpod-store (legacy
     * nested drives keep working). When the location cannot be claimed (card
     * absent, unowned store) the app-owned default below stays. */
    h->storage_claim_failed = 0; /* re-judged every boot: a card back in its slot claims again */
    if (!folder && h->storage_location[0]) {
        static char store_drive[STORE_PATH];
        if (storage_claim(h->storage_location, store_drive, sizeof store_drive) == 0)
            folder = store_drive;
        else
            h->storage_claim_failed = 1;
    }
    if (!folder || !*folder) {
        const char *xdg = getenv("XDG_DATA_HOME");
        const char *home = getenv("HOME");
        static char def[1024];
        if (h->data_dir && *h->data_dir)
            snprintf(def, sizeof def, "%s/drive", h->data_dir);
        else if (xdg && *xdg)
            snprintf(def, sizeof def, "%s/vpod/drive", xdg);
        else if (home && *home)
            snprintf(def, sizeof def, "%s/.local/share/vpod/drive", home);
        else
            snprintf(def, sizeof def, "vPodDrive");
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

static void draw_peak(uint32_t *buf, int cx, int base_y, int half_w, int height, uint32_t color) {
    for (int row = 0; row < height; row++) {
        int span = (row * half_w) / height;
        int y = base_y - row;
        for (int x = cx - span; x <= cx + span; x++)
            if (x >= 0 && x < WIN_W && y >= 0 && y < WIN_H) buf[y * WIN_W + x] = color;
    }
}

/* Alpine's three-peak mark: one large peak between two smaller shoulders. */
static void draw_alpine_mark(uint32_t *buf, int cx, int base_y, int size, uint32_t back, uint32_t front) {
    int hw = size / 2;
    draw_peak(buf, cx - hw, base_y, (hw * 2) / 3 + 1, (size * 3) / 4, back);
    draw_peak(buf, cx + hw, base_y, (hw * 2) / 3 + 1, (size * 3) / 4, back);
    draw_peak(buf, cx, base_y, (hw * 2) / 3 + 1, size, front);
}

/* Small state pill drawn from the right edge: HOLD, GAME, PAUSE. */
static void draw_dock_badge(uint32_t *buf, int right_x, int y, const char *text, int on,
                            const Palette *p) {
    int w = text_width(text, 1) + 12;
    VRect r = { right_x - w, y, w, 13 };
    fill_round_rect(buf, r, 6, on ? p->c[P_ACCENT] : p->c[P_PILL_BOT], p->c[P_PILL_EDGE]);
    draw_text(buf, text, r.x + 6, r.y + 3, 1, on ? argb(255, 255, 255, 255) : p->c[P_TEXT_DIM], 0);
}

/* Alpine status dock under the guest panel: Now Playing or the system line,
 * with HOLD / GAME / PAUSE state pills on the right. */
static void render_alpine_dock(HostState *h, const Palette *p) {
    VRect d = { h->screen_rect.x + 12, h->screen_rect.y + PANEL_H + 10,
                PANEL_W - 24, 46 };
    fill_round_rect_grad(h->canvas, d, 14, p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], p->c[P_GLASS_EDGE]);
    char np[200], line[200];
    nowplaying_summary(h, np, sizeof np);
    const char *caption = h->now_track[0] ? "NOW PLAYING" : "vPOD ON ALPINE";
    draw_text(h->canvas, caption, d.x + 12, d.y + 8, 1, p->c[P_TEXT_DIM], 0);
    if (np[0]) snprintf(line, sizeof line, "%s", np);
    else snprintf(line, sizeof line, "%s  %s", SYS_NAMES[h->system],
                  h->accurate_mode ? "ACCURATE" : "PERFORMANCE");
    draw_text(h->canvas, line, d.x + 12, d.y + 24, 1, p->c[P_TEXT], d.w - 120);

    int bx = d.x + d.w - 10;
    draw_dock_badge(h->canvas, bx, d.y + 6, h->hold_on ? "HOLD ON" : "HOLD", h->hold_on, p);
    bx -= text_width(h->hold_on ? "HOLD ON" : "HOLD", 1) + 18;
    draw_dock_badge(h->canvas, bx, d.y + 6, h->gaming_extras ? "GAMING" : "GAMING OFF", h->gaming_extras, p);
    if (h->gx_paused) {
        bx -= text_width(h->gaming_extras ? "GAMING" : "GAMING OFF", 1) + 18;
        draw_dock_badge(h->canvas, bx, d.y + 6, "PAUSED", 1, p);
    }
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

    {
        static const char *const SHORT[SYS_COUNT] = {
            "CLASSIC", "OSOS", "ROCKBOX", "PODBOX", "ROCKPOD"
        };
        draw_text(h->canvas, SHORT[h->system], h->btn_sys.x, h->btn_sys.y + 8,
                  2, p->c[P_PILL_TEXT], h->btn_sys.w);
    }
    draw_text(h->canvas, h->accurate_mode ? "ACCURATE" : "PERFORMANCE",
              h->btn_mode.x, h->btn_mode.y + 8, 2, p->c[P_PILL_TEXT], h->btn_mode.w);
    draw_text(h->canvas, "X", h->btn_close.x, h->btn_close.y + 8,
              2, p->c[P_PILL_TEXT], h->btn_close.w);

    /* Hold switch stays on the left of the toolbar, in both themes. */
    {
        VRect hr = h->btn_hold;
        draw_text(h->canvas, "HOLD", hr.x + 8, hr.y + 8, 2, p->c[P_TEXT], 0);
        VRect track = { hr.x + 64, hr.y + 7, 28, 16 };
        uint32_t track_fill = h->hold_on ? p->c[P_HOLD_ON] : p->c[P_HOLD_OFF];
        fill_round_rect(h->canvas, track, 8, track_fill, p->c[P_HOLD_EDGE]);
        int knob_x = h->hold_on ? track.x + track.w - 8 : track.x + 8;
        fill_circle(h->canvas, knob_x, track.y + 8, 6,
                    p->c[P_HOLD_KNOB], p->c[P_HOLD_EDGE]);
    }

    /* Anodized iPod Classic body using the Alpine Ice / Alpine Night material */
    fill_round_rect_grad(h->canvas, h->body_rect, 46,
                         p->c[P_BODY_TOP], p->c[P_BODY_BOT], p->c[P_BODY_EDGE]);
    VRect inner = { h->body_rect.x + 3, h->body_rect.y + 3,
                    h->body_rect.w - 6, h->body_rect.h - 6 };
    fill_round_rect_grad(h->canvas, inner, 43,
                         p->c[P_BODY_TOP], p->c[P_BODY_BOT], p->c[P_BODY_EDGE]);

    /* Alpine accent pinstripe along the body's top edge. */
    for (int x = h->body_rect.x + 40; x < h->body_rect.x + h->body_rect.w - 40; x++)
        for (int y = h->body_rect.y + 4; y < h->body_rect.y + 6; y++)
            if (x >= 0 && x < WIN_W && y >= 0 && y < WIN_H)
                h->canvas[y * WIN_W + x] = p->c[P_ACCENT];

    /* The Alpine wordmark: three peaks + ALPINE on the body's top band. */
    {
        VRect mark = { h->body_rect.x + (h->body_rect.w - 118) / 2,
                       h->body_rect.y + 10, 118, 24 };
        fill_round_rect_grad(h->canvas, mark, 12,
                             p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], p->c[P_ACCENT]);
        draw_alpine_mark(h->canvas, mark.x + 22, mark.y + 18, 16, p->c[P_ACCENT], p->c[P_TEXT]);
        draw_text(h->canvas, "ALPINE", mark.x + 42, mark.y + 9, 2, p->c[P_TEXT], 0);
    }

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

    render_alpine_dock(h, p);

    if (play_shelf_shown(h)) {
        play_render_shelf(h, p);
        if (h->play_cat_open) play_render_catalog(h, p);
    }

    /* Right-click Quick Menu overlay rendered inside the display frame */
    if (h->quick_menu_open) {
        VRect card = quick_menu_rect(h);
        fill_round_rect_grad(h->canvas, card, 10,
                             p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], p->c[P_ACCENT]);
        draw_text(h->canvas, h->store_build ? "ROCKBOX QUICK MENU" : "ALPINE QUICK MENU",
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

/* Run the host catalog tool (vpod-install-ctl) with up to two arguments,
 * against the folder drive and the data folder, like the Linux/Mac hosts. */
static void gm_progress_read(HostState *h) {
    if (!h->gm_progress_path[0]) return;
    FILE *f = fopen(h->gm_progress_path, "r");
    if (!f) return;
    char buf[200] = "";
    if (fgets(buf, sizeof buf, f)) {
        int pct = -1, eta = -1;
        long done = -1, total = -1;
        char phase[48] = "";
        int n = sscanf(buf, "%d\t%47[^\t\n]\t%ld\t%ld\t%d",
                       &pct, phase, &done, &total, &eta);
        if (n >= 1 && pct >= 0 && pct <= 100) {
            h->gm_percent = pct;
            if (phase[0]) snprintf(h->gm_phase, sizeof h->gm_phase, "%s", phase);
            h->gm_bytes_done = (n >= 3) ? done : -1;
            h->gm_bytes_total = (n >= 4) ? total : -1;
            h->gm_eta = (n >= 5) ? eta : -1;
        }
    }
    fclose(f);
}

static void gm_bytes_line(const HostState *h, char *out, size_t cap) {
    out[0] = '\0';
    if (h->gm_bytes_total >= 0 && h->gm_bytes_done >= 0) {
        snprintf(out, cap, "%.1f of %.1f MB", h->gm_bytes_done / 1048576.0,
                 h->gm_bytes_total / 1048576.0);
    } else if (h->gm_bytes_done >= 0) {
        snprintf(out, cap, "%.1f MB", h->gm_bytes_done / 1048576.0);
    }
}

static void gm_eta_line(const HostState *h, char *out, size_t cap) {
    out[0] = '\0';
    if (h->gm_eta >= 0)
        snprintf(out, cap, "%d:%02d remaining", h->gm_eta / 60, h->gm_eta % 60);
}

static int gm_tool2(const char *tool, const char *verb, const char *a1, const char *a2,
                    char *out, size_t cap) {
    const char *folder = (g_host.folder_path && *g_host.folder_path)
        ? g_host.folder_path : getenv("VPOD_FOLDER");
    if (folder && *folder) setenv("VPOD_DISK", folder, 1);
    if (!getenv("VPOD_DATA_DIR") || !*getenv("VPOD_DATA_DIR")) {
        const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
        char buf[1024];
        if (xdg && *xdg) snprintf(buf, sizeof buf, "%s/vpod", xdg);
        else if (home && *home) snprintf(buf, sizeof buf, "%s/.local/share/vpod", home);
        else buf[0] = 0;
        if (buf[0]) setenv("VPOD_DATA_DIR", buf, 1);
    }
    if (g_host.gm_progress_path[0]) setenv("VPOD_PROGRESS_FILE", g_host.gm_progress_path, 1);
    if (g_host.store_build) setenv("VPOD_STORE_BUILD", "1", 1);
    if (!tool || !verb || !out || cap == 0) return -1;
    out[0] = '\0';
    char cmd[1800];
    if (a2 && *a2) snprintf(cmd, sizeof cmd, "\"%s\" %s \"%s\" \"%s\" 2>&1", tool, verb, a1, a2);
    else if (a1 && *a1) snprintf(cmd, sizeof cmd, "\"%s\" %s \"%s\" 2>&1", tool, verb, a1);
    else snprintf(cmd, sizeof cmd, "\"%s\" %s 2>&1", tool, verb);
    FILE *fp = popen(cmd, "r");
    if (!fp) return -1;
    /* Read line by line so a download's progress lines drive the shelf and the
     * Add More status ("DOWNLOADING <id> 42%"); every other line is kept in
     * out for the callers' own result parsing. */
    size_t used = 0;
    char line[2048];
    while (fgets(line, sizeof line, fp)) {
        if (strncmp(line, "progress\t", 9) == 0) {
            char *lbl = line + 9;
            char *tab = strchr(lbl, '\t');
            if (tab) {
                *tab = 0;
                int pct = atoi(tab + 1);
                if (pct < 0) pct = 0;
                if (pct > 99) pct = 99;
                snprintf(g_host.play_cat_status, sizeof g_host.play_cat_status,
                         "DOWNLOADING %.30s %d%%", lbl, pct);
                snprintf(g_host.play_status, sizeof g_host.play_status,
                         "DOWNLOADING %.30s %d%%", lbl, pct);
            }
            continue;
        }
        size_t len = strlen(line);
        if (used + len < cap) {
            memcpy(out + used, line, len);
            used += len;
            out[used] = '\0';
        }
    }
    if (used == 0) out[0] = '\0';
    int st = pclose(fp);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

/* ---------- Host files: runner, body, firmware, seed, extensions ---------- */

/* Synthetic FireWire GUID. The Classic ignores an iTunesDB that is not signed
 * for the GUID its firmware reads, so the runner and the import tool share it. */
#define VPOD_HOST_GUID_DEFAULT "000A270012345678"

static const char *host_guid(void) {
    const char *g = getenv("PODIUM_GUID");
    if (g && strlen(g) == 16 && strspn(g, "0123456789abcdefABCDEF") == 16) return g;
    return VPOD_HOST_GUID_DEFAULT;
}

static int exe_dir(char *out, size_t cap) {
    char buf[1024];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return 0;
    buf[n] = 0;
    char *slash = strrchr(buf, '/');
    if (!slash) return 0;
    *slash = 0;
    snprintf(out, cap, "%s", buf);
    return 1;
}

static const char *resolve_runner(char *out, size_t cap) {
    const char *env = getenv("VPOD_RUNNER");
    if (env && *env) { snprintf(out, cap, "%s", env); return out; }
    char exe[512], cand[1024];
    if (exe_dir(exe, sizeof exe)) {
        snprintf(cand, sizeof cand, "%s/vpod-runner", exe);
        if (access(cand, X_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    }
    if (access("/usr/lib/vpod/runner", X_OK) == 0) {
        snprintf(out, cap, "/usr/lib/vpod/runner");
        return out;
    }
    snprintf(out, cap, "vpod-runner");
    return out;
}

static const char *resolve_body(const HostState *h, char *out, size_t cap) {
    /* The RepriseOS toggle swaps the iPod Classic body: RepriseOS on, the
     * stock firmware off. Forks always boot their own body. */
    const char *file = (h->system == SYS_REPRISE && !h->repriseos) ? "osos.bin"
                                                                   : SYS_FILES[h->system];
    const char *env = getenv("VPOD_BODY");
    if (h->system == SYS_REPRISE && env && *env) { snprintf(out, cap, "%s", env); return out; }
    char cand[1200], exe[512];
    if (h->data_dir && *h->data_dir) {
        snprintf(cand, sizeof cand, "%s/%s", h->data_dir, file);
        if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    }
    if (exe_dir(exe, sizeof exe)) {
        snprintf(cand, sizeof cand, "%s/%s", exe, file);
        if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
        snprintf(cand, sizeof cand, "%s/../../firmware/guest/classic-2.0.5/%s", exe, file);
        if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    }
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    if (xdg && *xdg) snprintf(cand, sizeof cand, "%s/vpod/%s", xdg, file);
    else snprintf(cand, sizeof cand, "%s/.local/share/vpod/%s", (home && *home) ? home : ".", file);
    if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    snprintf(cand, sizeof cand, "/usr/share/vpod/%s", file);
    if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    snprintf(out, cap, "%s", file);
    return out;
}

/* The firmware partition (Firmware-38.9.0.5 of the IPSW) carries the Classic
 * fonts and resources RepriseOS needs. It is not shipped with vPod; a host
 * points at a copy with VPOD_FIRMWARE. Without it the guest boots without
 * fonts. */
static const char *resolve_firmware(HostState *h, char *out, size_t cap) {
    const char *env = getenv("VPOD_FIRMWARE");
    if (!env || !*env) env = getenv("VDISK_FIRMWARE");
    char cand[1200], exe[512];
    if (env && *env) {
        if (access(env, R_OK) == 0) { snprintf(out, cap, "%s", env); return out; }
        fprintf(stderr, "vpod-host: firmware partition %s is not readable\n", env);
    }
    if (h->data_dir && *h->data_dir) {
        snprintf(cand, sizeof cand, "%s/fw/user-classic/Firmware-38.9.0.5", h->data_dir);
        if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    }
    if (exe_dir(exe, sizeof exe)) {
        snprintf(cand, sizeof cand, "%s/Firmware-38.9.0.5", exe);
        if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
        snprintf(cand, sizeof cand, "%s/../../firmware/.cache/classic/qemu/Firmware-38.9.0.5", exe);
        if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    }
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    if (xdg && *xdg) snprintf(cand, sizeof cand, "%s/vpod/Firmware-38.9.0.5", xdg);
    else snprintf(cand, sizeof cand, "%s/.local/share/vpod/Firmware-38.9.0.5", (home && *home) ? home : ".");
    if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    snprintf(cand, sizeof cand, "/usr/share/vpod/Firmware-38.9.0.5");
    if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    return NULL;
}

/* Preferences.seed makes the guest skip the first-boot language question. */
static const char *resolve_seed(char *out, size_t cap) {
    const char *env = getenv("VPOD_PREFERENCES_SEED");
    if (env && *env && access(env, R_OK) == 0) { snprintf(out, cap, "%s", env); return out; }
    char cand[1200], exe[512];
    if (exe_dir(exe, sizeof exe)) {
        snprintf(cand, sizeof cand, "%s/Preferences.seed", exe);
        if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
        snprintf(cand, sizeof cand, "%s/../../firmware/poc/Preferences.seed", exe);
        if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    }
    snprintf(cand, sizeof cand, "/usr/share/vpod/Preferences.seed");
    if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    return NULL;
}

static const char *resolve_extensions_dir(char *out, size_t cap) {
    const char *env = getenv("VPOD_EXTENSIONS_DIR");
    char cand[1200], exe[512];
    struct stat st;
    if (env && *env && stat(env, &st) == 0 && S_ISDIR(st.st_mode)) {
        snprintf(out, cap, "%s", env);
        return out;
    }
    if (exe_dir(exe, sizeof exe)) {
        snprintf(cand, sizeof cand, "%s/extensions", exe);
        if (stat(cand, &st) == 0 && S_ISDIR(st.st_mode)) { snprintf(out, cap, "%s", cand); return out; }
        snprintf(cand, sizeof cand, "%s/../../firmware/guest/classic-2.0.5/extensions", exe);
        if (stat(cand, &st) == 0 && S_ISDIR(st.st_mode)) { snprintf(out, cap, "%s", cand); return out; }
    }
    snprintf(cand, sizeof cand, "/usr/share/vpod/extensions");
    if (stat(cand, &st) == 0 && S_ISDIR(st.st_mode)) { snprintf(out, cap, "%s", cand); return out; }
    return NULL;
}

static const char *resolve_video_helper(char *out, size_t cap) {
    const char *env = getenv("VPOD_VIDEO");
    if (env && *env && access(env, X_OK) == 0) { snprintf(out, cap, "%s", env); return out; }
    char exe[512], cand[1024];
    if (exe_dir(exe, sizeof exe)) {
        snprintf(cand, sizeof cand, "%s/podium-video", exe);
        if (access(cand, X_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    }
    if (access("/usr/lib/vpod/podium-video", X_OK) == 0) {
        snprintf(out, cap, "/usr/lib/vpod/podium-video");
        return out;
    }
    if (access("/data/podium/bin/podium-video", X_OK) == 0) {
        snprintf(out, cap, "/data/podium/bin/podium-video");
        return out;
    }
    return NULL;
}

static const char *resolve_library_tool(char *out, size_t cap) {
    const char *env = getenv("VPOD_PODIUM_LIBRARY");
    if (!env || !*env) env = getenv("VPOD_LIBRARY_TOOL");
    if (env && *env) { snprintf(out, cap, "%s", env); return out; }
    char exe[512], cand[1024];
    if (exe_dir(exe, sizeof exe)) {
        snprintf(cand, sizeof cand, "%s/podium-library", exe);
        if (access(cand, X_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
        snprintf(cand, sizeof cand, "%s/../../firmware/poc/podium-library", exe);
        if (access(cand, X_OK) == 0) { snprintf(out, cap, "%s", cand); return out; }
    }
    snprintf(out, cap, "podium-library");
    return out;
}

static int same_content(const char *a, const char *b) {
    struct stat sa, sb;
    if (stat(a, &sa) != 0 || stat(b, &sb) != 0) return 0;
    if (sa.st_size != sb.st_size) return 0;
    FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
    if (!fa || !fb) {
        if (fa) fclose(fa);
        if (fb) fclose(fb);
        return 0;
    }
    unsigned char ba[4096], bb[4096];
    size_t na;
    int same = 1;
    while ((na = fread(ba, 1, sizeof ba, fa)) > 0) {
        if (fread(bb, 1, na, fb) != na || memcmp(ba, bb, na) != 0) { same = 0; break; }
    }
    if (same && fread(bb, 1, 1, fb) != 0) same = 0;
    fclose(fa);
    fclose(fb);
    return same;
}

static int copy_file_atomic(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    char tmp[1400];
    snprintf(tmp, sizeof tmp, "%s.vpod-tmp", dst);
    FILE *out = fopen(tmp, "wb");
    if (!out) { fclose(in); return -1; }
    unsigned char buf[65536];
    size_t n;
    int ok = 1;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
    }
    if (ferror(in)) ok = 0;
    if (fclose(out) != 0) ok = 0;
    fclose(in);
    if (!ok) { unlink(tmp); return -1; }
    return rename(tmp, dst) == 0 ? 0 : (unlink(tmp), -1);
}

/* Copy src to dst when dst is missing or differs. */
static int sync_file(const char *src, const char *dst) {
    if (same_content(src, dst)) return 0;
    return copy_file_atomic(src, dst);
}

/* Extensions that need the Y2 or hardware this host lacks; the list matches
 * the Mac host's excluded-extensions.txt so every non-Y2 host seeds the same
 * set. */
static int extension_excluded(const char *stem) {
    static const char *const excluded[] = {
        "wifi", "bluetooth", "y2-radio", "y2-tvout", "usb-sync-charge",
        "youtube-music", "power-off", "reprise-update", "ext-diag",
        "extension-manager", "voice-memos", "usb-debug", "iap-auth-bypass",
        "battery-percentage", NULL
    };
    for (int i = 0; excluded[i]; i++)
        if (strcasecmp(stem, excluded[i]) == 0) return 1;
    return 0;
}

/* Prepare a folder drive the way the guest expects it: Preferences.seed so
 * the first boot skips the language question, the RepriseOS body at
 * /Reprise/Firmware/reprise.bin (the core loads no extension without it), and
 * the bundled desktop extensions. Called with the guest stopped. */
static void folder_init(HostState *h) {
    if (!h->folder_path || !*h->folder_path) return;
    static const char *const dirs[] = {
        "iPod_Control/iTunes", "iPod_Control/Device", "iPod_Control/Music/F00",
        "iPod_Control/Artwork", "Photos/Full Resolution", "Import", "Playlists",
        "Reprise/Firmware", "Reprise/Extensions", "Reprise/Data/Extensions", "Reprise/Apps",
        "Reprise/Games", NULL
    };
    char path[1200];
    for (int i = 0; dirs[i]; i++) {
        snprintf(path, sizeof path, "%s/%s", h->folder_path, dirs[i]);
        mkdir_p_simple(path);
    }
    if (h->system == SYS_REPRISE && h->repriseos) {
        char body[1024];
        resolve_body(h, body, sizeof body);
        if (access(body, R_OK) == 0) {
            snprintf(path, sizeof path, "%s/Reprise/Firmware/reprise.bin", h->folder_path);
            if (sync_file(body, path) != 0)
                fprintf(stderr, "vpod-host: cannot stage %s\n", path);
        }
    }
    char seed[1024];
    if (resolve_seed(seed, sizeof seed)) {
        snprintf(path, sizeof path, "%s/iPod_Control/Device/Preferences", h->folder_path);
        if (access(path, F_OK) != 0 && copy_file_atomic(seed, path) != 0)
            fprintf(stderr, "vpod-host: cannot seed %s\n", path);
    }
    char extdir[1024];
    if (resolve_extensions_dir(extdir, sizeof extdir)) {
        DIR *d = opendir(extdir);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL) {
                size_t len = strlen(e->d_name);
                if (len < 5 || strcasecmp(e->d_name + len - 4, ".rvx") != 0) continue;
                char stem[300];
                size_t sl = len - 4;
                if (sl >= sizeof stem) sl = sizeof stem - 1;
                memcpy(stem, e->d_name, sl);
                stem[sl] = 0;
                if (extension_excluded(stem)) continue;
                char src[1400], dst[1400];
                snprintf(src, sizeof src, "%s/%s", extdir, e->d_name);
                snprintf(dst, sizeof dst, "%s/Reprise/Extensions/%s", h->folder_path, e->d_name);
                if (sync_file(src, dst) != 0)
                    fprintf(stderr, "vpod-host: cannot stage %s\n", dst);
            }
            closedir(d);
        }
    }
}

static int run_tool(char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execvp(argv[0], argv);
        fprintf(stderr, "vpod-host: cannot run %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

static int audio_ext(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    static const char *const exts[] = {
        ".mp3", ".m4a", ".m4b", ".wav", ".aif", ".aiff", NULL
    };
    for (int i = 0; exts[i]; i++)
        if (strcasecmp(dot, exts[i]) == 0) return 1;
    return 0;
}

/* Import audio from SRC into MNT (the folder drive) and rebuild the signed
 * iTunesDB with podium-library for the host's GUID. Call with the guest
 * stopped: the library tool rewrites the database and the guest must not
 * hold it open. */
/* Collect audio from a folder tree (a USB stick keeps its music in
 * subfolders) into the drive's Import folder. Returns the files copied. */
static int import_collect_audio(const char *src_dir, const char *imp, int depth) {
    DIR *d = opendir(src_dir);
    if (!d) return 0;
    int copied = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char src[1400];
        snprintf(src, sizeof src, "%s/%s", src_dir, e->d_name);
        struct stat st;
        if (lstat(src, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < 8) copied += import_collect_audio(src, imp, depth + 1);
            continue;
        }
        if (!S_ISREG(st.st_mode) || !audio_ext(e->d_name)) continue;
        char dst[1500];
        snprintf(dst, sizeof dst, "%s/%s", imp, e->d_name);
        if (copy_file_atomic(src, dst) == 0) copied++;
        else fprintf(stderr, "vpod-host: import: cannot copy %s\n", src);
    }
    closedir(d);
    return copied;
}

static int sync_folder_to_itunesdb(HostState *h, const char *src_dir, const char *mount_dir) {
    struct stat st;
    if (stat(src_dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        fprintf(stderr, "vpod-host: import: %s is not a folder\n", src_dir);
        return 1;
    }
    static char folder[1024];
    snprintf(folder, sizeof folder, "%s", mount_dir);
    size_t fl = strlen(folder);
    while (fl > 1 && folder[fl - 1] == '/') folder[--fl] = 0;
    mkdir_p_simple(folder);
    h->folder_path = folder;
    h->disk_path = NULL;
    folder_init(h);

    char imp[1200];
    snprintf(imp, sizeof imp, "%s/Import", folder);
    mkdir_p_simple(imp);
    {
        DIR *d = opendir(src_dir);
        if (!d) {
            fprintf(stderr, "vpod-host: import: cannot read %s: %s\n", src_dir, strerror(errno));
            return 1;
        }
        closedir(d);
    }
    int copied = import_collect_audio(src_dir, imp, 0);
    if (copied == 0) {
        fprintf(stderr, "vpod-host: import: no MP3, M4A, WAV or AIFF files in %s\n", src_dir);
        return 1;
    }

    char state[1300], manifest[1500], music[1300], tool[1024], guid[32];
    snprintf(state, sizeof state, "%s/.vpod", folder);
    mkdir_p_simple(state);
    snprintf(guid, sizeof guid, "%s", host_guid());
    snprintf(manifest, sizeof manifest, "%s/library-%s", state, guid);
    snprintf(music, sizeof music, "%s/iPod_Control/Music", folder);
    resolve_library_tool(tool, sizeof tool);
    char *args[] = { tool, "--guid", guid, "--ingest", imp, folder, manifest, music, NULL };
    int rc = run_tool(args);
    if (rc != 0) {
        fprintf(stderr, "vpod-host: import failed (podium-library exit %d)\n", rc);
        return rc ? rc : 1;
    }
    printf("vpod-host: imported %d file(s) into %s\n", copied, folder);
    return 0;
}

/* ---------- Audio sink ----------
 * Only the audio thread opens, writes and closes the sink. The frame thread
 * publishes the guest's sample rate and volume under audio_lock, and the
 * audio thread swaps its sink at the new rate on its next block. That keeps
 * a reopen from closing a pipe another thread is writing to. */
static void audio_pipe_close(HostState *h) {
    if (!h->audio_pipe) return;
    fflush(h->audio_pipe);
    pclose(h->audio_pipe);
    h->audio_pipe = NULL;
}

static void audio_pipe_open(HostState *h, int rate) {
    audio_pipe_close(h);
    if (!has_cap(h, VPOD_CAP_AUDIO_OUT)) return;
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
                pthread_mutex_lock(&h->audio_lock);
                h->audio_rate_hz = (int)val;
                pthread_mutex_unlock(&h->audio_lock);
            } else if (kind == EVENT_VOLUME) {
                uint32_t cb = val & 0xffffu;
                pthread_mutex_lock(&h->audio_lock);
                h->audio_gain = (cb == 0xffffu) ? 0.0f : powf(10.0f, -((float)cb / 200.0f));
                pthread_mutex_unlock(&h->audio_lock);
            } else if (kind == EVENT_BACKLIGHT) {
                h->backlight_level = (int)(val & 0xffu);
            } else if (kind == EVENT_GAME_LIFE) {
                int was = h->game_life;
                h->game_life = val ? 1 : 0;
                if (h->play_mode && h->play_running) {
                    if (h->game_life) {
                        h->play_visible = 1;
                    } else if (was) {
                        h->play_visible = 0;
                        h->play_running = 0;
                        snprintf(h->play_status, sizeof h->play_status, "GAME EXITED - BACK TO SHELF");
                    }
                }
            } else if (kind == EVENT_CLICKER) {
                int on = val ? 1 : 0;
                if (h->clicker_on && !on && h->dragging_wheel) {
                    send_key(h, '&');
                    h->wheel_pos = -1;
                }
                h->clicker_on = on;
            } else if (kind == EVENT_TRACK) {
                h->now_track_serial = (int)val;
                if (val == 0) h->now_track[0] = 0;
                else nowplaying_read(h);
            } else if (kind == EVENT_PLAYSTATE) {
                h->now_playing = val ? 1 : 0;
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
    int16_t buf[1024 * 2];
    int opened_rate = 0;
    while (h->running && h->audio_fd >= 0) {
        pthread_mutex_lock(&h->audio_lock);
        int rate = (h->audio_rate_hz >= 8000 && h->audio_rate_hz <= 96000)
                   ? h->audio_rate_hz : 44100;
        if (rate != opened_rate) {
            audio_pipe_open(h, rate);
            opened_rate = rate;
        }
        pthread_mutex_unlock(&h->audio_lock);
        ssize_t n = read(h->audio_fd, buf, sizeof buf);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        int samples = (int)(n / 2);
        pthread_mutex_lock(&h->audio_lock);
        float gain = h->audio_gain;
        if (gain < 0.999f) {
            for (int i = 0; i < samples; i++)
                buf[i] = (int16_t)((float)buf[i] * gain);
        }
        if (h->audio_pipe &&
            (fwrite(buf, 1, (size_t)n, h->audio_pipe) != (size_t)n ||
             fflush(h->audio_pipe) != 0)) {
            /* The sink exited (aplay closed, broken pipe): drop it and try
             * again on the next block. */
            audio_pipe_close(h);
            opened_rate = 0;
        }
        pthread_mutex_unlock(&h->audio_lock);
    }
    pthread_mutex_lock(&h->audio_lock);
    audio_pipe_close(h);
    pthread_mutex_unlock(&h->audio_lock);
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

/* Stop for a broken drive place: the runner may be wedged on the vanished
 * store, so the hibernate ask is bounded — SIGTERM after `seconds`, SIGKILL
 * one second later. The normal stop stays unbounded. */
static void stop_runner_bounded(HostState *h, int seconds) {
    h->running = 0;
    if (h->key_fd >= 0) { send_key(h, 'Z'); close(h->key_fd); h->key_fd = -1; }
    if (h->audio_fd >= 0) { close(h->audio_fd); h->audio_fd = -1; }
    if (h->runner_pid <= 0) return;
    pid_t pid = h->runner_pid;
    int st;
    time_t deadline = time(NULL) + seconds;
    while (waitpid(pid, &st, WNOHANG) == 0 && time(NULL) < deadline) usleep(20000);
    if (waitpid(pid, &st, WNOHANG) == 0) {
        kill(pid, SIGTERM);
        deadline = time(NULL) + 1;
        while (waitpid(pid, &st, WNOHANG) == 0 && time(NULL) < deadline) usleep(20000);
        if (waitpid(pid, &st, WNOHANG) == 0) {
            kill(pid, SIGKILL);
            while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        }
    }
    h->runner_pid = 0;
}

/* Watch the drive's place while the guest runs (2 s poll, one fire): a card
 * ejected, a stick unplugged or the store folder deleted stops the guest the
 * normal way and marks the STORAGE row NOT FOUND. Nothing is erased. The
 * headless host waits on drive_watch_active before exiting so the stopped /
 * set-up-again line always reaches stderr. */
static void *drive_watch_fn(void *arg) {
    HostState *h = arg;
    h->drive_watch_active = 1;
    pid_t started_pid = h->runner_pid;
    const char *watch = (h->folder_path && *h->folder_path) ? h->folder_path : h->disk_path;
    int st;
    if (!watch || !*watch || access(watch, F_OK) != 0) {
        h->drive_watch_active = 0;
        return NULL;
    }
    while (h->running && h->runner_pid == started_pid) {
        usleep(2000000);
        if (!h->running || h->runner_pid != started_pid) break;
        if (waitpid(started_pid, &st, WNOHANG) != 0) break; /* the guest left on its own */
        if (access(watch, F_OK) == 0) continue;
        fprintf(stderr, "vpod-host: vPod's drive folder is gone — vPod will stop cleanly.\n");
        h->storage_claim_failed = 1;
        stop_runner_bounded(h, 3);
        fprintf(stderr, "vpod-host: vPod stopped. Set up its drive again to continue.\n");
        break;
    }
    h->drive_watch_active = 0;
    return NULL;
}

static int start_runner(HostState *h) {
    stop_runner(h);
    resolve_drive(h);
    folder_init(h);
    host_power_publish(h);
    char body[1024];
    resolve_body(h, body, sizeof body);
    char rbin[1024];
    resolve_runner(rbin, sizeof rbin);

    static char fifo_buf[512];
    snprintf(fifo_buf, sizeof fifo_buf, "/tmp/vpod-frames-%ld.fifo", (long)getpid());
    unlink(fifo_buf);
    mkfifo(fifo_buf, 0666);
    h->fifo_path = fifo_buf;

    /* RUNNER_TMP scratch and the per-guest Gaming Extras slot folder. The
     * slot folder lives on the drive (owner data), never under /usr. */
    runtime_dir_ensure(h);
    {
        char stale[1300];
        snprintf(stale, sizeof stale, "%sgx.state", h->runtime_dir); unlink(stale);
        snprintf(stale, sizeof stale, "%snowplaying", h->runtime_dir); unlink(stale);
        snprintf(stale, sizeof stale, "%sgx.cmd", h->runtime_dir); unlink(stale);
    }
    h->gx_enabled = 0;
    h->game_life = 0;
    h->clicker_on = 1;
    h->gx_paused = 0;
    h->gx_rewind_frames = 0;
    h->gx_last[0] = 0;
    h->gx_slots[0] = 0;
    if (h->gaming_extras) {
        char tag[64];
        if (h->running_tag[0]) {
            snprintf(tag, sizeof tag, "%s", h->running_tag);
        } else {
            snprintf(tag, sizeof tag, "%s", SYS_FILES[h->system]);
            char *dot = strrchr(tag, '.');
            if (dot) *dot = 0;
        }
        for (char *c = tag; *c; c++)
            if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
                  (*c >= '0' && *c <= '9') || *c == '-' || *c == '_'))
                *c = '_';
        if (h->folder_path && *h->folder_path)
            snprintf(h->gaming_dir, sizeof h->gaming_dir, "%s/.vpod-store/gaming/%s",
                     h->folder_path, tag);
        else
            snprintf(h->gaming_dir, sizeof h->gaming_dir, "%s/gaming/%s",
                     h->data_dir && *h->data_dir ? h->data_dir : "/tmp/vpod", tag);
        mkdir_p_simple(h->gaming_dir);
    } else {
        h->gaming_dir[0] = 0;
    }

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
        setenv("RUNNER_TMP", h->runtime_dir, 1);
        /* Film sound clock: host output latency (pw-cat/aplay buffer + device). */
        setenv("VPOD_AV_LAG_MS", "180", 0);
        if (h->gaming_extras && h->gaming_dir[0]) {
            setenv("VPOD_GAMING_EXTRAS", "1", 1);
            setenv("VPOD_GAMING_DIR", h->gaming_dir, 1);
            setenv("VPOD_GAMING_GAME", h->running_tag[0] ? h->running_tag : "reprise", 1);
        } else {
            unsetenv("VPOD_GAMING_EXTRAS");
            unsetenv("VPOD_GAMING_DIR");
            unsetenv("VPOD_GAMING_GAME");
        }
        setenv("AUDIO_OUT", "-", 1);
        setenv("PODIUM_GUID", host_guid(), 1);
        setenv("PODIUM_POWER_JSON", h->power_json_path, 1);
        setenv("PODIUM_POWER_SUPPLY_DIR", h->power_supply_dir, 1);
        char fw[1024], video[1024];
        if (h->folder_path && *h->folder_path) {
            setenv("VDISK", h->folder_path, 1);
            if (resolve_firmware(h, fw, sizeof fw)) setenv("VDISK_FIRMWARE", fw, 1);
            else unsetenv("VDISK_FIRMWARE");
        }
        if (resolve_video_helper(video, sizeof video)) setenv("PODIUM_VIDEO", video, 1);
        if (h->folder_path && *h->folder_path) {
            char *args[] = { rbin, body, NULL };
            execvp(rbin, args);
        } else {
            char *args[] = { rbin, body, (char *)h->disk_path, NULL };
            execvp(rbin, args);
        }
        fprintf(stderr, "vpod-host: cannot start %s: %s\n", rbin, strerror(errno));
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
    {
        pthread_t drive_tid;
        pthread_create(&drive_tid, NULL, drive_watch_fn, h);
    }
    return 0;
}

/* Ask the desktop for an .ics file (zenity, then kdialog). */
static int calendar_pick_file(char *out, size_t cap) {
    static const char *const cmds[] = {
        "zenity --file-selection --title=\"Import Calendar\" "
        "--file-filter=\"iCalendar files | *.ics\" "
        "--file-filter=\"All files | *\" 2>/dev/null",
        "kdialog --getopenfilename $HOME \"*.ics|iCalendar files\" "
        "--title \"Import Calendar\" 2>/dev/null",
        NULL,
    };
    for (int i = 0; cmds[i]; i++) {
        FILE *fp = popen(cmds[i], "r");
        if (!fp) continue;
        size_t n = fread(out, 1, cap - 1, fp);
        out[n] = '\0';
        int rc = pclose(fp);
        n = strlen(out);
        while (n && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ')) out[--n] = '\0';
        if (rc == 0 && n && access(out, R_OK) == 0) return 0;
    }
    out[0] = '\0';
    return -1;
}

static void calendar_notice(const char *saved, const char *err) {
    char msg[512];
    if (err && *err)
        snprintf(msg, sizeof msg, "Could not import calendar: %.400s", err);
    else
        snprintf(msg, sizeof msg, "%s was added to Calendars on the vPod drive.", saved);
    fprintf(stderr, "vpod-host: %s\n", msg);
    int have = access("/usr/bin/zenity", X_OK) == 0 || access("/usr/bin/kdialog", X_OK) == 0;
    if (!have) return;
    pid_t pid = fork();
    if (pid == 0) {
        if (access("/usr/bin/zenity", X_OK) == 0)
            execlp("zenity", "zenity", "--info", "--title", "Calendars", "--text", msg, (char *)NULL);
        execlp("kdialog", "kdialog", "--title", "Calendars", "--msgbox", msg, (char *)NULL);
        _exit(127);
    }
    if (pid > 0) waitpid(pid, NULL, 0);
}

/* Import Calendar (.ics)…: stop the guest, copy into <drive>/Calendars,
 * start the guest again. */
static void calendar_import(HostState *h, int restart_runner) {
    char path[1024] = "";
    if (calendar_pick_file(path, sizeof path) != 0) return;
    if (!h->folder_path || !*h->folder_path) {
        calendar_notice("", "The vPod drive folder is not ready yet.");
        return;
    }
    char drive[1024];
    snprintf(drive, sizeof drive, "%s", h->folder_path);
    int was_running = h->runner_pid > 0 || h->running;
    stop_runner(h);
    char saved[160] = "", err[256] = "";
    int rc = vpod_calendar_import_file(drive, path, saved, sizeof saved, err, sizeof err);
    if (was_running && restart_runner) start_runner(h);
    if (rc != 0) calendar_notice("", err[0] ? err : "Could not import that calendar file.");
    else calendar_notice(saved, "");
}

/* ---------- vPod Play: game shelf, metadata, icons and launch ---------- */

static void play_clear_icons(HostState *h) {
    for (int i = 0; i < h->play_count && i < PLAY_MAX; i++) {
        free(h->play_games[i].icon);
        h->play_games[i].icon = NULL;
        h->play_games[i].icon_w = h->play_games[i].icon_h = 0;
    }
}

static void play_split_tabs(char *line, char *f[], int maxf) {
    int n = 0;
    f[n++] = line;
    for (char *q = line; *q && n < maxf; q++) {
        if (*q == '\t') {
            *q = 0;
            f[n++] = q + 1;
        }
    }
    while (n < maxf) f[n++] = NULL;
}

/* vPod Play no-GUI: the shelf stays on screen until the play-launcher
 * extension reports the game running, so the guest boots without painting the
 * iPod GUI; Expose full firmware shows the boot instead. */
static int play_shelf_shown(const HostState *h) {
    if (!h->play_mode) return 0;
    if (!h->play_running) return 1;
    return !h->play_visible && !h->play_expose;
}

static int play_total(const HostState *h) {
    return h->play_count + 1;  /* installed games followed by Add More */
}

static void play_load_games(HostState *h) {
    play_clear_icons(h);
    h->play_count = 0;
    h->play_sel = 0;
    h->play_top = 0;
    h->play_status[0] = 0;
    resolve_drive(h);
    if (h->folder_path && *h->folder_path) folder_init(h);
    char out[32768];
    if (gm_tool2(h->catalog_tool, "--play-list", NULL, NULL, out, sizeof out) != 0) return;
    char *save = NULL;
    for (char *line = strtok_r(out, "\n", &save); line && h->play_count < PLAY_MAX;
         line = strtok_r(NULL, "\n", &save)) {
        if (!*line) continue;
        char *f[8];
        play_split_tabs(line, f, 8);
        if (!f[0] || !*f[0]) continue;
        struct play_game *g = &h->play_games[h->play_count++];
        memset(g, 0, sizeof *g);
        snprintf(g->id, sizeof g->id, "%s", f[0]);
        snprintf(g->name, sizeof g->name, "%s", f[1] ? f[1] : f[0]);
        snprintf(g->version, sizeof g->version, "%s", f[2] ? f[2] : "");
        snprintf(g->publisher, sizeof g->publisher, "%s", f[3] ? f[3] : "");
        snprintf(g->released, sizeof g->released, "%s", f[4] ? f[4] : "");
        snprintf(g->description, sizeof g->description, "%s", f[5] ? f[5] : "");
        snprintf(g->icon_path, sizeof g->icon_path, "%s", f[6] ? f[6] : "");
        snprintf(g->folder, sizeof g->folder, "%s", f[7] ? f[7] : "");
    }
    if (h->play_sel >= play_total(h)) h->play_sel = 0;
    h->play_top = (h->play_sel / PLAY_VISIBLE) * PLAY_VISIBLE;
}

static int play_resolve_launcher(char *out, size_t cap) {
    const char *env = getenv("VPOD_PLAY_RVX");
    if (env && *env && access(env, R_OK) == 0) { snprintf(out, cap, "%s", env); return 0; }
    char exe[512], cand[1200];
    if (exe_dir(exe, sizeof exe)) {
        static const char *const rel[] = {
            "/play-launcher.rvx",
            "/../share/vpod/play-launcher.rvx",
            "/../../repriseOS-extensions/extensions/play-launcher/build/play-launcher.rvx",
            NULL
        };
        for (int i = 0; rel[i]; i++) {
            snprintf(cand, sizeof cand, "%s%s", exe, rel[i]);
            if (access(cand, R_OK) == 0) { snprintf(out, cap, "%s", cand); return 0; }
        }
    }
    static const char *const global[] = {
        "/usr/share/vpod/play-launcher.rvx", "/usr/lib/vpod/play-launcher.rvx", NULL
    };
    for (int i = 0; global[i]; i++)
        if (access(global[i], R_OK) == 0) { snprintf(out, cap, "%s", global[i]); return 0; }
    return -1;
}

/* Play builds keep RepriseOS USB debug on by default: seed the usb-debug
 * extension's stored Debugging=On / DiskMode=Off records (VPOD-99 contract)
 * when they are not already set. Bytes: 0003 = 01 04 01 00 00 00,
 * 0002 = 01 04 00 00 00 00. */
static void play_seed_usb_debug(HostState *h) {
    if (!h->folder_path || !*h->folder_path) return;
    char dir[1300], path[1400];
    snprintf(dir, sizeof dir, "%s/Reprise/Data/Extensions/usb-debug/.settings",
             h->folder_path);
    mkdir_p_simple(dir);
    static const unsigned char on[6]  = { 0x01, 0x04, 0x01, 0x00, 0x00, 0x00 };
    static const unsigned char off[6] = { 0x01, 0x04, 0x00, 0x00, 0x00, 0x00 };
    snprintf(path, sizeof path, "%s/0003", dir);
    if (access(path, F_OK) != 0) write_bytes_atomic(path, on, sizeof on);
    snprintf(path, sizeof path, "%s/0002", dir);
    if (access(path, F_OK) != 0) write_bytes_atomic(path, off, sizeof off);
}

static int play_launch_game(HostState *h, int idx) {
    if (idx < 0 || idx >= h->play_count) return 0;
    struct play_game *g = &h->play_games[idx];
    resolve_drive(h);
    if (!h->folder_path || !*h->folder_path) {
        snprintf(h->play_status, sizeof h->play_status, "PLAY MODE NEEDS A FOLDER DRIVE");
        return 0;
    }
    play_seed_usb_debug(h);
    char rvx[1024];
    if (play_resolve_launcher(rvx, sizeof rvx) != 0) {
        snprintf(h->play_status, sizeof h->play_status, "PLAY-LAUNCHER.RVX IS MISSING FROM THIS BUILD");
        return 0;
    }
    if (h->system != SYS_REPRISE) {
        if (!system_allowed(h, SYS_REPRISE)) {
            snprintf(h->play_status, sizeof h->play_status, "IMPORT FIRMWARE ZIP FIRST (DEV MENU)");
            return 0;
        }
        h->system = SYS_REPRISE;
    }
    stop_runner(h);
    folder_init(h);
    char dir[1200], req[1300], dst[1300];
    snprintf(dir, sizeof dir, "%s/Reprise/Data/Extensions/play-launcher", h->folder_path);
    mkdir_p_simple(dir);
    snprintf(req, sizeof req, "%s/request", dir);
    char text[100];
    snprintf(text, sizeof text, "%s\n", g->id);
    write_file_atomic(req, text);
    char statusf[1300];
    snprintf(statusf, sizeof statusf, "%s/status", dir);
    unlink(statusf);
    snprintf(h->running_tag, sizeof h->running_tag, "%s", g->id);
    h->play_visible = 0;
    h->gaming_dir[0] = 0;   /* rebuilt with the game tag at start_runner */
    snprintf(dst, sizeof dst, "%s/Reprise/Extensions/play-launcher.rvx", h->folder_path);
    if (sync_file(rvx, dst) != 0) {
        snprintf(h->play_status, sizeof h->play_status, "COULD NOT INSTALL PLAY-LAUNCHER.RVX");
        return 0;
    }
    h->play_running = 1;
    snprintf(h->play_status, sizeof h->play_status, "STARTING %.28s", g->name);
    if (!h->self_test) {
        if (start_runner(h) != 0) {
            h->play_running = 0;
            snprintf(h->play_status, sizeof h->play_status, "COULD NOT START %.28s", g->name);
        }
    }
    return 0;
}

/* vPod Play no-GUI boot + exit: the play-launcher extension reports each step
 * in Reprise/Data/Extensions/play-launcher/status (VPOD-99 contract).
 * 0 = nothing new, 1 = the game is launching (paint the guest), 2 = the game
 * ended ("exit") -> back to the shelf, 3 = the launch failed (msg has it). */
static int play_launcher_status(HostState *h, char *msg, size_t cap) {
    msg[0] = 0;
    if (!h->folder_path || !*h->folder_path) return 0;
    char path[1300], buf[600];
    snprintf(path, sizeof path, "%s/Reprise/Data/Extensions/play-launcher/status",
             h->folder_path);
    if (read_small_text(path, buf, sizeof buf) <= 0) return 0;
    char *last = buf, *nl;
    while ((nl = strchr(last, '\n')) != NULL) last = nl + 1;
    if (strncmp(last, "launched", 8) == 0) return 1;
    if (strncmp(last, "exit", 4) == 0) return 2;
    if (strncmp(last, "no-game", 7) == 0 || strncmp(last, "list-failed", 11) == 0 ||
        strstr(last, "failed") != NULL) {
        snprintf(msg, cap, "%s", last);
        return 3;
    }
    return 0;
}

static void host_notice(const char *title, const char *msg) {
    fprintf(stderr, "vpod-host: %s\n", msg);
    int have = access("/usr/bin/zenity", X_OK) == 0 || access("/usr/bin/kdialog", X_OK) == 0;
    if (!have) return;
    pid_t pid = fork();
    if (pid == 0) {
        if (access("/usr/bin/zenity", X_OK) == 0)
            execlp("zenity", "zenity", "--info", "--title", title, "--text", msg, (char *)NULL);
        execlp("kdialog", "kdialog", "--title", title, "--msgbox", msg, (char *)NULL);
        _exit(127);
    }
    if (pid > 0) waitpid(pid, NULL, 0);
}

/* Recursive copy for the fork backup guard. */
static int copy_tree(const char *src, const char *dst) {
    struct stat st;
    if (lstat(src, &st) != 0) return -1;
    if (S_ISDIR(st.st_mode)) {
        mkdir_p_simple(dst);
        DIR *d = opendir(src);
        if (!d) return -1;
        struct dirent *e;
        int rc = 0;
        while ((e = readdir(d)) != NULL) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
            char a[1500], b[1500];
            snprintf(a, sizeof a, "%s/%s", src, e->d_name);
            snprintf(b, sizeof b, "%s/%s", dst, e->d_name);
            if (copy_tree(a, b) != 0) rc = -1;
        }
        closedir(d);
        return rc;
    }
    return copy_file_atomic(src, dst);
}

/* Fork backup guard: before an update or install rewrites on-drive guest data,
 * copy the Rockbox / fork folders (.rockbox, .podbox, .rockpod) into
 * <drive>/.vpod-store/backups/<UTC stamp>/ so fork settings and playlists
 * survive the change. Returns 0 when nothing needed backing up or the backup
 * succeeded; -1 with a reason when it failed (the caller refuses the change). */
static int fork_backup_guard(HostState *h, char *err, size_t cap) {
    if (err && cap) err[0] = 0;
    if (!h->folder_path || !*h->folder_path) return 0;
    static const char *const FORKS[] = { ".rockbox", ".podbox", ".rockpod", NULL };
    int any = 0;
    for (int i = 0; FORKS[i]; i++) {
        char path[1300];
        snprintf(path, sizeof path, "%s/%s", h->folder_path, FORKS[i]);
        if (access(path, F_OK) == 0) any = 1;
    }
    if (!any) return 0;
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    char stamp[32];
    strftime(stamp, sizeof stamp, "%Y%m%dT%H%M%SZ", &tm);
    char root[1400];
    snprintf(root, sizeof root, "%s/.vpod-store/backups/%s", h->folder_path, stamp);
    mkdir_p_simple(root);
    int total_files = 0;
    char forks_json[128] = "[";
    size_t flen = 1;
    for (int i = 0; FORKS[i]; i++) {
        char src[1300], dst[1500];
        snprintf(src, sizeof src, "%s/%s", h->folder_path, FORKS[i]);
        if (access(src, F_OK) != 0) continue;
        snprintf(dst, sizeof dst, "%s/%s", root, FORKS[i]);
        if (copy_tree(src, dst) != 0) {
            if (err && cap) snprintf(err, cap, "Could not back up %s", FORKS[i]);
            return -1;
        }
        DIR *cd = opendir(dst);
        if (cd) {
            struct dirent *ce;
            while ((ce = readdir(cd)) != NULL) {
                if (ce->d_name[0] != '.') total_files++;
            }
            closedir(cd);
        }
        if (flen > 1 && flen + 1 < sizeof forks_json) forks_json[flen++] = ',';
        flen += (size_t)snprintf(forks_json + flen, sizeof forks_json - flen, "\"%s\"", FORKS[i]);
    }
    if (flen + 1 < sizeof forks_json) { forks_json[flen++] = ']'; forks_json[flen] = 0; }
    char meta[1550], json[256];
    snprintf(meta, sizeof meta, "%s/backup.json", root);
    snprintf(json, sizeof json, "{\"files\":%d,\"fork\":%s,\"timestamp\":\"%s\"}\n",
             total_files, forks_json, stamp);
    if (write_file_atomic(meta, json) != 0) {
        if (err && cap) snprintf(err, cap, "Could not write backup.json");
        return -1;
    }
    return 0;
}

/* USB import: mounted removable volumes, from VPOD_USB_ROOTS (a colon list
 * for tests), or the /run/media/<user> and /media mounts. */
static int usb_find_volumes(char out[][1024], int max) {
    int count = 0;
    const char *roots = getenv("VPOD_USB_ROOTS");
    char list[1024] = "";
    if (roots && *roots) {
        snprintf(list, sizeof list, "%s", roots);
    } else {
        const char *user = getenv("USER");
        if (!user || !*user) user = "root";
        const char *xdg = getenv("XDG_RUNTIME_DIR");
        if (xdg && *xdg) snprintf(list, sizeof list, "%s/media:/run/media/%s:/media/<dir>", xdg, user);
        else snprintf(list, sizeof list, "/run/media/%s:/media/<dir>", user);
    }
    char copy[1024];
    snprintf(copy, sizeof copy, "%s", list);
    char *save = NULL;
    for (char *root = strtok_r(copy, ":", &save); root && count < max;
         root = strtok_r(NULL, ":", &save)) {
        size_t rl = strlen(root);
        if (rl >= 6 && strcmp(root + rl - 6, "/<dir>") == 0) {
            /* /media: its immediate children are the mounted volumes. */
            char base[1024];
            snprintf(base, sizeof base, "%.*s", (int)(rl - 6), root);
            DIR *d = opendir(base);
            if (!d) continue;
            struct dirent *e;
            while ((e = readdir(d)) != NULL && count < max) {
                if (e->d_name[0] == '.') continue;
                char p[1300];
                snprintf(p, sizeof p, "%s/%s", base, e->d_name);
                struct stat st;
                if (stat(p, &st) == 0 && S_ISDIR(st.st_mode))
                    snprintf(out[count++], 1024, "%s", p);
            }
            closedir(d);
            continue;
        }
        DIR *d = opendir(root);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL && count < max) {
                if (e->d_name[0] == '.') continue;
                char p[1300];
                snprintf(p, sizeof p, "%s/%s", root, e->d_name);
                struct stat st;
                if (stat(p, &st) == 0 && S_ISDIR(st.st_mode))
                    snprintf(out[count++], 1024, "%s", p);
            }
            closedir(d);
            continue;
        }
        struct stat st;
        if (stat(root, &st) == 0 && S_ISDIR(st.st_mode) && count < max)
            snprintf(out[count++], 1024, "%s", root);
    }
    return count;
}

static void play_apply_staged(HostState *h, char *err, size_t cap) {
    err[0] = 0;
    if (!h->folder_path || !*h->folder_path) {
        snprintf(err, cap, "No drive folder");
        return;
    }
    if (h->runner_pid > 0 || h->running) stop_runner(h);
    resolve_drive(h);
    char bk_err[160];
    if (fork_backup_guard(h, bk_err, sizeof bk_err) != 0) {
        snprintf(err, cap, "%s", bk_err[0] ? bk_err : "Fork backup failed");
        return;
    }
    char out[2048] = "";
    if (gm_tool2(h->catalog_tool, "--apply", h->folder_path, NULL, out, sizeof out) != 0) {
        char *line = strstr(out, "error\t");
        snprintf(err, cap, "%s", line ? line + 6 : "Could not apply the staged game");
    }
}

static void play_pick_local(HostState *h) {
    char path[1024] = "";
    const char *preset = getenv("VPOD_GAME_ZIP");
    if (preset && *preset) snprintf(path, sizeof path, "%s", preset);
    if (!path[0]) {
        static const char *const cmds[] = {
            "zenity --file-selection --title=\"Install Game\" "
            "--file-filter=\"Game bundles | *.zip *.ipg\" --file-filter=\"All files | *\" 2>/dev/null",
            "kdialog --getopenfilename $HOME \"*.zip *.ipg|Game bundles\" "
            "--title \"Install Game\" 2>/dev/null",
            NULL,
        };
        for (int i = 0; cmds[i]; i++) {
            FILE *fp = popen(cmds[i], "r");
            if (!fp) continue;
            if (fgets(path, sizeof path, fp)) {
                char *nl = strpbrk(path, "\r\n");
                if (nl) *nl = 0;
            }
            pclose(fp);
            if (path[0] && access(path, R_OK) == 0) break;
            path[0] = 0;
        }
    }
    if (!path[0]) { snprintf(h->play_cat_status, sizeof h->play_cat_status, "NO GAME FILE CHOSEN"); return; }
    char out[2048] = "";
    if (gm_tool2(h->catalog_tool, "--install-file", path, NULL, out, sizeof out) != 0) {
        char *line = strstr(out, "error\t");
        snprintf(h->play_cat_status, sizeof h->play_cat_status, "COULD NOT INSTALL: %.90s",
                 line ? line + 6 : "invalid or encrypted game bundle");
        return;
    }
    char err[160];
    play_apply_staged(h, err, sizeof err);
    if (err[0]) { snprintf(h->play_cat_status, sizeof h->play_cat_status, "COULD NOT INSTALL: %.90s", err); return; }
    play_load_games(h);
    snprintf(h->play_status, sizeof h->play_status, "LOCAL GAME INSTALLED");
    snprintf(h->play_cat_status, sizeof h->play_cat_status, "LOCAL GAME INSTALLED");
}

/* Name order for the combined games list, case-insensitive. */
static int play_cat_name_cmp(const void *a, const void *b) {
    const struct play_cat_row *ra = a, *rb = b;
    int c = strcasecmp(ra->name, rb->name);
    return c ? c : strcasecmp(ra->kind, rb->kind);
}

/* Add More Games: ONE combined list of RepriseOS homebrew games and
 * click-wheel archive games sorted by name, then the local ZIP/.ipg row.
 * Refreshes the online catalogs first so newly listed homebrew games appear;
 * when the catalog cannot be reached only the local file row is offered. */
static void play_cat_load(HostState *h) {
    h->play_cat_count = 0;
    h->play_cat_sel = 0;
    h->play_cat_top = 0;
    h->play_cat_status[0] = 0;
    if (h->store_build) return;
    char ignore[64];
    gm_tool2(h->catalog_tool, "--refresh-catalog", NULL, NULL, ignore, sizeof ignore);
    char out[32768];
    if (gm_tool2(h->catalog_tool, "--list", "all", NULL, out, sizeof out) != 0) {
        snprintf(h->play_cat_status, sizeof h->play_cat_status, "CATALOG UNAVAILABLE - TRY LOCAL ZIP");
        return;
    }
    char *save = NULL;
    for (char *line = strtok_r(out, "\n", &save); line && h->play_cat_count < 160;
         line = strtok_r(NULL, "\n", &save)) {
        if (!*line) continue;
        char *f[8];
        play_split_tabs(line, f, 8);
        if (!f[0] || !f[1] || !f[2]) continue;
        if (strcmp(f[0], "game") != 0 && strcmp(f[0], "clickwheel") != 0) continue;
        struct play_cat_row *r = &h->play_cat[h->play_cat_count++];
        memset(r, 0, sizeof *r);
        snprintf(r->kind, sizeof r->kind, "%s", f[0]);
        snprintf(r->id, sizeof r->id, "%s", f[1]);
        snprintf(r->name, sizeof r->name, "%s", f[2]);
        snprintf(r->version, sizeof r->version, "%s", f[3] ? f[3] : "");
        snprintf(r->state, sizeof r->state, "%s", f[5] ? f[5] : "-");
    }
    qsort(h->play_cat, (size_t)h->play_cat_count, sizeof h->play_cat[0], play_cat_name_cmp);
}

static int play_cat_total(const HostState *h) { return h->play_cat_count + 1; }

static void play_cat_move(HostState *h, int delta) {
    int total = play_cat_total(h);
    if (total <= 0) return;
    h->play_cat_sel = (h->play_cat_sel + delta + total) % total;
    if (h->play_cat_sel < h->play_cat_top) h->play_cat_top = h->play_cat_sel;
    if (h->play_cat_sel >= h->play_cat_top + PLAY_CAT_VISIBLE)
        h->play_cat_top = h->play_cat_sel - PLAY_CAT_VISIBLE + 1;
    h->play_cat_status[0] = 0;
}

static void play_cat_activate(HostState *h, int idx) {
    if (idx == h->play_cat_count) { play_pick_local(h); return; }
    if (idx < 0 || idx >= h->play_cat_count) return;
    char kind[16], id[48], name[64], state[16];
    snprintf(kind, sizeof kind, "%s", h->play_cat[idx].kind);
    snprintf(id, sizeof id, "%s", h->play_cat[idx].id);
    snprintf(name, sizeof name, "%s", h->play_cat[idx].name);
    snprintf(state, sizeof state, "%s", h->play_cat[idx].state);
    if (strcmp(state, "installed") == 0) {
        snprintf(h->play_cat_status, sizeof h->play_cat_status, "%.40s IS ALREADY INSTALLED", name);
        return;
    }
    char out[2048] = "";
    if (gm_tool2(h->catalog_tool, "--stage", kind, id, out, sizeof out) != 0) {
        char *line = strstr(out, "error\t");
        snprintf(h->play_cat_status, sizeof h->play_cat_status, "COULD NOT STAGE: %.90s",
                 line ? line + 6 : name);
        return;
    }
    char err[160];
    play_apply_staged(h, err, sizeof err);
    if (err[0]) { snprintf(h->play_cat_status, sizeof h->play_cat_status, "COULD NOT INSTALL: %.90s", err); return; }
    play_load_games(h);
    snprintf(h->play_status, sizeof h->play_status, "%.40s INSTALLED", name);
    snprintf(h->play_cat_status, sizeof h->play_cat_status, "%.40s INSTALLED", name);
}

static void play_render_catalog(HostState *h, const Palette *p) {
    VRect s = h->screen_rect;
    VRect card = { s.x + 8, s.y + 8, PANEL_W - 16, PANEL_H - 16 };
    fill_round_rect_grad(h->canvas, card, 10, p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], p->c[P_ACCENT]);
    draw_text(h->canvas, "Add More Games", card.x + 6, card.y + 6, 1, p->c[P_TEXT], card.w - 12);
    int total = play_cat_total(h);
    int row_h = 17;
    for (int i = 0; i < PLAY_CAT_VISIBLE; i++) {
        int idx = h->play_cat_top + i;
        if (idx >= total) break;
        VRect r = { card.x + 6, card.y + 24 + i * row_h, card.w - 12, row_h - 2 };
        int sel = idx == h->play_cat_sel;
        fill_round_rect_grad(h->canvas, r, 5,
                             sel ? p->c[P_ACCENT] : p->c[P_PILL_TOP],
                             sel ? p->c[P_ACCENT] : p->c[P_PILL_BOT],
                             sel ? p->c[P_ACCENT] : p->c[P_PILL_EDGE]);
        uint32_t fg = sel ? argb(255, 255, 255, 255) : p->c[P_PILL_TEXT];
        char text[140];
        if (idx < h->play_cat_count) {
            const struct play_cat_row *cr = &h->play_cat[idx];
            snprintf(text, sizeof text, "%s%s%s%s", cr->name,
                     cr->version[0] ? "  v" : "", cr->version[0] ? cr->version : "",
                     strcmp(cr->state, "-") == 0 ? "" : "  [update]");
        } else {
            snprintf(text, sizeof text, "Install local ZIP or .ipg file...");
        }
        draw_text(h->canvas, text, r.x + 5, r.y + (r.h - 7) / 2, 1, fg, r.w - 8);
    }
    if (h->play_cat_status[0]) {
        draw_text(h->canvas, h->play_cat_status, card.x + 6, card.y + card.h - 22, 1, p->c[P_ACCENT], card.w - 12);
        draw_text(h->canvas, "UP/DOWN CHOOSE  ENTER INSTALL  ESC BACK", card.x + 6, card.y + card.h - 11, 1,
                  p->c[P_TEXT_DIM], card.w - 12);
    } else {
        draw_text(h->canvas, "UP/DOWN CHOOSE  ENTER INSTALL  ESC BACK", card.x + 6, card.y + card.h - 11, 1,
                  p->c[P_TEXT_DIM], card.w - 12);
    }
}

static void play_open_add_more(HostState *h) {
    h->quick_menu_open = 0;
    if (h->store_build) { play_pick_local(h); return; }
    h->play_cat_open = 1;
    h->play_cat_sel = 0;
    h->play_cat_top = 0;
    play_cat_load(h);
}

static int play_activate(HostState *h) {
    if (h->play_sel >= play_total(h)) return 0;
    if (h->play_sel == h->play_count) { play_open_add_more(h); return 0; }
    return play_launch_game(h, h->play_sel);
}

static int play_move(HostState *h, int delta) {
    int total = play_total(h);
    if (total <= 0) return 0;
    h->play_sel = (h->play_sel + delta + total) % total;
    h->play_top = (h->play_sel / PLAY_VISIBLE) * PLAY_VISIBLE;
    h->play_status[0] = 0;
    return 1;
}

static void play_draw_icon(uint32_t *canvas, const unsigned char *px, int iw, int ih,
                           int x, int y, int box) {
    if (!px || iw <= 0 || ih <= 0) return;
    double scale = (double)(iw < ih ? iw : ih) / (double)box;
    if (scale < 1.0) scale = 1.0;
    int sw = (int)(box * scale);
    int sh = (int)(box * scale);
    if (sw > iw) sw = iw;
    if (sh > ih) sh = ih;
    int ox = (iw - sw) / 2, oy = (ih - sh) / 2;
    for (int dy = 0; dy < box; dy++) {
        int sy = oy + dy * sh / box;
        if (sy < 0 || sy >= ih) continue;
        for (int dx = 0; dx < box; dx++) {
            int sx = ox + dx * sw / box;
            if (sx < 0 || sx >= iw) continue;
            const unsigned char *c = px + ((size_t)sy * iw + sx) * 4;
            int cx = x + dx, cy = y + dy;
            if (cx < 0 || cx >= WIN_W || cy < 0 || cy >= WIN_H) continue;
            uint32_t dst = canvas[cy * WIN_W + cx];
            unsigned a = c[3];
            unsigned r = ((unsigned)((dst >> 16) & 0xff) * (255 - a) + c[0] * a) / 255;
            unsigned g = ((unsigned)((dst >> 8) & 0xff) * (255 - a) + c[1] * a) / 255;
            unsigned b = ((unsigned)(dst & 0xff) * (255 - a) + c[2] * a) / 255;
            canvas[cy * WIN_W + cx] = argb(255, r, g, b);
        }
    }
}

static void play_wrap_line(const char *src, int line_no, int width, char *out, size_t cap) {
    while (*src == ' ') src++;
    for (int l = 0; l < line_no && *src; l++) {
        int n = 0;
        while (src[n] && n < width) n++;
        while (n > 0 && src[n - 1] != ' ' && src[n] && src[n] != ' ') n--;
        if (n <= 0) n = width;
        src += n;
        while (*src == ' ') src++;
    }
    int n = 0;
    while (src[n] && n < width) n++;
    if (src[n] && n > 0) {
        int cut = n;
        while (cut > 0 && src[cut - 1] != ' ') cut--;
        if (cut > width / 2) n = cut;
    }
    if (n >= (int)cap) n = (int)cap - 1;
    memcpy(out, src, (size_t)n);
    out[n] = 0;
}

static void play_render_shelf(HostState *h, const Palette *p) {
    VRect s = h->screen_rect;
    uint32_t bg = color_mix(p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], 0.45f);
    for (int y = s.y; y < s.y + s.h; y++)
        for (int x = s.x; x < s.x + s.w; x++)
            if (x >= 0 && x < WIN_W && y >= 0 && y < WIN_H)
                h->canvas[y * WIN_W + x] = bg;
    draw_text(h->canvas, "vPod Play", s.x + 6, s.y + 5, 1, p->c[P_TEXT], 0);
    char count[32];
    snprintf(count, sizeof count, "%d GAMES", h->play_count);
    draw_text(h->canvas, count, s.x + s.w - 6 * (int)strlen(count) - 6, s.y + 5, 1,
              p->c[P_TEXT_DIM], 0);

    const int cols = 4, tile_w = 72, tile_h = 68, gap = 4;
    int grid_x = s.x + 8, grid_y = s.y + 18;
    int total = play_total(h);
    int page = (h->play_sel / PLAY_VISIBLE) * PLAY_VISIBLE;
    h->play_top = page;
    for (int i = 0; i < PLAY_VISIBLE; i++) {
        int idx = page + i;
        if (idx >= total) break;
        int col = i % cols, row = i / cols;
        VRect r = { grid_x + col * (tile_w + gap), grid_y + row * (tile_h + gap), tile_w, tile_h };
        int sel = idx == h->play_sel;
        fill_round_rect_grad(h->canvas, r, 6,
                             sel ? p->c[P_ACCENT] : p->c[P_PILL_TOP],
                             sel ? p->c[P_ACCENT] : p->c[P_PILL_BOT],
                             sel ? p->c[P_ACCENT] : p->c[P_PILL_EDGE]);
        uint32_t fg = sel ? argb(255, 255, 255, 255) : p->c[P_PILL_TEXT];
        if (idx < h->play_count) {
            struct play_game *g = &h->play_games[idx];
            if (!g->icon && g->icon_path[0]) {
                int w = 0, hh = 0, comp = 0;
                unsigned char *px = stbi_load(g->icon_path, &w, &hh, &comp, 4);
                if (px) { g->icon = px; g->icon_w = w; g->icon_h = hh; }
            }
            if (g->icon) {
                play_draw_icon(h->canvas, g->icon, g->icon_w, g->icon_h, r.x + 14, r.y + 3, 44);
            } else {
                VRect ph = { r.x + 14, r.y + 3, 44, 44 };
                fill_round_rect(h->canvas, ph, 6, p->c[P_PILL_EDGE], p->c[P_PILL_EDGE]);
            }
            draw_text(h->canvas, g->name, r.x + 3, r.y + 52, 1, fg, tile_w - 6);
        } else {
            VRect plus_h = { r.x + 30, r.y + 20, 12, 3 };
            VRect plus_v = { r.x + 34, r.y + 16, 3, 11 };
            fill_round_rect(h->canvas, plus_h, 1, fg, fg);
            fill_round_rect(h->canvas, plus_v, 1, fg, fg);
            draw_text(h->canvas, "Add More", r.x + 3, r.y + 52, 1, fg, tile_w - 6);
        }
    }
    int dy = s.y + 166;
    if (h->play_sel < h->play_count) {
        struct play_game *g = &h->play_games[h->play_sel];
        char line[160];
        if (g->version[0]) snprintf(line, sizeof line, "%s  v%s", g->name, g->version);
        else snprintf(line, sizeof line, "%s", g->name);
        draw_text(h->canvas, line, s.x + 8, dy, 1, p->c[P_TEXT], s.w - 16);
        dy += 12;
        snprintf(line, sizeof line, "%s%s%s", g->publisher,
                 (g->publisher[0] && g->released[0]) ? "  " : "", g->released);
        if (line[0]) { draw_text(h->canvas, line, s.x + 8, dy, 1, p->c[P_TEXT_DIM], s.w - 16); }
        dy += 12;
        const char *desc = g->description[0] ? g->description : "Click-wheel game";
        char w1[64], w2[64];
        play_wrap_line(desc, 0, 48, w1, sizeof w1);
        play_wrap_line(desc, 1, 48, w2, sizeof w2);
        draw_text(h->canvas, w1, s.x + 8, dy, 1, p->c[P_TEXT_DIM], s.w - 16);
        if (w2[0]) draw_text(h->canvas, w2, s.x + 8, dy + 11, 1, p->c[P_TEXT_DIM], s.w - 16);
    } else {
        draw_text(h->canvas, "Add More Games", s.x + 8, dy, 1, p->c[P_TEXT], s.w - 16);
        draw_text(h->canvas, "Open the combined RepriseOS and click-wheel", s.x + 8, dy + 13, 1,
                  p->c[P_TEXT_DIM], s.w - 16);
        draw_text(h->canvas, "catalog, or install a local ZIP or .ipg file.", s.x + 8, dy + 24, 1,
                  p->c[P_TEXT_DIM], s.w - 16);
    }
    if (h->play_status[0]) {
        draw_text(h->canvas, h->play_status, s.x + 8, s.y + s.h - 13, 1, p->c[P_ACCENT], s.w - 16);
    } else {
        draw_text(h->canvas, h->play_expose ? "E EXPOSE ON - GUEST BOOT VISIBLE"
                                            : "UP/DOWN CHOOSE  ENTER PLAY  E EXPOSE  F10 MENU",
                  s.x + 8, s.y + s.h - 13, 1, p->c[P_TEXT_DIM], s.w - 16);
    }
}

/* Update the RepriseOS body/extensions and our own extensions on the drive. */
static void host_update_reprise(HostState *h, int restart_runner) {
    if (h->store_build) {
        host_notice("vPod Update", "Online updates are off in a store build. Use the Developer Menu to import firmware and games.");
        return;
    }
    int shelf = h->play_mode && !h->play_running;
    int was_running = h->runner_pid > 0 || h->running;
    if (!h->self_test) stop_runner(h);
    char bk_err[160];
    if (!h->self_test) {
        resolve_drive(h);
        if (fork_backup_guard(h, bk_err, sizeof bk_err) != 0) {
            host_notice("vPod Update", bk_err[0] ? bk_err : "Fork backup failed - update cancelled.");
            return;
        }
    }
    char out[2048] = "";
    int rc = gm_tool2(h->catalog_tool, "--update-reprise", NULL, NULL, out, sizeof out);
    if (!h->self_test && was_running && restart_runner && !shelf) start_runner(h);
    char *last = NULL, *save = NULL;
    for (char *line = strtok_r(out, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save))
        if (*line) last = line;
    char msg[320];
    if (rc == 0) {
        snprintf(msg, sizeof msg, "%s%s", (last && *last) ? last : "RepriseOS updated.",
                 shelf ? "" : " - vPod restarted.");
    } else {
        const char *why = (last && strncmp(last, "error\t", 6) == 0) ? last + 6 : "RepriseOS update failed.";
        snprintf(msg, sizeof msg, "Could not update RepriseOS: %.260s", why);
    }
    host_notice("vPod Update", msg);
    if (h->play_mode && !h->play_running) play_load_games(h);
}

/* Execute the selected Quick Menu row. Returns 1 when Quit is requested. */
static int quick_menu_activate(HostState *h, int idx, int restart_runner) {
    int quit_idx = quick_menu_count(h) - 1;
    int allow_start = restart_runner;
    if (h->play_mode && !h->play_running) restart_runner = 0;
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
    } else if (idx == gx_toggle_row(h)) {
        h->gaming_extras = !h->gaming_extras;
        settings_set_bool(h->settings_path, "gaming_extras", h->gaming_extras);
    } else if (idx == gx_pause_row(h)) {
        if (h->gaming_extras && h->running) {
            gx_send(h, h->gx_paused ? "resume" : "pause", NULL);
            h->gx_paused = !h->gx_paused;
        }
    } else if (idx == gx_save_row(h)) {
        if (h->gaming_extras && h->running) gx_send(h, "save", "quick");
    } else if (idx == gx_load_row(h)) {
        if (h->gaming_extras && h->running) gx_send(h, "load", "quick");
    } else if (idx == gx_rewind_row(h)) {
        if (h->gaming_extras && h->running) gx_send(h, "rewind", "back");
    } else if (play_row_visible(h) && idx == play_row_index(h)) {
        if (h->play_mode && h->play_running) {
            stop_runner(h);
            h->play_running = 0;
            play_load_games(h);
        } else if (h->play_mode) {
            h->play_mode = 0;
            h->play_running = 0;
            h->play_cat_open = 0;
            if (allow_start) start_runner(h);
        } else {
            h->play_mode = 1;
            h->play_running = 0;
            h->play_cat_open = 0;
            if (!h->store_build) h->system = SYS_REPRISE;
            stop_runner(h);
            play_load_games(h);
        }
        h->quick_menu_open = 0;
    } else if (h->store_build && idx == store_dev_row_index(h)) {
        char picked[1024] = "";
        const char *zip = getenv("VPOD_FIRMWARE_ZIP");
        if (!zip || !*zip) {
            static const char *const cmds[] = {
                "zenity --file-selection --title=\"Install Firmware\" "
                "--file-filter=\"Firmware archives | *.zip *.bin\" 2>/dev/null",
                "kdialog --getopenfilename $HOME \"*.zip *.bin|Firmware archives\" "
                "--title \"Install Firmware\" 2>/dev/null",
                NULL,
            };
            for (int i = 0; cmds[i]; i++) {
                FILE *fp = popen(cmds[i], "r");
                if (!fp) continue;
                if (fgets(picked, sizeof picked, fp)) {
                    char *nl = strpbrk(picked, "\r\n");
                    if (nl) *nl = 0;
                }
                pclose(fp);
                if (picked[0]) break;
            }
            zip = picked;
        }
        if (zip && *zip) {
            char out[512] = "";
            if (gm_tool2(h->catalog_tool, "install-firmware", zip, NULL, out, sizeof out) == 0) {
                h->dev_unlocked = 1;
                if (h->play_mode) play_load_games(h);
            }
        }
    } else if (idx == storage_row_index(h)) {
        cycle_storage(h, restart_runner);
    } else if (idx == calendar_row_index(h)) {
        h->quick_menu_open = 0;
        calendar_import(h, restart_runner);
    } else if (update_row_visible(h) && idx == update_row_index(h)) {
        h->quick_menu_open = 0;
        host_update_reprise(h, restart_runner);
    } else if (repriseos_row_visible(h) && idx == quit_idx - 1) {
        h->repriseos = !h->repriseos;
        settings_set_bool(h->settings_path, "repriseos", h->repriseos);
        if (restart_runner) start_runner(h);
    } else if (idx == battery_row_index(h)) {
        h->battery_passthrough = !h->battery_passthrough;
        settings_set_bool(h->settings_path, "battery_passthrough", h->battery_passthrough);
        host_power_publish(h);
    } else if (idx == quit_idx) {
        h->quick_menu_open = 0;
        return 1;
    }
    return 0;
}

static int run_self_test(void) {
    init_state(&g_host);
    g_host.self_test = 1;
    /* The shell checks below expect the player, not the Play shelf overlay;
     * the Play section turns play_mode on for its own rows. */
    g_host.play_mode = 0;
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

    /* Storage row: label matches the chosen location. */
    {
        char lbl[64];
        quick_menu_label(&g_host, storage_row_index(&g_host), lbl, sizeof lbl);
        if (strncmp(lbl, "STORAGE: ", 9) != 0) return 91;
        snprintf(g_host.storage_location, sizeof g_host.storage_location, "/media/sd");
        quick_menu_label(&g_host, storage_row_index(&g_host), lbl, sizeof lbl);
        if (strcmp(lbl, "STORAGE: SD CARD") != 0) return 92;
        g_host.storage_claim_failed = 1; /* a vanished card place says so */
        quick_menu_label(&g_host, storage_row_index(&g_host), lbl, sizeof lbl);
        if (strcmp(lbl, "STORAGE: NOT FOUND") != 0) return 93;
        g_host.storage_claim_failed = 0;
        g_host.storage_location[0] = '\0';
    }

    /* RepriseOS toggle: one iPod Classic row in the selector; the settings
     * row swaps the body and persists. */
    {
        char lbl[64], body[1200];
        g_host.system = SYS_REPRISE;
        g_host.repriseos = 1;
        if (g_host.store_build && !g_host.dev_unlocked &&
            quick_menu_count(&g_host) != 15) return 93;  /* App Store build: no toggle */
        g_host.dev_unlocked = 1;
        if (quick_menu_count(&g_host) != 16) return 93;
        quick_menu_label(&g_host, calendar_row_index(&g_host), lbl, sizeof lbl);
        if (strcmp(lbl, "CALENDAR: IMPORT") != 0) return 111;
        /* Regular vPod has no Play row; the vPod Play variety shows its own. */
        quick_menu_label(&g_host, play_row_index(&g_host), lbl, sizeof lbl);
        if (strcmp(lbl, "PLAY: OFF") == 0) return 148;
        g_host.play_mode = 1;
        if (quick_menu_count(&g_host) != 17) return 151;
        quick_menu_label(&g_host, play_row_index(&g_host), lbl, sizeof lbl);
        if (strncmp(lbl, "PLAY: ", 6) != 0) return 152;
        g_host.play_mode = 0;
        if (!g_host.store_build) {
            quick_menu_label(&g_host, update_row_index(&g_host), lbl, sizeof lbl);
            if (strcmp(lbl, "UPDATE: REPRISEO") != 0) return 149;
        }
        quick_menu_label(&g_host, quick_menu_count(&g_host) - 2, lbl, sizeof lbl);
        if (strcmp(lbl, "REPRISEOS: ON") != 0) return 94;
        if (quick_menu_activate(&g_host, quick_menu_count(&g_host) - 2, 0) != 0 ||
            g_host.repriseos != 0 ||
            settings_get_bool(g_host.settings_path, "repriseos", 1) != 0) return 95;
        quick_menu_label(&g_host, quick_menu_count(&g_host) - 2, lbl, sizeof lbl);
        if (strcmp(lbl, "REPRISEOS: OFF") != 0) return 96;
        resolve_body(&g_host, body, sizeof body);
        if (!strstr(body, "osos.bin")) return 97;
        /* The selector never offers the stock firmware as its own row. */
        g_host.system = SYS_OSOS;
        cycle_system(&g_host);
        if (g_host.system == SYS_OSOS) return 98;
        g_host.system = SYS_REPRISE;
        g_host.repriseos = 1;
        resolve_body(&g_host, body, sizeof body);
        if (!strstr(body, "reprise.bin")) return 99;
    }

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

    /* Host GUID and folder-drive staging */
    if (strlen(host_guid()) != 16) return 33;
    static char selftest_drive[] = "/tmp/vpod-host-selftest-drive";
    mkdir_p_simple(selftest_drive);
    g_host.folder_path = selftest_drive;
    g_host.disk_path = NULL;
    g_host.system = SYS_REPRISE;
    folder_init(&g_host);
    char probe[160];
    snprintf(probe, sizeof probe, "%s/Import", selftest_drive);
    if (access(probe, F_OK) != 0) return 34;
    snprintf(probe, sizeof probe, "%s/Reprise/Firmware", selftest_drive);
    if (access(probe, F_OK) != 0) return 35;
    g_host.folder_path = NULL;

    /* Host battery passthrough: real battery/AC, no battery, toggle off. */
    if (!has_cap(&g_host, VPOD_CAP_CHARGING)) return 36;
    {
        char root[] = "/tmp/vpod-host-selftest-power-XXXXXX";
        if (!mkdtemp(root)) return 37;
        char dir[1200], p[1300], buf[512];
        snprintf(dir, sizeof dir, "%s/BAT0", root);
        mkdir_p_simple(dir);
        snprintf(p, sizeof p, "%s/capacity", dir);
        write_file_atomic(p, "63\n");
        snprintf(p, sizeof p, "%s/status", dir);
        write_file_atomic(p, "Charging\n");
        snprintf(dir, sizeof dir, "%s/AC", root);
        mkdir_p_simple(dir);
        snprintf(p, sizeof p, "%s/online", dir);
        write_file_atomic(p, "1\n");
        /* A peripheral battery (scope Device) must not win over BAT0. */
        snprintf(dir, sizeof dir, "%s/hidpp_battery_0", root);
        mkdir_p_simple(dir);
        snprintf(p, sizeof p, "%s/type", dir);
        write_file_atomic(p, "Battery\n");
        snprintf(p, sizeof p, "%s/scope", dir);
        write_file_atomic(p, "Device\n");
        snprintf(p, sizeof p, "%s/capacity", dir);
        write_file_atomic(p, "15\n");
        snprintf(p, sizeof p, "%s/status", dir);
        write_file_atomic(p, "Discharging\n");
        setenv("VPOD_HOST_POWER_DIR", root, 1);
        HostPower hp;
        host_power_read(&hp);
        if (!hp.present || hp.percent != 63 || !hp.charging || !hp.external ||
            strcmp(hp.status, "Charging") != 0) return 38;
        snprintf(p, sizeof p, "%s/BAT0/status", root);
        write_file_atomic(p, "Full\n");
        host_power_read(&hp);
        if (!hp.full || hp.charging || !hp.external || strcmp(hp.status, "Full") != 0) return 39;
        write_file_atomic(p, "Discharging\n");
        snprintf(p, sizeof p, "%s/AC/online", root);
        write_file_atomic(p, "0\n");
        host_power_read(&hp);
        if (hp.external || hp.charging || hp.percent != 63 ||
            strcmp(hp.status, "Discharging") != 0) return 40;

        snprintf(g_host.power_json_path, sizeof g_host.power_json_path, "%s/rt/power.json", root);
        snprintf(g_host.power_supply_dir, sizeof g_host.power_supply_dir, "%s/rt/power_supply", root);
        g_host.battery_passthrough = 1;
        snprintf(p, sizeof p, "%s/BAT0/status", root);
        write_file_atomic(p, "Charging\n");
        host_power_publish(&g_host);
        if (read_small_text(g_host.power_json_path, buf, sizeof buf) <= 0) return 41;
        if (!strstr(buf, "\"has_battery\":true") || !strstr(buf, "\"external_power\":true") ||
            !strstr(buf, "\"percent\":63") || !strstr(buf, "\"charging\":true") ||
            !strstr(buf, "\"status\":\"Charging\"") || !strstr(buf, "\"full_latched\":false")) return 42;
        snprintf(p, sizeof p, "%s/AC/online", g_host.power_supply_dir);
        if (read_small_text(p, buf, sizeof buf) <= 0 || strcmp(buf, "0") != 0) return 43;
        g_host.battery_passthrough = 0;
        host_power_publish(&g_host);
        if (read_small_text(g_host.power_json_path, buf, sizeof buf) <= 0) return 44;
        if (strcmp(buf, "{\"battery\":{\"enabled\":false}}") != 0) return 45;
        if (read_small_text(p, buf, sizeof buf) <= 0 || strcmp(buf, "0") != 0) return 46;
        snprintf(dir, sizeof dir, "%s/nobat", root);
        mkdir_p_simple(dir);
        setenv("VPOD_HOST_POWER_DIR", dir, 1);
        g_host.battery_passthrough = 1;
        host_power_publish(&g_host);
        if (read_small_text(g_host.power_json_path, buf, sizeof buf) <= 0) return 47;
        if (strcmp(buf, "{\"battery\":{\"has_battery\":false}}") != 0) return 48;
        if (read_small_text(p, buf, sizeof buf) <= 0 || strcmp(buf, "0") != 0) return 49;
        /* A system battery not named BAT* (macsmc-battery) is used as fallback. */
        snprintf(dir, sizeof dir, "%s/macsmc", root);
        mkdir_p_simple(dir);
        snprintf(p, sizeof p, "%s/macsmc-battery", dir);
        mkdir_p_simple(p);
        snprintf(p, sizeof p, "%s/macsmc-battery/type", dir);
        write_file_atomic(p, "Battery\n");
        snprintf(p, sizeof p, "%s/macsmc-battery/scope", dir);
        write_file_atomic(p, "System\n");
        snprintf(p, sizeof p, "%s/macsmc-battery/capacity", dir);
        write_file_atomic(p, "42\n");
        snprintf(p, sizeof p, "%s/macsmc-battery/status", dir);
        write_file_atomic(p, "Discharging\n");
        setenv("VPOD_HOST_POWER_DIR", dir, 1);
        host_power_read(&hp);
        if (!hp.present || hp.percent != 42 || hp.external ||
            strcmp(hp.status, "Discharging") != 0) return 58;
        unsetenv("VPOD_HOST_POWER_DIR");

        /* Settings file: default ON, off persists, other keys kept. */
        char sp[1024];
        snprintf(sp, sizeof sp, "%s/settings.conf", root);
        if (settings_get_bool(sp, "battery_passthrough", 1) != 1) return 50;
        write_file_atomic(sp, "theme=dark\n");
        if (settings_set_bool(sp, "battery_passthrough", 0) != 0) return 51;
        if (settings_get_bool(sp, "battery_passthrough", 1) != 0) return 52;
        if (read_small_text(sp, buf, sizeof buf) <= 0 || !strstr(buf, "theme=dark")) return 53;
        if (settings_set_bool(sp, "battery_passthrough", 1) != 0 ||
            settings_get_bool(sp, "battery_passthrough", 0) != 1) return 54;
        /* Quick Menu battery row toggles and persists. */
        snprintf(g_host.settings_path, sizeof g_host.settings_path, "%s", sp);
        g_host.battery_passthrough = 1;
        int bi = battery_row_index(&g_host);
        if (quick_menu_activate(&g_host, bi, 0) != 0 || g_host.battery_passthrough != 0) return 55;
        if (settings_get_bool(sp, "battery_passthrough", 1) != 0) return 56;
        if (quick_menu_activate(&g_host, bi, 0) != 0 || g_host.battery_passthrough != 1) return 57;
    }


    /* vPod Play: game shelf metadata, launch request and Add More catalog. */
    {
        char tool[256], logp[256], pdrive[] = "/tmp/vpod-host-selftest-play-XXXXXX";
        snprintf(tool, sizeof tool, "/tmp/vpod-host-selftest-catalog-%ld.sh", (long)getpid());
        snprintf(logp, sizeof logp, "/tmp/vpod-host-selftest-catalog-%ld.log", (long)getpid());
        unlink(logp);
        FILE *f = fopen(tool, "w");
        if (!f) return 150;
        fprintf(f, "#!/bin/sh\n"
                   "log=\"%s\"\n"
                   "case \"$1\" in\n"
                   "  --list) printf 'clickwheel\\t22020\\tAsphalt 4\\t1.0\\t100\\t-\\n"
                   "game\\tdemo\\tDemo Game\\t1.2\\t200\\t-\\n"
                   "app\\tcalc\\tCalc\\t1.0\\t300\\t-\\n"
                   "extension\\tequalizer\\tEqualizer\\t0.2.1\\t400\\t-\\n'; exit 0 ;;\n"
                   "  --refresh-catalog) exit 0 ;;\n"
                   "  --play-list) printf '22020\\tAsphalt 4\\t1.0\\tGameloft\\t2008-12-02\\tRace your car.\\t\\t/tmp\\n"
                   "demo\\tDemo Game\\t1.2\\tTest Dev\\t2008-01-02\\tPuzzle game.\\t\\t/tmp\\n'; exit 0 ;;\n"
                   "  --stage) echo \"stage $2 $3\" >> \"$log\"; exit 0 ;;\n"
                   "  --apply) echo \"apply\" >> \"$log\"; exit 0 ;;\n"
                   "  --install-file) echo \"install-file $2\" >> \"$log\"; printf 'ok\\tgame\\tdemo\\tLocal Game\\n'; exit 0 ;;\n"
                   "  --update-reprise) echo \"update-reprise\" >> \"$log\"; exit 0 ;;\n"
                   "esac\n"
                   "exit 1\n", logp);
        fclose(f);
        chmod(tool, 0755);
        if (!mkdtemp(pdrive)) return 150;
        int old_store = g_host.store_build;
        const char *oldf = getenv("VPOD_FOLDER");
        char savef[512] = "";
        if (oldf) snprintf(savef, sizeof savef, "%s", oldf);
        setenv("VPOD_FOLDER", pdrive, 1);
        unsetenv("VPOD_DISK");
        g_host.catalog_tool = tool;
        g_host.system = SYS_REPRISE;
        g_host.store_build = 0;
        g_host.folder_path = NULL;
        g_host.disk_path = NULL;
        g_host.play_mode = 1;
        g_host.play_running = 0;
        g_host.play_sel = 0;
        play_load_games(&g_host);
        if (g_host.play_count != 2) return 151;
        if (strcmp(g_host.play_games[0].name, "Asphalt 4") != 0) return 152;
        if (strcmp(g_host.play_games[0].publisher, "Gameloft") != 0) return 153;
        if (play_total(&g_host) != 3) return 154;
        play_move(&g_host, -1);
        if (g_host.play_sel != 2) return 155;
        play_move(&g_host, 1);
        if (g_host.play_sel != 0) return 156;
        char rvx[600], req[700], dst[700], cmd[512];
        snprintf(rvx, sizeof rvx, "%s/fake-launcher.rvx", pdrive);
        write_file_atomic(rvx, "RVX-launcher\n");
        setenv("VPOD_PLAY_RVX", rvx, 1);
        play_activate(&g_host);
        if (!g_host.play_running) return 157;
        snprintf(req, sizeof req, "%s/Reprise/Data/Extensions/play-launcher/request", pdrive);
        snprintf(dst, sizeof dst, "%s/Reprise/Extensions/play-launcher.rvx", pdrive);
        if (read_small_text(req, cmd, sizeof cmd) <= 0 || !strstr(cmd, "22020")) return 158;
        if (access(dst, R_OK) != 0) return 159;
        {
            char usb[1400];
            unsigned char sbuf[8];
            snprintf(usb, sizeof usb,
                     "%s/Reprise/Data/Extensions/usb-debug/.settings/0003", pdrive);
            int fd = open(usb, O_RDONLY);
            if (fd < 0) return 166;
            ssize_t n = read(fd, sbuf, sizeof sbuf);
            close(fd);
            if (n != 6 || sbuf[0] != 0x01 || sbuf[1] != 0x04 || sbuf[2] != 0x01) return 167;
        }
        g_host.play_running = 0;
        g_host.play_sel = g_host.play_count;
        play_activate(&g_host);
        if (!g_host.play_cat_open || g_host.play_cat_count != 2) return 160;
        play_cat_move(&g_host, 1);
        if (g_host.play_cat_sel != 1) return 161;
        play_cat_activate(&g_host, 1);
        if (!strstr(g_host.play_cat_status, "Demo Game INSTALLED")) return 162;
        char gamelog[1024] = "";
        if (read_small_text(logp, gamelog, sizeof gamelog) <= 0 ||
            !strstr(gamelog, "stage game demo") || !strstr(gamelog, "apply")) return 163;
        /* Local ZIP import row in the Add More overlay. */
        char lz[600];
        snprintf(lz, sizeof lz, "%s/local.zip", pdrive);
        write_file_atomic(lz, "PK");
        setenv("VPOD_GAME_ZIP", lz, 1);
        g_host.play_cat_sel = g_host.play_cat_count;
        play_cat_activate(&g_host, g_host.play_cat_count);
        if (!strstr(g_host.play_status, "LOCAL GAME INSTALLED")) return 164;
        if (read_small_text(logp, gamelog, sizeof gamelog) <= 0 ||
            !strstr(gamelog, "install-file")) return 165;
        unsetenv("VPOD_GAME_ZIP");
        unsetenv("VPOD_PLAY_RVX");
        if (savef[0]) setenv("VPOD_FOLDER", savef, 1);
        else unsetenv("VPOD_FOLDER");
        g_host.play_mode = 0;
        g_host.play_running = 0;
        g_host.play_cat_open = 0;
        g_host.store_build = old_store;
        g_host.folder_path = NULL;
        unlink(tool);
        unlink(logp);
    }

    /* Alpine material: Alpine Night unless VPOD_THEME=light. */
    {
        const char *saved = getenv("VPOD_THEME");
        char keep[32] = "";
        if (saved) snprintf(keep, sizeof keep, "%s", saved);
        unsetenv("VPOD_THEME");
        if (!detect_alpine_dark()) return 200;
        setenv("VPOD_THEME", "light", 1);
        if (detect_alpine_dark()) return 201;
        setenv("VPOD_THEME", "dark", 1);
        if (!detect_alpine_dark()) return 202;
        if (keep[0]) setenv("VPOD_THEME", keep, 1);
        else unsetenv("VPOD_THEME");
    }

    /* Gaming Extras: toggle row, gx.cmd, gx.state mirror, Now Playing. */
    {
        char rt[] = "/tmp/vpod-alpine-selftest-rt-XXXXXX";
        if (!mkdtemp(rt)) return 210;
        snprintf(g_host.runtime_dir, sizeof g_host.runtime_dir, "%s/", rt);
        snprintf(g_host.settings_path, sizeof g_host.settings_path, "%s/settings.conf", rt);
        g_host.gaming_extras = 0;
        g_host.running = 0;
        g_host.gx_paused = 0;
        g_host.gx_seq_n = 0;
        char lbl[96];
        int gi = gx_toggle_row(&g_host);
        quick_menu_label(&g_host, gi, lbl, sizeof lbl);
        if (strcmp(lbl, "GAMING EXTRAS: OFF") != 0) return 211;
        if (quick_menu_activate(&g_host, gi, 0) != 0 || !g_host.gaming_extras) return 212;
        if (settings_get_bool(g_host.settings_path, "gaming_extras", 0) != 1) return 213;
        quick_menu_label(&g_host, gi, lbl, sizeof lbl);
        if (strcmp(lbl, "GAMING EXTRAS: ON") != 0) return 214;
        quick_menu_label(&g_host, gx_pause_row(&g_host), lbl, sizeof lbl);
        if (strcmp(lbl, "PAUSE: NO GUEST") != 0) return 215;

        /* Commands are one line per file, renamed atomically to gx.cmd. */
        g_host.running = 1;
        char cmdp[1300], cmdtxt[256], statep[1300];
        snprintf(cmdp, sizeof cmdp, "%sgx.cmd", g_host.runtime_dir);
        if (quick_menu_activate(&g_host, gx_pause_row(&g_host), 0) != 0 || !g_host.gx_paused) return 216;
        if (read_small_text(cmdp, cmdtxt, sizeof cmdtxt) <= 0 || !strstr(cmdtxt, "1 pause")) return 217;
        quick_menu_label(&g_host, gx_pause_row(&g_host), lbl, sizeof lbl);
        if (strcmp(lbl, "RESUME") != 0) return 218;
        if (quick_menu_activate(&g_host, gx_save_row(&g_host), 0) != 0) return 219;
        if (read_small_text(cmdp, cmdtxt, sizeof cmdtxt) <= 0 || !strstr(cmdtxt, "2 save quick")) return 220;
        if (quick_menu_activate(&g_host, gx_load_row(&g_host), 0) != 0) return 221;
        if (read_small_text(cmdp, cmdtxt, sizeof cmdtxt) <= 0 || !strstr(cmdtxt, "3 load quick")) return 222;
        if (quick_menu_activate(&g_host, gx_rewind_row(&g_host), 0) != 0) return 223;
        if (read_small_text(cmdp, cmdtxt, sizeof cmdtxt) <= 0 || !strstr(cmdtxt, "4 rewind back")) return 224;
        if (quick_menu_activate(&g_host, gx_pause_row(&g_host), 0) != 0 || g_host.gx_paused) return 225;
        if (read_small_text(cmdp, cmdtxt, sizeof cmdtxt) <= 0 || !strstr(cmdtxt, "5 resume")) return 226;
        if (access("/tmp/gx.cmd.tmp", F_OK) == 0) return 227;   /* no temp left behind */

        /* gx.state mirror drives the dock and the Rewind row. */
        snprintf(statep, sizeof statep, "%sgx.state", g_host.runtime_dir);
        write_file_atomic(statep, "enabled=1\npaused=1\nseq=7\nlast=saved quick\n"
                                  "slots=quick,slot1\nrewind_frames=24\n");
        gx_state_read(&g_host);
        if (!g_host.gx_enabled || !g_host.gx_paused || g_host.gx_rewind_frames != 24) return 228;
        if (strcmp(g_host.gx_last, "saved quick") != 0) return 229;
        if (strcmp(g_host.gx_slots, "quick,slot1") != 0) return 230;
        quick_menu_label(&g_host, gx_rewind_row(&g_host), lbl, sizeof lbl);
        if (strcmp(lbl, "REWIND BACK (24)") != 0) return 231;

        /* Now Playing: path in $RUNNER_TMP/nowplaying, state from PLAYSTATE. */
        char npp[1300];
        snprintf(npp, sizeof npp, "%snowplaying", g_host.runtime_dir);
        write_file_atomic(npp, "/Music/My Song - Artist.mp3\n3\n");
        nowplaying_read(&g_host);
        if (strcmp(g_host.now_track, "My Song - Artist") != 0) return 232;
        g_host.now_playing = 1;
        char sum[96];
        nowplaying_summary(&g_host, sum, sizeof sum);
        if (strcmp(sum, "PLAYING  My Song - Artist") != 0) return 233;
        g_host.now_playing = 0;
        nowplaying_summary(&g_host, sum, sizeof sum);
        if (strcmp(sum, "PAUSED  My Song - Artist") != 0) return 234;
        write_file_atomic(npp, "(none)\n0\n");
        nowplaying_read(&g_host);
        if (g_host.now_track[0]) return 235;
        g_host.now_track[0] = 0;

        /* Dock renders in both Alpine materials with the game/pause pills. */
        g_host.gaming_extras = 1;
        g_host.gx_paused = 1;
        g_host.hold_on = 1;
        g_host.has_frame = 1;
        for (int dark = 0; dark <= 1; dark++) {
            g_host.theme_dark = dark;
            g_host.theme_target = dark;
            g_host.theme_mix = dark ? 1.0f : 0.0f;
            render_shell(&g_host);
            VRect d = { g_host.screen_rect.x + 12, g_host.screen_rect.y + PANEL_H + 10,
                        PANEL_W - 24, 46 };
            if (g_host.canvas[(d.y + 4) * WIN_W + d.x + 4] == g_host.canvas[(d.y + 20) * WIN_W + d.x + 4])
                return 236;
        }
        g_host.hold_on = 0;
        g_host.gx_paused = 0;
        g_host.theme_dark = 1;
        g_host.theme_target = 1;
        g_host.theme_mix = 1.0f;
        g_host.running = 0;
    }

    /* vPod Play no-GUI boot + exit: the launcher status file decides when the
     * guest is painted (launched) and when the shelf comes back (exit). */
    {
        char drv[] = "/tmp/vpod-alpine-selftest-play2-XXXXXX";
        if (!mkdtemp(drv)) return 240;
        char dir[1200], stp[1300], msg[160];
        snprintf(dir, sizeof dir, "%s/Reprise/Data/Extensions/play-launcher", drv);
        mkdir_p_simple(dir);
        snprintf(stp, sizeof stp, "%s/status", dir);
        g_host.folder_path = drv;
        g_host.play_mode = 1;
        g_host.play_running = 1;
        g_host.play_visible = 0;
        g_host.play_expose = 0;
        if (!play_shelf_shown(&g_host)) return 241;      /* still boots without painting */
        write_file_atomic(stp, "launched 22020 row 1\n");
        if (play_launcher_status(&g_host, msg, sizeof msg) != 1) return 242;
        g_host.play_visible = 1;
        if (play_shelf_shown(&g_host)) return 243;       /* the game is on screen now */
        write_file_atomic(stp, "exit\n");
        if (play_launcher_status(&g_host, msg, sizeof msg) != 2) return 244;
        write_file_atomic(stp, "no-game\n");
        if (play_launcher_status(&g_host, msg, sizeof msg) != 3) return 245;
        g_host.play_visible = 0;
        g_host.play_expose = 1;
        if (play_shelf_shown(&g_host)) return 246;       /* Expose full firmware paints the boot */
        g_host.play_expose = 0;
        g_host.play_mode = 0;
        g_host.play_running = 0;
        g_host.play_visible = 0;
        g_host.folder_path = NULL;
    }

    /* Fork backup guard: a Rockbox fork folder is copied before a change. */
    {
        char drv[] = "/tmp/vpod-alpine-selftest-bk-XXXXXX";
        if (!mkdtemp(drv)) return 250;
        char p[1300], inside[1400];
        snprintf(p, sizeof p, "%s/.rockbox", drv);
        mkdir_p_simple(p);
        snprintf(inside, sizeof inside, "%s/config.cfg", p);
        write_file_atomic(inside, "volume: 7\n");
        g_host.folder_path = drv;
        char berr[160];
        if (fork_backup_guard(&g_host, berr, sizeof berr) != 0) return 251;
        char glob[1400];
        snprintf(glob, sizeof glob, "%s/.vpod-store/backups", drv);
        DIR *d = opendir(glob);
        if (!d) return 252;
        int found = 0, found_json = 0;
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.') continue;
            char cfg[1600], jpath[1600], buf[64];
            snprintf(cfg, sizeof cfg, "%s/%s/.rockbox/config.cfg", glob, e->d_name);
            snprintf(jpath, sizeof jpath, "%s/%s/backup.json", glob, e->d_name);
            if (read_small_text(cfg, buf, sizeof buf) > 0 && strstr(buf, "volume: 7")) found = 1;
            if (access(jpath, F_OK) == 0) found_json = 1;
        }
        closedir(d);
        if (!found || !found_json) return 253;
        /* Shared 2- and 5-field install progress parsing and formatting. */
        snprintf(g_host.gm_progress_path, sizeof g_host.gm_progress_path, "%s/progress", drv);
        write_file_atomic(g_host.gm_progress_path, "45\tDOWNLOADING\n");
        gm_progress_read(&g_host);
        if (g_host.gm_percent != 45 || strcmp(g_host.gm_phase, "DOWNLOADING") != 0
            || g_host.gm_bytes_done != -1) return 254;
        write_file_atomic(g_host.gm_progress_path, "42\tDOWNLOADING\t12918456\t36909875\t161\n");
        gm_progress_read(&g_host);
        char bline[64], eline[64];
        gm_bytes_line(&g_host, bline, sizeof bline);
        gm_eta_line(&g_host, eline, sizeof eline);
        if (g_host.gm_percent != 42 || g_host.gm_bytes_done != 12918456
            || !strstr(bline, "12.3 of 35.2 MB") || strcmp(eline, "2:41 remaining") != 0)
            return 255;
        g_host.gm_progress_path[0] = 0;
        g_host.folder_path = NULL;
    }

    /* USB import: mounted volumes under VPOD_USB_ROOTS are found. */
    {
        char root[] = "/tmp/vpod-alpine-selftest-usb-XXXXXX";
        if (!mkdtemp(root)) return 260;
        char vol[1200], mus[1300];
        snprintf(vol, sizeof vol, "%s/USBDISK", root);
        snprintf(mus, sizeof mus, "%s/Music", vol);
        mkdir_p_simple(mus);
        setenv("VPOD_USB_ROOTS", root, 1);
        char vols[8][1024];
        int n = usb_find_volumes(vols, 8);
        if (n != 1 || strcmp(vols[0], vol) != 0) return 261;
        unsetenv("VPOD_USB_ROOTS");
    }

    printf("vpod-host self-test: PASS (shell=%dx%d, system=%s, mode=%s, store=%d, theme=%s, hold=left, wheel=absolute, quickmenu=ok, drive=folder, storage=store-row, battery=passthrough, play=shelf, gaming-extras=ok, nowplaying=ok, compose=ok, fork-backup=ok, usb-import=ok)\n",
           WIN_W, WIN_H, SYS_NAMES[g_host.system],
           g_host.accurate_mode ? "accurate" : "performance",
           g_host.store_build,
           g_host.theme_dark ? "dark" : "light");
    return 0;
}

/* Headless frame compose: render the Alpine shell around a synthetic 320x240
 * guest card and write it as a binary PPM, so the bespoke chrome can be
 * reviewed (and captured as evidence) without a display. The guest panel is
 * a placeholder card, never a redrawn guest. */
static int compose_frame(HostState *h, const char *out, const char *theme, const char *what) {
    init_state(h);
    int wants_light = theme && strcmp(theme, "light") == 0;
    h->theme_dark = !wants_light;
    h->theme_target = h->theme_dark;
    h->theme_mix = h->theme_dark ? 1.0f : 0.0f;
    palette_mix(&h->pal, h->theme_dark, h->theme_mix);
    for (int y = 0; y < PANEL_H; y++) {
        for (int x = 0; x < PANEL_W; x++) {
            int r = 20 + (x * 150) / PANEL_W;
            int g = 90 + (y * 120) / PANEL_H;
            int b = 150 + ((PANEL_W - x) * 80) / PANEL_W;
            h->panel_argb[y * PANEL_W + x] = argb(255, (uint8_t)r, (uint8_t)g, (uint8_t)b);
        }
    }
    h->has_frame = 1;
    if (what && strcmp(what, "menu") == 0) {
        h->quick_menu_open = 1;
        h->quick_menu_sel = gx_toggle_row(h);
    } else if (what && strcmp(what, "shelf") == 0) {
        h->play_mode = 1;
        h->play_running = 0;
        h->play_count = 0;
        h->play_status[0] = 0;
    } else if (what && strcmp(what, "nowplaying") == 0) {
        snprintf(h->now_track, sizeof h->now_track, "Northern Lights");
        h->now_playing = 1;
        h->hold_on = 1;
        h->gaming_extras = 1;
        h->gx_paused = 1;
        snprintf(h->gx_last, sizeof h->gx_last, "saved quick");
    } else {
        h->gaming_extras = 1;
    }
    render_shell(h);
    FILE *f = fopen(out, "wb");
    if (!f) {
        fprintf(stderr, "vpod-host: --compose-frame: cannot write %s\n", out);
        return 1;
    }
    fprintf(f, "P6\n%d %d\n255\n", WIN_W, WIN_H);
    for (int i = 0; i < WIN_W * WIN_H; i++) {
        uint32_t c = h->canvas[i];
        unsigned char rgb[3] = { (unsigned char)((c >> 16) & 0xffu),
                                 (unsigned char)((c >> 8) & 0xffu),
                                 (unsigned char)(c & 0xffu) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    printf("vpod-host: composed %s (%dx%d, %s, %s)\n", out, WIN_W, WIN_H,
           h->theme_dark ? "dark" : "light", what ? what : "player");
    return 0;
}

static void print_usage(void) {
    printf("vpod-host (vPod Alpine Linux armv7 host)\n"
           "  --self-test             verify the Alpine shell, palette, input, Play, Gaming Extras and Now Playing\n"
           "  --system NAME           select iPod Classic (reprise, default), rockbox, podbox, rockpod;\n"
           "                          osos means iPod Classic with the stock firmware\n"
           "  --play                  start in the vPod Play game shelf (same as VPOD_PLAY=1)\n"
           "  --mode performance|accurate\n"
           "  --sync SRC MNT          import audio into MNT and rebuild iTunesDB\n"
           "  --import SRC MNT        same as --sync, with the guest stopped\n"
           "  --import-usb [SRC] [MNT] import music from a mounted USB volume into the drive\n"
           "  --youtube VERB [ARG]    invoke YouTube Music host bridge\n"
           "  --get-more VERB [ARG]   invoke extension catalog host bridge\n"
           "  --import-calendar FILE [MNT] import an .ics calendar into MNT/Calendars\n"
           "  --now-playing           print the guest's Now Playing track and play state\n"
           "  --gx VERB [ARG]         Gaming Extras: pause|resume|save SLOT|load SLOT|delete SLOT|\n"
           "                          rewind back|on|off|state\n"
           "  --compose-frame FILE [dark|light] [player|menu|shelf|nowplaying]\n"
           "                          write the Alpine shell as a PPM (headless screenshot)\n"
           "Environment:\n"
           "  VPOD_FOLDER=DIR         host folder used as the FAT32 iPod drive\n"
           "  VPOD_DRIVE_LOCATION=DIR user-chosen storage location (the folder is\n"
           "                          the drive; metadata lives in DIR/.vpod-store)\n"
           "  VPOD_DISK=FILE.img      legacy disk image fallback\n"
           "  VPOD_RUNNER=PATH        runner binary (default: beside vpod-host)\n"
           "  VPOD_BODY=PATH          guest body (default: reprise.bin beside host)\n"
           "  VPOD_FIRMWARE=FILE      Firmware-38.9.0.5 firmware partition for fonts\n"
           "  VPOD_PREFERENCES_SEED=F seed Preferences for a fresh drive\n"
           "  VPOD_EXTENSIONS_DIR=DIR desktop .rvx extensions to stage\n"
           "  VPOD_PODIUM_LIBRARY=P   podium-library used by --sync/--import\n"
           "  VPOD_VIDEO=PATH         podium-video H.264 helper\n"
           "  VPOD_AUDIO_CMD=CMD       audio sink; CMD gets the rate as %%d\n"
           "  VPOD_THEME=light|dark   Alpine Ice or Alpine Night (default Alpine Night)\n"
           "  VPOD_STORE_BUILD=1      Rockbox UI Simulator store flavour\n"
           "  VPOD_BATTERY_PASSTHROUGH=0|1  host battery/charging passthrough (default 1)\n"
           "  VPOD_REPRISEOS=0|1      iPod Classic boots RepriseOS (default 1) or the stock firmware\n"
           "  VPOD_GAMING_EXTRAS=0|1  Gaming Extras (default ON in vPod Play, OFF in vPod)\n"
           "  VPOD_SETTINGS_FILE=PATH settings file (default $XDG_CONFIG_HOME/vpod/settings.conf)\n"
           "  VPOD_HOST_POWER_DIR=DIR power supplies read instead of /sys/class/power_supply\n"
           "  RUNNER_TMP=DIR/         runner scratch (gx.cmd, gx.state, nowplaying)\n"
           "  VPOD_PLAY=1             start in the vPod Play game shelf\n"
           "  VPOD_PLAY_RVX=PATH      play-launcher.rvx used by Play launches\n");
}

#ifdef VPOD_USE_SDL2
static void refresh_theme(HostState *h, int now_ms) {
    if (now_ms - h->theme_checked_ms < 2000) return;
    h->theme_checked_ms = now_ms;
    int target = detect_alpine_dark();
    if (target != h->theme_target) h->theme_target = target;
}

static void alpine_set_status(HostState *h, const char *fmt, ...) {
    char msg[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    snprintf(h->play_status, sizeof h->play_status, "%s", msg);
    fprintf(stderr, "vpod-host: %s\n", msg);
}

static void handle_drop_file(HostState *h, const char *path) {
    if (!h || !path || !*path) return;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    const char *ext = strrchr(base, '.');
    const char *drive = (h->folder_path && *h->folder_path) ? h->folder_path : getenv("VPOD_FOLDER");
    char out[4096];
    if (ext && (strcasecmp(ext, ".zip") == 0 || strcasecmp(ext, ".ipg") == 0)) {
        if (gm_tool2("vpod-install-ctl", "--install-file", path, NULL, out, sizeof out) == 0) {
            if (h->runner_pid > 0) stop_runner(h);
            gm_tool2("vpod-install-ctl", "--apply", NULL, NULL, out, sizeof out);
            if (h->play_mode && !h->play_running) play_load_games(h);
            else start_runner(h);
            alpine_set_status(h, "Installed %s.", base);
        } else {
            alpine_set_status(h, "Could not install %s.", base);
        }
    } else if (ext && strcasecmp(ext, ".ics") == 0 && drive && *drive) {
        char cal_dir[PATH_MAX], dst[PATH_MAX];
        snprintf(cal_dir, sizeof cal_dir, "%s/Calendars", drive);
        mkdir(cal_dir, 0755);
        snprintf(dst, sizeof dst, "%s/%s", cal_dir, base);
        FILE *fi = fopen(path, "rb"), *fo = fopen(dst, "wb");
        if (fi && fo) {
            char buf[4096]; size_t n;
            while ((n = fread(buf, 1, sizeof buf, fi)) > 0) fwrite(buf, 1, n, fo);
            fclose(fi); fclose(fo);
            alpine_set_status(h, "Imported calendar %s.", base);
        } else {
            if (fi) fclose(fi);
            if (fo) fclose(fo);
            alpine_set_status(h, "Could not import %s.", base);
        }
    } else if (strcasecmp(base, "reprise.bin") == 0 && drive && *drive) {
        char fw_dir[PATH_MAX], dst[PATH_MAX];
        snprintf(fw_dir, sizeof fw_dir, "%s/Reprise/Firmware", drive);
        mkdir(fw_dir, 0755);
        snprintf(dst, sizeof dst, "%s/reprise.bin", fw_dir);
        FILE *fi = fopen(path, "rb"), *fo = fopen(dst, "wb");
        if (fi && fo) {
            char buf[4096]; size_t n;
            while ((n = fread(buf, 1, sizeof buf, fi)) > 0) fwrite(buf, 1, n, fo);
            fclose(fi); fclose(fo);
            h->repriseos = 1;
            alpine_set_status(h, "Imported RepriseOS firmware.");
        } else {
            if (fi) fclose(fi);
            if (fo) fclose(fo);
            alpine_set_status(h, "Could not import reprise.bin.");
        }
    }
}

static void handle_sdl_controller_button(HostState *h, int btn, int down) {
    unsigned char ch = 0;
    switch (btn) {
    case SDL_CONTROLLER_BUTTON_A: ch = down ? 'C' : 'c'; break;
    case SDL_CONTROLLER_BUTTON_B:
    case SDL_CONTROLLER_BUTTON_DPAD_UP: ch = down ? 'M' : 'm'; break;
    case SDL_CONTROLLER_BUTTON_X:
    case SDL_CONTROLLER_BUTTON_Y:
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: ch = down ? 'P' : 'p'; break;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: ch = down ? 'B' : 'b'; break;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: ch = down ? 'F' : 'f'; break;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: if (down) ch = 'q'; break;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: if (down) ch = 'e'; break;
    case SDL_CONTROLLER_BUTTON_START:
        if (down) { h->quick_menu_open = !h->quick_menu_open; h->quick_menu_sel = 0; }
        return;
    default: return;
    }
    if (ch) send_key(h, ch);
}

static int run_sdl2_ui(HostState *h) {
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "vpod-host: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    /* Keep the player's screen awake while a guest runs (the guest's own idle
     * screen is what the person should see, not a blanked panel). */
    SDL_DisableScreenSaver();
    const char *win_title = h->store_build ? "Rockbox UI Simulator - Alpine" : "vPod - Alpine";
    SDL_Window *win = SDL_CreateWindow(win_title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       WIN_W, WIN_H, SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, WIN_W, WIN_H);
    SDL_EventState(SDL_SYSWMEVENT, SDL_IGNORE);
    SDL_GameController *gpad = NULL;
    float gpad_wheel_acc = 0.0f;
    for (int gi = 0; gi < SDL_NumJoysticks() && !gpad; gi++) {
        if (SDL_IsGameController(gi)) gpad = SDL_GameControllerOpen(gi);
    }
    if (h->play_mode) play_load_games(h);
    else start_runner(h);
    uint32_t last_tick = SDL_GetTicks();

    int quit = 0;
    while (!quit) {
        uint32_t now = SDL_GetTicks();
        refresh_theme(h, (int)now);
        {
            static uint32_t last_power_ms;
            if (now - last_power_ms >= 1000u) {
                last_power_ms = now;
                host_power_publish(h);
            }
        }
        {
            static uint32_t last_state_ms;
            if (now - last_state_ms >= 250u) {
                last_state_ms = now;
                gx_state_read(h);
                if (h->now_track_serial) nowplaying_read(h);
            }
        }
        /* vPod Play no-GUI boot and exit: follow the launcher's status file. */
        if (h->play_mode && h->play_running) {
            static uint32_t last_play_ms;
            if (now - last_play_ms >= 400u) {
                last_play_ms = now;
                char lmsg[160];
                int st = play_launcher_status(h, lmsg, sizeof lmsg);
                if (st == 1 && !h->play_visible) {
                    h->play_visible = 1;
                    h->play_status[0] = '\0';
                } else if (st == 2 || st == 3) {
                    stop_runner(h);
                    h->play_running = 0;
                    h->play_visible = 0;
                    h->running_tag[0] = '\0';
                    play_load_games(h);
                    snprintf(h->play_status, sizeof h->play_status, "%s",
                             st == 3 ? lmsg : "GAME EXITED - BACK TO SHELF");
                }
            }
        }
        float dt = (float)(now - last_tick) / 1000.0f;
        last_tick = now;
        if (dt > 0.1f) dt = 0.1f;
        if (gpad) {
            Sint16 rx = SDL_GameControllerGetAxis(gpad, SDL_CONTROLLER_AXIS_RIGHTX);
            float fx = (float)rx / 32767.0f;
            if (fabsf(fx) >= 0.28f) {
                gpad_wheel_acc += fx * 18.0f * (dt > 0.0f ? dt : 0.016f);
                while (gpad_wheel_acc >= 1.0f) { send_key(h, 'e'); gpad_wheel_acc -= 1.0f; }
                while (gpad_wheel_acc <= -1.0f) { send_key(h, 'q'); gpad_wheel_acc += 1.0f; }
            } else {
                gpad_wheel_acc = 0.0f;
            }
        }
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
            if (ev.type == SDL_DROPFILE && ev.drop.file) {
                handle_drop_file(h, ev.drop.file);
                SDL_free(ev.drop.file);
                continue;
            }
            if (ev.type == SDL_CONTROLLERDEVICEADDED && !gpad && SDL_IsGameController(ev.cdevice.which)) {
                gpad = SDL_GameControllerOpen(ev.cdevice.which);
                continue;
            }
            if (ev.type == SDL_CONTROLLERDEVICEREMOVED && gpad) {
                SDL_Joystick *js = SDL_GameControllerGetJoystick(gpad);
                if (js && SDL_JoystickInstanceID(js) == ev.cdevice.which) {
                    SDL_GameControllerClose(gpad);
                    gpad = NULL;
                }
                continue;
            }
            if (ev.type == SDL_CONTROLLERBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONUP) {
                handle_sdl_controller_button(h, ev.cbutton.button, ev.type == SDL_CONTROLLERBUTTONDOWN);
                continue;
            }
            if (ev.type == SDL_CONTROLLERAXISMOTION && ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT && ev.caxis.value > 20000) {
                if (h->gaming_extras) gx_send(h, "rewind", "back");
                continue;
            }
            if (ev.type == SDL_KEYDOWN) {
                if (ev.key.repeat) continue; /* one key press = one step */
                if (h->play_cat_open) {
                    switch (ev.key.keysym.sym) {
                    case SDLK_w: case SDLK_UP: case SDLK_a: case SDLK_LEFT:
                        play_cat_move(h, -1);
                        break;
                    case SDLK_s: case SDLK_DOWN: case SDLK_d: case SDLK_RIGHT:
                        play_cat_move(h, 1);
                        break;
                    case SDLK_RETURN: case SDLK_SPACE:
                        play_cat_activate(h, h->play_cat_sel);
                        break;
                    case SDLK_ESCAPE: case SDLK_BACKSPACE: case SDLK_F10:
                        h->play_cat_open = 0;
                        break;
                    case SDLK_q: quit = 1; break;
                    default: break;
                    }
                    continue;
                }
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
                if (play_shelf_shown(h)) {
                    switch (ev.key.keysym.sym) {
                    case SDLK_w: case SDLK_UP: case SDLK_a: case SDLK_LEFT:
                        play_move(h, -1);
                        break;
                    case SDLK_s: case SDLK_DOWN: case SDLK_d: case SDLK_RIGHT:
                        play_move(h, 1);
                        break;
                    case SDLK_RETURN: case SDLK_SPACE:
                        play_activate(h);
                        break;
                    case SDLK_F10: case SDLK_ESCAPE: case SDLK_BACKSPACE:
                        h->quick_menu_open = 1;
                        h->quick_menu_sel = 0;
                        break;
                    case SDLK_e: /* Expose full firmware: paint the guest boot */
                        h->play_expose = !h->play_expose;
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
                /* Media keys drive the guest's own play/pause and skip. */
                case SDLK_AUDIOPLAY: case SDLK_AUDIOSTOP:
                                              send_key(h, 'P'); break;
                case SDLK_AUDIONEXT:          send_key(h, 'F'); break;
                case SDLK_AUDIOPREV:          send_key(h, 'B'); break;
                /* Gaming Extras: Pause, Quick Save, Quick Load, Rewind back. */
                case SDLK_PAUSE:
                    if (h->gaming_extras && h->running) {
                        gx_send(h, h->gx_paused ? "resume" : "pause", NULL);
                        h->gx_paused = !h->gx_paused;
                    }
                    break;
                case SDLK_F5:
                    if (h->gaming_extras && h->running) gx_send(h, "save", "quick");
                    break;
                case SDLK_F6:
                    if (h->gaming_extras && h->running) gx_send(h, "load", "quick");
                    break;
                case SDLK_F7:
                    if (h->gaming_extras && h->running) gx_send(h, "rewind", "back");
                    break;
                case SDLK_q: quit = 1; break;
                default: break;
                }
            } else if (ev.type == SDL_KEYUP) {
                if (h->quick_menu_open || h->play_cat_open || play_shelf_shown(h)) continue;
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
                if (h->play_cat_open && dir) {
                    play_cat_move(h, dir == 'q' ? -1 : 1);
                    continue;
                }
                if (play_shelf_shown(h) && dir) {
                    play_move(h, dir == 'q' ? -1 : 1);
                    continue;
                }
                if (dir) send_key(h, (unsigned char)dir);
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_RIGHT) {
                h->quick_menu_open = !h->quick_menu_open;
                h->quick_menu_sel = 0;
                h->play_cat_open = 0;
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
                if (h->play_cat_open) {
                    VRect s = h->screen_rect;
                    VRect card = { s.x + 8, s.y + 8, PANEL_W - 16, PANEL_H - 16 };
                    if (!in_rect(card, x, y)) { h->play_cat_open = 0; continue; }
                    int row = (y - (card.y + 24)) / 17;
                    int gx = x - (card.x + 6);
                    if (y >= card.y + 24 && row >= 0 && row < PLAY_CAT_VISIBLE &&
                        gx >= 0 && gx < card.w - 12) {
                        int idx = h->play_cat_top + row;
                        if (idx < play_cat_total(h)) {
                            h->play_cat_sel = idx;
                            play_cat_activate(h, idx);
                        }
                    }
                    continue;
                }
                if (play_shelf_shown(h)) {
                    VRect s = h->screen_rect;
                    if (in_rect(s, x, y)) {
                        int gx = x - (s.x + 8), gy = y - (s.y + 18);
                        const int tw = 72, th = 68, gap = 4;
                        if (gx >= 0 && gy >= 0) {
                            int col = gx / (tw + gap), row = gy / (th + gap);
                            if (col < 4 && row < 2 && gx % (tw + gap) < tw && gy % (th + gap) < th) {
                                int idx = h->play_top + row * 4 + col;
                                if (idx < play_total(h)) {
                                    h->play_sel = idx;
                                    if (idx == h->play_count) play_open_add_more(h);
                                    else play_activate(h);
                                }
                            }
                        }
                        continue;
                    }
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
                        if (!h->clicker_on) continue;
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
    if (gpad) { SDL_GameControllerClose(gpad); gpad = NULL; }
    stop_runner(h);
    SDL_EnableScreenSaver();
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
#endif

int main(int argc, char **argv) {
    /* A closed audio sink (aplay exited, route switched) must not kill the host. */
    signal(SIGPIPE, SIG_IGN);
    init_state(&g_host);
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--self-test") == 0) return run_self_test();
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) { print_usage(); return 0; }
        if (strcmp(argv[i], "--system") == 0 && i + 1 < argc) {
            const char *s = argv[++i];
            /* One iPod Classic row: "reprise" and "osos" both mean it, with
             * "osos" booting the stock firmware (the RepriseOS toggle off). */
            if (strcasecmp(s, "reprise") == 0 || strcasecmp(s, "ipod classic") == 0 ||
                strcasecmp(s, SYS_NAMES[SYS_REPRISE]) == 0) {
                g_host.system = SYS_REPRISE;
            } else if (strcasecmp(s, "osos") == 0) {
                g_host.system = SYS_REPRISE;
                g_host.repriseos = 0;
            } else {
                for (int k = 0; k < SYS_COUNT; k++)
                    if (strcasecmp(s, SYS_NAMES[k]) == 0) g_host.system = (VpodSystem)k;
            }
        } else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            g_host.accurate_mode = (strcmp(argv[++i], "accurate") == 0);
        } else if ((strcmp(argv[i], "--sync") == 0 || strcmp(argv[i], "--import") == 0) &&
                   i + 2 < argc) {
            return sync_folder_to_itunesdb(&g_host, argv[i + 1], argv[i + 2]);
        } else if (strcmp(argv[i], "--usb-volumes") == 0) {
            /* Mounted removable volumes the host would import from. */
            char vols[8][1024];
            int n = usb_find_volumes(vols, 8);
            for (int k = 0; k < n; k++) printf("%s\n", vols[k]);
            return n > 0 ? 0 : 1;
        } else if (strcmp(argv[i], "--import-usb") == 0) {
            /* Import audio from a mounted USB volume into the iPod drive. */
            const char *src = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i] : NULL;
            const char *mnt = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i] : NULL;
            char vols[8][1024];
            int n;
            if (src) {
                snprintf(vols[0], sizeof vols[0], "%s", src);
                n = 1;
            } else {
                n = usb_find_volumes(vols, 8);
            }
            if (n <= 0) {
                fprintf(stderr, "vpod-host: import-usb: no mounted USB volume found"
                                " (set VPOD_USB_ROOTS to scan another folder)\n");
                return 1;
            }
            char drive[1024];
            if (mnt) {
                snprintf(drive, sizeof drive, "%s", mnt);
            } else {
                resolve_drive(&g_host);
                if (!g_host.folder_path || !*g_host.folder_path) {
                    fprintf(stderr, "vpod-host: import-usb: no drive folder\n");
                    return 1;
                }
                snprintf(drive, sizeof drive, "%s", g_host.folder_path);
            }
            int rc = 0;
            for (int k = 0; k < n; k++) {
                printf("vpod-host: import-usb: %s\n", vols[k]);
                if (sync_folder_to_itunesdb(&g_host, vols[k], drive) != 0) rc = 1;
            }
            return rc;
        } else if (strcmp(argv[i], "--youtube") == 0 && i + 1 < argc) {
            char out[4096];
            int rc = ext_run(g_host.youtube_ctl, argv[i + 1], (i + 2 < argc) ? argv[i + 2] : NULL, out, sizeof out);
            fputs(out, stdout);
            return rc;
        } else if (strcmp(argv[i], "--import-calendar") == 0 && i + 1 < argc) {
            const char *src = argv[++i];
            const char *mnt = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i] : NULL;
            char drive[1024];
            if (mnt && *mnt) {
                snprintf(drive, sizeof drive, "%s", mnt);
            } else {
                resolve_drive(&g_host);
                if (!g_host.folder_path || !*g_host.folder_path) {
                    fprintf(stderr, "vpod-host: import-calendar: no drive folder\n");
                    return 1;
                }
                snprintf(drive, sizeof drive, "%s", g_host.folder_path);
            }
            char saved[160] = "", err[256] = "";
            if (vpod_calendar_import_file(drive, src, saved, sizeof saved, err, sizeof err) != 0) {
                fprintf(stderr, "vpod-host: import-calendar: %s\n",
                        err[0] ? err : "Could not import that calendar file.");
                return 1;
            }
            printf("vpod-host: calendar imported: %s -> %s/Calendars/%s\n", src, drive, saved);
            return 0;
        } else if (strcmp(argv[i], "--get-more") == 0 && i + 1 < argc) {
            char out[8192];
            const char *verb = argv[++i];
            const char *a1 = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i] : NULL;
            const char *a2 = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i] : NULL;
            if (strcmp(verb, "--list") == 0) {
                /* Listing refreshes the online catalogs first so newly listed
                 * RepriseOS homebrew games appear. Best effort: offline keeps
                 * the cached catalog. */
                char ignore[64];
                gm_tool2(g_host.catalog_tool, "--refresh-catalog", NULL, NULL, ignore, sizeof ignore);
            }
            int rc = gm_tool2(g_host.catalog_tool, verb, a1, a2, out, sizeof out);
            fputs(out, stdout);
            /* The runner reads extensions and games at boot: say when that is. */
            if (rc == 0 && strcmp(verb, "--list") != 0 && strcmp(verb, "--play-list") != 0)
                fprintf(stderr, "vpod-host: done - the change takes effect when the guest restarts\n");
            return rc;
        } else if (strcmp(argv[i], "--folder") == 0 && i + 1 < argc) {
            setenv("VPOD_FOLDER", argv[++i], 1);
        } else if (strcmp(argv[i], "--play") == 0) {
            g_host.play_mode = 1;
            g_host.play_running = 0;
            if (!g_host.store_build) g_host.system = SYS_REPRISE;
        } else if (strcmp(argv[i], "--now-playing") == 0) {
            /* One-line state for a desktop status bar / script. */
            runtime_dir_ensure(&g_host);
            nowplaying_read(&g_host);
            gx_state_read(&g_host);
            printf("track=%s\nstate=%s\n", g_host.now_track,
                   g_host.now_playing ? "playing" : "paused");
            return 0;
        } else if (strcmp(argv[i], "--gx") == 0 && i + 1 < argc) {
            /* Gaming Extras command line (pause, resume, save, load, rewind,
             * delete, or "state" to print the gx.state mirror). */
            const char *verb = argv[++i];
            const char *arg = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i] : NULL;
            runtime_dir_ensure(&g_host);
            if (strcmp(verb, "state") == 0) {
                gx_state_read(&g_host);
                printf("enabled=%d paused=%d rewind_frames=%d last=%s slots=%s\n",
                       g_host.gx_enabled, g_host.gx_paused, g_host.gx_rewind_frames,
                       g_host.gx_last, g_host.gx_slots);
            } else {
                if (gx_send(&g_host, verb, arg) != 0) {
                    fprintf(stderr, "vpod-host: --gx: could not write %sgx.cmd"
                                    " (set RUNNER_TMP to the runner's folder)\n",
                            g_host.runtime_dir);
                    return 1;
                }
                printf("sent %s%s%s\n", verb, arg ? " " : "", arg ? arg : "");
            }
            return 0;
        } else if (strcmp(argv[i], "--compose-frame") == 0 && i + 1 < argc) {
            const char *out = argv[++i];
            const char *theme = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i] : "dark";
            const char *what = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i] : "player";
            return compose_frame(&g_host, out, theme, what);
        }
    }

#ifdef VPOD_USE_SDL2
    return run_sdl2_ui(&g_host);
#else
    if (g_host.play_mode) {
        fprintf(stderr, "vpod-host: the vPod Play shelf needs the SDL2 window backend; "
                        "use --get-more --play-list to list installed games.\n");
        return 1;
    }
    if (start_runner(&g_host) != 0) {
        fprintf(stderr, "vpod-host: built without SDL2 window backend (use make USE_SDL2=1 for GUI).\n"
                        "Use --self-test, --sync, --youtube, or --get-more in headless builds.\n");
        return 1;
    }
    fprintf(stderr, "vpod-host: headless runner started (system=%s mode=%s)\n",
            SYS_NAMES[g_host.system], g_host.accurate_mode ? "accurate" : "performance");
    waitpid(g_host.runner_pid, NULL, 0);
    /* The drive watcher may still be stopping the guest and explaining on
     * stderr; let it finish its lines before the headless host exits. */
    while (g_host.drive_watch_active) usleep(50000);
    return 0;
#endif
}
