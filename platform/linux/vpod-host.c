/* Standalone Linux desktop host for the shared vPod Classic machine.
 *
 * Renders the iPod Classic simulator around the guest's 320x240 RGB565
 * frames from FRAMES_FIFO (IPF1/IPE1), sends the shared key-byte contract to
 * the runner stdin pipe, handles audio output, folder-to-iTunesDB sync, and
 * capability-gated host extensions.
 *
 * The window is the user's own desktop theme: window, text, button and
 * selection colors are read from kdeglobals ([Colors:Window], [Colors:Button],
 * [Colors:Selection]) on Plasma desktops and from the GTK gtk-color-scheme
 * setting on GTK desktops, so a Plasma Windows 95 theme gives a
 * Windows-95-looking window. VPOD_THEME=light|dark overrides the theme with
 * neutral light/dark materials. There is no painted iPod body or bezel: the
 * 320x240 guest LCD and the Click Wheel input surface sit directly on the
 * theme window background.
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
#ifndef VPOD_NO_CALENDAR
#include "vpod-calendar.h"
#endif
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
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <poll.h>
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

#ifdef __linux__
#include <linux/input.h>
#include <sys/ioctl.h>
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
/* Shared frameout events the runner publishes when a guest asks for them
 * (firmware/runner/frameout.h). The numbers are the contract, so the host
 * compiles against a runner that predates them. */
#define EVENT_GAME_LIFE  7u   /* 1 a click-wheel game window is up, 0 it dropped */
#define EVENT_CLICKER    8u   /* 1 the guest's piezo clicker is on, 0 it is Off */
#define EVENT_TRACK      9u   /* the guest opened a track (path in RUNNER_TMP/nowplaying) */
#define EVENT_PLAYSTATE 10u   /* the guest's audio is playing (1) or not (0) */

#ifndef VPOD_STORE_BUILD
#define VPOD_STORE_BUILD 0
#endif

#define PI_D     3.14159265358979323846

/* Functions that only the SDL2 window path calls: the headless build must
 * still compile clean with -Wall -Wextra. */
#if defined(__GNUC__) || defined(__clang__)
#define VPOD_UNUSED_FN __attribute__((unused))
#else
#define VPOD_UNUSED_FN
#endif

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

/* Theme palette slots, all derived from the desktop theme: the window slots
 * come from the theme's window background, the pill/button slots from its
 * button background, and text slots from its window text. Neutral fallbacks
 * keep legibility when the theme colors cannot be read. */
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

/* Input actions produced by the trackpad/mouse-lock virtual click wheel and
 * translated to the runner's key bytes by apply_actions(). */
enum {
    ACT_NONE = 0,
    ACT_TOUCH_POS,   /* value: wire position 0..119 -> "@xx" */
    ACT_TOUCH_LIFT,  /* "&" */
    ACT_SELECT,      /* "\n" then "0" */
    ACT_SECTOR       /* value 1..4: Menu / Next / Play / Prev press+release */
};

typedef struct {
    int kind;
    int value;
} InputAction;

typedef struct VirtualWheel {
    int    active;       /* a contact or captured pointer is driving the wheel */
    int    ring_active;  /* an absolute "@xx" touch is down */
    int    moved;        /* contact moved enough to be a drag, not a tap */
    int    on_center;
    int    sector;
    int    raw96;        /* 0..95 clockwise from 12 o'clock, 3.75 deg per count */
    double last_angle;
    double accum;
    double vx, vy;       /* relative virtual finger position for mouse lock */
    int    click_on_center;
    int    click_sector;
} VirtualWheel;

struct gm_row {
    char kind[12];
    char id[48];
    char name[64];
    char version[24];
    char bytes[16];
    char state[16];
};

#define PLAY_MAX 64
#define PLAY_VISIBLE 8
struct play_game {
    char id[80];
    char name[80];
    char version[32];
    char publisher[80];
    char released[16];
    char description[240];
    char icon_path[1024];
    char folder[1024];
    unsigned char *icon;   /* decoded RGBA thumbnail, loaded on demand */
    int icon_w, icon_h;
};

static const struct { const char *kind, *title; } GM_KINDS[3] = {
    { "games", "Games" },
    { "app", "Apps" },
    { "extension", "Extensions" },
};

/* Catalog kinds map into the three menu groups: RepriseOS homebrew games and
 * click-wheel archive games share the one combined Games list. */
static int gm_group_of(const char *kind) {
    if (strcmp(kind, "game") == 0 || strcmp(kind, "clickwheel") == 0) return 0;
    if (strcmp(kind, "app") == 0) return 1;
    if (strcmp(kind, "extension") == 0) return 2;
    return -1;
}
#define GM_VISIBLE 9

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
    char           data_base[1024];        /* $VPOD_DATA_DIR or the XDG default */
    char           power_json_path[1280];
    char           power_supply_dir[1280];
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
    /* 1 = follow the desktop's own theme colors (default); 0 = the manual
     * VPOD_THEME light/dark override or the Quick Menu toggle. */
    int            theme_follow;

    VRect          toolbar_rect;
    VRect          btn_hold;
    VRect          btn_sys;
    /* Effective system-pill text scale chosen by layout_toolbar: long
     * labels (e.g. "iPod Classic · Acc") step down instead of clipping. */
    int            sys_scale;
    VRect          btn_mute;
    VRect          vol_track;
    VRect          btn_battery;
    VRect          btn_settings;
    VRect          btn_plus;
    VRect          btn_close;
    VRect          body_rect;
    VRect          screen_rect;
    int            wheel_cx, wheel_cy, wheel_r, center_r;

    int            dragging_wheel;
    int            dragging_window;
    int            dragging_volume;
    int            wheel_moved;
    int            wheel_down_x, wheel_down_y;
    int            drag_off_x, drag_off_y;
    int            sys_press;      /* mouse held on the firmware pill, drag not yet decided */
    int            sys_down_x, sys_down_y;
    int            press_sector; /* 0 none, 1 menu, 2 next, 3 play, 4 prev, 5 center */
    int            wheel_down_pos;
    int            wheel_pos;
    int            show_touch;
    double         touch_angle;

    /* Toolbar volume/battery and host input modes */
    int            host_volume_pct;      /* 0..100 host output volume (persisted) */
    int            host_muted;
    int            batt_present, batt_percent, batt_charging, batt_external, batt_full;
    int            trackpad_wheel_enabled; /* persisted, default 1 */
    int            trackpad_wheel_active;  /* runtime capture */
    int            mouse_lock_enabled;     /* persisted, default 0 */
    int            mouse_lock_active;      /* runtime capture */
    int            capture_skip_motion;
    int            want_quit;
    int            self_test;              /* 1 while --self-test runs: never spawn the runner */
    int            touch_finger;           /* active SDL finger id, -1 none */
    int            action_delay_us;        /* key hold time for taps/clicks */

    /* Get More... overlay: the three catalog groups, then one group's items */
    int            gm_open;
    int            gm_sel;
    int            gm_top;
    int            gm_kind;      /* -1 = the groups, 0..2 = one group */
    int            gm_count;     /* rows in the current view */
    int            gm_all_count; /* rows in the loaded catalog */
    struct gm_row *gm_view[160]; /* rows of the open group, Games sorted by name */
    int            gm_view_n;
    int            gm_confirm;   /* 1 = the ask is showing; Enter commits */
    char           gm_status[160];
    char           gm_action[16];   /* install | update | remove | file */
    char           gm_subject[64];
    char           gm_item_kind[16];
    char           gm_item_id[48];
    char           gm_pick[1024];   /* local game file for Install from File */
    struct gm_row  gm_all[160];

    /* vPod Play: game-centric shelf and straight-into-game launch. */
    int            play_mode;      /* 1 = Play shelf is available */
    int            play_running;   /* 1 = a game launched from the shelf is on screen */
    int            play_sel;
    int            play_top;
    int            play_count;
    char           play_status[160];
    struct play_game play_games[PLAY_MAX];
    /* vPod Play boots silently: the guest's boot screens stay off the panel
     * until the launched game maps its window (FRAMEOUT_EVENT_GAME_LIFE).
     * expose_firmware shows them anyway; the launcher's exit note returns the
     * shelf. */
    int            expose_firmware;   /* persisted, default 0 */
    int            game_life;         /* runner: 1 = a game window is up */
    int            clicker_on;        /* runner: 1 = piezo clicker on (EVENT_CLICKER) */
    int            play_exit;         /* launcher status said the game ended */
    int            play_checked_ms;
    char           play_seen_status[64];
    char           play_launch_name[80];

    /* Gaming Extras (docs/GAMING-EXTRAS.md): pause, save states, rewind. The
     * runner reads gx.cmd and answers in gx.state, both in RUNNER_TMP. */
    int            gaming_extras;    /* persisted setting; ON by default in Play */
    int            gx_open;          /* the Gaming Extras card is showing */
    int            gx_sel;
    int            gx_seq;           /* last command sequence number sent */
    int            gx_enabled;       /* runner said enabled=1 */
    int            gx_paused;
    int            gx_rewinding;
    int            gx_rewind_frames;
    int            gx_interval_ms;
    int            gx_checked_ms;
    char           gx_tmp[1024];     /* RUNNER_TMP shared with the runner, trailing / */
    char           gx_last[96];
    char           gx_slots[256];
    uint64_t       gx_guest_us;

    /* Now Playing → MPRIS (org.mpris.MediaPlayer2.vpod) over the session bus */
    int            track_serial;
    int            playing;          /* guest audio playing (FRAMEOUT_EVENT_PLAYSTATE) */
    char           np_title[128];
    char           np_artist[128];
    char           np_album[128];
    int            mpris_fd;
    int            np_dirty;         /* track or play state changed since the last emit */
    int            mpris_state;      /* 0 idle, 1 authenticating, 2 ready */
    int            mpris_checked_ms;
    int            mpris_rx_len;
    unsigned char  mpris_rx[8192];
    uint32_t       mpris_serial;
    char           mpris_status[16]; /* last PlaybackStatus announced */

    /* Idle screen: the host asks the desktop session not to idle while the
     * guest is awake, so the guest's own idle frame stays visible. */
    int            sleep_inhibit;    /* persisted, default 1 */
    pid_t          inhibit_pid;

    /* Numeric install progress for Get More (staged by vpod-install-ctl). */
    int            gm_busy;          /* the install worker is running */
    int            gm_percent;       /* 0..100 */
    long           gm_bytes_done;    /* -1 unknown (shared record field 3) */
    long           gm_bytes_total;   /* -1 unknown (shared record field 4) */
    int            gm_eta;           /* seconds left, -1 unknown (field 5) */
    char           gm_phase[48];
    char           gm_progress_path[1100];
    pthread_t      gm_tid;
    volatile int   gm_done;
    int            gm_rc;
    char           gm_worker_out[1024];
    char           gm_worker_action[16];
    char           gm_worker_subject[64];
    char           gm_worker_kind[16];
    char           gm_worker_id[48];
    char           gm_worker_path[1024];
    char           gm_worker_drive[1024];
    int            gm_worker_was_running;

    /* Last bytes sent to the runner (debug and self-test evidence) */
    char           key_log[1024];
    int            key_log_len;

    /* Trackpad/mouse-lock virtual click wheel */
    struct VirtualWheel vwheel;

#ifdef VPOD_USE_SDL2
    SDL_Window    *win;
#endif

    const char    *runner_bin;
    const char    *data_dir;
    const char    *body_override;
    const char    *disk_path;
    const char    *folder_path;
    const char    *fifo_path;
    const char    *youtube_ctl;
    const char    *catalog_tool;
} HostState;

static int gm_view_row(const HostState *h, int idx, struct gm_row *out);

/* Progress-record field formatters, defined beside gm_progress_read. */
static void gm_bytes_line(const HostState *h, char *out, size_t cap);
static void gm_eta_line(const HostState *h, char *out, size_t cap);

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

static int get_more_supported(const HostState *h) {
    return h->system == SYS_REPRISE && (!h->store_build || h->dev_unlocked);
}

/* vPod Play is its own variety (--play / VPOD_PLAY=1), so the regular vPod
 * Quick Menu has no Play row; in Play mode the row stays as the Play
 * variety's own control. */
static int play_row_visible(const HostState *h) { return h->play_mode; }
static int play_row_index(const HostState *h) { (void)h; return 7; }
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
static int gaming_row_index(const HostState *h) {
    return battery_row_index(h) + 1;
}
static int quick_menu_count(const HostState *h) {
    int n = gaming_row_index(h) + 1;       /* after battery: RepriseOS or quit */
    if (repriseos_row_visible(h)) n++;     /* REPRISEOS toggle sits before quit */
    return n + 1;                          /* Quit */
}

static VRect quick_menu_rect(const HostState *h) {
    return (VRect){ h->screen_rect.x + 12, h->screen_rect.y + 10,
                    PANEL_W - 24, PANEL_H - 20 };
}

static VRect quick_menu_row_rect(const HostState *h, int idx) {
    VRect card = quick_menu_rect(h);
    /* The STORAGE and RepriseOS rows added some; keep every row inside the card. */
    int n = quick_menu_count(h);
    int row_h = n >= 14 ? 12 : n >= 13 ? 13 : n >= 12 ? 15 : n >= 11 ? 17 : 19;
    return (VRect){ card.x + 10, card.y + 30 + idx * row_h, card.w - 20, row_h - 3 };
}

static int start_runner(HostState *h);
static void stop_runner(HostState *h);
static int extension_excluded(const char *stem);
static void storage_label(const char *location, char *buf, size_t cap);
static void folder_init(HostState *h);
static void play_load_games(HostState *h);
static void play_render_shelf(HostState *h, const Palette *p);
static void play_render_boot(HostState *h, const Palette *p);
static int play_move(HostState *h, int delta);
static int play_activate(HostState *h);
static void host_update_reprise(HostState *h, int restart_runner);
static const char *gm_action_verb(const char *action);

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
        snprintf(buf, cap, "TRACKPAD: %s", h->trackpad_wheel_enabled ? "ON" : "OFF");
    } else if (idx == 5) {
        snprintf(buf, cap, "MOUSE LOCK: %s", h->mouse_lock_enabled ? "ON" : "OFF");
    } else if (idx == 6) {
        snprintf(buf, cap, "THEME: %s", h->theme_follow ? "DESKTOP"
                : (h->theme_target ? "DARK" : "LIGHT"));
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
    } else if (idx == gaming_row_index(h)) {
        snprintf(buf, cap, "GAMING EXTRAS: %s", h->gaming_extras ? "ON" : "OFF");
    } else if (idx == quit_idx) {
        snprintf(buf, cap, "QUIT");
    } else {
        buf[0] = '\0';
    }
}

static VRect get_more_rect(const HostState *h) {
    return (VRect){ h->screen_rect.x + 8, h->screen_rect.y + 8,
                    PANEL_W - 16, PANEL_H - 16 };
}

static VRect get_more_row_rect(const HostState *h, int idx) {
    VRect card = get_more_rect(h);
    int row_h = 18;
    return (VRect){ card.x + 8, card.y + 24 + idx * row_h, card.w - 16, row_h - 3 };
}

static uint32_t argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

static void palette_set(Palette *p, int dark) {
    memset(p, 0, sizeof *p);
    if (!dark) {
        p->c[P_BG_TOP]      = argb(255, 240, 243, 248);
        p->c[P_BG_BOT]      = argb(255, 240, 243, 248);
        p->c[P_GLASS_TOP]   = argb(255, 255, 255, 255);
        p->c[P_GLASS_BOT]   = argb(255, 246, 248, 251);
        p->c[P_GLASS_EDGE]  = argb(255, 255, 255, 255);
        p->c[P_BODY_TOP]    = argb(255, 251, 252, 254);
        p->c[P_BODY_BOT]    = argb(255, 246, 248, 251);
        p->c[P_BODY_EDGE]   = argb(255, 166, 175, 187);
        p->c[P_BEZEL]       = argb(255, 240, 243, 248);
        p->c[P_BEZEL_EDGE]  = argb(255, 216, 219, 224);
        p->c[P_WHEEL_TOP]   = argb(255, 255, 255, 255);
        p->c[P_WHEEL_BOT]   = argb(255, 255, 255, 255);
        p->c[P_WHEEL_EDGE]  = argb(255, 188, 195, 205);
        p->c[P_PILL_TOP]    = argb(255, 255, 255, 255);
        p->c[P_PILL_BOT]    = argb(255, 246, 248, 251);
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
        p->c[P_BG_BOT]      = argb(255, 20, 23, 29);
        p->c[P_GLASS_TOP]   = argb(255, 40, 44, 52);
        p->c[P_GLASS_BOT]   = argb(255, 38, 41, 47);
        p->c[P_GLASS_EDGE]  = argb(255, 107, 113, 125);
        p->c[P_BODY_TOP]    = argb(255, 40, 44, 52);
        p->c[P_BODY_BOT]    = argb(255, 38, 41, 47);
        p->c[P_BODY_EDGE]   = argb(255, 96, 102, 113);
        p->c[P_BEZEL]       = argb(255, 20, 23, 29);
        p->c[P_BEZEL_EDGE]  = argb(255, 44, 47, 53);
        p->c[P_WHEEL_TOP]   = argb(255, 40, 44, 52);
        p->c[P_WHEEL_BOT]   = argb(255, 40, 44, 52);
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

/* Read the desktop theme's own colors: the window background, button
 * background and window text from kdeglobals ([Colors:Window],
 * [Colors:Button], [Colors:Selection]) on Plasma, or from GTK's
 * gtk-color-scheme XSETTINGS/setting on GTK desktops (fg_color /
 * bg_color keys). Missing slots stay -1 so the caller keeps its fallback. */
static int hex2byte(const char *s) {
    int v = 0;
    for (int i = 0; i < 2; i++) {
        char c = s[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return -1;
        v = v * 16 + d;
    }
    return v;
}

/* Accepts "#rrggbb", "r,g,b" and Plasma's 4-component "r,g,b,a" (the
 * trailing component is ignored; the window material is always opaque).
 * Returns 1 and stores the ARGB pattern in *out; validity is the return,
 * never the sign, because every opaque ARGB pattern has the top bit set. */
static int theme_color_parse(const char *s, uint32_t *out) {
    if (!s || !*s) return 0;
    int r, g, b;
    if (s[0] == '#') {
        if (hex2byte(s + 1) < 0 || hex2byte(s + 3) < 0 || hex2byte(s + 5) < 0) return 0;
        r = hex2byte(s + 1); g = hex2byte(s + 3); b = hex2byte(s + 5);
    } else {
        int extra = 0;
        if (sscanf(s, "%d,%d,%d,%d", &r, &g, &b, &extra) < 3) return 0;
        if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) return 0;
    }
    *out = argb(255, (uint8_t)r, (uint8_t)g, (uint8_t)b);
    return 1;
}

/* Pull one color value out of a "[Colors:Group]" section of kdeglobals as
 * text ("236,236,236" or "#ffffff"). */
static int kdeglobals_value(const char *path, const char *group, const char *key,
                            char *out, size_t cap) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[512];
    int in = 0, found = 0;
    while (fgets(line, sizeof line, f)) {
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '[') {
            char name[64];
            if (sscanf(p, "[%63[^]]]", name) == 1) in = strcmp(name, group) == 0;
            continue;
        }
        if (!in) continue;
        if (strncasecmp(p, key, strlen(key)) != 0) continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        snprintf(out, cap, "%s", eq + 1);
        size_t n = strlen(out);
        while (n > 0 && isspace((unsigned char)out[n - 1])) out[--n] = 0;
        found = 1;
        break;
    }
    fclose(f);
    return found;
}

/* Fill palette slots the window theme exposes. bg is the theme window
 * background: every material slot that the old glass wash covered now sits
 * on it, and text colors stay the theme's own so a Plasma Windows 95 theme
 * renders a Windows-95-looking window. The wheel ring reads as a more
 * opaque control surface on the theme's button color. Slots the theme does
 * not name keep their neutral light/dark fallbacks. */
static void palette_apply_theme(Palette *p, const char *win_bg,
                                const char *btn_bg, const char *win_fg,
                                const char *sel_bg) {
    uint32_t bg = 0, btn = 0, fg = 0, sel = 0;
    int have_bg = theme_color_parse(win_bg, &bg);
    int have_btn = theme_color_parse(btn_bg, &btn);
    int have_fg = theme_color_parse(win_fg, &fg);
    int have_sel = theme_color_parse(sel_bg, &sel);
    int lum_bg = -1, lum_fg = -1;
    if (have_bg) {
        int r = (int)((bg >> 16) & 0xff), g = (int)((bg >> 8) & 0xff), b = (int)(bg & 0xff);
        lum_bg = (int)((0.2126 * r + 0.7152 * g + 0.0722 * b) / 2.55);
    }
    if (have_fg) {
        int r = (int)((fg >> 16) & 0xff), g = (int)((fg >> 8) & 0xff), b = (int)(fg & 0xff);
        lum_fg = (int)((0.2126 * r + 0.7152 * g + 0.0722 * b) / 2.55);
    }
    if (have_bg) {
        /* A flat theme window color: the window and every material that
         * used to be a painted wash now show the theme background. */
        p->c[P_BG_TOP] = bg;
        p->c[P_BG_BOT] = bg;
        p->c[P_GLASS_TOP] = bg;
        p->c[P_GLASS_BOT] = bg;
        p->c[P_BODY_TOP] = bg;
        p->c[P_BODY_BOT] = bg;
        p->c[P_BEZEL] = bg;
        /* The wheel ring is the one deliberately more opaque surface: the
         * theme's button color when it names one, else mixed toward the
         * theme text so it stays distinct from the chassis. */
        if (have_btn && btn != bg) {
            p->c[P_WHEEL_TOP] = btn;
            p->c[P_WHEEL_BOT] = btn;
        } else if (have_fg) {
            uint32_t wheel = color_mix(bg, fg, 0.12f);
            p->c[P_WHEEL_TOP] = wheel;
            p->c[P_WHEEL_BOT] = wheel;
        }
        if (lum_bg >= 0) {
            /* Rim/edge derivation from the theme color itself, not fixed
             * grays: slightly darker on light themes, lighter on dark ones. */
            int step = lum_bg >= 128 ? 24 : -24;
            int er = (int)((bg >> 16) & 0xff), eg = (int)((bg >> 8) & 0xff), eb = (int)(bg & 0xff);
            er += step; eg += step; eb += step;
            if (er < 0) er = 0; if (er > 255) er = 255;
            if (eg < 0) eg = 0; if (eg > 255) eg = 255;
            if (eb < 0) eb = 0;
            if (eb > 255) eb = 255;
            uint32_t edgec = argb(255, (uint8_t)er, (uint8_t)eg, (uint8_t)eb);
            p->c[P_GLASS_EDGE] = edgec;
            p->c[P_BODY_EDGE] = edgec;
            p->c[P_BEZEL_EDGE] = edgec;
            p->c[P_WHEEL_EDGE] = edgec;
        }
    }
    if (have_btn) {
        p->c[P_PILL_TOP] = btn;
        p->c[P_PILL_BOT] = btn;
    }
    if (have_fg) {
        p->c[P_TEXT] = fg;
        p->c[P_PILL_TEXT] = fg;
        if (have_bg) {
            /* Dim text: 40% toward the background, keeping the theme hues. */
            int r = (int)((fg >> 16) & 0xff), g = (int)((fg >> 8) & 0xff), b = (int)(fg & 0xff);
            int br = (int)((bg >> 16) & 0xff), bg2 = (int)((bg >> 8) & 0xff), bb = (int)(bg & 0xff);
            r = r + (br - r) * 2 / 5;
            g = g + (bg2 - g) * 2 / 5;
            b = b + (bb - b) * 2 / 5;
            p->c[P_TEXT_DIM] = argb(255, (uint8_t)r, (uint8_t)g, (uint8_t)b);
        }
    }
    if (have_sel) {
        /* Selection color doubles as the press highlight, the way the
         * desktop itself marks the active row. */
        p->c[P_ACCENT] = sel;
        p->c[P_CENTER_PRESS] = sel;
        p->c[P_HOLD_ON] = sel;
    }
    if (have_bg && have_fg) {
        /* Switch track and knob derive from the theme as well. */
        p->c[P_HOLD_OFF] = argb(255,
            (uint8_t)(((bg >> 16) & 0xff) * 3 / 4 + ((fg >> 16) & 0xff) / 4),
            (uint8_t)(((bg >> 8) & 0xff) * 3 / 4 + ((fg >> 8) & 0xff) / 4),
            (uint8_t)((bg & 0xff) * 3 / 4 + (fg & 0xff) / 4));
        p->c[P_HOLD_KNOB] = have_btn ? btn : bg;
    }
    if (lum_fg >= 0 && lum_bg >= 0 && abs(lum_fg - lum_bg) < 40) {
        /* Low-contrast theme: keep the theme surfaces but fall back to the
         * neutral text pair so labels stay legible. */
        p->c[P_TEXT] = lum_bg < 128 ? argb(255, 245, 247, 250)
                                    : argb(255, 24, 28, 34);
    }
}

/* Find "token:" at a word boundary inside a GTK color-scheme string
 * ("bg_color:#ffffff\nfg_color:#000000"), skipping matches inside longer
 * names like selected_bg_color. */
static const char *scheme_token(const char *s, const char *token) {
    const char *hit = s;
    while ((hit = strcasestr(hit, token)) != NULL) {
        if (hit == s || (isalnum((unsigned char)hit[-1]) == 0 && hit[-1] != '_')) return hit;
        hit += 1;
    }
    return NULL;
}

/* Cached desktop theme colors, read at startup and on the 2 s theme check —
 * never per render frame. */
static struct {
    int valid;
    char win[128], btn[128], fg[128], sel[128];
} g_theme;

static void theme_read_desktop(void) {
    memset(&g_theme, 0, sizeof g_theme);
    const char *home = getenv("HOME");
    if (!home || !*home) return;

    /* Plasma: the desktop's own window, button, text and selection colors. */
    char path[512];
    snprintf(path, sizeof path, "%s/.config/kdeglobals", home);
    if (kdeglobals_value(path, "Colors:Window", "BackgroundNormal",
                         g_theme.win, sizeof g_theme.win)) {
        kdeglobals_value(path, "Colors:Button", "BackgroundNormal",
                         g_theme.btn, sizeof g_theme.btn);
        kdeglobals_value(path, "Colors:Window", "ForegroundNormal",
                         g_theme.fg, sizeof g_theme.fg);
        kdeglobals_value(path, "Colors:Selection", "BackgroundNormal",
                         g_theme.sel, sizeof g_theme.sel);
        g_theme.valid = 1;
        return;
    }

    /* GTK desktops: the theme's own color scheme when the settings file
     * carries one (bg_color / fg_color / selected_bg_color tokens). */
    const char *xdg = getenv("XDG_CONFIG_HOME");
    char gpath[512], scheme[1024];
    if (xdg && *xdg) snprintf(gpath, sizeof gpath, "%s/gtk-3.0/settings.ini", xdg);
    else snprintf(gpath, sizeof gpath, "%s/.config/gtk-3.0/settings.ini", home);
    if (!read_file_line_value(gpath, "gtk-color-scheme", scheme, sizeof scheme)) {
        if (xdg && *xdg) snprintf(gpath, sizeof gpath, "%s/gtk-4.0/settings.ini", xdg);
        else snprintf(gpath, sizeof gpath, "%s/.config/gtk-4.0/settings.ini", home);
        if (!read_file_line_value(gpath, "gtk-color-scheme", scheme, sizeof scheme)) return;
    }
    const char *bghit = scheme_token(scheme, "bg_color:");
    if (!bghit) return;
    const char *fghit = scheme_token(scheme, "fg_color:");
    const char *selhit = scheme_token(scheme, "selected_bg_color:");
    snprintf(g_theme.win, sizeof g_theme.win, "%.24s", bghit + strlen("bg_color:"));
    if (fghit) snprintf(g_theme.fg, sizeof g_theme.fg, "%.24s", fghit + strlen("fg_color:"));
    if (selhit) snprintf(g_theme.sel, sizeof g_theme.sel, "%.24s", selhit + strlen("selected_bg_color:"));
    g_theme.valid = 1;
}

/* Overlay the desktop's own colors onto the current palette. Called with the
 * cached theme so render frames stay free of file I/O. */
static void palette_follow_desktop(Palette *p) {
    if (!g_theme.valid) return;
    palette_apply_theme(p, g_theme.win, g_theme.btn, g_theme.fg, g_theme.sel);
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

/* 5x7 bitmap font, uppercase, digits and the few symbols the toolbar needs. */
static const char *const GLYPHS[42] = {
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
    "01110/10001/10001/01111/00001/00010/01100", /* 9 */
    "00000/00000/00000/11111/00000/00000/00000", /* - */
    "00000/00000/00000/00000/00000/00110/00110", /* . */
    "00000/00100/00000/00000/00000/00100/00000", /* : */
    "00000/00100/00100/11111/00100/00100/00000", /* + */
    "11001/11010/00010/00100/01000/01011/10011", /* % */
    "00000/00000/00000/00100/00000/00000/00000"  /* middle dot */
};

static int glyph_index(char ch) {
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= '0' && ch <= '9') return 26 + ch - '0';
    if (ch == '-') return 36;
    if (ch == '.') return 37;
    if (ch == ':') return 38;
    if (ch == '+') return 39;
    if (ch == '%') return 40;
    return -1;
}

static int text_width(const char *s, int scale) {
    int n = 0;
    for (; *s; s++) {
        if ((unsigned char)s[0] == 0xC2 && (unsigned char)s[1] == 0xB7) s++;
        n++;
    }
    if (n == 0) return 0;
    return n * 6 * scale - scale;
}

static void draw_glyph(uint32_t *buf, int x, int y, int scale, uint32_t color, const char *g) {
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
}

static void draw_text(uint32_t *buf, const char *s, int x, int y, int scale,
                      uint32_t color, int center_w) {
    if (!s) return;
    int w = text_width(s, scale);
    if (center_w > 0) x += (center_w - w) / 2;
    for (; *s; s++) {
        if ((unsigned char)s[0] == 0xC2 && (unsigned char)s[1] == 0xB7) {
            draw_glyph(buf, x, y, scale, color, GLYPHS[41]);
            s++;
            x += 6 * scale;
            continue;
        }
        char ch = *s;
        if (ch == ' ') { x += 6 * scale; continue; }
        int gi = glyph_index(ch);
        if (gi < 0) { x += 6 * scale; continue; }
        draw_glyph(buf, x, y, scale, color, GLYPHS[gi]);
        x += 6 * scale;
    }
}

static void put_px(uint32_t *buf, int x, int y, uint32_t c) {
    if (x >= 0 && x < WIN_W && y >= 0 && y < WIN_H) buf[y * WIN_W + x] = c;
}

static void draw_icon_speaker(uint32_t *buf, int cx, int cy, int muted, uint32_t color) {
    for (int y = cy - 2; y <= cy + 2; y++)
        for (int x = cx - 7; x <= cx - 4; x++) put_px(buf, x, y, color);
    for (int i = 0; i <= 5; i++) {
        int half = 2 + (i * 3) / 5;
        for (int y = cy - half; y <= cy + half; y++) put_px(buf, cx - 4 + i, y, color);
    }
    if (muted) {
        for (int i = -3; i <= 3; i++) {
            put_px(buf, cx + 3 + i, cy + i, color);
            put_px(buf, cx + 4 + i, cy + i, color);
        }
    } else {
        for (int r = 4; r <= 7; r += 3)
            for (int deg = -45; deg <= 45; deg += 15) {
                double a = deg * PI_D / 180.0;
                put_px(buf, cx + 2 + (int)lrint(cos(a) * r), cy + (int)lrint(sin(a) * r), color);
            }
    }
}

static void draw_icon_sliders(uint32_t *buf, int cx, int cy, uint32_t color) {
    static const int knob[3] = { -3, 2, -1 };
    for (int i = 0; i < 3; i++) {
        int ly = cy - 5 + i * 5;
        for (int x = cx - 7; x <= cx + 7; x++)
            for (int t = 0; t < 2; t++) put_px(buf, x, ly + t, color);
        fill_circle(buf, cx + knob[i], ly, 2, color, color);
    }
}

static void draw_icon_plus(uint32_t *buf, int cx, int cy, uint32_t color) {
    for (int i = -5; i <= 5; i++) {
        put_px(buf, cx + i, cy, color); put_px(buf, cx + i, cy + 1, color);
        put_px(buf, cx, cy + i, color); put_px(buf, cx + 1, cy + i, color);
    }
}

static void draw_icon_battery(uint32_t *buf, int x, int y, int present, int pct, int charging,
                              uint32_t stroke, uint32_t fill, uint32_t accent) {
    for (int i = 0; i < 9; i++) { put_px(buf, x, y + i, stroke); put_px(buf, x + 11, y + i, stroke); }
    for (int i = 0; i < 12; i++) { put_px(buf, x + i, y, stroke); put_px(buf, x + i, y + 8, stroke); }
    for (int i = 2; i < 7; i++) { put_px(buf, x + 12, y + i, stroke); put_px(buf, x + 13, y + i, stroke); }
    if (present) {
        int w = (pct * 9 + 50) / 100;
        if (w < 1 && pct > 0) w = 1;
        for (int i = 0; i < w; i++)
            for (int j = 0; j < 7; j++) put_px(buf, x + 1 + i, y + 1 + j, fill);
    }
    if (charging) {
        static const char *bolt[7] = { "..1..", ".11..", "1111.", "..1..", ".11..", "11...", "....." };
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++)
                if (bolt[r][c] == '1') put_px(buf, x + 3 + c, y + 1 + r, accent);
    }
}

static void toolbar_sys_label(const HostState *h, char *buf, size_t cap) {
    if (h->trackpad_wheel_active || h->mouse_lock_active)
        snprintf(buf, cap, "Press any key to release");
    else if (h->accurate_mode)
        snprintf(buf, cap, "%s · Acc", SYS_NAMES[h->system]);
    else
        snprintf(buf, cap, "%s", SYS_NAMES[h->system]);
}

static int toolbar_sys_scale(const HostState *h) {
    return (h->trackpad_wheel_active || h->mouse_lock_active) ? 1 : 2;
}

static void layout_toolbar(HostState *h) {
    const int y = 13, bh = 30, gap = 3;
    h->toolbar_rect = (VRect){ 10, 8, WIN_W - 20, 40 };
    h->btn_hold = (VRect){ 12, y, 80, bh };
    int right = WIN_W - 12;
    h->btn_close = (VRect){ right - 20, y, 20, bh };
    int x = h->btn_close.x - gap;
    h->btn_settings = (VRect){ x - 20, y, 20, bh };
    x = h->btn_settings.x - gap;
    h->btn_battery = (VRect){ x - 42, y, 42, bh };
    x = h->btn_battery.x - gap;
    int vol_w = 16 + 28 + 2;
    int vol_x = x - vol_w;
    h->btn_mute = (VRect){ vol_x, y, 16, bh };
    h->vol_track = (VRect){ vol_x + 16, y + 12, 28, 6 };
    x = vol_x - gap;
    if (get_more_supported(h)) {
        h->btn_plus = (VRect){ x - 20, y, 20, bh };
        x = h->btn_plus.x - gap;
    } else {
        h->btn_plus = (VRect){ 0, 0, 0, 0 };
    }
    char label[48];
    toolbar_sys_label(h, label, sizeof label);
    int scale = toolbar_sys_scale(h);
    int tw = text_width(label, scale);
    int sw = tw + 14;
    if (sw < 118) sw = 118;
    int left = h->btn_hold.x + h->btn_hold.w + gap;
    int avail = x - left;
    /* A long label steps down a scale instead of clipping inside the
     * clamped pill. */
    while (scale > 1 && tw + 14 > avail) {
        scale--;
        tw = text_width(label, scale);
        sw = (tw + 14 < 118) ? 118 : tw + 14;
    }
    if (sw > avail) sw = avail;
    if (sw < 40) sw = 40;
    h->btn_sys = (VRect){ left + (avail - sw) / 2, y, sw, bh };
    h->sys_scale = scale;
}

static void battery_pill_label(const HostState *h, char *buf, size_t cap) {
    if (!h->battery_passthrough) snprintf(buf, cap, "OFF");
    else if (!h->batt_present) snprintf(buf, cap, "AC");
    else snprintf(buf, cap, "%d%%", h->batt_percent);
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

static int settings_get_int(const char *path, const char *key, int def) {
    FILE *f = fopen(path, "r");
    if (!f) return def;
    char line[256];
    size_t kl = strlen(key);
    int val = def;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, key, kl) == 0 && line[kl] == '=') {
            char *end = NULL;
            long v = strtol(line + kl + 1, &end, 10);
            if (end != line + kl + 1) val = (int)v;
        }
    }
    fclose(f);
    return val;
}

static int settings_write_value(const char *path, const char *key, const char *val) {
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
    fprintf(out, "%s=%s\n", key, val);
    int ok = (fclose(out) == 0);
    if (!ok) { unlink(tmp); return -1; }
    return rename(tmp, path);
}

static int settings_set_bool(const char *path, const char *key, int val) {
    return settings_write_value(path, key, val ? "1" : "0");
}

static int settings_set_int(const char *path, const char *key, int val) {
    char v[16];
    snprintf(v, sizeof v, "%d", val);
    return settings_write_value(path, key, v);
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
    return settings_write_value(path, key, val ? val : "");
}

/* ---------- Unified storage location (.vpod-store contract) ----------
 *
 * The user picks a drive (a microSD card included, whatever filesystem the
 * host mounts it as) or a folder on it. The chosen folder itself is the
 * iPod drive; vPod keeps its metadata in <location>/.vpod-store behind the
 * vpod-owned marker. Older <location>/.vpod-store/drive installs keep their
 * nested drive. A fresh start is never automatic; erasing stays a
 * clearly-asked choice in setup (Iridium/macOS), never a host side effect
 * here. See comms/20261230T1216Z-grok-storage-choice-contract.md. */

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
 * default, "SD CARD" for the player's card mount, else the folder's name. */
static void storage_label(const char *location, char *buf, size_t cap) {
    if (!location || !*location) { snprintf(buf, cap, "VPOD FOLDER"); return; }
    if (!strcmp(location, "/media/sd")) { snprintf(buf, cap, "SD CARD"); return; }
    char base[STORE_PATH];
    snprintf(base, sizeof base, "%s", location);
    size_t n = strlen(base);
    while (n > 1 && base[n - 1] == '/') base[--n] = '\0';
    const char *slash = strrchr(base, '/');
    snprintf(buf, cap, "%s", slash ? slash + 1 : base);
    char *dot = strrchr(buf, '.');
    (void)dot;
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
 * first, then user-mounted volumes under /media and /run/media/<user> (the
 * layouts desktop Linux, Alpine and Raspberry Pi OS all use). Only real,
 * writable folders; a folder whose .vpod-store is not vPod's is skipped, so
 * the menu never offers a choice that claim would refuse. Returns the count
 * found, at most `max`. */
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

/* Ask the desktop for a folder (zenity, then kdialog). Returns 0 with the
 * trimmed path in `out`, or -1 when no picker answered. */
static int storage_pick_folder(char *out, size_t cap) {
    static const char *const cmds[] = {
        "zenity --file-selection --directory --title=\"Choose where vPod keeps its files\" 2>/dev/null",
        "kdialog --getexistingdirectory $HOME --title \"Choose where vPod keeps its files\" 2>/dev/null",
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
        if (rc == 0 && n && store_is_dir(out)) return 0;
    }
    out[0] = '\0';
    return -1;
}

/* Ask the desktop for an .ics file (zenity, then kdialog). Returns 0 with
 * the path in `out`, or -1 when no picker answered. */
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

/* Tell the user what the calendar import did. Uses zenity/kdialog when
 * present; the message always goes to stderr too. */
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

/* Import Calendar (.ics)…: stop the guest, copy the file into
 * <drive>/Calendars/<own name>.ics with the shared C calendar helper, then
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
#ifdef VPOD_NO_CALENDAR
    /* A sparse platform worktree has no firmware/poc, so the shared calendar
     * helper is not in this build: the row stays and says why. */
    (void)drive;
    int rc = -1;
    snprintf(err, sizeof err, "Calendar import is not in this build.");
#else
    int rc = vpod_calendar_import_file(drive, path, saved, sizeof saved, err, sizeof err);
#endif
    if (was_running && restart_runner) start_runner(h);
    if (rc != 0) calendar_notice("", err[0] ? err : "Could not import that calendar file.");
    else calendar_notice(saved, "");
}

/* Every choice the STORAGE row can cycle to: the app-owned default first,
 * then the mounts found, then Choose Folder when a picker exists. */
static int storage_choices(const HostState *h, struct storage_choice *out, int max) {
    int count = 0;
    out[count].path[0] = '\0';
    snprintf(out[count].label, sizeof out[0].label, "VPOD FOLDER");
    count++;
    count += storage_scan_mounts(out + count, max - count);
    if (access("/usr/bin/zenity", X_OK) == 0 || access("/usr/bin/kdialog", X_OK) == 0) {
        snprintf(out[count].path, sizeof out[0].path, "\x01");
        snprintf(out[count].label, sizeof out[0].label, "CHOOSE FOLDER");
        count++;
    }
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
    const char *next = choices[(cur + 1) % n].path;
    if (next[0] == '\x01') { /* Choose Folder... */
        char picked[1024];
        if (storage_pick_folder(picked, sizeof picked) != 0) return;
        storage_select(h, picked, restart_runner);
        return;
    }
    storage_select(h, next, restart_runner);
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
    snprintf(h->data_base, sizeof h->data_base, "%s", base);
    snprintf(h->power_json_path, sizeof h->power_json_path, "%s/power/power.json", base);
    snprintf(h->power_supply_dir, sizeof h->power_supply_dir, "%s/power/power_supply", base);
    /* RUNNER_TMP is the runner's scratch: nowplaying, gx.cmd and gx.state live
     * there, with the trailing slash the runner's path join expects. */
    const char *rt = getenv("VPOD_RUNNER_TMP");
    if (rt && *rt) {
        size_t n = strlen(rt);
        snprintf(h->gx_tmp, sizeof h->gx_tmp, "%s%s", rt, rt[n - 1] == '/' ? "" : "/");
    } else {
        snprintf(h->gx_tmp, sizeof h->gx_tmp, "%s/run/", base);
    }
    const char *pf = getenv("VPOD_PROGRESS_FILE");
    if (pf && *pf) snprintf(h->gm_progress_path, sizeof h->gm_progress_path, "%s", pf);
    else snprintf(h->gm_progress_path, sizeof h->gm_progress_path, "%s/install-progress", base);
}

static void host_power_publish(HostState *h) {
    HostPower p;
    char acdir[1400], acpath[1420], json[512];
    host_power_read(&p);
    h->batt_present = p.present;
    h->batt_percent = p.percent;
    h->batt_charging = p.charging;
    h->batt_external = p.external;
    h->batt_full = p.full;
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

/* ---------- Gaming Extras: pause, save states and rewind ----------------
 * docs/GAMING-EXTRAS.md is the contract. The host owns the setting and the
 * persistent slot folder; the runner owns the machine. A command is one line
 * ("<seq> <verb> [arg]\n") written to $RUNNER_TMP/gx.cmd.tmp and renamed to
 * gx.cmd, so the runner never reads half of it; the runner answers in
 * gx.state. Nothing here touches the guest's drive or its screen. */

enum {
    GXR_TOGGLE = 0, GXR_PAUSE, GXR_REWIND, GXR_BACK, GXR_FWD,
    GXR_SAVE1, GXR_LOAD1, GXR_SAVE2, GXR_LOAD2, GXR_SAVE3, GXR_LOAD3,
    GXR_COUNT
};

/* Only the Classic guest has a restorable register file, and only while the
 * Gaming Extras setting is on. */
static int gx_runner_on(const HostState *h) {
    return h->gaming_extras && h->system == SYS_REPRISE;
}

static void gx_slot_dir(const HostState *h, char *out, size_t cap) {
    snprintf(out, cap, "%s/gaming/classic", h->data_base);
}

static int gx_send(HostState *h, const char *verb, const char *arg) {
    char line[160], tmp[1400], dst[1300];
    h->gx_seq++;
    if (arg && *arg) snprintf(line, sizeof line, "%d %s %s\n", h->gx_seq, verb, arg);
    else snprintf(line, sizeof line, "%d %s\n", h->gx_seq, verb);
    mkdir_p_simple(h->gx_tmp);
    snprintf(tmp, sizeof tmp, "%sgx.cmd.tmp", h->gx_tmp);
    snprintf(dst, sizeof dst, "%sgx.cmd", h->gx_tmp);
    if (write_file_atomic(tmp, line) != 0) return -1;
    if (rename(tmp, dst) != 0) return -1;
    return 0;
}

static void gx_read_state(HostState *h) {
    char path[1300], buf[512];
    snprintf(path, sizeof path, "%sgx.state", h->gx_tmp);
    FILE *f = fopen(path, "r");
    if (!f) { h->gx_enabled = 0; return; }
    while (fgets(buf, sizeof buf, f)) {
        char *nl = strpbrk(buf, "\r\n"); if (nl) *nl = 0;
        char *eq = strchr(buf, '=');
        if (!eq) continue;
        *eq = 0;
        const char *k = buf, *v = eq + 1;
        if (!strcmp(k, "enabled")) h->gx_enabled = atoi(v);
        else if (!strcmp(k, "paused")) h->gx_paused = atoi(v);
        else if (!strcmp(k, "seq")) { int s = atoi(v); if (s > h->gx_seq) h->gx_seq = s; }
        else if (!strcmp(k, "last")) {
            snprintf(h->gx_last, sizeof h->gx_last, "%s", v);
            if (!strcmp(v, "rewinding")) h->gx_rewinding = 1;
            else if (!strcmp(v, "rewound")) h->gx_rewinding = 0;
        }
        else if (!strcmp(k, "rewind_frames")) h->gx_rewind_frames = atoi(v);
        else if (!strcmp(k, "interval_ms")) h->gx_interval_ms = atoi(v);
        else if (!strcmp(k, "guest_us")) h->gx_guest_us = strtoull(v, NULL, 10);
        else if (!strcmp(k, "slots")) snprintf(h->gx_slots, sizeof h->gx_slots, "%s", v);
    }
    fclose(f);
}

static void VPOD_UNUSED_FN gx_poll(HostState *h, int now_ms) {
    if (now_ms - h->gx_checked_ms < 250) return;
    h->gx_checked_ms = now_ms;
    gx_read_state(h);
}

static void gx_row_label(const HostState *h, int idx, char *buf, size_t cap) {
    switch (idx) {
    case GXR_TOGGLE: snprintf(buf, cap, "GAMING EXTRAS: %s", h->gaming_extras ? "ON" : "OFF"); break;
    case GXR_PAUSE:  snprintf(buf, cap, "%s", h->gx_paused ? "RESUME" : "PAUSE"); break;
    case GXR_REWIND: snprintf(buf, cap, "REWIND: %s", h->gx_rewinding ? "STOP" : "HOLD"); break;
    case GXR_BACK:   snprintf(buf, cap, "STEP BACK"); break;
    case GXR_FWD:    snprintf(buf, cap, "STEP FORWARD"); break;
    case GXR_SAVE1:  snprintf(buf, cap, "QUICK SAVE  [SLOT 1]"); break;
    case GXR_LOAD1:  snprintf(buf, cap, "QUICK LOAD  [SLOT 1]"); break;
    case GXR_SAVE2:  snprintf(buf, cap, "SAVE SLOT 2"); break;
    case GXR_LOAD2:  snprintf(buf, cap, "LOAD SLOT 2"); break;
    case GXR_SAVE3:  snprintf(buf, cap, "SAVE SLOT 3"); break;
    case GXR_LOAD3:  snprintf(buf, cap, "LOAD SLOT 3"); break;
    default: buf[0] = 0; break;
    }
}

static void gx_setting_set(HostState *h, int on) {
    h->gaming_extras = on;
    settings_set_bool(h->settings_path, "gaming_extras", on);
    if (h->gx_enabled || on) snprintf(h->gx_last, sizeof h->gx_last,
                                     on ? "TAKES EFFECT NEXT GUEST" : "OFF - NEXT GUEST");
}

static void gx_activate(HostState *h, int idx) {
    char dir[1300];
    gx_slot_dir(h, dir, sizeof dir);
    mkdir_p_simple(dir);
    switch (idx) {
    case GXR_TOGGLE: gx_setting_set(h, !h->gaming_extras); break;
    case GXR_PAUSE:  gx_send(h, h->gx_paused ? "resume" : "pause", NULL); break;
    case GXR_REWIND: gx_send(h, "rewind", h->gx_rewinding ? "off" : "on"); break;
    case GXR_BACK:   gx_send(h, "rewind", "back"); break;
    case GXR_FWD:    gx_send(h, "rewind", "fwd"); break;
    case GXR_SAVE1:  gx_send(h, "save", "1"); break;
    case GXR_LOAD1:  gx_send(h, "load", "1"); break;
    case GXR_SAVE2:  gx_send(h, "save", "2"); break;
    case GXR_LOAD2:  gx_send(h, "load", "2"); break;
    case GXR_SAVE3:  gx_send(h, "save", "3"); break;
    case GXR_LOAD3:  gx_send(h, "load", "3"); break;
    default: break;
    }
    gx_read_state(h);
}

static VRect gx_card_rect(const HostState *h) {
    return (VRect){ h->screen_rect.x + 8, h->screen_rect.y + 8, PANEL_W - 16, PANEL_H - 16 };
}

static VRect gx_row_rect(const HostState *h, int idx) {
    VRect card = gx_card_rect(h);
    return (VRect){ card.x + 8, card.y + 24 + idx * 16, card.w - 16, 13 };
}

static void init_state(HostState *h) {
    memset(h, 0, sizeof *h);
    pthread_mutex_init(&h->fb_lock, NULL);
    pthread_mutex_init(&h->audio_lock, NULL);
    /* Absent hardware (FM radio, raw USB gadget) stays inactive on desktop */
    h->caps = VPOD_CAP_DISPLAY | VPOD_CAP_TOUCH_WHEEL | VPOD_CAP_KEYBOARD |
              VPOD_CAP_AUDIO_OUT | VPOD_CAP_STORAGE | VPOD_CAP_CHARGING;
    h->clicker_on = 1;
    h->store_build = is_store_build();
    h->system = h->store_build ? SYS_ROCKBOX : SYS_REPRISE;
    {
        const char *play_env = getenv("VPOD_PLAY");
        if (play_env && *play_env && !(play_env[0] == '0' || play_env[0] == 'f' ||
                                       play_env[0] == 'F' || play_env[0] == 'n' ||
                                       play_env[0] == 'N')) {
            h->play_mode = 1;
            if (!h->store_build) h->system = SYS_REPRISE;
        }
    }
    h->accurate_mode = 0;
    h->audio_rate_hz = 44100;
    h->audio_gain = 1.0f;
    h->backlight_level = 32;
    h->key_fd = -1;
    h->audio_fd = -1;
    h->touch_finger = -1;
    h->action_delay_us = 40000;
    h->host_volume_pct = 100;
    h->batt_percent = 100;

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

    h->theme_dark = detect_desktop_dark();
    h->theme_target = h->theme_dark;
    h->theme_mix = h->theme_dark ? 1.0f : 0.0f;
    h->theme_follow = !(getenv("VPOD_THEME") && *getenv("VPOD_THEME"));
    theme_read_desktop();
    palette_mix(&h->pal, h->theme_dark, h->theme_mix);
    if (h->theme_follow) palette_follow_desktop(&h->pal);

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
    {
        const char *rp = getenv("VPOD_REPRISEOS");
        if (rp && *rp)
            h->repriseos = !(rp[0] == '0' || rp[0] == 'f' || rp[0] == 'F' ||
                             rp[0] == 'n' || rp[0] == 'N');
        else
            h->repriseos = settings_get_bool(h->settings_path, "repriseos", 1);
    }
    h->trackpad_wheel_enabled = settings_get_bool(h->settings_path, "trackpad_wheel", 1);
    h->mouse_lock_enabled = settings_get_bool(h->settings_path, "mouse_lock", 0);
    h->host_volume_pct = settings_get_int(h->settings_path, "host_volume", 100);
    if (h->host_volume_pct < 0) h->host_volume_pct = 0;
    if (h->host_volume_pct > 100) h->host_volume_pct = 100;
    /* Gaming Extras: ON by default in vPod Play, OFF in regular vPod until
     * enabled (docs/GAMING-EXTRAS.md); VPOD_GAMING_EXTRAS overrides a run. */
    {
        const char *ge = getenv("VPOD_GAMING_EXTRAS");
        if (ge && *ge)
            h->gaming_extras = !(ge[0] == '0' || ge[0] == 'f' || ge[0] == 'F' ||
                                 ge[0] == 'n' || ge[0] == 'N');
        else
            h->gaming_extras = settings_get_bool(h->settings_path, "gaming_extras",
                                                 h->play_mode ? 1 : 0);
    }
    h->expose_firmware = settings_get_bool(h->settings_path, "play_expose_firmware", 0);
    h->sleep_inhibit = settings_get_bool(h->settings_path, "sleep_inhibit", 1);
    h->mpris_fd = -1;
    /* Storage choice: VPOD_DRIVE_LOCATION (explicit) then the saved one. */
    const char *loc = getenv("VPOD_DRIVE_LOCATION");
    if (loc && *loc)
        snprintf(h->storage_location, sizeof h->storage_location, "%s", loc);
    else
        settings_get_str(h->settings_path, "storage_location", h->storage_location,
                         sizeof h->storage_location);
    layout_toolbar(h);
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

static void render_shell(HostState *h) {
    Palette local;
    palette_mix(&local, h->theme_dark, h->theme_mix);
    /* When the desktop publishes its own theme colors the window follows
     * them instead of the neutral materials (VPOD_THEME or the Quick Menu
     * THEME row turn this off). */
    if (h->theme_follow) palette_follow_desktop(&local);
    h->pal = local;
    const Palette *p = &h->pal;

    /* Theme-aware desktop backdrop, slightly translucent-looking vertical wash */
    for (int y = 0; y < WIN_H; y++) {
        float ty = (float)y / (float)(WIN_H - 1);
        uint32_t row = color_mix(p->c[P_BG_TOP], p->c[P_BG_BOT], ty);
        uint32_t *dst = &h->canvas[y * WIN_W];
        for (int x = 0; x < WIN_W; x++) dst[x] = row;
    }

    /* Unified glass toolbar: HOLD, system selector, volume, battery, settings, "+" Get More, close */
    layout_toolbar(h);
    fill_round_rect_grad(h->canvas, h->toolbar_rect, 20,
                         p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], p->c[P_GLASS_EDGE]);

    /* Pills sit on the glass toolbar and use the matching material; the
     * firmware pill brightens while held (it is also the window drag handle). */
    fill_round_rect_grad(h->canvas, h->btn_sys, 15,
                         h->sys_press ? color_mix(p->c[P_PILL_TOP], p->c[P_PILL_TEXT], 0.20f) : p->c[P_PILL_TOP],
                         h->sys_press ? color_mix(p->c[P_PILL_BOT], p->c[P_PILL_TEXT], 0.20f) : p->c[P_PILL_BOT],
                         p->c[P_PILL_EDGE]);
    fill_round_rect_grad(h->canvas, h->btn_battery, 15,
                         p->c[P_PILL_TOP], p->c[P_PILL_BOT], p->c[P_PILL_EDGE]);
    fill_round_rect_grad(h->canvas, h->btn_close, 15,
                         p->c[P_PILL_TOP], p->c[P_PILL_BOT], p->c[P_PILL_EDGE]);
    fill_round_rect_grad(h->canvas, h->btn_settings, 15,
                         p->c[P_PILL_TOP], p->c[P_PILL_BOT], p->c[P_PILL_EDGE]);
    draw_icon_sliders(h->canvas, h->btn_settings.x + 10, h->btn_settings.y + 15, p->c[P_PILL_TEXT]);
    if (get_more_supported(h)) {
        fill_round_rect_grad(h->canvas, h->btn_plus, 15,
                             p->c[P_PILL_TOP], p->c[P_PILL_BOT], p->c[P_PILL_EDGE]);
        draw_icon_plus(h->canvas, h->btn_plus.x + 9, h->btn_plus.y + 14, p->c[P_PILL_TEXT]);
    }
    fill_round_rect_grad(h->canvas, h->btn_mute, 12,
                         p->c[P_PILL_TOP], p->c[P_PILL_BOT], p->c[P_PILL_EDGE]);
    draw_icon_speaker(h->canvas, h->btn_mute.x + 8, h->btn_mute.y + 15,
                      h->host_muted, p->c[P_PILL_TEXT]);
    {
        VRect tr = h->vol_track;
        fill_round_rect(h->canvas, tr, 3, p->c[P_PILL_EDGE], p->c[P_PILL_EDGE]);
        int pct = h->host_muted ? 0 : h->host_volume_pct;
        int fill_w = (tr.w - 1) * pct / 100;
        if (fill_w > 0) {
            VRect fr = { tr.x, tr.y, fill_w + 1, tr.h };
            fill_round_rect(h->canvas, fr, 3, p->c[P_ACCENT], p->c[P_ACCENT]);
        }
        int kx = tr.x + (tr.w - 1) * pct / 100;
        fill_circle(h->canvas, kx, tr.y + tr.h / 2, 4, p->c[P_HOLD_KNOB], p->c[P_PILL_EDGE]);
    }
    {
        char blbl[16];
        battery_pill_label(h, blbl, sizeof blbl);
        draw_icon_battery(h->canvas, h->btn_battery.x + 3, h->btn_battery.y + 10,
                          h->battery_passthrough && h->batt_present, h->batt_percent,
                          h->battery_passthrough && h->batt_charging,
                          p->c[P_PILL_TEXT], p->c[P_ACCENT], p->c[P_HOLD_ON]);
        draw_text(h->canvas, blbl, h->btn_battery.x + 18, h->btn_battery.y + 11,
                  1, p->c[P_PILL_TEXT], 0);
    }
    {
        char label[48];
        toolbar_sys_label(h, label, sizeof label);
        int sc = h->sys_scale > 0 ? h->sys_scale : toolbar_sys_scale(h);
        draw_text(h->canvas, label, h->btn_sys.x, h->btn_sys.y + (sc == 1 ? 11 : 8),
                  sc, p->c[P_PILL_TEXT], h->btn_sys.w);
    }
    draw_text(h->canvas, "X", h->btn_close.x, h->btn_close.y + 8,
              2, p->c[P_PILL_TEXT], h->btn_close.w);

    /* Hold switch stays on the left of the toolbar, in both themes. */
    {
        VRect hr = h->btn_hold;
        draw_text(h->canvas, "HOLD", hr.x + 4, hr.y + 8, 2, p->c[P_TEXT], 0);
        VRect track = { hr.x + 52, hr.y + 8, 22, 14 };
        uint32_t track_fill = h->hold_on ? p->c[P_HOLD_ON] : p->c[P_HOLD_OFF];
        fill_round_rect(h->canvas, track, 7, track_fill, p->c[P_HOLD_EDGE]);
        int knob_x = h->hold_on ? track.x + track.w - 6 : track.x + 6;
        fill_circle(h->canvas, knob_x, track.y + 7, 5,
                    p->c[P_HOLD_KNOB], p->c[P_HOLD_EDGE]);
    }

    /* No painted iPod body: the theme's own window background is the shell.
     * The 320x240 guest panel and the wheel input surface sit directly on
     * it, so the window keeps whatever look the user's desktop theme has. */

    /* Hairline bezel ring around the guest panel, in theme-derived colors */
    VRect bezel = { h->screen_rect.x - 7, h->screen_rect.y - 7,
                    PANEL_W + 14, PANEL_H + 14 };
    fill_round_rect_grad(h->canvas, bezel, 8, p->c[P_BEZEL], p->c[P_BEZEL], p->c[P_BEZEL_EDGE]);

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

    /* vPod Play shelf replaces the guest panel while no game is running, and
     * while the guest boots silently for a launch (no boot screens on the
     * panel until the game puts its window up, unless Expose full firmware
     * is on). */
    if (h->play_mode && !h->play_running) play_render_shelf(h, p);
    else if (h->play_mode && h->play_running && !h->game_life && !h->expose_firmware)
        play_render_boot(h, p);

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

    /* Numeric install progress: the host shows the percentage the installer
     * reports (download, verify, unpack, apply) instead of a spinner. */
    if (h->gm_busy) {
        VRect card = get_more_rect(h);
        fill_round_rect_grad(h->canvas, card, 10,
                             p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], p->c[P_ACCENT]);
        char line[96];
        snprintf(line, sizeof line, "%s %.20s", gm_action_verb(h->gm_worker_action),
                 h->gm_worker_subject);
        draw_text(h->canvas, line, card.x, card.y + 12, 1, p->c[P_TEXT], card.w);
        {
            /* Phase plus the byte counts and ETA the shared record carries
             * (-1 when unknown): "DOWNLOADING · 12.3 of 35.2 MB · 2:41 remaining". */
            char bytes[40], eta[24], sub[120];
            gm_bytes_line(h, bytes, sizeof bytes);
            gm_eta_line(h, eta, sizeof eta);
            snprintf(sub, sizeof sub, "%s%s%s%s%s",
                     h->gm_phase[0] ? h->gm_phase : "STARTING",
                     bytes[0] ? " · " : "", bytes,
                     eta[0] ? " · " : "", eta);
            draw_text(h->canvas, sub, card.x, card.y + 34, 1, p->c[P_TEXT_DIM], card.w);
        }
        VRect bar = { card.x + 8, card.y + 60, card.w - 16, 12 };
        fill_round_rect(h->canvas, bar, 4, p->c[P_PILL_EDGE], p->c[P_PILL_EDGE]);
        int fw = (bar.w - 2) * h->gm_percent / 100;
        if (fw > 0) {
            VRect fill = { bar.x + 1, bar.y + 1, fw, bar.h - 2 };
            fill_round_rect(h->canvas, fill, 3, p->c[P_ACCENT], p->c[P_ACCENT]);
        }
        char pct[16];
        snprintf(pct, sizeof pct, "%d%%", h->gm_percent);
        draw_text(h->canvas, pct, card.x + (card.w - text_width(pct, 2)) / 2, card.y + 88, 2,
                  p->c[P_TEXT], 0);
    }

    /* "+" Get More... menu: the three catalog groups, then one group's items */
    if (h->gm_open && !h->gm_busy) {
        VRect card = get_more_rect(h);
        fill_round_rect_grad(h->canvas, card, 10,
                             p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], p->c[P_ACCENT]);
        const char *heading = h->gm_kind < 0 ? "GET MORE" : GM_KINDS[h->gm_kind].title;
        draw_text(h->canvas, heading, card.x, card.y + 8, 1, p->c[P_TEXT], card.w);
        if (h->gm_count == 0) {
            draw_text(h->canvas, "THE CATALOG IS EMPTY", card.x, card.y + 70, 1, p->c[P_TEXT], card.w);
            draw_text(h->canvas, "CHECK THE NETWORK CONNECTION", card.x, card.y + 86, 1, p->c[P_TEXT_DIM], card.w);
            draw_text(h->canvas, "AND TRY AGAIN", card.x, card.y + 100, 1, p->c[P_TEXT_DIM], card.w);
        } else {
            for (int i = 0; i < GM_VISIBLE; i++) {
                int abs = h->gm_top + i;
                if (abs >= h->gm_count) break;
                struct gm_row row;
                if (!gm_view_row(h, abs, &row)) continue;
                VRect rr = get_more_row_rect(h, i);
                int sel = (abs == h->gm_sel);
                fill_round_rect_grad(h->canvas, rr, 5,
                                     sel ? p->c[P_ACCENT] : p->c[P_PILL_TOP],
                                     sel ? p->c[P_ACCENT] : p->c[P_PILL_BOT], p->c[P_PILL_EDGE]);
                uint32_t fg = sel ? argb(255, 255, 255, 255) : p->c[P_PILL_TEXT];
                char lbl[112];
                if (strcmp(row.kind, "group") == 0) {
                    snprintf(lbl, sizeof lbl, "%.30s", row.name);
                } else if (strcmp(row.kind, "file") == 0) {
                    snprintf(lbl, sizeof lbl, "%.30s", row.name);
                } else {
                    const char *st = strcmp(row.state, "installed") == 0 ? " INSTALLED"
                                   : (strcmp(row.state, "update") == 0 ? " UPDATE"
                                   : (strcmp(row.state, "staged") == 0 ? " RESTART NEEDED" : ""));
                    snprintf(lbl, sizeof lbl, "%.26s %.8s%s", row.name, row.version, st);
                }
                draw_text(h->canvas, lbl, rr.x + 6, rr.y + (rr.h - 7) / 2, 1, fg, 0);
            }
        }
        if (h->gm_status[0]) {
            draw_text(h->canvas, h->gm_status, card.x, card.y + card.h - 20, 1, p->c[P_HOLD_ON], card.w);
        } else if (h->gm_count > 0) {
            char hint[96];
            snprintf(hint, sizeof hint, "%d/%d  ENTER: CHOOSE  ESC: %s",
                     h->gm_sel + 1, h->gm_count, h->gm_kind < 0 ? "CLOSE" : "BACK");
            draw_text(h->canvas, hint, card.x, card.y + card.h - 20, 1, p->c[P_TEXT_DIM], card.w);
        } else {
            draw_text(h->canvas, "ESC: CLOSE", card.x, card.y + card.h - 20, 1, p->c[P_TEXT_DIM], card.w);
        }
    }

    /* Gaming Extras card: pause, save states and rewind, answered by the
     * runner's gx.state. Rows stay inert-looking with a sentence when the
     * guest has no restorable state rather than pretending to work. */
    if (h->gx_open) {
        VRect card = gx_card_rect(h);
        fill_round_rect_grad(h->canvas, card, 10,
                             p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], p->c[P_ACCENT]);
        draw_text(h->canvas, "GAMING EXTRAS", card.x, card.y + 8, 1, p->c[P_TEXT], card.w);
        for (int i = 0; i < GXR_COUNT; i++) {
            VRect rr = gx_row_rect(h, i);
            int sel = (i == h->gx_sel);
            fill_round_rect_grad(h->canvas, rr, 5,
                                 sel ? p->c[P_ACCENT] : p->c[P_PILL_TOP],
                                 sel ? p->c[P_ACCENT] : p->c[P_PILL_BOT], p->c[P_PILL_EDGE]);
            uint32_t fg = sel ? argb(255, 255, 255, 255)
                              : ((i == GXR_TOGGLE || h->gaming_extras)
                                 ? p->c[P_PILL_TEXT] : p->c[P_TEXT_DIM]);
            char lbl[40];
            gx_row_label(h, i, lbl, sizeof lbl);
            draw_text(h->canvas, lbl, rr.x + 6, rr.y + 3, 1, fg, 0);
        }
        char foot[96];
        if (!gx_runner_on(h)) {
            snprintf(foot, sizeof foot, "NEEDS THE CLASSIC GUEST AND GAMING EXTRAS ON");
        } else if (!h->gx_enabled) {
            snprintf(foot, sizeof foot, "TAKES EFFECT WITH THE NEXT GUEST");
        } else {
            snprintf(foot, sizeof foot, "%.18s  RW %d  %.10s", h->gx_last,
                     h->gx_rewind_frames, h->gx_slots[0] ? h->gx_slots : "NO SLOTS");
        }
        draw_text(h->canvas, foot, card.x, card.y + card.h - 18, 1,
                  h->gx_enabled ? p->c[P_HOLD_ON] : p->c[P_TEXT_DIM], card.w);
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

static void key_log_append(HostState *h, const char *s, size_t n) {
    if (h->key_log_len + (int)n > (int)sizeof h->key_log) return;
    memcpy(h->key_log + h->key_log_len, s, n);
    h->key_log_len += (int)n;
}

static void send_key(HostState *h, unsigned char b) {
    char c = (char)b;
    key_log_append(h, &c, 1);
    if (h->key_fd < 0) return;
    ssize_t n = write(h->key_fd, &b, 1);
    (void)n;
}

static void send_touch_pos(HostState *h, int pos) {
    char msg[4];
    snprintf(msg, sizeof msg, "@%02x", pos & 0x7f);
    key_log_append(h, msg, 3);
    if (h->key_fd < 0) return;
    ssize_t n = write(h->key_fd, msg, 3);
    (void)n;
}

/* Virtual click wheel shared by trackpad wheel mode and mouse lock. Positions
 * match the macOS mapping: 96 counts per turn (3.75 deg each), mapped to the
 * runner's 0..119 wire positions by the same bijection macOS uses. */
static int wire_pos_from_raw96(int raw) {
    int r = ((raw % 96) + 96) % 96;
    return ((r * 5 + 3) / 4) % 120;
}

static int raw96_from_xy(double dx, double dy) {
    double cw = atan2(dx, -dy) * 180.0 / PI_D;
    if (cw < 0) cw += 360.0;
    int r = (int)(cw / 3.75);
    if (r >= 96) r = 95;
    return r;
}

static int sector_from_xy(double dx, double dy) {
    double deg = atan2(dy, dx) * 180.0 / PI_D;
    if (deg >= -135.0 && deg < -45.0) return 1; /* Menu */
    if (deg >= -45.0  && deg < 45.0)  return 2; /* Next */
    if (deg >= 45.0   && deg < 135.0) return 3; /* Play */
    return 4;                                   /* Prev */
}

static double normalize_angle(double a) {
    while (a > PI_D) a -= 2.0 * PI_D;
    while (a < -PI_D) a += 2.0 * PI_D;
    return a;
}

static void vwheel_reset(VirtualWheel *w) { memset(w, 0, sizeof *w); }

/* Map a normalized finger position on a trackpad (0..1, 0..1) onto a virtual
 * click wheel centred on the pad and filling its short side, like macOS. */
static void trackpad_map(double nx, double ny, double aspect,
                         double *qx, double *qy, int *on_center, int *sector) {
    double ar = aspect > 0.1 ? aspect : 1.6;
    double u = (nx - 0.5) * ar;
    double v = (ny - 0.5);
    double half_min = 0.49 * (ar < 1.0 ? ar : 1.0);
    *qx = u / half_min;
    *qy = v / half_min;
    double d = hypot(*qx, *qy);
    *on_center = d <= 0.36;
    *sector = *on_center ? 0 : sector_from_xy(*qx, *qy);
}

static int vwheel_accumulate(VirtualWheel *w, double angle, InputAction *out) {
    double delta = normalize_angle(angle - w->last_angle);
    if (fabs(delta) <= PI_D / 2.0) w->accum += delta * 180.0 / PI_D;
    const double step = 3.75;
    int n = 0;
    while (fabs(w->accum) >= step && n < 24) {
        int dir = w->accum > 0 ? 1 : -1;
        w->accum -= (double)dir * step;
        w->raw96 = ((w->raw96 + dir) % 96 + 96) % 96;
        out[n].kind = ACT_TOUCH_POS;
        out[n].value = wire_pos_from_raw96(w->raw96);
        n++;
    }
    w->last_angle = angle;
    return n;
}

/* One absolute trackpad contact: down / move / up produce runner actions. */
static int trackpad_contact_down(VirtualWheel *w, double nx, double ny, double aspect, InputAction *out) {
    vwheel_reset(w);
    double qx, qy;
    int oc, sec;
    trackpad_map(nx, ny, aspect, &qx, &qy, &oc, &sec);
    w->active = 1;
    w->on_center = oc;
    w->sector = sec;
    w->last_angle = atan2(qy, qx);
    if (oc) { w->ring_active = 0; return 0; }
    w->raw96 = raw96_from_xy(qx, qy);
    w->ring_active = 1;
    out[0].kind = ACT_TOUCH_POS;
    out[0].value = wire_pos_from_raw96(w->raw96);
    return 1;
}

static int trackpad_contact_move(VirtualWheel *w, double nx, double ny, double aspect, InputAction *out) {
    if (!w->active) return 0;
    double qx, qy;
    int oc, sec;
    trackpad_map(nx, ny, aspect, &qx, &qy, &oc, &sec);
    w->on_center = oc;
    w->sector = sec;
    int n = 0;
    if (oc) {
        if (w->ring_active) {
            out[n].kind = ACT_TOUCH_LIFT; out[n].value = 0; n++;
            w->ring_active = 0;
        }
        w->last_angle = atan2(qy, qx);
        w->accum = 0;
        return n;
    }
    double angle = atan2(qy, qx);
    if (!w->ring_active) {
        w->ring_active = 1;
        w->raw96 = raw96_from_xy(qx, qy);
        out[n].kind = ACT_TOUCH_POS;
        out[n].value = wire_pos_from_raw96(w->raw96);
        n++;
        w->last_angle = angle;
        w->accum = 0;
        return n;
    }
    n += vwheel_accumulate(w, angle, out + n);
    if (n > 0) w->moved = 1;
    return n;
}

static int trackpad_contact_up(VirtualWheel *w, InputAction *out) {
    if (!w->active) return 0;
    int n = 0;
    if (w->ring_active) {
        out[n].kind = ACT_TOUCH_LIFT; out[n].value = 0; n++;
        w->ring_active = 0;
    }
    if (!w->moved) {
        if (w->on_center) {
            out[n].kind = ACT_SELECT; out[n].value = 0; n++;
        } else if (w->sector >= 1 && w->sector <= 4) {
            out[n].kind = ACT_SECTOR; out[n].value = w->sector; n++;
        }
    }
    w->active = 0;
    return n;
}

/* Captured pointer (mouse lock, or relative touchpad motion): relative motion
 * moves a virtual finger inside a virtual wheel. */
static void vwheel_relative_begin(VirtualWheel *w) {
    vwheel_reset(w);
    w->active = 1;
    w->on_center = 1;
}

static int vwheel_relative_move(VirtualWheel *w, double dx, double dy, InputAction *out) {
    if (!w->active) return 0;
    w->vx += dx;
    w->vy += dy;
    double r = hypot(w->vx, w->vy);
    const double radius = 70.0;
    if (r > radius) { w->vx *= radius / r; w->vy *= radius / r; r = radius; }
    int oc = r <= 22.0;
    w->on_center = oc;
    w->sector = oc ? 0 : sector_from_xy(w->vx, w->vy);
    int n = 0;
    if (r < 1.0) { w->last_angle = 0.0; return 0; }
    double angle = atan2(w->vy, w->vx);
    if (oc) {
        if (w->ring_active) {
            out[n].kind = ACT_TOUCH_LIFT; out[n].value = 0; n++;
            w->ring_active = 0;
        }
        w->last_angle = angle;
        w->accum = 0;
        return n;
    }
    if (!w->ring_active) {
        w->ring_active = 1;
        w->raw96 = raw96_from_xy(w->vx, w->vy);
        out[n].kind = ACT_TOUCH_POS;
        out[n].value = wire_pos_from_raw96(w->raw96);
        n++;
        w->last_angle = angle;
        w->accum = 0;
        return n;
    }
    n += vwheel_accumulate(w, angle, out + n);
    return n;
}

static void vwheel_press(VirtualWheel *w) {
    if (!w->active) return;
    w->click_on_center = w->on_center;
    w->click_sector = w->sector;
}

static int vwheel_release(VirtualWheel *w, InputAction *out) {
    if (!w->active) return 0;
    int n = 0;
    if (w->ring_active) {
        out[n].kind = ACT_TOUCH_LIFT; out[n].value = 0; n++;
        w->ring_active = 0;
    }
    if (w->click_on_center) {
        out[n].kind = ACT_SELECT; out[n].value = 0; n++;
    } else if (w->click_sector >= 1 && w->click_sector <= 4) {
        out[n].kind = ACT_SECTOR; out[n].value = w->click_sector; n++;
    }
    w->click_on_center = 0;
    w->click_sector = 0;
    return n;
}

static void apply_actions(HostState *h, const InputAction *acts, int n) {
    static const unsigned char dn[5] = { 0, 'M', 'F', 'P', 'B' };
    static const unsigned char up[5] = { 0, 'm', 'f', 'p', 'b' };
    for (int i = 0; i < n; i++) {
        switch (acts[i].kind) {
        case ACT_TOUCH_POS:
            send_touch_pos(h, acts[i].value);
            break;
        case ACT_TOUCH_LIFT:
            send_key(h, '&');
            break;
        case ACT_SELECT:
            send_key(h, '\n');
            usleep((useconds_t)h->action_delay_us);
            send_key(h, 0);
            break;
        case ACT_SECTOR:
            if (acts[i].value >= 1 && acts[i].value <= 4) {
                send_key(h, dn[acts[i].value]);
                usleep((useconds_t)h->action_delay_us);
                send_key(h, up[acts[i].value]);
            }
            break;
        default:
            break;
        }
    }
}

/* ---------- Idle screen: ask the desktop session not to idle ----------
 * The guest paints its own idle frame; the desktop must not blank or suspend
 * before the guest does. systemd-inhibit holds an idle/sleep lock while it
 * runs, so the host keeps one child for as long as the guest is awake and
 * stops it with the guest. VPOD_SLEEP_INHIBIT=0 turns it off, and
 * VPOD_SLEEP_INHIBIT_CMD swaps the command for tests. */
static void sleep_inhibit_start(HostState *h) {
    if (h->inhibit_pid > 0 || !h->sleep_inhibit) return;
    const char *cmd = getenv("VPOD_SLEEP_INHIBIT_CMD");
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }
        if (cmd && *cmd) execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        execlp("systemd-inhibit", "systemd-inhibit", "--what=idle:sleep", "--who=vPod",
               "--why=vPod keeps the guest idle screen visible", "--mode=block",
               "sleep", "infinity", (char *)NULL);
        _exit(127);
    }
    h->inhibit_pid = pid;
}

static void sleep_inhibit_stop(HostState *h) {
    if (h->inhibit_pid <= 0) return;
    kill(h->inhibit_pid, SIGTERM);
    waitpid(h->inhibit_pid, NULL, 0);
    h->inhibit_pid = 0;
}

/* ---------- Now Playing: track metadata from the drive's own file ----------
 * The runner announces the track the guest opened and whether the guest's
 * audio is playing (FRAMEOUT_EVENT_TRACK / FRAMEOUT_EVENT_PLAYSTATE) and
 * writes the file's volume path to $RUNNER_TMP/nowplaying. The host reads the
 * ID3v2 tags straight out of that file; it never writes to the drive. */

static void id3_utf8(const unsigned char *b, size_t n, int enc, char *out, size_t cap) {
    size_t o = 0;
    char *dst = out;
    if (cap == 0) return;
    if (enc == 0) {                     /* ISO-8859-1 */
        for (size_t i = 0; i < n && o + 1 < cap; i++) {
            unsigned c = b[i];
            if (c == 0) break;
            if (c < 0x80) dst[o++] = (char)c;
            else if (o + 2 < cap) { dst[o++] = (char)(0xC0 | (c >> 6)); dst[o++] = (char)(0x80 | (c & 0x3F)); }
            else break;
        }
    } else if (enc == 3) {              /* UTF-8 */
        for (size_t i = 0; i < n && o + 1 < cap; i++) {
            if (b[i] == 0) break;
            dst[o++] = (char)b[i];
        }
    } else {                            /* UTF-16 with or without a BOM */
        size_t i = 0;
        int be = 0;
        if (n >= 2 && b[0] == 0xFE && b[1] == 0xFF) { be = 1; i = 2; }
        else if (n >= 2 && b[0] == 0xFF && b[1] == 0xFE) { be = 0; i = 2; }
        else be = (enc == 2);
        for (; i + 1 < n && o + 1 < cap; i += 2) {
            unsigned cp = be ? ((unsigned)b[i] << 8) | b[i + 1] : b[i] | ((unsigned)b[i + 1] << 8);
            if (cp == 0) break;
            if (cp < 0x80) dst[o++] = (char)cp;
            else if (cp < 0x800 && o + 2 < cap) {
                dst[o++] = (char)(0xC0 | (cp >> 6));
                dst[o++] = (char)(0x80 | (cp & 0x3F));
            } else if (o + 3 < cap) {
                dst[o++] = (char)(0xE0 | (cp >> 12));
                dst[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                dst[o++] = (char)(0x80 | (cp & 0x3F));
            } else break;
        }
    }
    dst[o] = 0;
}

static long id3_syncsafe(const unsigned char *b) {
    return ((long)(b[0] & 0x7f) << 21) | ((long)(b[1] & 0x7f) << 14) |
           ((long)(b[2] & 0x7f) << 7) | (long)(b[3] & 0x7f);
}

/* Reads the ID3v2 title, artist and album of one file. Returns 1 when a
 * title was found. Anything unreadable leaves the strings empty. */
static int id3_read_tags(const char *file, char *title, size_t tcap,
                         char *artist, size_t acap, char *album, size_t bcap) {
    if (tcap) title[0] = 0;
    if (acap) artist[0] = 0;
    if (bcap) album[0] = 0;
    FILE *f = fopen(file, "rb");
    if (!f) return 0;
    unsigned char hdr[10];
    if (fread(hdr, 1, 10, f) != 10 || memcmp(hdr, "ID3", 3) != 0) { fclose(f); return 0; }
    int ver = hdr[3];
    long size = id3_syncsafe(hdr + 6);
    if (size <= 0 || size > 4 * 1024 * 1024) { fclose(f); return 0; }
    unsigned char *buf = malloc((size_t)size);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);
    size_t off = 0;
    while (off + 10 <= got) {
        if (buf[off] == 0) break;
        char id[5];
        memcpy(id, buf + off, 4); id[4] = 0;
        long fsz = (ver >= 4) ? id3_syncsafe(buf + off + 4)
                              : (long)((buf[off + 4] << 24) | (buf[off + 5] << 16) |
                                       (buf[off + 6] << 8) | buf[off + 7]);
        if (fsz <= 0 || off + 10 + (size_t)fsz > got) break;
        const unsigned char *body = buf + off + 10;
        if (!strcmp(id, "TIT2") && tcap > 1)
            id3_utf8(body + 1, (size_t)fsz - 1, body[0], title, tcap);
        else if (!strcmp(id, "TPE1") && acap > 1)
            id3_utf8(body + 1, (size_t)fsz - 1, body[0], artist, acap);
        else if (!strcmp(id, "TALB") && bcap > 1)
            id3_utf8(body + 1, (size_t)fsz - 1, body[0], album, bcap);
        off += 10 + (size_t)fsz;
    }
    free(buf);
    return tcap > 0 && title[0] != 0;
}

static void np_base_name(const char *path, char *out, size_t cap) {
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
    snprintf(out, cap, "%s", b);
    char *dot = strrchr(out, '.');
    if (dot && dot != out) *dot = 0;
}

/* Resolve the file the runner announced and read what it says it is. The
 * runner writes "<volume path>\n<serial>\n" to nowplaying. */
static void VPOD_UNUSED_FN np_resolve(HostState *h) {
    char path[1300], file[2400], line[512];
    h->np_title[0] = h->np_artist[0] = h->np_album[0] = 0;
    if (h->track_serial <= 0) return;
    snprintf(path, sizeof path, "%snowplaying", h->gx_tmp);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char vol[512] = "";
    if (fgets(vol, sizeof vol, f)) { char *nl = strpbrk(vol, "\r\n"); if (nl) *nl = 0; }
    (void)fgets(line, sizeof line, f);
    fclose(f);
    if (!vol[0]) return;
    resolve_drive(h);
    if (h->folder_path && *h->folder_path)
        snprintf(file, sizeof file, "%s/%s", h->folder_path, vol);
    else
        snprintf(file, sizeof file, "%s", vol);
    if (!id3_read_tags(file, h->np_title, sizeof h->np_title,
                       h->np_artist, sizeof h->np_artist,
                       h->np_album, sizeof h->np_album)) {
        np_base_name(vol, h->np_title, sizeof h->np_title);
    }
}

/* ---------- MPRIS: org.mpris.MediaPlayer2.vpod on the session bus ----------
 * A small D-Bus client is enough here: the host owns one well-known name,
 * answers Introspect / Properties.Get / Properties.GetAll, and turns
 * PlayPause, Next and Previous into the guest's own key bytes. Everything
 * else the desktop asks (CanSeek, TrackList) is answered honestly with no. */

typedef struct { uint8_t *p; size_t len, cap; } Dbuf;

static void db_need(Dbuf *b, size_t n) {
    if (b->len + n <= b->cap) return;
    size_t c = b->cap ? b->cap : 128;
    while (c < b->len + n) c *= 2;
    b->p = (uint8_t *)realloc(b->p, c);
    b->cap = c;
}
static void db_u8(Dbuf *b, uint8_t v) { db_need(b, 1); b->p[b->len++] = v; }
static void db_align(Dbuf *b, size_t a) { while (a > 1 && (b->len % a) != 0) db_u8(b, 0); }
static void db_u32(Dbuf *b, uint32_t v) {
    db_align(b, 4);
    for (int i = 0; i < 4; i++) db_u8(b, (uint8_t)(v >> (8 * i)));
}
static void db_u64(Dbuf *b, uint64_t v) {
    db_align(b, 8);
    for (int i = 0; i < 8; i++) db_u8(b, (uint8_t)(v >> (8 * i)));
}
static void db_str(Dbuf *b, const char *s) {
    uint32_t n = (uint32_t)strlen(s);
    db_u32(b, n);
    for (uint32_t i = 0; i < n; i++) db_u8(b, (uint8_t)s[i]);
    db_u8(b, 0);
}
static void db_sig(Dbuf *b, const char *s) {
    uint8_t n = (uint8_t)strlen(s);
    db_u8(b, n);
    for (uint8_t i = 0; i < n; i++) db_u8(b, (uint8_t)s[i]);
    db_u8(b, 0);
}
static void db_append(Dbuf *b, const Dbuf *src) {
    if (!src->len) return;
    db_need(b, src->len);
    memcpy(b->p + b->len, src->p, src->len);
    b->len += src->len;
}
static void db_array(Dbuf *out, size_t elem_align, const Dbuf *inner) {
    db_align(out, 4);
    db_u32(out, (uint32_t)inner->len);
    db_align(out, elem_align);
    db_append(out, inner);
}
static void db_dict_s(Dbuf *d, const char *key, const char *val) {
    db_align(d, 8); db_str(d, key); db_sig(d, "s"); db_str(d, val);
}
static void db_dict_o(Dbuf *d, const char *key, const char *val) {
    db_align(d, 8); db_str(d, key); db_sig(d, "o"); db_str(d, val);
}
static size_t db_sig_align(const char *sig) {
    return (sig[0] == 'x' || sig[0] == 'd') ? 8u : 4u;
}
static void db_dict_sv(Dbuf *d, const char *key, const char *sig, const Dbuf *val) {
    db_align(d, 8); db_str(d, key); db_sig(d, sig);
    db_align(d, db_sig_align(sig));
    db_append(d, val);
}

static void db_field_s(Dbuf *f, uint8_t code, const char *sigch, const char *val) {
    db_align(f, 8); db_u8(f, code); db_sig(f, sigch); db_str(f, val);
}
static void db_field_u32(Dbuf *f, uint8_t code, uint32_t val) {
    db_align(f, 8); db_u8(f, code); db_sig(f, "u"); db_u32(f, val);
}
static void db_field_sig(Dbuf *f, uint8_t code, const char *val) {
    db_align(f, 8); db_u8(f, code); db_sig(f, "g"); db_sig(f, val);
}

static void db_message(Dbuf *out, uint8_t type, uint32_t serial,
                       const Dbuf *fields, const Dbuf *body) {
    out->len = 0;
    db_u8(out, 'l'); db_u8(out, type); db_u8(out, 0); db_u8(out, 1);
    db_u32(out, (uint32_t)body->len);
    db_u32(out, serial);
    /* the field array (a(yv)) starts right after the 12-byte fixed header */
    db_u32(out, (uint32_t)fields->len);
    db_append(out, fields);
    db_align(out, 8);
    db_append(out, body);
}

typedef struct {
    uint8_t  type;
    uint32_t serial, reply_serial, body_len;
    char     path[96], iface[96], member[64], sig[64], sender[128];
    const uint8_t *body;
} Dmsg;

static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Parse one message out of buf; *used is its wire length. Returns 1 for a
 * complete message. */
static int db_parse(const uint8_t *buf, size_t len, Dmsg *m, size_t *used) {
    memset(m, 0, sizeof *m);
    if (len < 16 || buf[0] != 'l') return 0;
    m->type = buf[1];
    m->serial = rd_u32(buf + 8);
    m->body_len = rd_u32(buf + 4);
    size_t off = 12;
    uint32_t flen = rd_u32(buf + off); off += 4;
    size_t fend = off + flen;
    if (fend > len) return 0;
    while (off < fend) {
        off = (off + 7) & ~(size_t)7;
        if (off >= fend) break;
        uint8_t code = buf[off++];
        if (off >= fend) break;
        uint8_t slen = buf[off++];
        char sig[16];
        if (slen >= sizeof sig) return 0;
        memcpy(sig, buf + off, slen); sig[slen] = 0; off += slen + 1;
        if (sig[0] == 'u') {
            off = (off + 3) & ~(size_t)3;
            if (off + 4 > fend) break;
            uint32_t v = rd_u32(buf + off); off += 4;
            if (code == 5) m->reply_serial = v;
        } else if (sig[0] == 's' || sig[0] == 'o') {
            off = (off + 3) & ~(size_t)3;
            if (off + 4 > fend) break;
            uint32_t n = rd_u32(buf + off); off += 4;
            if (off + n + 1 > fend) break;
            char tmp[128];
            snprintf(tmp, sizeof tmp, "%.*s", (int)(n < sizeof tmp - 1 ? n : sizeof tmp - 1),
                     (const char *)(buf + off));
            if (code == 1) snprintf(m->path, sizeof m->path, "%s", tmp);
            else if (code == 2) snprintf(m->iface, sizeof m->iface, "%s", tmp);
            else if (code == 3) snprintf(m->member, sizeof m->member, "%s", tmp);
            else if (code == 7) snprintf(m->sender, sizeof m->sender, "%s", tmp);
            off += n + 1;
        } else if (sig[0] == 'g') {
            if (off >= fend) break;
            uint8_t n = buf[off++];
            if (off + n + 1 > fend) break;
            snprintf(m->sig, sizeof m->sig, "%.*s", (int)n, (const char *)(buf + off));
            off += n + 1;
        } else {
            break;
        }
    }
    size_t bstart = (fend + 7) & ~(size_t)7;
    if (bstart + m->body_len > len) return 0;
    m->body = buf + bstart;
    *used = bstart + m->body_len;
    return 1;
}

static const char *rd_str_next(const uint8_t *body, size_t body_len, size_t *off) {
    static char tmp[128];
    size_t o = (*off + 3) & ~(size_t)3;
    if (o + 4 > body_len) { *off = body_len; return NULL; }
    uint32_t n = rd_u32(body + o); o += 4;
    if (o + n + 1 > body_len) { *off = body_len; return NULL; }
    snprintf(tmp, sizeof tmp, "%.*s", (int)(n < sizeof tmp - 1 ? n : sizeof tmp - 1),
             (const char *)(body + o));
    *off = o + n + 1;
    return tmp;
}

static void mpris_send(HostState *h, uint8_t type, Dbuf *fields, Dbuf *body) {
    if (h->mpris_fd < 0 || h->mpris_state != 2) return;
    Dbuf out = {0};
    db_message(&out, type, ++h->mpris_serial, fields, body ? body : &(Dbuf){0});
    ssize_t n = write(h->mpris_fd, out.p, out.len);
    (void)n;
    free(out.p);
}

static void mpris_reply(HostState *h, const Dmsg *m, const char *sig, Dbuf *body) {
    Dbuf f = {0};
    db_field_u32(&f, 5, m->serial);
    if (m->sender[0]) db_field_s(&f, 6, "s", m->sender);
    if (sig && *sig) db_field_sig(&f, 8, sig);
    mpris_send(h, 2, &f, body);
    free(f.p);
}

static const char *mpris_playback(const HostState *h) {
    if (h->playing) return "Playing";
    return h->track_serial > 0 ? "Paused" : "Stopped";
}

/* a{sv} of the Player metadata, entries only (the caller wraps the array). */
static void mpris_metadata_dict(const HostState *h, Dbuf *dict) {
    char trackid[64];
    snprintf(trackid, sizeof trackid, "/org/vpod/track/%d",
             h->track_serial > 0 ? h->track_serial : 0);
    db_dict_o(dict, "mpris:trackid", trackid);
    db_dict_s(dict, "xesam:title", h->np_title[0] ? h->np_title : "vPod");
    {
        Dbuf one = {0}, arr = {0};
        db_str(&one, h->np_artist[0] ? h->np_artist : "vPod");
        db_array(&arr, 4, &one);
        db_dict_sv(dict, "xesam:artist", "as", &arr);
        free(one.p);
        free(arr.p);
    }
    if (h->np_album[0]) db_dict_s(dict, "xesam:album", h->np_album);
}

/* One Player/Root property value (no variant wrapper). Returns 1 when the
 * property exists, filling sig and the value bytes. */
static int mpris_prop_value(const HostState *h, const char *iface, const char *prop,
                            Dbuf *val, char *sig, size_t sigcap) {
    val->len = 0;
    if (!strcmp(iface, "org.mpris.MediaPlayer2")) {
        if (!strcmp(prop, "Identity")) { snprintf(sig, sigcap, "s"); db_str(val, "vPod"); return 1; }
        if (!strcmp(prop, "DesktopEntry")) { snprintf(sig, sigcap, "s"); db_str(val, "vpod-classic"); return 1; }
        if (!strcmp(prop, "CanQuit") || !strcmp(prop, "CanRaise") || !strcmp(prop, "HasTrackList")) {
            snprintf(sig, sigcap, "b"); db_u32(val, 0); return 1;
        }
        if (!strcmp(prop, "SupportedUriSchemes") || !strcmp(prop, "SupportedMimeTypes")) {
            Dbuf empty = {0};
            snprintf(sig, sigcap, "as"); db_array(val, 4, &empty); return 1;
        }
        return 0;
    }
    if (!strcmp(iface, "org.mpris.MediaPlayer2.Player")) {
        if (!strcmp(prop, "PlaybackStatus")) { snprintf(sig, sigcap, "s"); db_str(val, mpris_playback(h)); return 1; }
        if (!strcmp(prop, "Metadata")) {
            Dbuf dict = {0};
            snprintf(sig, sigcap, "a{sv}");
            mpris_metadata_dict(h, &dict);
            db_array(val, 8, &dict);
            free(dict.p);
            return 1;
        }
        if (!strcmp(prop, "Position")) { snprintf(sig, sigcap, "x"); db_u64(val, 0); return 1; }
        if (!strcmp(prop, "CanSeek")) { snprintf(sig, sigcap, "b"); db_u32(val, 0); return 1; }
        if (!strcmp(prop, "CanPlay") || !strcmp(prop, "CanPause") || !strcmp(prop, "CanGoNext") ||
            !strcmp(prop, "CanGoPrevious") || !strcmp(prop, "CanControl")) {
            snprintf(sig, sigcap, "b"); db_u32(val, 1); return 1;
        }
        if (!strcmp(prop, "Rate") || !strcmp(prop, "MinimumRate") || !strcmp(prop, "MaximumRate")) {
            uint64_t bits = 0x3ff0000000000000ull;   /* 1.0 */
            snprintf(sig, sigcap, "d");
            db_align(val, 8);
            for (int i = 0; i < 8; i++) db_u8(val, (uint8_t)(bits >> (8 * i)));
            return 1;
        }
        return 0;
    }
    return 0;
}

static void media_key(HostState *h, unsigned char down, unsigned char up) {
    send_key(h, down);
    usleep((useconds_t)h->action_delay_us);
    send_key(h, up);
}

static const char MPRIS_XML[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<node>\n"
    "  <interface name=\"org.mpris.MediaPlayer2\">\n"
    "    <method name=\"Raise\"/>\n"
    "    <method name=\"Quit\"/>\n"
    "    <property name=\"CanQuit\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanRaise\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"HasTrackList\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"Identity\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"DesktopEntry\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"SupportedUriSchemes\" type=\"as\" access=\"read\"/>\n"
    "    <property name=\"SupportedMimeTypes\" type=\"as\" access=\"read\"/>\n"
    "  </interface>\n"
    "  <interface name=\"org.mpris.MediaPlayer2.Player\">\n"
    "    <method name=\"Next\"/>\n"
    "    <method name=\"Previous\"/>\n"
    "    <method name=\"Pause\"/>\n"
    "    <method name=\"PlayPause\"/>\n"
    "    <method name=\"Stop\"/>\n"
    "    <method name=\"Play\"/>\n"
    "    <property name=\"PlaybackStatus\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"Metadata\" type=\"a{sv}\" access=\"read\"/>\n"
    "    <property name=\"Position\" type=\"x\" access=\"read\"/>\n"
    "    <property name=\"Rate\" type=\"d\" access=\"read\"/>\n"
    "    <property name=\"MinimumRate\" type=\"d\" access=\"read\"/>\n"
    "    <property name=\"MaximumRate\" type=\"d\" access=\"read\"/>\n"
    "    <property name=\"CanGoNext\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanGoPrevious\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanPlay\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanPause\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanSeek\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanControl\" type=\"b\" access=\"read\"/>\n"
    "  </interface>\n"
    "</node>\n";

/* The properties Changed signal: one property, or the whole metadata. */
static void mpris_emit(HostState *h, const char *iface, int want_status, int want_metadata) {
    Dbuf changed = {0}, f = {0}, body = {0}, inval = {0};
    if (want_status) {
        Dbuf v = {0};
        db_str(&v, mpris_playback(h));
        db_dict_sv(&changed, "PlaybackStatus", "s", &v);
        snprintf(h->mpris_status, sizeof h->mpris_status, "%s", mpris_playback(h));
        free(v.p);
    }
    if (want_metadata) {
        Dbuf dict = {0}, arr = {0};
        mpris_metadata_dict(h, &dict);
        db_array(&arr, 8, &dict);
        db_dict_sv(&changed, "Metadata", "a{sv}", &arr);
        free(dict.p); free(arr.p);
    }
    db_str(&body, iface);
    db_array(&body, 8, &changed);
    db_array(&body, 4, &inval);
    db_field_s(&f, 1, "o", "/org/mpris/MediaPlayer2");
    db_field_s(&f, 2, "s", "org.freedesktop.DBus.Properties");
    db_field_s(&f, 3, "s", "PropertiesChanged");
    db_field_sig(&f, 8, "sa{sv}as");
    mpris_send(h, 4, &f, &body);
    free(changed.p); free(f.p); free(body.p);
}

static void mpris_handle(HostState *h, const Dmsg *m) {
    if (m->type != 1) return;              /* only method calls need an answer */
    const char *iface = m->iface, *member = m->member;
    if (!strcmp(iface, "org.freedesktop.DBus.Peer") && !strcmp(member, "Ping")) {
        mpris_reply(h, m, "", NULL);
        return;
    }
    if (!strcmp(iface, "org.freedesktop.DBus.Introspectable") && !strcmp(member, "Introspect")) {
        Dbuf v = {0};
        db_str(&v, MPRIS_XML);
        mpris_reply(h, m, "s", &v);
        free(v.p);
        return;
    }
    if (!strcmp(iface, "org.freedesktop.DBus.Properties")) {
        size_t off = 0;
        if (!strcmp(member, "Get")) {
            const char *pi = rd_str_next(m->body, m->body_len, &off);
            char want[64] = "";
            if (pi) snprintf(want, sizeof want, "%s", pi);
            const char *pp = rd_str_next(m->body, m->body_len, &off);
            char prop[64] = "";
            if (pp) snprintf(prop, sizeof prop, "%s", pp);
            Dbuf v = {0}, out = {0};
            char sig[8] = "";
            if (mpris_prop_value(h, want, prop, &v, sig, sizeof sig)) {
                db_sig(&out, sig);
                db_align(&out, db_sig_align(sig));
                db_append(&out, &v);
                mpris_reply(h, m, "v", &out);
            } else {
                Dbuf ef = {0}, eb = {0};
                db_field_s(&ef, 4, "s", "org.freedesktop.DBus.Error.UnknownProperty");
                db_field_u32(&ef, 5, m->serial);
                if (m->sender[0]) db_field_s(&ef, 6, "s", m->sender);
                db_field_sig(&ef, 8, "s");
                db_str(&eb, "no such property");
                mpris_send(h, 3, &ef, &eb);
                free(ef.p); free(eb.p);
            }
            free(v.p); free(out.p);
            return;
        }
        if (!strcmp(member, "GetAll")) {
            const char *pi = rd_str_next(m->body, m->body_len, &off);
            char want[64] = "";
            if (pi) snprintf(want, sizeof want, "%s", pi);
            Dbuf dict = {0}, out = {0};
            static const char *const root[] = { "Identity", "DesktopEntry", "CanQuit", "CanRaise",
                                                "HasTrackList", "SupportedUriSchemes",
                                                "SupportedMimeTypes", NULL };
            static const char *const player[] = { "PlaybackStatus", "Metadata", "Position", "Rate",
                                                  "MinimumRate", "MaximumRate", "CanGoNext",
                                                  "CanGoPrevious", "CanPlay", "CanPause", "CanSeek",
                                                  "CanControl", NULL };
            const char *const *names = !strcmp(want, "org.mpris.MediaPlayer2") ? root
                                    : !strcmp(want, "org.mpris.MediaPlayer2.Player") ? player : NULL;
            for (int i = 0; names && names[i]; i++) {
                Dbuf v = {0};
                char sig[8] = "";
                if (mpris_prop_value(h, want, names[i], &v, sig, sizeof sig))
                    db_dict_sv(&dict, names[i], sig, &v);
                free(v.p);
            }
            db_array(&out, 8, &dict);
            mpris_reply(h, m, "a{sv}", &out);
            free(dict.p); free(out.p);
            return;
        }
        return;
    }
    if (!strcmp(iface, "org.mpris.MediaPlayer2.Player")) {
        if (!strcmp(member, "Next")) { media_key(h, 'F', 'f'); mpris_reply(h, m, "", NULL); return; }
        if (!strcmp(member, "Previous")) { media_key(h, 'B', 'b'); mpris_reply(h, m, "", NULL); return; }
        if (!strcmp(member, "PlayPause")) { media_key(h, 'P', 'p'); mpris_reply(h, m, "", NULL); return; }
        if (!strcmp(member, "Play")) {
            if (!h->playing) media_key(h, 'P', 'p');
            mpris_reply(h, m, "", NULL);
            return;
        }
        if (!strcmp(member, "Pause") || !strcmp(member, "Stop")) {
            if (h->playing) media_key(h, 'P', 'p');
            mpris_reply(h, m, "", NULL);
            return;
        }
    }
    if (!strcmp(iface, "org.mpris.MediaPlayer2") &&
        (!strcmp(member, "Raise") || !strcmp(member, "Quit"))) {
        mpris_reply(h, m, "", NULL);
        return;
    }
}

static void mpris_close(HostState *h) {
    if (h->mpris_fd >= 0) close(h->mpris_fd);
    h->mpris_fd = -1;
    h->mpris_state = 0;
    h->mpris_rx_len = 0;
}

static void mpris_hello(HostState *h) {
    Dbuf f = {0}, b = {0};
    db_field_s(&f, 1, "o", "/org/freedesktop/DBus");
    db_field_s(&f, 2, "s", "org.freedesktop.DBus");
    db_field_s(&f, 3, "s", "Hello");
    db_field_s(&f, 6, "s", "org.freedesktop.DBus");
    mpris_send(h, 1, &f, NULL);
    f.len = 0;
    db_field_s(&f, 1, "o", "/org/freedesktop/DBus");
    db_field_s(&f, 2, "s", "org.freedesktop.DBus");
    db_field_s(&f, 3, "s", "RequestName");
    db_field_sig(&f, 8, "su");
    db_str(&b, "org.mpris.MediaPlayer2.vpod");
    db_u32(&b, 0);
    mpris_send(h, 1, &f, &b);
    free(f.p); free(b.p);
}

/* Connect to the session bus named in DBUS_SESSION_BUS_ADDRESS and start the
 * handshake; the rest happens in mpris_poll. */
static void mpris_connect(HostState *h) {
    if (h->mpris_fd >= 0) return;
    const char *addr = getenv("DBUS_SESSION_BUS_ADDRESS");
    if (!addr || !*addr) return;
    char path[512] = "";
    int abstract_socket = 0;
    const char *p = strstr(addr, "unix:path=");
    const char *ab = strstr(addr, "unix:abstract=");
    if (p) {
        p += 10;
        size_t n = strcspn(p, ",;");
        if (n >= sizeof path) return;
        snprintf(path, sizeof path, "%.*s", (int)n, p);
    } else if (ab) {
        ab += 14;
        size_t n = strcspn(ab, ",;");
        if (n >= sizeof path - 1) return;
        snprintf(path, sizeof path, "%.*s", (int)n, ab);
        abstract_socket = 1;
    } else {
        return;
    }
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    size_t plen = strlen(path);
    socklen_t slen;
    if (abstract_socket) {
        sa.sun_path[0] = 0;
        memcpy(sa.sun_path + 1, path, plen);
        slen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + plen);
    } else {
        memcpy(sa.sun_path, path, plen);
        slen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + plen + 1);
    }
    if (connect(fd, (struct sockaddr *)&sa, slen) != 0) { close(fd); return; }
    char uid[32], hex[64];
    snprintf(uid, sizeof uid, "%d", (int)getuid());
    size_t ul = strlen(uid);
    for (size_t i = 0; i < ul && i * 2 + 1 < sizeof hex; i++) snprintf(hex + i * 2, 3, "%02x", uid[i] & 0xff);
    hex[ul * 2] = 0;
    char auth[96];
    int an = snprintf(auth, sizeof auth, "%cAUTH EXTERNAL %s\r\n", 0, hex);
    ssize_t wn = write(fd, auth, (size_t)an);
    (void)wn;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    h->mpris_fd = fd;
    h->mpris_state = 1;
    h->mpris_rx_len = 0;
    h->mpris_serial = 0;
}

static void mpris_publish(HostState *h) {
    if (h->mpris_fd < 0 || h->mpris_state != 2) return;
    int status_changed = strcmp(h->mpris_status, mpris_playback(h)) != 0;
    if (status_changed || h->np_dirty) {
        mpris_emit(h, "org.mpris.MediaPlayer2.Player", status_changed, h->np_dirty);
        h->np_dirty = 0;
    }
}

static void VPOD_UNUSED_FN mpris_poll(HostState *h, int now_ms) {
    if (h->mpris_fd < 0) {
        if (h->running && !h->self_test && now_ms - h->mpris_checked_ms >= 2000) {
            h->mpris_checked_ms = now_ms;
            mpris_connect(h);
        }
        return;
    }
    for (;;) {
        if (h->mpris_rx_len >= (int)sizeof h->mpris_rx) break;
        ssize_t n = recv(h->mpris_fd, h->mpris_rx + h->mpris_rx_len,
                         sizeof h->mpris_rx - (size_t)h->mpris_rx_len, 0);
        if (n > 0) { h->mpris_rx_len += (int)n; continue; }
        if (n == 0) { mpris_close(h); return; }
        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
        if (errno == EINTR) continue;
        mpris_close(h);
        return;
    }
    if (h->mpris_state == 1) {
        int line_end = -1;
        for (int i = 0; i + 1 < h->mpris_rx_len; i++)
            if (h->mpris_rx[i] == '\r' && h->mpris_rx[i + 1] == '\n') { line_end = i + 2; break; }
        if (line_end < 0) {
            if (h->mpris_rx_len >= 5 &&
                (memcmp(h->mpris_rx, "REJEC", 5) == 0 || memcmp(h->mpris_rx, "ERROR", 5) == 0))
                mpris_close(h);
            return;
        }
        if (memcmp(h->mpris_rx, "OK", 2) != 0) { mpris_close(h); return; }
        memmove(h->mpris_rx, h->mpris_rx + line_end, (size_t)(h->mpris_rx_len - line_end));
        h->mpris_rx_len -= line_end;
        ssize_t wn = write(h->mpris_fd, "BEGIN\r\n", 7);
        (void)wn;
        h->mpris_state = 2;
        h->mpris_serial = 0;
        h->mpris_status[0] = 0;
        mpris_hello(h);
    }
    if (h->mpris_state == 2) {
        for (;;) {
            Dmsg m;
            size_t used = 0;
            if (!db_parse(h->mpris_rx, (size_t)h->mpris_rx_len, &m, &used)) break;
            if (m.type == 1) mpris_handle(h, &m);
            memmove(h->mpris_rx, h->mpris_rx + used, (size_t)(h->mpris_rx_len - (int)used));
            h->mpris_rx_len -= (int)used;
        }
    }
    mpris_publish(h);
}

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

/* ---------- "+" Get More... menu (host catalog tool) ---------- */

#define GM_MAX_ROWS 160

/* The catalog tool (vpod-install-ctl) works on the folder drive and keeps
 * its staging under the data folder, like the Mac host. */
static void get_more_setenv(HostState *h) {
    resolve_drive(h);
    const char *drive = (h->folder_path && *h->folder_path) ? h->folder_path : h->disk_path;
    if (drive && *drive) setenv("VPOD_DISK", drive, 1);
    if (h->gm_progress_path[0]) setenv("VPOD_PROGRESS_FILE", h->gm_progress_path, 1);
    if (h->data_dir && *h->data_dir) {
        setenv("VPOD_DATA_DIR", h->data_dir, 1);
    } else {
        const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
        char buf[1024];
        if (xdg && *xdg) snprintf(buf, sizeof buf, "%s/vpod", xdg);
        else if (home && *home) snprintf(buf, sizeof buf, "%s/.local/share/vpod", home);
        else buf[0] = 0;
        if (buf[0]) setenv("VPOD_DATA_DIR", buf, 1);
    }
}

static int gm_tool2(HostState *h, const char *verb, const char *a1, const char *a2,
                    char *out, size_t cap) {
    get_more_setenv(h);
    char cmd[1800];
    if (a2 && *a2) snprintf(cmd, sizeof cmd, "\"%s\" %s \"%s\" \"%s\" 2>&1", h->catalog_tool, verb, a1, a2);
    else if (a1 && *a1) snprintf(cmd, sizeof cmd, "\"%s\" %s \"%s\" 2>&1", h->catalog_tool, verb, a1);
    else snprintf(cmd, sizeof cmd, "\"%s\" %s 2>&1", h->catalog_tool, verb);
    FILE *fp = popen(cmd, "r");
    if (!fp) return -1;
    size_t n = 0;
    if (out && cap > 1) { n = fread(out, 1, cap - 1, fp); out[n] = 0; }
    else { char sink[256]; while (fread(sink, 1, sizeof sink, fp) > 0) {} }
    int st = pclose(fp);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

/* Load the whole catalog (kind, id, name, version, bytes, state), hiding
 * Y2-only and host-provided extensions. */
static int get_more_load(HostState *h) {
    h->gm_all_count = 0;
    get_more_setenv(h);
    /* Refresh the online catalogs first so newly listed RepriseOS homebrew
     * games appear without waiting for the cache TTL. Best effort: offline
     * keeps the cached catalog. */
    gm_tool2(h, "--refresh-catalog", NULL, NULL, NULL, 0);
    char cmd[1400];
    snprintf(cmd, sizeof cmd, "\"%s\" --list all 2>/dev/null", h->catalog_tool);
    FILE *fp = popen(cmd, "r");
    if (fp) {
        char line[512];
        while (fgets(line, sizeof line, fp) && h->gm_all_count < GM_MAX_ROWS) {
            char *nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
            char *f[6]; int nf = 0; char *q = line; f[nf++] = q;
            while (*q && nf < 6) { if (*q == '\t') { *q = 0; f[nf++] = q + 1; } q++; }
            if (nf < 6 || !f[0][0] || !f[1][0]) continue;
            if (gm_group_of(f[0]) < 0) continue;
            if (extension_excluded(f[1])) continue;
            struct gm_row *r = &h->gm_all[h->gm_all_count++];
            snprintf(r->kind, sizeof r->kind, "%s", f[0]);
            snprintf(r->id, sizeof r->id, "%s", f[1]);
            snprintf(r->name, sizeof r->name, "%s", f[2]);
            snprintf(r->version, sizeof r->version, "%s", f[3]);
            snprintf(r->bytes, sizeof r->bytes, "%s", f[4]);
            snprintf(r->state, sizeof r->state, "%s", f[5]);
        }
        pclose(fp);
    }
    return h->gm_all_count;
}

/* Name order for the combined Games list, case-insensitive. */
static int gm_ptr_cmp(const void *a, const void *b) {
    const struct gm_row *ra = *(struct gm_row * const *)a;
    const struct gm_row *rb = *(struct gm_row * const *)b;
    int c = strcasecmp(ra->name, rb->name);
    return c ? c : strcasecmp(ra->kind, rb->kind);
}

/* Build the open group's view: its catalog rows, with the Games group a
 * single combined list (RepriseOS homebrew + click-wheel) sorted by name. */
static void gm_refresh(HostState *h) {
    h->gm_view_n = 0;
    if (h->gm_kind >= 0) {
        for (int i = 0; i < h->gm_all_count && h->gm_view_n < GM_MAX_ROWS; i++)
            if (gm_group_of(h->gm_all[i].kind) == h->gm_kind)
                h->gm_view[h->gm_view_n++] = &h->gm_all[i];
        if (h->gm_kind == 0)
            qsort(h->gm_view, (size_t)h->gm_view_n, sizeof h->gm_view[0], gm_ptr_cmp);
    }
    h->gm_count = h->gm_kind < 0 ? 3 : h->gm_view_n + (h->gm_kind == 0 ? 1 : 0);
    if (h->gm_sel >= h->gm_count) h->gm_sel = h->gm_count ? h->gm_count - 1 : 0;
    if (h->gm_sel < 0) h->gm_sel = 0;
    if (h->gm_sel < h->gm_top) h->gm_top = h->gm_sel;
    if (h->gm_sel >= h->gm_top + GM_VISIBLE) h->gm_top = h->gm_sel - GM_VISIBLE + 1;
    if (h->gm_top < 0) h->gm_top = 0;
}

static int gm_view_row(const HostState *h, int idx, struct gm_row *out) {
    memset(out, 0, sizeof *out);
    if (h->gm_kind < 0) {
        if (idx < 0 || idx >= 3) return 0;
        snprintf(out->kind, sizeof out->kind, "group");
        snprintf(out->id, sizeof out->id, "%s", GM_KINDS[idx].kind);
        snprintf(out->name, sizeof out->name, "%s", GM_KINDS[idx].title);
        return 1;
    }
    if (idx >= 0 && idx < h->gm_view_n) { *out = *h->gm_view[idx]; return 1; }
    /* Games always ends with Install from File..., the offline fallback too. */
    if (h->gm_kind == 0 && idx == h->gm_view_n) {
        snprintf(out->kind, sizeof out->kind, "file");
        snprintf(out->name, sizeof out->name, "Install from File...");
        return 1;
    }
    return 0;
}

static void get_more_open(HostState *h) {
    if (!get_more_supported(h)) return;
    h->quick_menu_open = 0;
    h->gm_open = 1;
    h->gm_kind = -1;
    h->gm_sel = 0;
    h->gm_top = 0;
    h->gm_status[0] = '\0';
    h->gm_confirm = 0;
    h->gm_action[0] = '\0';
    get_more_load(h);
    gm_refresh(h);
}

static void get_more_enter_kind(HostState *h, int k) {
    h->gm_kind = k;
    h->gm_sel = 0;
    h->gm_top = 0;
    h->gm_status[0] = '\0';
    h->gm_confirm = 0;
    gm_refresh(h);
}

static void get_more_cancel(HostState *h) {
    h->gm_confirm = 0;
    h->gm_action[0] = '\0';
    h->gm_status[0] = '\0';
}

static void get_more_back(HostState *h) {
    h->gm_confirm = 0;
    h->gm_status[0] = '\0';
    if (h->gm_kind >= 0) {
        h->gm_kind = -1;
        h->gm_sel = 0;
        h->gm_top = 0;
        gm_refresh(h);
    } else {
        h->gm_open = 0;
    }
}

static const char *gm_action_verb(const char *action) {
    if (strcmp(action, "remove") == 0) return "REMOVE";
    if (strcmp(action, "update") == 0) return "UPDATE";
    return "INSTALL";
}

/* The before-notice is an ask: Enter installs/removes and restarts, Esc or a
 * click outside cancels. Nothing is downloaded until the owner confirms. */
static void get_more_ask(HostState *h, const char *action, const char *kind,
                         const char *id, const char *name, const char *path) {
    snprintf(h->gm_action, sizeof h->gm_action, "%s", action);
    snprintf(h->gm_subject, sizeof h->gm_subject, "%.40s", name);
    snprintf(h->gm_item_kind, sizeof h->gm_item_kind, "%s", kind ? kind : "");
    snprintf(h->gm_item_id, sizeof h->gm_item_id, "%s", id ? id : "");
    snprintf(h->gm_pick, sizeof h->gm_pick, "%s", path ? path : "");
    h->gm_confirm = 1;
    snprintf(h->gm_status, sizeof h->gm_status, "%.26s %s? ENTER: %s & RESTART  ESC: NOT NOW",
             name, gm_action_verb(action), gm_action_verb(action));
}

static void get_more_check_file(HostState *h, const char *path) {
    char out[512] = "";
    if (gm_tool2(h, "--inspect-file", path, NULL, out, sizeof out) != 0) {
        char *nl = strpbrk(out, "\r\n"); if (nl) *nl = 0;
        const char *why = strncmp(out, "error\t", 6) == 0 ? out + 6 : "THAT FILE CANNOT BE INSTALLED";
        snprintf(h->gm_status, sizeof h->gm_status, "%.*s", (int)sizeof h->gm_status - 1, why);
        return;
    }
    char kind[16] = "", id[48] = "", name[64] = "";
    if (sscanf(out, "ok\t%15[^\t]\t%47[^\t]\t%63[^\n]", kind, id, name) != 3) {
        snprintf(h->gm_status, sizeof h->gm_status, "THAT FILE CANNOT BE INSTALLED");
        return;
    }
    get_more_ask(h, "file", kind, id, name, path);
}

static void get_more_pick_file(HostState *h) {
    const char *cmds[] = {
        "zenity --file-selection --title=\"Install a Game from a File\" "
        "--file-filter=\"Game bundles | *.zip *.ipg\" 2>/dev/null",
        "kdialog --getopenfilename $HOME \"*.zip *.ipg|Game bundles\" "
        "--title \"Install a Game from a File\" 2>/dev/null",
    };
    char path[1024] = "";
    for (int i = 0; i < 2 && !path[0]; i++) {
        FILE *fp = popen(cmds[i], "r");
        if (!fp) continue;
        if (fgets(path, sizeof path, fp)) { char *nl = strpbrk(path, "\r\n"); if (nl) *nl = 0; }
        pclose(fp);
    }
    if (!path[0]) { h->gm_status[0] = '\0'; return; }
    get_more_check_file(h, path);
}

static void get_more_activate(HostState *h, int idx) {
    struct gm_row row;
    if (!gm_view_row(h, idx, &row)) return;
    if (strcmp(row.kind, "group") == 0) {
        int k = 0; for (; k < 3; k++) if (strcmp(row.id, GM_KINDS[k].kind) == 0) break;
        if (k < 3) get_more_enter_kind(h, k);
        return;
    }
    if (strcmp(row.kind, "file") == 0) { get_more_pick_file(h); return; }
    const char *action = strcmp(row.state, "installed") == 0 ? "remove"
                       : (strcmp(row.state, "update") == 0 ? "update" : "install");
    get_more_ask(h, action, row.kind, row.id, row.name, "");
}

/* Enter on the ask: stop the guest, stage/download, apply into the drive,
 * start the guest again, and say what happened. */
/* Everything after the tool finished: start the guest again, refresh the
 * catalog and say what happened (the restart-notice contract). */
static void gm_finish_commit(HostState *h, const char *action, const char *subject,
                             int rc, const char *out, int was_running) {
    int restarted = 0;
    if (rc == 0) {
        if (h->self_test) restarted = 1;
        else if (h->play_mode && !h->play_running) { play_load_games(h); restarted = 1; }
        else if (start_runner(h) == 0) restarted = 1;
        get_more_load(h);
        gm_refresh(h);
        if (h->play_mode && !h->play_running) play_load_games(h);
        if (restarted)
            snprintf(h->gm_status, sizeof h->gm_status, "%.26s %s - VPOD RESTARTED", subject, gm_action_verb(action));
        else
            snprintf(h->gm_status, sizeof h->gm_status, "%.26s %s - READY ON NEXT START", subject, gm_action_verb(action));
    } else {
        char whybuf[512];
        snprintf(whybuf, sizeof whybuf, "%s", out ? out : "");
        char *nl = strpbrk(whybuf, "\r\n"); if (nl) *nl = 0;
        const char *why = strncmp(whybuf, "error\t", 6) == 0 ? whybuf + 6 : "";
        if (why[0])
            snprintf(h->gm_status, sizeof h->gm_status, "COULD NOT %s %.20s: %.60s", gm_action_verb(action), subject, why);
        else
            snprintf(h->gm_status, sizeof h->gm_status, "COULD NOT %s %.26s", gm_action_verb(action), subject);
        if (!h->self_test && was_running) start_runner(h);
    }
}

/* Read the progress file vpod-install-ctl rewrites as it works. The shared
 * record (docs/INSTALL-PROGRESS.md) is "<pct>\t<phase>\t<done>\t<total>\t<eta>";
 * records from older installers without the numeric tail still parse. */
static void gm_progress_read(HostState *h) {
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

/* "12.3 of 35.2 MB" for the byte counts a download reported, "" when unknown. */
static void gm_bytes_line(const HostState *h, char *out, size_t cap) {
    out[0] = '\0';
    if (h->gm_bytes_total >= 0 && h->gm_bytes_done >= 0) {
        snprintf(out, cap, "%.1f of %.1f MB", h->gm_bytes_done / 1048576.0,
                 h->gm_bytes_total / 1048576.0);
    } else if (h->gm_bytes_done >= 0) {
        snprintf(out, cap, "%.1f MB", h->gm_bytes_done / 1048576.0);
    }
}

/* "2:41 remaining" from the record's eta seconds, "" when unknown. */
static void gm_eta_line(const HostState *h, char *out, size_t cap) {
    out[0] = '\0';
    if (h->gm_eta >= 0)
        snprintf(out, cap, "%d:%02d remaining", h->gm_eta / 60, h->gm_eta % 60);
}

static int fork_backup_guard(const char *drive, char *err, size_t cap);

/* The install worker: stage/remove/download, then apply into the drive. */
static void *gm_worker_fn(void *arg) {
    HostState *h = (HostState *)arg;
    char out[512] = "";
    char bk_err[256] = "";
    int rc = 0;
    const char *drive = h->gm_worker_drive;
    if (fork_backup_guard(drive, bk_err, sizeof bk_err) != 0) {
        snprintf(h->gm_worker_out, sizeof h->gm_worker_out, "error\t%s", bk_err);
        h->gm_rc = 1;
        snprintf(h->gm_phase, sizeof h->gm_phase, "FAILED");
        h->gm_done = 1;
        return NULL;
    }
    if (!strcmp(h->gm_worker_action, "file")) {
        rc = gm_tool2(h, "--install-file", h->gm_worker_path, NULL, out, sizeof out);
        if (rc == 0) rc = gm_tool2(h, "--apply", drive, NULL, out, sizeof out);
    } else if (!strcmp(h->gm_worker_action, "remove")) {
        rc = gm_tool2(h, "--remove", h->gm_worker_kind, h->gm_worker_id, out, sizeof out);
        if (rc == 0) rc = gm_tool2(h, "--apply", drive, NULL, out, sizeof out);
    } else {
        rc = gm_tool2(h, "--stage", h->gm_worker_kind, h->gm_worker_id, out, sizeof out);
        if (rc == 0) rc = gm_tool2(h, "--apply", drive, NULL, out, sizeof out);
    }
    snprintf(h->gm_worker_out, sizeof h->gm_worker_out, "%s", out);
    h->gm_rc = rc;
    if (rc == 0) { h->gm_percent = 100; snprintf(h->gm_phase, sizeof h->gm_phase, "DONE"); }
    else snprintf(h->gm_phase, sizeof h->gm_phase, "FAILED");
    h->gm_done = 1;
    return NULL;
}

/* While the worker runs: read its progress and finish the commit when it is
 * done. The window keeps painting (and the percentage ticks) in between. */
static void VPOD_UNUSED_FN gm_poll(HostState *h) {
    if (!h->gm_busy) return;
    gm_progress_read(h);
    if (!h->gm_done) return;
    pthread_join(h->gm_tid, NULL);
    h->gm_busy = 0;
    gm_finish_commit(h, h->gm_worker_action, h->gm_worker_subject, h->gm_rc,
                     h->gm_worker_out, h->gm_worker_was_running);
}

/* Enter on the ask: stop the guest, stage/download, apply into the drive,
 * start the guest again, and say what happened. The self-test runs it inline;
 * the window runs it on a worker thread so the progress number can tick. */
static void get_more_commit(HostState *h) {
    if (!h->gm_confirm) return;
    char action[16], subject[64], kind[16], id[48], path[1024];
    snprintf(action, sizeof action, "%s", h->gm_action);
    snprintf(subject, sizeof subject, "%s", h->gm_subject);
    snprintf(kind, sizeof kind, "%s", h->gm_item_kind);
    snprintf(id, sizeof id, "%s", h->gm_item_id);
    snprintf(path, sizeof path, "%s", h->gm_pick);
    h->gm_confirm = 0;
    h->gm_action[0] = '\0';

    int was_running = (h->running && h->runner_pid > 0);
    if (!h->self_test) stop_runner(h);
    get_more_setenv(h);
    const char *drive = (h->folder_path && *h->folder_path) ? h->folder_path : h->disk_path;
    if (h->self_test) {
        char out[512] = "";
        char bk_err[256] = "";
        int rc = 0;
        if (fork_backup_guard(drive, bk_err, sizeof bk_err) != 0) {
            gm_finish_commit(h, action, subject, 1, bk_err, was_running);
            return;
        }
        if (strcmp(action, "file") == 0) {
            rc = gm_tool2(h, "--install-file", path, NULL, out, sizeof out);
            if (rc == 0) rc = gm_tool2(h, "--apply", drive ? drive : "", NULL, out, sizeof out);
        } else if (strcmp(action, "remove") == 0) {
            rc = gm_tool2(h, "--remove", kind, id, out, sizeof out);
            if (rc == 0) rc = gm_tool2(h, "--apply", drive ? drive : "", NULL, out, sizeof out);
        } else {
            rc = gm_tool2(h, "--stage", kind, id, out, sizeof out);
            if (rc == 0) rc = gm_tool2(h, "--apply", drive ? drive : "", NULL, out, sizeof out);
        }
        gm_finish_commit(h, action, subject, rc, out, was_running);
        return;
    }
    if (h->gm_busy) return;
    snprintf(h->gm_worker_action, sizeof h->gm_worker_action, "%s", action);
    snprintf(h->gm_worker_subject, sizeof h->gm_worker_subject, "%s", subject);
    snprintf(h->gm_worker_kind, sizeof h->gm_worker_kind, "%s", kind);
    snprintf(h->gm_worker_id, sizeof h->gm_worker_id, "%s", id);
    snprintf(h->gm_worker_path, sizeof h->gm_worker_path, "%s", path);
    snprintf(h->gm_worker_drive, sizeof h->gm_worker_drive, "%s", drive ? drive : "");
    h->gm_worker_was_running = was_running;
    unlink(h->gm_progress_path);
    h->gm_percent = 0;
    h->gm_bytes_done = -1;
    h->gm_bytes_total = -1;
    h->gm_eta = -1;
    snprintf(h->gm_phase, sizeof h->gm_phase, "STARTING");
    h->gm_done = 0;
    h->gm_rc = -1;
    h->gm_busy = 1;
    if (pthread_create(&h->gm_tid, NULL, gm_worker_fn, h) != 0) {
        h->gm_busy = 0;
    }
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

static int copy_tree_count(const char *src, const char *dst, int *files_out) {
    struct stat st;
    if (lstat(src, &st) != 0) return -1;
    if (S_ISLNK(st.st_mode)) return 0;
    if (S_ISDIR(st.st_mode)) {
        mkdir_p_simple(dst);
        DIR *d = opendir(src);
        if (!d) return -1;
        int rc = 0;
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char s[1600], t[1600];
            snprintf(s, sizeof s, "%s/%s", src, de->d_name);
            snprintf(t, sizeof t, "%s/%s", dst, de->d_name);
            if (copy_tree_count(s, t, files_out) != 0) { rc = -1; break; }
        }
        closedir(d);
        return rc;
    }
    if (copy_file_atomic(src, dst) != 0) return -1;
    if (files_out) (*files_out)++;
    return 0;
}

/* Back up Rockbox and fork folders (.rockbox, .podbox, .rockpod) into
 * <drive>/.vpod-store/backups/<UTC stamp>/ with backup.json before installs
 * or updates rewrite drive state. */
static int fork_backup_guard(const char *drive, char *err, size_t cap) {
    if (err && cap) err[0] = 0;
    if (!drive || !*drive) return 0;
    struct stat dst;
    if (stat(drive, &dst) != 0 || !S_ISDIR(dst.st_mode)) return 0;
    static const char *const FORKS[] = { ".rockbox", ".podbox", ".rockpod", NULL };
    int any = 0;
    for (int i = 0; FORKS[i]; i++) {
        char path[1300];
        snprintf(path, sizeof path, "%s/%s", drive, FORKS[i]);
        if (access(path, F_OK) == 0) any = 1;
    }
    if (!any) return 0;
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    char stamp[32];
    strftime(stamp, sizeof stamp, "%Y%m%dT%H%M%SZ", &tm);
    char root[1400];
    snprintf(root, sizeof root, "%s/.vpod-store/backups/%s", drive, stamp);
    for (int suffix = 1; access(root, F_OK) == 0 && suffix < 100; suffix++) {
        snprintf(root, sizeof root, "%s/.vpod-store/backups/%s-%d", drive, stamp, suffix);
    }
    mkdir_p_simple(root);
    int total_files = 0;
    char forks_json[128] = "[";
    size_t flen = 1;
    for (int i = 0; FORKS[i]; i++) {
        char src[1300], tgt[1600];
        snprintf(src, sizeof src, "%s/%s", drive, FORKS[i]);
        if (access(src, F_OK) != 0) continue;
        snprintf(tgt, sizeof tgt, "%s/%s", root, FORKS[i]);
        if (copy_tree_count(src, tgt, &total_files) != 0) {
            if (err && cap) snprintf(err, cap, "Could not back up %s", FORKS[i]);
            return -1;
        }
        if (flen > 1 && flen + 1 < sizeof forks_json) forks_json[flen++] = ',';
        flen += (size_t)snprintf(forks_json + flen, sizeof forks_json - flen, "\"%s\"", FORKS[i]);
    }
    if (flen + 1 < sizeof forks_json) { forks_json[flen++] = ']'; forks_json[flen] = 0; }
    char meta[1600], json[256];
    snprintf(meta, sizeof meta, "%s/backup.json", root);
    snprintf(json, sizeof json, "{\"files\":%d,\"fork\":%s,\"timestamp\":\"%s\"}\n",
             total_files, forks_json, stamp);
    if (write_file_atomic(meta, json) != 0) {
        if (err && cap) snprintf(err, cap, "Could not write backup.json");
        return -1;
    }
    return 0;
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

static int play_total(const HostState *h) {
    /* installed games, then Add More and the Expose full firmware toggle */
    return h->play_count + 2;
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
    if (gm_tool2(h, "--play-list", NULL, NULL, out, sizeof out) != 0) return;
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

/* Binary write with the same tmp-and-rename discipline as the text helper. */
static int write_bytes_atomic(const char *path, const void *data, size_t n) {
    char tmp[1400];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    int ok = fwrite(data, 1, n, f) == n;
    fclose(f);
    if (!ok) { unlink(tmp); return -1; }
    return rename(tmp, path);
}

/* Where the play-launcher extension leaves its one-line status note. */
static void play_status_path(const HostState *h, char *out, size_t cap) {
    snprintf(out, cap, "%s/Reprise/Data/Extensions/play-launcher/status",
             (h->folder_path && *h->folder_path) ? h->folder_path : "");
}

/* vPod Play keeps RepriseOS USB Debug on by default: the guest's own
 * usb-debug extension reads its setting store, so the host seeds the two
 * keys (Debugging on, Disk mode off) before the guest boots. Each settings
 * file is { type=1 bool, bytes=4 } followed by the little-endian int32. */
static void play_seed_usb_debug(HostState *h) {
    if (!h->folder_path || !*h->folder_path) return;
    char dir[1300], path[1400];
    snprintf(dir, sizeof dir, "%s/Reprise/Data/Extensions/usb-debug/.settings", h->folder_path);
    mkdir_p_simple(dir);
    struct { unsigned char b[6]; } on  = { { 1, 4, 1, 0, 0, 0 } };
    struct { unsigned char b[6]; } off = { { 1, 4, 0, 0, 0, 0 } };
    snprintf(path, sizeof path, "%s/0003", dir);
    if (write_bytes_atomic(path, on.b, sizeof on.b) != 0) return;
    snprintf(path, sizeof path, "%s/0002", dir);
    write_bytes_atomic(path, off.b, sizeof off.b);
}

/* The guest left the game (launcher "exit" note): stop the guest it booted
 * for and go back to the shelf. */
static void play_exit_game(HostState *h) {
    stop_runner(h);
    h->play_running = 0;
    h->game_life = 0;
    h->track_serial = 0;
    h->playing = 0;
    h->play_seen_status[0] = 0;
    play_load_games(h);
    snprintf(h->play_status, sizeof h->play_status, "GAME CLOSED - BACK TO THE SHELF");
}

static void VPOD_UNUSED_FN play_poll_status(HostState *h, int now_ms) {
    if (!h->play_running || h->self_test) return;
    if (now_ms - h->play_checked_ms < 250) return;
    h->play_checked_ms = now_ms;
    char path[1300], buf[160] = "";
    play_status_path(h, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = 0;
    fclose(f);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    if (!strcmp(buf, h->play_seen_status)) return;
    snprintf(h->play_seen_status, sizeof h->play_seen_status, "%s", buf);
    if (strstr(buf, "exit")) play_exit_game(h);
    else if (buf[0])
        snprintf(h->play_status, sizeof h->play_status, "LAUNCHING (%.38s)", buf);
}

/* vPod Play boots the guest silently: until the launched game puts its window
 * up, the panel shows the shelf's own "starting" card instead of the guest's
 * boot screens (Expose full firmware shows them). */
static void play_render_boot(HostState *h, const Palette *p) {
    VRect s = h->screen_rect;
    uint32_t bg = color_mix(p->c[P_GLASS_TOP], p->c[P_GLASS_BOT], 0.45f);
    for (int y = s.y; y < s.y + s.h; y++)
        for (int x = s.x; x < s.x + s.w; x++)
            if (x >= 0 && x < WIN_W && y >= 0 && y < WIN_H)
                h->canvas[y * WIN_W + x] = bg;
    draw_text(h->canvas, "vPod Play", s.x + 6, s.y + 5, 1, p->c[P_TEXT], 0);
    draw_text(h->canvas, "STARTING", s.x + 8, s.y + 92, 2, p->c[P_TEXT], s.w - 16);
    if (h->play_launch_name[0])
        draw_text(h->canvas, h->play_launch_name, s.x + 8, s.y + 116, 1, p->c[P_ACCENT], s.w - 16);
    if (h->play_status[0] && strncmp(h->play_status, "STARTING", 8) != 0)
        draw_text(h->canvas, h->play_status, s.x + 8, s.y + 134, 1, p->c[P_TEXT_DIM], s.w - 16);
    draw_text(h->canvas, "ESC: BACK TO THE SHELF", s.x + 8, s.y + s.h - 13, 1,
              p->c[P_TEXT_DIM], s.w - 16);
}

static int play_launch_game(HostState *h, int idx) {
    if (idx < 0 || idx >= h->play_count) return 0;
    struct play_game *g = &h->play_games[idx];
    resolve_drive(h);
    if (!h->folder_path || !*h->folder_path) {
        snprintf(h->play_status, sizeof h->play_status, "PLAY MODE NEEDS A FOLDER DRIVE");
        return 0;
    }
    char rvx[1024];
    if (play_resolve_launcher(rvx, sizeof rvx) != 0) {
        snprintf(h->play_status, sizeof h->play_status, "PLAY-LAUNCHER.RVX IS MISSING FROM THIS BUILD");
        return 0;
    }
    stop_runner(h);
    if (h->system != SYS_REPRISE && system_allowed(h, SYS_REPRISE)) h->system = SYS_REPRISE;
    folder_init(h);
    char dir[1200], req[1300], dst[1300], status[1300];
    snprintf(dir, sizeof dir, "%s/Reprise/Data/Extensions/play-launcher", h->folder_path);
    mkdir_p_simple(dir);
    /* Drop the previous boot's status so an old "exit" cannot end this one. */
    play_status_path(h, status, sizeof status);
    unlink(status);
    h->play_seen_status[0] = 0;
    snprintf(req, sizeof req, "%s/request", dir);
    char text[100];
    snprintf(text, sizeof text, "%s\n", g->id);
    write_file_atomic(req, text);
    snprintf(dst, sizeof dst, "%s/Reprise/Extensions/play-launcher.rvx", h->folder_path);
    if (sync_file(rvx, dst) != 0) {
        snprintf(h->play_status, sizeof h->play_status, "COULD NOT INSTALL PLAY-LAUNCHER.RVX");
        return 0;
    }
    play_seed_usb_debug(h);
    h->game_life = 0;
    snprintf(h->play_launch_name, sizeof h->play_launch_name, "%.60s", g->name);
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

static int play_open_add_more(HostState *h) {
    h->quick_menu_open = 0;
    if (get_more_supported(h)) { get_more_open(h); return 0; }
    if (h->store_build) {
        /* Store build: manual ZIP import only, no online catalog. */
        h->gm_open = 1;
        h->gm_kind = 0;
        h->gm_sel = 0;
        h->gm_top = 0;
        h->gm_all_count = 0;
        h->gm_confirm = 0;
        h->gm_status[0] = 0;
        gm_refresh(h);
        get_more_pick_file(h);
    }
    return 0;
}

static void play_toggle_expose(HostState *h) {
    h->expose_firmware = !h->expose_firmware;
    settings_set_bool(h->settings_path, "play_expose_firmware", h->expose_firmware);
    snprintf(h->play_status, sizeof h->play_status, "EXPOSE FULL FIRMWARE: %s",
             h->expose_firmware ? "ON" : "OFF");
}

static int play_activate(HostState *h) {
    if (h->play_sel >= play_total(h)) return 0;
    if (h->play_sel == h->play_count) return play_open_add_more(h);
    if (h->play_sel == h->play_count + 1) { play_toggle_expose(h); return 0; }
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
        } else if (idx == h->play_count) {
            VRect plus_h = { r.x + 30, r.y + 20, 12, 3 };
            VRect plus_v = { r.x + 34, r.y + 16, 3, 11 };
            fill_round_rect(h->canvas, plus_h, 1, fg, fg);
            fill_round_rect(h->canvas, plus_v, 1, fg, fg);
            draw_text(h->canvas, "Add More", r.x + 3, r.y + 52, 1, fg, tile_w - 6);
        } else {
            /* Expose full firmware: show the guest's own boot screens in Play. */
            draw_text(h->canvas, h->expose_firmware ? "ON" : "OFF", r.x + 3, r.y + 22, 2, fg, tile_w - 6);
            draw_text(h->canvas, "Firmware", r.x + 3, r.y + 52, 1, fg, tile_w - 6);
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
    } else if (h->play_sel == h->play_count) {
        draw_text(h->canvas, "Add More Games", s.x + 8, dy, 1, p->c[P_TEXT], s.w - 16);
        draw_text(h->canvas, "Open the combined RepriseOS and click-wheel", s.x + 8, dy + 13, 1,
                  p->c[P_TEXT_DIM], s.w - 16);
        draw_text(h->canvas, "catalog, or install a local ZIP or .ipg file.", s.x + 8, dy + 24, 1,
                  p->c[P_TEXT_DIM], s.w - 16);
    } else {
        draw_text(h->canvas, "Expose Full Firmware", s.x + 8, dy, 1, p->c[P_TEXT], s.w - 16);
        draw_text(h->canvas, "vPod Play boots the guest silently and shows only", s.x + 8, dy + 13, 1,
                  p->c[P_TEXT_DIM], s.w - 16);
        draw_text(h->canvas, "the game. Turn this on to see the boot screens.", s.x + 8, dy + 24, 1,
                  p->c[P_TEXT_DIM], s.w - 16);
    }
    if (h->play_status[0]) {
        draw_text(h->canvas, h->play_status, s.x + 8, s.y + s.h - 13, 1, p->c[P_ACCENT], s.w - 16);
    } else {
        draw_text(h->canvas, "UP/DOWN CHOOSE  ENTER PLAY  F10 MENU", s.x + 8, s.y + s.h - 13, 1,
                  p->c[P_TEXT_DIM], s.w - 16);
    }
}

/* Update the RepriseOS body/extensions and our own extensions on the drive. */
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

static void host_update_reprise(HostState *h, int restart_runner) {
    if (h->store_build) {
        host_notice("vPod Update", "Online updates are off in a store build. Use the Developer Menu to import firmware and games.");
        return;
    }
    int shelf = h->play_mode && !h->play_running;
    int was_running = h->runner_pid > 0 || h->running;
    char bk_err[256] = "";
    const char *drive = (h->folder_path && *h->folder_path) ? h->folder_path : h->disk_path;
    if (fork_backup_guard(drive, bk_err, sizeof bk_err) != 0) {
        host_notice("vPod Update", bk_err[0] ? bk_err : "Could not back up Rockbox folders.");
        return;
    }
    if (!h->self_test) stop_runner(h);
    get_more_setenv(h);
    char out[2048] = "";
    int rc = gm_tool2(h, "--update-reprise", NULL, NULL, out, sizeof out);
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
    DIR *d = opendir(src_dir);
    if (!d) {
        fprintf(stderr, "vpod-host: import: cannot read %s: %s\n", src_dir, strerror(errno));
        return 1;
    }
    int copied = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!audio_ext(e->d_name)) continue;
        char src[1400], dst[1400];
        snprintf(src, sizeof src, "%s/%s", src_dir, e->d_name);
        if (stat(src, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        snprintf(dst, sizeof dst, "%s/%s", imp, e->d_name);
        if (copy_file_atomic(src, dst) == 0) copied++;
        else fprintf(stderr, "vpod-host: import: cannot copy %s\n", src);
    }
    closedir(d);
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
                h->game_life = val ? 1 : 0;
            } else if (kind == EVENT_CLICKER) {
                int on = val ? 1 : 0;
                if (h->clicker_on && !on && h->dragging_wheel) {
                    send_key(h, '&');
                    h->wheel_pos = -1;
                }
                h->clicker_on = on;
            } else if (kind == EVENT_TRACK) {
                h->track_serial = (int)val;
                h->np_dirty = 1;
            } else if (kind == EVENT_PLAYSTATE) {
                h->playing = val ? 1 : 0;
                h->np_dirty = 1;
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
        gain *= h->host_muted ? 0.0f : (float)h->host_volume_pct / 100.0f;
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
    sleep_inhibit_stop(h);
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
    h->clicker_on = 1;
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
        setenv("PODIUM_GUID", host_guid(), 1);
        setenv("PODIUM_POWER_JSON", h->power_json_path, 1);
        setenv("PODIUM_POWER_SUPPLY_DIR", h->power_supply_dir, 1);
        setenv("RUNNER_TMP", h->gx_tmp, 1);
        /* Film sound clock: host output latency (pw-cat/aplay buffer + device). */
        setenv("VPOD_AV_LAG_MS", "180", 0);
        if (gx_runner_on(h)) {
            char slot_dir[1300];
            gx_slot_dir(h, slot_dir, sizeof slot_dir);
            mkdir_p_simple(slot_dir);
            setenv("VPOD_GAMING_EXTRAS", "1", 1);
            setenv("VPOD_GAMING_DIR", slot_dir, 1);
            setenv("VPOD_GAMING_GAME", "classic", 1);
        } else {
            unsetenv("VPOD_GAMING_EXTRAS");
        }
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
    else sleep_inhibit_start(h);
    pthread_create(&h->frame_tid, NULL, frame_thread_fn, h);
    pthread_create(&h->audio_tid, NULL, audio_thread_fn, h);
    {
        pthread_t drive_tid;
        pthread_create(&drive_tid, NULL, drive_watch_fn, h);
    }
    return 0;
}

static void toggle_hold(HostState *h) {
    h->hold_on = !h->hold_on;
    if (h->hold_on) sleep_inhibit_stop(h);
    else if (h->running) sleep_inhibit_start(h);
    send_key(h, 'H');
    if (h->hold_on) {
        if (h->dragging_wheel) send_key(h, '&');
        h->dragging_wheel = 0; h->wheel_moved = 0; h->show_touch = 0; h->press_sector = 0;
    }
}

static void toggle_battery_passthrough(HostState *h) {
    h->battery_passthrough = !h->battery_passthrough;
    settings_set_bool(h->settings_path, "battery_passthrough", h->battery_passthrough);
    host_power_publish(h);
}

static void set_host_volume_pct(HostState *h, int pct, int persist) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    pthread_mutex_lock(&h->audio_lock);
    h->host_volume_pct = pct;
    if (pct > 0) h->host_muted = 0;
    pthread_mutex_unlock(&h->audio_lock);
    if (persist) settings_set_int(h->settings_path, "host_volume", pct);
}

static void toggle_host_mute(HostState *h) {
    pthread_mutex_lock(&h->audio_lock);
    h->host_muted = !h->host_muted;
    pthread_mutex_unlock(&h->audio_lock);
}

static void set_host_volume_from_x(HostState *h, int x, int persist) {
    VRect tr = h->vol_track;
    int span = tr.w > 1 ? tr.w - 1 : 1;
    set_host_volume_pct(h, (x - tr.x) * 100 / span, persist);
}

#ifdef VPOD_USE_SDL2
/* QEMU-style capture for Trackpad Wheel Mode (mode 1) and Mouse Lock (mode 2):
 * hide and confine the pointer; any key releases it. */
static void capture_begin(HostState *h, int mode) {
    if (!h->win || h->trackpad_wheel_active || h->mouse_lock_active) return;
    if (mode == 1) h->trackpad_wheel_active = 1;
    else { h->mouse_lock_active = 1; SDL_SetRelativeMouseMode(SDL_TRUE); }
    h->capture_skip_motion = 1;
    SDL_ShowCursor(SDL_DISABLE);
    SDL_SetWindowGrab(h->win, SDL_TRUE);
    vwheel_relative_begin(&h->vwheel);
    h->dragging_wheel = 0; h->wheel_moved = 0; h->show_touch = 0; h->press_sector = 0;
}

static void capture_end(HostState *h) {
    if (!h->win) return;
    if (!h->trackpad_wheel_active && !h->mouse_lock_active) return;
    if (h->vwheel.ring_active) {
        send_key(h, '&');
        h->vwheel.ring_active = 0;
    }
    if (h->mouse_lock_active) SDL_SetRelativeMouseMode(SDL_FALSE);
    h->trackpad_wheel_active = 0;
    h->mouse_lock_active = 0;
    vwheel_reset(&h->vwheel);
    SDL_SetWindowGrab(h->win, SDL_FALSE);
    SDL_ShowCursor(SDL_ENABLE);
}
#else
static void capture_begin(HostState *h, int mode) { (void)h; (void)mode; }
static void capture_end(HostState *h) {
    if (!h->trackpad_wheel_active && !h->mouse_lock_active) return;
    if (h->vwheel.ring_active) { send_key(h, '&'); h->vwheel.ring_active = 0; }
    h->trackpad_wheel_active = 0;
    h->mouse_lock_active = 0;
    vwheel_reset(&h->vwheel);
}
#endif

#if defined(__linux__) && defined(VPOD_USE_SDL2)
#define VPOD_EV_MAX 4
typedef struct {
    int fd;
    int xmin, xmax, ymin, ymax;
    int slot;
    int tracking[10];
    int px[10], py[10];
    int active_count;
    int primary_tracking;
} EvdevPad;
static EvdevPad g_pads[VPOD_EV_MAX];
static int g_pad_count;
static int g_touchpad_click_ms = -1;

#define VPOD_BIT(bits, b) (((bits)[(b) / (8 * sizeof(unsigned long))] >> ((b) % (8 * sizeof(unsigned long)))) & 1UL)

static void evdev_open_pads(void) {
    g_pad_count = 0;
    for (int i = 0; i < 32 && g_pad_count < VPOD_EV_MAX; i++) {
        char path[48];
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned long propbits[(INPUT_PROP_MAX / (8 * sizeof(unsigned long))) + 1];
        unsigned long evbits[(EV_MAX / (8 * sizeof(unsigned long))) + 1];
        unsigned long absbits[(ABS_MAX / (8 * sizeof(unsigned long))) + 1];
        unsigned long keybits[(KEY_MAX / (8 * sizeof(unsigned long))) + 1];
        memset(propbits, 0, sizeof propbits);
        memset(evbits, 0, sizeof evbits);
        memset(absbits, 0, sizeof absbits);
        memset(keybits, 0, sizeof keybits);
        if (ioctl(fd, EVIOCGPROP(sizeof propbits), propbits) < 0 ||
            ioctl(fd, EVIOCGBIT(0, sizeof evbits), evbits) < 0 ||
            ioctl(fd, EVIOCGBIT(EV_ABS, sizeof absbits), absbits) < 0 ||
            ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keybits), keybits) < 0) {
            close(fd);
            continue;
        }
        int has_mt = VPOD_BIT(absbits, ABS_MT_POSITION_X) && VPOD_BIT(absbits, ABS_MT_POSITION_Y);
        int direct = VPOD_BIT(propbits, INPUT_PROP_DIRECT);
        int pointer = VPOD_BIT(propbits, INPUT_PROP_POINTER);
        int buttonpad = VPOD_BIT(propbits, INPUT_PROP_BUTTONPAD);
        int tool_finger = VPOD_BIT(keybits, BTN_TOOL_FINGER);
        if (!has_mt || direct || !(pointer || buttonpad) || !(tool_finger || buttonpad)) {
            close(fd);
            continue;
        }
        struct input_absinfo xi, yi;
        if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &xi) < 0 ||
            ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &yi) < 0 ||
            xi.maximum <= xi.minimum || yi.maximum <= yi.minimum) {
            close(fd);
            continue;
        }
        EvdevPad *p = &g_pads[g_pad_count++];
        memset(p, 0, sizeof *p);
        p->fd = fd;
        p->xmin = xi.minimum; p->xmax = xi.maximum;
        p->ymin = yi.minimum; p->ymax = yi.maximum;
        p->primary_tracking = -1;
        for (int k = 0; k < 10; k++) p->tracking[k] = -1;
    }
}

static void evdev_close_pads(void) {
    for (int i = 0; i < g_pad_count; i++) if (g_pads[i].fd >= 0) close(g_pads[i].fd);
    g_pad_count = 0;
}

static int take_touchpad_click(void) {
    if (g_touchpad_click_ms < 0) return 0;
    int recent = (int)SDL_GetTicks() - g_touchpad_click_ms < 150;
    g_touchpad_click_ms = -1;
    return recent;
}

static void pad_contact(HostState *h, EvdevPad *p, int kind) {
    int slot = -1;
    for (int s = 0; s < 10; s++) if (p->tracking[s] >= 0) { slot = s; break; }
    double nx = 0.5, ny = 0.5;
    if (slot >= 0) {
        nx = (double)(p->px[slot] - p->xmin) / (double)(p->xmax - p->xmin);
        ny = (double)(p->py[slot] - p->ymin) / (double)(p->ymax - p->ymin);
        if (nx < 0.0) nx = 0.0;
        if (nx > 1.0) nx = 1.0;
        if (ny < 0.0) ny = 0.0;
        if (ny > 1.0) ny = 1.0;
    }
    InputAction acts[32];
    int n = 0;
    if (!h->trackpad_wheel_active) {
        if (kind != 0 || !h->trackpad_wheel_enabled || !h->win) return;
        int mx = 0, my = 0;
        SDL_GetMouseState(&mx, &my);
        int inside = mx >= 0 && mx < WIN_W && my >= 0 && my < WIN_H;
        int focused = SDL_GetKeyboardFocus() == h->win;
        int clicked = g_touchpad_click_ms >= 0 && (int)SDL_GetTicks() - g_touchpad_click_ms < 150;
        if (!(inside && (focused || clicked))) return;
        capture_begin(h, 1);
        if (!h->trackpad_wheel_active) return;
    }
    if (kind == 0) n = trackpad_contact_down(&h->vwheel, nx, ny, 1.6, acts);
    else if (kind == 1) n = trackpad_contact_move(&h->vwheel, nx, ny, 1.6, acts);
    else n = trackpad_contact_up(&h->vwheel, acts);
    apply_actions(h, acts, n);
}

static void evdev_poll_pads(HostState *h) {
    for (int d = 0; d < g_pad_count; d++) {
        EvdevPad *p = &g_pads[d];
        struct input_event evs[64];
        ssize_t n;
        int saw_syn = 0;
        while ((n = read(p->fd, evs, sizeof evs)) > 0) {
            int cnt = (int)(n / (ssize_t)sizeof(struct input_event));
            for (int i = 0; i < cnt; i++) {
                struct input_event *ev = &evs[i];
                if (ev->type == EV_ABS) {
                    switch (ev->code) {
                    case ABS_MT_SLOT:
                        if (ev->value >= 0 && ev->value < 10) p->slot = ev->value;
                        break;
                    case ABS_MT_TRACKING_ID:
                        if (p->slot < 10) {
                            if (ev->value >= 0) {
                                if (p->tracking[p->slot] < 0) p->active_count++;
                                p->tracking[p->slot] = ev->value;
                            } else if (p->tracking[p->slot] >= 0) {
                                p->tracking[p->slot] = -1;
                                p->active_count--;
                            }
                        }
                        break;
                    case ABS_MT_POSITION_X:
                        if (p->slot < 10) p->px[p->slot] = ev->value;
                        break;
                    case ABS_MT_POSITION_Y:
                        if (p->slot < 10) p->py[p->slot] = ev->value;
                        break;
                    default:
                        break;
                    }
                } else if (ev->type == EV_KEY && ev->code == BTN_LEFT) {
                    if (ev->value == 1) {
                        g_touchpad_click_ms = (int)SDL_GetTicks();
                        if (h->trackpad_wheel_active) vwheel_press(&h->vwheel);
                    } else if (ev->value == 0 && h->trackpad_wheel_active) {
                        InputAction acts[8];
                        int k = vwheel_release(&h->vwheel, acts);
                        apply_actions(h, acts, k);
                    }
                } else if (ev->type == EV_SYN && ev->code == SYN_REPORT) {
                    saw_syn = 1;
                }
            }
        }
        if (!saw_syn) continue;
        int slot = -1;
        for (int s = 0; s < 10; s++) if (p->tracking[s] >= 0) { slot = s; break; }
        int single = p->active_count == 1 && slot >= 0;
        if (single) {
            int tid = p->tracking[slot];
            if (p->primary_tracking < 0) {
                p->primary_tracking = tid;
                pad_contact(h, p, 0);
            } else if (p->primary_tracking != tid) {
                pad_contact(h, p, 2);
                p->primary_tracking = tid;
                pad_contact(h, p, 0);
            } else {
                pad_contact(h, p, 1);
            }
        } else if (p->primary_tracking >= 0) {
            pad_contact(h, p, 2);
            p->primary_tracking = -1;
        }
    }
}
#else
static void VPOD_UNUSED_FN evdev_open_pads(void) {}
static void VPOD_UNUSED_FN evdev_close_pads(void) {}
static void VPOD_UNUSED_FN evdev_poll_pads(HostState *h) { (void)h; }
static int VPOD_UNUSED_FN take_touchpad_click(void) { return 0; }
#endif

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
        toggle_hold(h);
    } else if (idx == 4) {
        h->trackpad_wheel_enabled = !h->trackpad_wheel_enabled;
        settings_set_bool(h->settings_path, "trackpad_wheel", h->trackpad_wheel_enabled);
        if (!h->trackpad_wheel_enabled && h->trackpad_wheel_active) capture_end(h);
    } else if (idx == 5) {
        h->mouse_lock_enabled = !h->mouse_lock_enabled;
        settings_set_bool(h->settings_path, "mouse_lock", h->mouse_lock_enabled);
        if (!h->mouse_lock_enabled && h->mouse_lock_active) capture_end(h);
    } else if (idx == 6) {
        /* Toggle between following the desktop theme and the manual
         * neutral light/dark material. */
        h->theme_follow = !h->theme_follow;
        if (h->theme_follow) {
            h->theme_dark = detect_desktop_dark();
            h->theme_target = h->theme_dark;
        } else {
            h->theme_target = !h->theme_target;
            h->theme_dark = h->theme_target;
        }
    } else if (play_row_visible(h) && idx == play_row_index(h)) {
        if (h->play_mode && h->play_running) {
            stop_runner(h);
            h->play_running = 0;
            play_load_games(h);
        } else if (h->play_mode) {
            h->play_mode = 0;
            h->play_running = 0;
            if (allow_start) start_runner(h);
        } else {
            h->play_mode = 1;
            h->play_running = 0;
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
            char out[512];
            get_more_setenv(h);
            if (ext_run(h->catalog_tool, "install-firmware", zip, out, sizeof out) == 0) {
                h->dev_unlocked = 1;
                play_load_games(h);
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
        toggle_battery_passthrough(h);
    } else if (idx == gaming_row_index(h)) {
        h->quick_menu_open = 0;
        h->gx_open = 1;
        h->gx_sel = 0;
        gx_read_state(h);
    } else if (idx == quit_idx) {
        h->quick_menu_open = 0;
        return 1;
    }
    return 0;
}

static void start_window_drag(HostState *h) {
#ifdef VPOD_USE_SDL2
    if (h->win) {
        int wx, wy, gx, gy;
        SDL_GetWindowPosition(h->win, &wx, &wy);
        SDL_GetGlobalMouseState(&gx, &gy);
        h->drag_off_x = gx - wx;
        h->drag_off_y = gy - wy;
    }
#else
    (void)h;
#endif
    h->dragging_window = 1;
}

/* Single click on the firmware-name pill: the guest selector as before. */
static void sys_pill_click(HostState *h) {
    cycle_system(h);
    if (!h->self_test) start_runner(h);
}

static void host_pointer_down(HostState *h, int x, int y, int from_touch) {
    layout_toolbar(h);
    if (h->gm_open) {
        VRect card = get_more_rect(h);
        if (!in_rect(card, x, y)) {
            if (h->gm_confirm) get_more_cancel(h);
            else get_more_back(h);
            return;
        }
        if (h->gm_confirm) { get_more_commit(h); return; }
        for (int i = 0; i < GM_VISIBLE; i++) {
            int abs = h->gm_top + i;
            if (abs >= h->gm_count) break;
            if (in_rect(get_more_row_rect(h, i), x, y)) {
                h->gm_sel = abs;
                get_more_activate(h, abs);
                return;
            }
        }
        return;
    }
    if (h->gx_open) {
        VRect card = gx_card_rect(h);
        if (!in_rect(card, x, y)) { h->gx_open = 0; return; }
        for (int i = 0; i < GXR_COUNT; i++) {
            if (in_rect(gx_row_rect(h, i), x, y)) {
                h->gx_sel = i;
                gx_activate(h, i);
                return;
            }
        }
        return;
    }
    if (h->quick_menu_open) {
        VRect card = quick_menu_rect(h);
        if (!in_rect(card, x, y)) { h->quick_menu_open = 0; return; }
        int n = quick_menu_count(h);
        for (int r = 0; r < n; r++) {
            if (in_rect(quick_menu_row_rect(h, r), x, y)) {
                h->quick_menu_sel = r;
                if (quick_menu_activate(h, r, 1)) h->want_quit = 1;
                return;
            }
        }
        return;
    }
    if (h->play_mode && !h->play_running) {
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
                        if (idx == h->play_count + 1) play_toggle_expose(h);
                        else if (idx == h->play_count) play_open_add_more(h);
                        else play_launch_game(h, idx);
                    }
                }
            }
            return;
        }
        if (in_rect(h->body_rect, x, y)) return;
    }
    if (in_rect(h->btn_close, x, y)) { h->want_quit = 1; return; }
    if (in_rect(h->btn_hold, x, y)) { toggle_hold(h); return; }
    if (in_rect(h->btn_sys, x, y)) {
        if (from_touch) { sys_pill_click(h); return; }
        /* Mouse: wait for the release so a drag can move the window instead. */
        h->sys_press = 1;
        h->sys_down_x = x;
        h->sys_down_y = y;
        return;
    }
    if (get_more_supported(h) && in_rect(h->btn_plus, x, y)) { get_more_open(h); return; }
    if (in_rect(h->btn_settings, x, y)) { h->quick_menu_open = 1; h->quick_menu_sel = 0; return; }
    if (in_rect(h->btn_battery, x, y)) { toggle_battery_passthrough(h); return; }
    if (in_rect(h->btn_mute, x, y)) { toggle_host_mute(h); return; }
    if (x >= h->vol_track.x - 2 && x < h->vol_track.x + h->vol_track.w + 2 &&
        y >= h->btn_mute.y && y < h->btn_mute.y + h->btn_mute.h) {
        h->dragging_volume = 1;
        set_host_volume_from_x(h, x, 0);
        return;
    }
    if (!from_touch && in_rect(h->toolbar_rect, x, y)) {
        start_window_drag(h);
        return;
    }
    if (h->hold_on) return;
    if (!from_touch && h->mouse_lock_enabled && !h->mouse_lock_active && !h->trackpad_wheel_active &&
        in_rect(h->body_rect, x, y)) {
        capture_begin(h, 2);
        return;
    }
    int s = hit_sector(h, x, y);
    if (s == 5) {
        h->press_sector = 5;
        send_key(h, '\n');
    } else if (s >= 1 && s <= 4) {
        h->press_sector = s;
        h->dragging_wheel = 1;
        h->wheel_moved = 0;
        h->wheel_down_x = x;
        h->wheel_down_y = y;
        h->wheel_down_pos = touch_pos_from_xy(h, x, y);
        h->wheel_pos = h->wheel_down_pos;
        h->touch_angle = atan2((double)(y - h->wheel_cy), (double)(x - h->wheel_cx));
        h->show_touch = 1;
    } else if (s == 0) {
        h->press_sector = 0;
        h->dragging_wheel = 1;
        h->wheel_moved = 0;
        h->wheel_down_x = x;
        h->wheel_down_y = y;
        h->wheel_down_pos = touch_pos_from_xy(h, x, y);
        h->wheel_pos = h->wheel_down_pos;
        h->touch_angle = atan2((double)(y - h->wheel_cy), (double)(x - h->wheel_cx));
        h->show_touch = 1;
    }
}

static void host_pointer_move(HostState *h, int x, int y) {
    if (h->dragging_volume) {
        set_host_volume_from_x(h, x, 0);
        return;
    }
    if (h->sys_press) {
        /* 3 px of movement turns the press into a window drag; less stays a click. */
        if (abs(x - h->sys_down_x) + abs(y - h->sys_down_y) >= 3) {
            h->sys_press = 0;
            start_window_drag(h);
        }
        return;
    }
    if (h->dragging_window) {
#ifdef VPOD_USE_SDL2
        if (h->win) {
            int gx, gy;
            SDL_GetGlobalMouseState(&gx, &gy);
            SDL_SetWindowPosition(h->win, gx - h->drag_off_x, gy - h->drag_off_y);
        }
#endif
        return;
    }
    if (h->dragging_wheel) {
        if (!h->clicker_on) return;
        if (!h->wheel_moved &&
            abs(x - h->wheel_down_x) + abs(y - h->wheel_down_y) >= 3) {
            h->wheel_moved = 1;
            h->touch_angle = atan2((double)(y - h->wheel_cy), (double)(x - h->wheel_cx));
            send_touch_pos(h, h->wheel_down_pos);
            h->wheel_pos = h->wheel_down_pos;
        }
        if (h->wheel_moved) {
            int pos = touch_pos_from_xy(h, x, y);
            h->touch_angle = atan2((double)(y - h->wheel_cy), (double)(x - h->wheel_cx));
            if (pos != h->wheel_pos) {
                h->wheel_pos = pos;
                send_touch_pos(h, pos);
            }
        }
    }
}

static void host_pointer_up(HostState *h, int x, int y) {
    static const unsigned char dn[5] = { 0, 'M', 'F', 'P', 'B' };
    static const unsigned char up[5] = { 0, 'm', 'f', 'p', 'b' };
    if (h->dragging_volume) {
        set_host_volume_from_x(h, x, 1);
        h->dragging_volume = 0;
        return;
    }
    if (h->sys_press) {
        int click = in_rect(h->btn_sys, x, y);
        h->sys_press = 0;
        if (click) sys_pill_click(h);
        return;
    }
    if (h->dragging_window) {
        h->dragging_window = 0;
        return;
    }
    if (h->press_sector == 5) {
        send_key(h, 0);
        h->press_sector = 0;
    } else if (h->dragging_wheel) {
        if (h->wheel_moved) {
            send_key(h, '&');
        } else if (h->press_sector >= 1 && h->press_sector <= 4) {
            send_key(h, dn[h->press_sector]);
            usleep((useconds_t)h->action_delay_us);
            send_key(h, up[h->press_sector]);
        }
        h->press_sector = 0;
        h->dragging_wheel = 0;
        h->wheel_moved = 0;
        h->show_touch = 0;
    }
}

static void write_ppm(const char *path, const uint32_t *buf) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", WIN_W, WIN_H);
    for (int i = 0; i < WIN_W * WIN_H; i++) {
        unsigned char px[3] = { (unsigned char)((buf[i] >> 16) & 0xff),
                                (unsigned char)((buf[i] >> 8) & 0xff),
                                (unsigned char)(buf[i] & 0xff) };
        fwrite(px, 1, 3, f);
    }
    fclose(f);
}

/* ---------- wave 1 self-test: Gaming Extras, MPRIS, sleep inhibit, Play ---------- */

/* Optional visual evidence, same convention as the rest of the self-test:
 * VPOD_SELFTEST_RENDER=<prefix> writes a PPM of the frame just drawn. */
static void wave1_render(const char *name) {
    const char *prefix = getenv("VPOD_SELFTEST_RENDER");
    if (!prefix || !*prefix) return;
    char path[1100];
    snprintf(path, sizeof path, "%s-%s.ppm", prefix, name);
    write_ppm(path, g_host.canvas);
}

/* A fake session bus on a socketpair: answers the auth line, takes Hello and
 * RequestName, then asks the host for PlaybackStatus and sends PlayPause. The
 * host's D-Bus marshalling is the real code; only the daemon is a stand-in. */
static int selftest_mpris_child(int fd) {
    char buf[4096];
    /* auth */
    size_t got = 0;
    while (got < sizeof buf - 1) {
        ssize_t n = read(fd, buf + got, 1);
        if (n != 1) return 30;
        if (buf[got++] == '\n') break;
    }
    if (strncmp(buf, "\0AUTH EXTERNAL ", 15) != 0) return 31;
    const char *ok = "OK 0123456789abcdef0123456789abcdef\r\n";
    if (write(fd, ok, strlen(ok)) != (ssize_t)strlen(ok)) return 32;
    char begin[16];
    size_t bn = 0;
    while (bn < 7) {
        ssize_t n = read(fd, begin + bn, 7 - bn);
        if (n <= 0) return 33;
        bn += (size_t)n;
    }
    if (memcmp(begin, "BEGIN\r\n", 7) != 0) return 34;
    /* Hello and RequestName; the host writes both back to back */
    usleep(30000);
    for (;;) {
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, 60) <= 0) break;
        ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0) break;
    }
    /* Properties.Get(org.mpris.MediaPlayer2.Player, PlaybackStatus) */
    Dbuf f = {0}, b = {0}, out = {0};
    db_field_s(&f, 1, "o", "/org/mpris/MediaPlayer2");
    db_field_s(&f, 2, "s", "org.freedesktop.DBus.Properties");
    db_field_s(&f, 3, "s", "Get");
    db_field_s(&f, 6, "s", "org.freedesktop.DBus");
    db_field_sig(&f, 8, "ss");
    db_str(&b, "org.mpris.MediaPlayer2.Player");
    db_str(&b, "PlaybackStatus");
    db_message(&out, 1, 7, &f, &b);
    if (write(fd, out.p, out.len) != (ssize_t)out.len) return 35;
    size_t rn = 0;
    int seen = 0;
    for (int i = 0; i < 60 && !seen; i++) {
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, 50) <= 0) continue;
        ssize_t n = read(fd, buf + rn, sizeof buf - 1 - rn);
        if (n <= 0) break;
        rn += (size_t)n;
        buf[rn] = 0;
        if (memmem(buf, rn, "Stopped", 7)) seen = 1;
    }
    if (!seen) return 36;
    /* PlayPause: the host answers and turns it into the guest's play key */
    f.len = 0; b.len = 0; out.len = 0;
    db_field_s(&f, 1, "o", "/org/mpris/MediaPlayer2");
    db_field_s(&f, 2, "s", "org.mpris.MediaPlayer2.Player");
    db_field_s(&f, 3, "s", "PlayPause");
    db_field_s(&f, 6, "s", "org.freedesktop.DBus");
    db_message(&out, 1, 8, &f, &b);
    if (write(fd, out.p, out.len) != (ssize_t)out.len) return 37;
    for (int i = 0; i < 40; i++) {
        struct pollfd p = { fd, POLLIN, 0 };
        if (poll(&p, 1, 50) <= 0) break;
        if (read(fd, buf, sizeof buf) <= 0) break;
    }
    free(f.p); free(b.p); free(out.p);
    return 0;
}

static int selftest_mpris(void) {
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) return 230;
    pid_t pid = fork();
    if (pid < 0) { close(sv[0]); close(sv[1]); return 231; }
    if (pid == 0) {
        close(sv[0]);
        _exit(selftest_mpris_child(sv[1]));
    }
    close(sv[1]);
    HostState *h = &g_host;
    int saved_fd = h->mpris_fd;
    char saved_status[16], saved_key[1024];
    snprintf(saved_status, sizeof saved_status, "%s", h->mpris_status);
    snprintf(saved_key, sizeof saved_key, "%s", h->key_log);
    h->mpris_rx_len = 0;
    h->mpris_serial = 0;
    h->mpris_status[0] = 0;
    h->track_serial = 0;
    h->playing = 0;
    h->key_log_len = 0;
    h->key_log[0] = 0;
    char auth[96];
    int an = snprintf(auth, sizeof auth, "%cAUTH EXTERNAL 31303030\r\n", 0);
    ssize_t wn = write(sv[0], auth, (size_t)an);
    (void)wn;
    fcntl(sv[0], F_SETFL, fcntl(sv[0], F_GETFL, 0) | O_NONBLOCK);
    h->mpris_fd = sv[0];
    h->mpris_state = 1;
    int status = -1;
    for (int i = 0; i < 400; i++) {
        mpris_poll(h, 0);
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) break;
        usleep(5000);
    }
    if (waitpid(pid, &status, WNOHANG) != pid) { kill(pid, SIGKILL); waitpid(pid, NULL, 0); }
    int child_rc = WIFEXITED(status) ? WEXITSTATUS(status) : 99;
    mpris_close(h);
    int keys_ok = strstr(h->key_log, "P") != NULL;
    h->mpris_fd = saved_fd;
    snprintf(h->mpris_status, sizeof h->mpris_status, "%s", saved_status);
    snprintf(h->key_log, sizeof h->key_log, "%s", saved_key);
    h->key_log_len = (int)strlen(h->key_log);
    if (child_rc != 0) return 232 + child_rc;
    if (!keys_ok) return 233;
    return 0;
}

static int selftest_wave1(void) {
    char tmp[] = "/tmp/vpod-linux-wave1-XXXXXX";
    if (!mkdtemp(tmp)) return 200;
    char path[700], cmd[512];

    /* Gaming Extras: commands go one per file into gx.cmd and the runner's
     * gx.state drives the card, exactly as docs/GAMING-EXTRAS.md says. */
    {
        HostState *h = &g_host;
        char saved_tmp[1024], saved_base[1024];
        snprintf(saved_tmp, sizeof saved_tmp, "%s", h->gx_tmp);
        snprintf(saved_base, sizeof saved_base, "%s", h->data_base);
        snprintf(h->gx_tmp, sizeof h->gx_tmp, "%s/run/", tmp);
        snprintf(h->data_base, sizeof h->data_base, "%s", tmp);
        h->gx_seq = 0;
        h->gaming_extras = 1;
        h->system = SYS_REPRISE;
        if (!gx_runner_on(h)) return 201;
        if (gx_send(h, "pause", NULL) != 0) return 202;
        snprintf(path, sizeof path, "%s/run/gx.cmd", tmp);
        cmd[0] = 0;
        if (read_small_text(path, cmd, sizeof cmd) <= 0 || strcmp(cmd, "1 pause") != 0) return 203;
        if (gx_send(h, "save", "2") != 0) return 204;
        if (read_small_text(path, cmd, sizeof cmd) <= 0 || strcmp(cmd, "2 save 2") != 0) return 205;
        snprintf(path, sizeof path, "%s/run/gx.state", tmp);
        write_file_atomic(path,
            "enabled=1\npaused=1\nseq=4\nlast=loaded 1\ngame=classic\ninterval_ms=1000\n"
            "rewind_frames=12\nrewind_bytes=1234\nrewind_span_ms=12000\ncapture_us=40\n"
            "guest_us=1000\npause_us=900\nslots=1,2\n");
        gx_read_state(h);
        if (!h->gx_enabled || !h->gx_paused) return 206;
        if (strcmp(h->gx_last, "loaded 1") != 0 || h->gx_rewind_frames != 12) return 207;
        if (strcmp(h->gx_slots, "1,2") != 0) return 208;
        char lbl[64];
        gx_row_label(h, GXR_PAUSE, lbl, sizeof lbl);
        if (strcmp(lbl, "RESUME") != 0) return 209;
        gx_row_label(h, GXR_SAVE1, lbl, sizeof lbl);
        if (strcmp(lbl, "QUICK SAVE  [SLOT 1]") != 0) return 210;
        gx_row_label(h, GXR_TOGGLE, lbl, sizeof lbl);
        if (strcmp(lbl, "GAMING EXTRAS: ON") != 0) return 211;
        gx_activate(h, GXR_SAVE3);
        if (read_small_text(path, cmd, sizeof cmd) <= 0) {
            /* the state was re-read after the command; read the command file again */
        }
        snprintf(path, sizeof path, "%s/run/gx.cmd", tmp);
        cmd[0] = 0;
        if (read_small_text(path, cmd, sizeof cmd) <= 0 || !strstr(cmd, "save 3")) return 212;
        /* the rewind hold shows while the runner says it is rewinding */
        snprintf(path, sizeof path, "%s/run/gx.state", tmp);
        write_file_atomic(path, "enabled=1\npaused=1\nlast=rewinding\n");
        gx_read_state(h);
        gx_row_label(h, GXR_REWIND, lbl, sizeof lbl);
        if (strcmp(lbl, "REWIND: STOP") != 0) return 213;
        /* the card paints with the rows and the footer */
        gx_read_state(h);
        h->gx_open = 1;
        h->gx_sel = 2;
        render_shell(h);
        wave1_render("gaming");
        h->gx_open = 0;
        /* the Quick Menu row that opens it */
        h->quick_menu_open = 1;
        h->quick_menu_sel = gaming_row_index(h);
        render_shell(h);
        wave1_render("quickmenu-gaming");
        h->quick_menu_open = 0;
        /* the setting is off for this guest without the toggle */
        h->gaming_extras = 0;
        if (gx_runner_on(h)) return 214;
        h->gaming_extras = 1;
        h->system = SYS_ROCKBOX;
        if (gx_runner_on(h)) return 215;    /* not the Classic guest: no save states */
        h->system = SYS_REPRISE;
        snprintf(h->gx_tmp, sizeof h->gx_tmp, "%s", saved_tmp);
        snprintf(h->data_base, sizeof h->data_base, "%s", saved_base);
    }

    /* Gaming Extras defaults: OFF in regular vPod, ON in vPod Play. */
    {
        static HostState t;
        char sdir[700], sfile[760];
        snprintf(sdir, sizeof sdir, "%s/cfg", tmp);
        mkdir_p_simple(sdir);
        snprintf(sfile, sizeof sfile, "%s/settings.conf", sdir);
        const char *saved_play = getenv("VPOD_PLAY");
        char play_buf[64] = "";
        if (saved_play) snprintf(play_buf, sizeof play_buf, "%s", saved_play);
        setenv("VPOD_SETTINGS_FILE", sfile, 1);
        unsetenv("VPOD_PLAY");
        init_state(&t);
        if (t.gaming_extras != 0) return 216;
        setenv("VPOD_PLAY", "1", 1);
        init_state(&t);
        if (t.gaming_extras != 1) return 217;
        if (t.expose_firmware != 0) return 218;   /* Play hides boot screens by default */
        /* the setting persists once the owner turns it on in regular vPod */
        settings_set_bool(sfile, "gaming_extras", 1);
        unsetenv("VPOD_PLAY");
        init_state(&t);
        if (t.gaming_extras != 1) return 219;
        settings_set_bool(sfile, "gaming_extras", 0);
        if (play_buf[0]) setenv("VPOD_PLAY", play_buf, 1);
        else unsetenv("VPOD_PLAY");
        setenv("VPOD_SETTINGS_FILE", "/tmp/vpod-host-selftest-settings.conf", 1);
    }

    /* Idle screen: the sleep lock starts with the guest and stops with it. */
    {
        setenv("VPOD_SLEEP_INHIBIT_CMD", "sleep 5", 1);
        g_host.sleep_inhibit = 1;
        g_host.inhibit_pid = 0;
        sleep_inhibit_start(&g_host);
        if (g_host.inhibit_pid <= 0) return 220;
        pid_t p = g_host.inhibit_pid;
        if (kill(p, 0) != 0) return 221;
        sleep_inhibit_stop(&g_host);
        if (g_host.inhibit_pid != 0) return 222;
        if (kill(p, 0) == 0) return 223;
        unsetenv("VPOD_SLEEP_INHIBIT_CMD");
        g_host.sleep_inhibit = 0;
    }

    /* Numeric install progress: the host reads the installer's percentage. */
    {
        snprintf(g_host.gm_progress_path, sizeof g_host.gm_progress_path, "%s/progress", tmp);
        write_file_atomic(g_host.gm_progress_path, "45\tDOWNLOADING\n");
        g_host.gm_percent = 0;
        g_host.gm_phase[0] = 0;
        gm_progress_read(&g_host);
        if (g_host.gm_percent != 45 || strcmp(g_host.gm_phase, "DOWNLOADING") != 0) return 224;
        /* The shared 5-field record (docs/INSTALL-PROGRESS.md): byte counts
         * and an ETA seconds value ride fields 3-5. */
        write_file_atomic(g_host.gm_progress_path,
                          "42\tDOWNLOADING\t12918456\t30408704\t161\n");
        g_host.gm_bytes_done = -1;
        g_host.gm_bytes_total = -1;
        g_host.gm_eta = -1;
        gm_progress_read(&g_host);
        if (g_host.gm_percent != 42 || g_host.gm_bytes_done != 12918456
                || g_host.gm_bytes_total != 30408704 || g_host.gm_eta != 161) return 226;
        g_host.gm_busy = 1;
        snprintf(g_host.gm_worker_action, sizeof g_host.gm_worker_action, "install");
        snprintf(g_host.gm_worker_subject, sizeof g_host.gm_worker_subject, "Equalizer");
        render_shell(&g_host);
        wave1_render("install-progress");
        g_host.gm_busy = 0;
        g_host.gm_progress_path[0] = 0;
        g_host.gm_phase[0] = 0;
        g_host.gm_percent = 0;
    }

    /* Now Playing: the ID3v2 tags of the file the runner announced. */
    {
        char file[700];
        snprintf(file, sizeof file, "%s/song.mp3", tmp);
        unsigned char tag[256];
        memset(tag, 0, sizeof tag);
        memcpy(tag, "ID3\x03\x00\x00\x00\x00\x00\x40", 10);   /* 64-byte tag body */
        size_t n = 10;
        const char *frames[3][2] = { { "TIT2", "My Song" }, { "TPE1", "The Artist" }, { "TALB", "An Album" } };
        for (int i = 0; i < 3; i++) {
            size_t len = 1 + strlen(frames[i][1]);
            memcpy(tag + n, frames[i][0], 4); n += 4;
            tag[n++] = 0; tag[n++] = 0; tag[n++] = 0; tag[n++] = (unsigned char)len;
            tag[n++] = 0; tag[n++] = 0;
            tag[n++] = 0;                                 /* ISO-8859-1 */
            memcpy(tag + n, frames[i][1], strlen(frames[i][1])); n += strlen(frames[i][1]);
        }
        /* pad the body to the size the syncsafe header declares */
        unsigned char pad = 74 - (unsigned char)n;
        for (unsigned k = 0; k < pad; k++) tag[n++] = 0;
        FILE *f = fopen(file, "wb");
        if (!f) return 225;
        fwrite(tag, 1, n, f);
        fclose(f);
        char title[64], artist[64], album[64];
        if (!id3_read_tags(file, title, sizeof title, artist, sizeof artist, album, sizeof album))
            return 226;
        if (strcmp(title, "My Song") != 0 || strcmp(artist, "The Artist") != 0 ||
            strcmp(album, "An Album") != 0) return 227;
    }

    /* MPRIS: the host owns org.mpris.MediaPlayer2.vpod and answers the bus. */
    {
        int rc = selftest_mpris();
        if (rc != 0) return rc;
    }

    /* vPod Play: the guest boots silently, the launcher's exit returns the shelf. */
    {
        HostState *h = &g_host;
        char pdrive[700];
        snprintf(pdrive, sizeof pdrive, "%s/play", tmp);
        mkdir_p_simple(pdrive);
        char saved_folder[1024];
        const char *of = getenv("VPOD_FOLDER");
        snprintf(saved_folder, sizeof saved_folder, "%s", of ? of : "");
        setenv("VPOD_FOLDER", pdrive, 1);
        h->folder_path = NULL;
        h->disk_path = NULL;
        resolve_drive(h);
        h->play_mode = 1;
        h->play_running = 1;
        h->game_life = 0;
        h->expose_firmware = 0;
        snprintf(h->play_launch_name, sizeof h->play_launch_name, "Asphalt 4");
        h->has_frame = 1;
        render_shell(h);
        wave1_render("play-boot");
        if (h->canvas[h->screen_rect.y * WIN_W + h->screen_rect.x] == h->panel_argb[0])
            return 240;                  /* silent boot: the guest's frame is not shown */
        h->game_life = 1;
        render_shell(h);
        if (h->canvas[h->screen_rect.y * WIN_W + h->screen_rect.x] != h->panel_argb[0])
            return 241;                  /* the game's window is shown */
        h->game_life = 0;
        h->expose_firmware = 1;
        render_shell(h);
        if (h->canvas[h->screen_rect.y * WIN_W + h->screen_rect.x] != h->panel_argb[0])
            return 242;                  /* Expose full firmware shows the boot screens */
        h->expose_firmware = 0;
        /* the launcher's "exit" note sends the host back to the shelf */
        play_seed_usb_debug(h);
        char sp[900];
        snprintf(sp, sizeof sp, "%s/Reprise/Data/Extensions/usb-debug/.settings/0003", pdrive);
        unsigned char dbg[6] = { 0 };
        FILE *sf = fopen(sp, "rb");
        if (!sf) return 243;
        size_t sn = fread(dbg, 1, sizeof dbg, sf);
        fclose(sf);
        if (sn != 6 || dbg[0] != 1 || dbg[1] != 4 || dbg[2] != 1) return 244;
        snprintf(sp, sizeof sp, "%s/Reprise/Data/Extensions/play-launcher/status", pdrive);
        char sdir[760];
        snprintf(sdir, sizeof sdir, "%s/Reprise/Data/Extensions/play-launcher", pdrive);
        mkdir_p_simple(sdir);
        write_file_atomic(sp, "v7 exit");
        h->play_seen_status[0] = 0;
        h->self_test = 0;                 /* play_poll_status is a window-path poll */
        play_poll_status(h, 1000);
        h->self_test = 1;
        if (h->play_running) return 245;
        if (strcmp(h->play_status, "GAME CLOSED - BACK TO THE SHELF") != 0) return 246;
        h->play_mode = 0;
        h->play_running = 0;
        if (saved_folder[0]) setenv("VPOD_FOLDER", saved_folder, 1);
        else unsetenv("VPOD_FOLDER");
        h->folder_path = NULL;
    }

    /* Fork backup guard: backs up .rockbox with backup.json. */
    {
        char fdrive[700], rb[760], cfg[800], broot[760], berr[256] = "";
        snprintf(fdrive, sizeof fdrive, "%s/fork-drive", tmp);
        snprintf(rb, sizeof rb, "%s/.rockbox", fdrive);
        snprintf(cfg, sizeof cfg, "%s/config.cfg", rb);
        snprintf(broot, sizeof broot, "%s/.vpod-store/backups", fdrive);
        mkdir_p_simple(rb);
        if (write_file_atomic(cfg, "theme=dark\n") != 0) return 247;
        if (fork_backup_guard(fdrive, berr, sizeof berr) != 0) return 248;
        DIR *bd = opendir(broot);
        if (!bd) return 249;
        int found_json = 0;
        struct dirent *de;
        while ((de = readdir(bd)) != NULL) {
            if (de->d_name[0] == '.') continue;
            char jpath[1024];
            snprintf(jpath, sizeof jpath, "%s/%s/backup.json", broot, de->d_name);
            if (access(jpath, F_OK) == 0) { found_json = 1; break; }
        }
        closedir(bd);
        if (!found_json) return 250;
    }

    snprintf(path, sizeof path, "rm -rf %s", tmp);
    if (system(path) != 0) { /* best effort */ }
    return 0;
}

static int run_self_test(void) {
    /* The self-test drives the settings toggles, so it keeps its own settings
     * file: a previous run's saved values must not decide this one, and the
     * person's real vPod settings must not be touched by a test. */
    {
        static char self_settings[] = "/tmp/vpod-host-selftest-settings.conf";
        unlink(self_settings);
        setenv("VPOD_SETTINGS_FILE", self_settings, 1);
    }
    init_state(&g_host);
    g_host.self_test = 1;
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

    /* Toolbar (macOS order): HOLD left, system pill, "+" Get More, volume, battery, settings, close. */
    g_host.system = SYS_REPRISE;
    g_host.store_build = 0;
    g_host.dev_unlocked = 0;
    g_host.accurate_mode = 0;
    g_host.trackpad_wheel_active = 0;
    g_host.mouse_lock_active = 0;
    g_host.action_delay_us = 0;
    layout_toolbar(&g_host);
    if (!(g_host.btn_hold.x < g_host.btn_sys.x && g_host.btn_sys.x + g_host.btn_sys.w <= g_host.btn_plus.x &&
          g_host.btn_plus.x + g_host.btn_plus.w <= g_host.btn_mute.x &&
          g_host.btn_mute.x + g_host.btn_mute.w <= g_host.vol_track.x + 1 &&
          g_host.vol_track.x + g_host.vol_track.w <= g_host.btn_battery.x &&
          g_host.btn_battery.x + g_host.btn_battery.w <= g_host.btn_settings.x &&
          g_host.btn_settings.x + g_host.btn_settings.w <= g_host.btn_close.x &&
          g_host.btn_close.x + g_host.btn_close.w <= g_host.toolbar_rect.x + g_host.toolbar_rect.w)) return 59;
    if (g_host.btn_plus.w <= 0) return 60;
    /* "+" Get More is shown only for the iPod Classic (RepriseOS) guest on
     * non-Store builds (or unlocked Store). */
    g_host.system = SYS_ROCKBOX;
    layout_toolbar(&g_host);
    if (g_host.btn_plus.w != 0) return 61;
    g_host.system = SYS_REPRISE;
    g_host.store_build = 1;
    layout_toolbar(&g_host);
    if (g_host.btn_plus.w != 0) return 62;
    g_host.dev_unlocked = 1;
    layout_toolbar(&g_host);
    if (g_host.btn_plus.w <= 0) return 63;
    g_host.store_build = 0;
    g_host.dev_unlocked = 0;
    layout_toolbar(&g_host);
    /* Accurate mode folds into the system pill like macOS: "iPod Classic · Acc". */
    {
        char lbl[48];
        g_host.accurate_mode = 1;
        layout_toolbar(&g_host);
        toolbar_sys_label(&g_host, lbl, sizeof lbl);
        if (strcmp(lbl, "iPod Classic · Acc") != 0) return 64;
        if (g_host.btn_sys.x + g_host.btn_sys.w > g_host.btn_mute.x) return 65;
        if (g_host.sys_scale != 1) return 121; /* long label steps down, no clipping */
        g_host.accurate_mode = 0;
        layout_toolbar(&g_host);
        toolbar_sys_label(&g_host, lbl, sizeof lbl);
        if (strcmp(lbl, "iPod Classic") != 0) return 103;
        if (g_host.sys_scale != 2) return 122;
    }
    /* Firmware-name pill: 3 px drag moves the window, a click still selects. */
    {
        int saved_store = g_host.store_build;
        g_host.system = SYS_REPRISE;
        g_host.store_build = 0;
        g_host.dev_unlocked = 0;
        g_host.accurate_mode = 0;
        g_host.sys_press = 0;
        g_host.dragging_window = 0;
        layout_toolbar(&g_host);
        int cx = g_host.btn_sys.x + g_host.btn_sys.w / 2;
        int cy = g_host.btn_sys.y + g_host.btn_sys.h / 2;
        host_pointer_down(&g_host, cx, cy, 0);
        if (!g_host.sys_press || g_host.system != SYS_REPRISE || g_host.dragging_window) return 131;
        host_pointer_move(&g_host, cx + 2, cy);
        if (!g_host.sys_press || g_host.dragging_window) return 132;
        host_pointer_up(&g_host, cx + 2, cy);
        if (g_host.sys_press || g_host.dragging_window || g_host.system == SYS_REPRISE) return 133;
        VpodSystem held = g_host.system;
        host_pointer_down(&g_host, cx, cy, 0);
        host_pointer_move(&g_host, cx + 3, cy);
        if (g_host.sys_press || !g_host.dragging_window || g_host.system != held) return 134;
        host_pointer_move(&g_host, cx + 30, cy + 12);
        if (!g_host.dragging_window || g_host.system != held) return 135;
        host_pointer_up(&g_host, cx + 30, cy + 12);
        if (g_host.dragging_window || g_host.system != held) return 136;
        host_pointer_down(&g_host, cx, cy, 0);
        host_pointer_move(&g_host, cx + 1, cy + 1);
        host_pointer_up(&g_host, g_host.btn_close.x, g_host.btn_close.y);
        if (g_host.system != held || g_host.sys_press) return 137;
        /* Held pill draws brighter than the idle pill. */
        g_host.system = SYS_REPRISE;
        layout_toolbar(&g_host);
        g_host.sys_press = 0;
        render_shell(&g_host);
        uint32_t idle_px = g_host.canvas[(g_host.btn_sys.y + 15) * WIN_W + g_host.btn_sys.x + 4];
        g_host.sys_press = 1;
        render_shell(&g_host);
        uint32_t press_px = g_host.canvas[(g_host.btn_sys.y + 15) * WIN_W + g_host.btn_sys.x + 4];
        g_host.sys_press = 0;
        if (idle_px == press_px) return 138;
        g_host.store_build = saved_store;
        g_host.system = g_host.store_build ? SYS_ROCKBOX : SYS_REPRISE;
        g_host.dragging_window = 0;
        layout_toolbar(&g_host);
    }
    /* Battery pill reflects the host reading and the passthrough toggle. */
    {
        char blbl[16];
        g_host.battery_passthrough = 1;
        g_host.batt_present = 1; g_host.batt_percent = 63; g_host.batt_charging = 1;
        battery_pill_label(&g_host, blbl, sizeof blbl);
        if (strcmp(blbl, "63%") != 0) return 66;
        g_host.batt_present = 0;
        battery_pill_label(&g_host, blbl, sizeof blbl);
        if (strcmp(blbl, "AC") != 0) return 67;
        g_host.battery_passthrough = 0;
        battery_pill_label(&g_host, blbl, sizeof blbl);
        if (strcmp(blbl, "OFF") != 0) return 68;
        g_host.battery_passthrough = 1;
        g_host.batt_present = 1; g_host.batt_percent = 80;
    }
    /* Toolbar volume slider and mute: pointer clicks set the host volume and persist. */
    {
        char sp[1024];
        snprintf(sp, sizeof sp, "/tmp/vpod-host-selftest-settings-%ld.conf", (long)getpid());
        unlink(sp);
        snprintf(g_host.settings_path, sizeof g_host.settings_path, "%s", sp);
        g_host.host_volume_pct = 100; g_host.host_muted = 0;
        host_pointer_down(&g_host, g_host.vol_track.x + g_host.vol_track.w - 1, g_host.vol_track.y + 2, 0);
        host_pointer_up(&g_host, g_host.vol_track.x + g_host.vol_track.w - 1, g_host.vol_track.y + 2);
        if (g_host.host_volume_pct != 100) return 69;
        host_pointer_down(&g_host, g_host.vol_track.x, g_host.vol_track.y + 2, 0);
        host_pointer_up(&g_host, g_host.vol_track.x, g_host.vol_track.y + 2);
        if (g_host.host_volume_pct != 0) return 70;
        host_pointer_down(&g_host, g_host.vol_track.x + g_host.vol_track.w / 2, g_host.vol_track.y + 2, 0);
        host_pointer_up(&g_host, g_host.vol_track.x + g_host.vol_track.w / 2, g_host.vol_track.y + 2);
        if (g_host.host_volume_pct < 40 || g_host.host_volume_pct > 60) return 71;
        if (settings_get_int(sp, "host_volume", -1) != g_host.host_volume_pct) return 72;
        host_pointer_down(&g_host, g_host.btn_mute.x + 4, g_host.btn_mute.y + 10, 0);
        if (!g_host.host_muted) return 73;
        host_pointer_down(&g_host, g_host.btn_mute.x + 4, g_host.btn_mute.y + 10, 0);
        if (g_host.host_muted) return 74;
        host_pointer_down(&g_host, g_host.btn_mute.x + 4, g_host.btn_mute.y + 10, 0);
        host_pointer_down(&g_host, g_host.vol_track.x + g_host.vol_track.w - 1, g_host.vol_track.y + 2, 0);
        if (g_host.host_muted || g_host.host_volume_pct != 100) return 75;
        host_pointer_up(&g_host, g_host.vol_track.x + g_host.vol_track.w - 1, g_host.vol_track.y + 2);
        unlink(sp);
        g_host.settings_path[0] = '\0';
    }
    /* Settings/sliders button opens the Quick Menu; trackpad and mouse-lock rows toggle and persist. */
    {
        char sp[1024];
        snprintf(sp, sizeof sp, "/tmp/vpod-host-selftest-settings-%ld.conf", (long)getpid());
        unlink(sp);
        snprintf(g_host.settings_path, sizeof g_host.settings_path, "%s", sp);
        g_host.quick_menu_open = 0;
        host_pointer_down(&g_host, g_host.btn_settings.x + 4, g_host.btn_settings.y + 8, 0);
        if (!g_host.quick_menu_open) return 76;
        g_host.quick_menu_open = 0;
        g_host.trackpad_wheel_enabled = 1;
        g_host.mouse_lock_enabled = 0;
        if (quick_menu_activate(&g_host, 4, 0) != 0 || g_host.trackpad_wheel_enabled != 0) return 77;
        if (settings_get_bool(sp, "trackpad_wheel", 1) != 0) return 78;
        if (quick_menu_activate(&g_host, 5, 0) != 0 || g_host.mouse_lock_enabled != 1) return 79;
        if (settings_get_bool(sp, "mouse_lock", 0) != 1) return 80;
        g_host.trackpad_wheel_enabled = 1;
        g_host.mouse_lock_enabled = 0;
        unlink(sp);
        g_host.settings_path[0] = '\0';
    }
    /* Touch screen / pointer path: tap selects, tap on a sector presses it, body circles drive the wheel. */
    {
        g_host.key_log_len = 0;
        host_pointer_down(&g_host, g_host.wheel_cx, g_host.wheel_cy, 1);
        host_pointer_up(&g_host, g_host.wheel_cx, g_host.wheel_cy);
        if (g_host.key_log_len != 2 || g_host.key_log[0] != '\n' || g_host.key_log[1] != 0) return 104;
        g_host.key_log_len = 0;
        host_pointer_down(&g_host, g_host.wheel_cx, g_host.wheel_cy - 90, 1);
        host_pointer_up(&g_host, g_host.wheel_cx, g_host.wheel_cy - 90);
        if (g_host.key_log_len != 2 || g_host.key_log[0] != 'M' || g_host.key_log[1] != 'm') return 105;
        g_host.key_log_len = 0;
        host_pointer_down(&g_host, g_host.wheel_cx + 180, g_host.wheel_cy, 1);
        host_pointer_move(&g_host, g_host.wheel_cx, g_host.wheel_cy + 180);
        host_pointer_up(&g_host, g_host.wheel_cx, g_host.wheel_cy + 180);
        if (strncmp(g_host.key_log, "@1e@3c&", 7) != 0) return 106;
    }
    /* "+" Get More overlay: catalog groups -> items, ask -> install -> restart. */
    {
        char tool[256], logp[256], cmd[600];
        snprintf(tool, sizeof tool, "/tmp/vpod-host-selftest-catalog-%ld.sh", (long)getpid());
        snprintf(logp, sizeof logp, "/tmp/vpod-host-selftest-catalog-%ld.log", (long)getpid());
        unlink(logp);
        FILE *f = fopen(tool, "w");
        if (!f) return 81;
        fprintf(f, "#!/bin/sh\n"
                   "log=\"%s\"\n"
                   "case \"$1\" in\n"
                   "  --list) printf 'clickwheel\\t22020\\tAsphalt 4\\t1.0\\t100\\tinstalled\\n"
                   "game\\tdemo\\tDemo Game\\t1.2\\t200\\t-\\n"
                   "app\\tcalc\\tCalc\\t1.0\\t300\\t-\\n"
                   "extension\\tequalizer\\tEqualizer\\t0.2.1\\t400\\tupdate\\n"
                   "extension\\twifi\\tWi-Fi\\t1.0\\t500\\t-\\n'; exit 0 ;;\n"
                   "  --stage) echo \"stage $2 $3\" >> \"$log\"; exit 0 ;;\n"
                   "  --remove) echo \"remove $2 $3\" >> \"$log\"; exit 0 ;;\n"
                   "  --apply) echo \"apply\" >> \"$log\"; exit 0 ;;\n"
                   "  --install-file) echo \"install-file $2\" >> \"$log\"; exit 0 ;;\n"
                   "  --inspect-file)\n"
                   "    if [ \"$2\" = \"/tmp/vpod-selftest-local.ipg\" ]; then\n"
                   "      printf 'ok\\tgame\\tdemo\\tLocal Game\\n'; exit 0\n"
                   "    fi\n"
                   "    printf 'error\\tThat game is encrypted. Only unencrypted zip and .ipg bundles can be installed from a file.\\n'\n"
                   "    exit 1 ;;\n"
                   "  --play-list) printf '22020\\tAsphalt 4\\t1.0\\tGameloft\\t2008-12-02\\tRace your car.\\t\\t/tmp\\n'\n"
                   "                 printf 'demo\\tDemo Game\\t1.2\\tTest Dev\\t2008-01-02\\tPuzzle game.\\t\\t/tmp\\n'; exit 0 ;;\n"
                   "  --update-reprise) echo \"update-reprise\" >> \"$log\"; exit 0 ;;\n"
                   "  --refresh-catalog) exit 0 ;;\n"
                   "esac\n"
                   "exit 1\n", logp);
        fclose(f);
        chmod(tool, 0755);
        g_host.catalog_tool = tool;
        g_host.system = SYS_REPRISE;
        g_host.store_build = 0;
        layout_toolbar(&g_host);
        host_pointer_down(&g_host, g_host.btn_plus.x + 5, g_host.btn_plus.y + 8, 0);
        if (!g_host.gm_open) return 82;
        /* The three catalog groups, like the Mac submenus. */
        if (g_host.gm_kind != -1 || g_host.gm_count != 3) return 83;
        struct gm_row row;
        if (!gm_view_row(&g_host, 0, &row) || strcmp(row.name, "Games") != 0) return 84;
        if (!gm_view_row(&g_host, 1, &row) || strcmp(row.name, "Apps") != 0) return 149;
        if (!gm_view_row(&g_host, 2, &row) || strcmp(row.name, "Extensions") != 0) return 150;
        /* Y2-only extensions from the catalog are hidden on this host. */
        if (g_host.gm_all_count != 4) return 86;
        for (int i = 0; i < g_host.gm_all_count; i++)
            if (strcmp(g_host.gm_all[i].id, "wifi") == 0) return 131;
        render_shell(&g_host);
        /* Games: ONE combined list of click-wheel archive rows and RepriseOS
         * homebrew rows sorted by name, then Install from File... */
        get_more_activate(&g_host, 0);
        if (g_host.gm_kind != 0 || g_host.gm_count != 3) return 85;
        if (!gm_view_row(&g_host, 0, &row) || strcmp(row.id, "22020") != 0 ||
            strcmp(row.kind, "clickwheel") != 0) return 132;
        if (!gm_view_row(&g_host, 1, &row) || strcmp(row.id, "demo") != 0 ||
            strcmp(row.kind, "game") != 0) return 148;
        if (!gm_view_row(&g_host, 2, &row) || strcmp(row.name, "Install from File...") != 0) return 133;
        /* Choosing an item asks first: nothing is downloaded until Enter. */
        get_more_activate(&g_host, 1);
        if (!g_host.gm_confirm || !strstr(g_host.gm_status, "Demo Game INSTALL? ENTER: INSTALL & RESTART")) return 109;
        if (read_small_text(logp, cmd, sizeof cmd) > 0 && strstr(cmd, "stage")) return 134;
        get_more_commit(&g_host);
        if (read_small_text(logp, cmd, sizeof cmd) <= 0 ||
            !strstr(cmd, "stage game demo") || !strstr(cmd, "apply")) return 110;
        if (!strstr(g_host.gm_status, "Demo Game INSTALL - VPOD RESTARTED")) return 111;
        if (g_host.gm_confirm) return 112;
        /* Esc on the ask cancels without touching the tool. */
        unlink(logp);
        get_more_activate(&g_host, 0);
        if (!g_host.gm_confirm) return 135;
        get_more_cancel(&g_host);
        if (g_host.gm_confirm || g_host.gm_status[0] || g_host.gm_kind != 0) return 136;
        /* Extensions: an item with a newer package asks UPDATE, then installs. */
        get_more_back(&g_host);
        get_more_activate(&g_host, 2);
        if (g_host.gm_kind != 2 || g_host.gm_count != 1) return 137;
        get_more_activate(&g_host, 0);
        if (!strstr(g_host.gm_status, "Equalizer UPDATE? ENTER: UPDATE & RESTART")) return 113;
        get_more_commit(&g_host);
        if (read_small_text(logp, cmd, sizeof cmd) <= 0 ||
            !strstr(cmd, "stage extension equalizer") || !strstr(cmd, "apply")) return 138;
        if (!strstr(g_host.gm_status, "Equalizer UPDATE - VPOD RESTARTED")) return 139;
        /* Installed items ask REMOVE. */
        snprintf(g_host.gm_all[3].state, sizeof g_host.gm_all[3].state, "installed");
        get_more_activate(&g_host, 0);
        if (!strstr(g_host.gm_status, "Equalizer REMOVE? ENTER: REMOVE & RESTART")) return 140;
        get_more_commit(&g_host);
        if (read_small_text(logp, cmd, sizeof cmd) <= 0 ||
            !strstr(cmd, "remove extension equalizer") || !strstr(cmd, "apply")) return 141;
        if (!strstr(g_host.gm_status, "Equalizer REMOVE - VPOD RESTARTED")) return 142;
        /* Games > Install from File...: check the file, ask, then stage it. */
        unlink(logp);
        get_more_check_file(&g_host, "/tmp/vpod-selftest-local.ipg");
        if (!g_host.gm_confirm || !strstr(g_host.gm_status, "Local Game INSTALL?")) return 143;
        get_more_commit(&g_host);
        if (read_small_text(logp, cmd, sizeof cmd) <= 0 ||
            !strstr(cmd, "install-file /tmp/vpod-selftest-local.ipg") || !strstr(cmd, "apply")) return 144;
        if (!strstr(g_host.gm_status, "Local Game INSTALL - VPOD RESTARTED")) return 145;
        /* An encrypted bundle is refused with its reason, nothing staged. */
        unlink(logp);
        get_more_check_file(&g_host, "/tmp/vpod-selftest-enc.ipg");
        if (g_host.gm_confirm || !strstr(g_host.gm_status, "encrypted")) return 146;
        /* A fresh open clears the status and starts at the groups. */
        get_more_open(&g_host);
        if (g_host.gm_kind != -1 || g_host.gm_status[0] || g_host.gm_confirm) return 147;
        host_pointer_down(&g_host, 0, 0, 0);
        if (g_host.gm_open) return 107;
        /* "+" is inert for firmware that does not support Get More. */
        g_host.system = SYS_ROCKBOX;
        get_more_open(&g_host);
        if (g_host.gm_open) return 108;
        g_host.system = SYS_REPRISE;
        /* vPod Play shelf: metadata rows, navigation, launch request and launcher copy. */
        {
            char pdrive[] = "/tmp/vpod-host-selftest-play-XXXXXX";
            if (!mkdtemp(pdrive)) return 150;
            const char *oldf = getenv("VPOD_FOLDER");
            char savef[512] = "";
            if (oldf) snprintf(savef, sizeof savef, "%s", oldf);
            setenv("VPOD_FOLDER", pdrive, 1);
            g_host.folder_path = NULL;
            g_host.disk_path = NULL;
            g_host.play_mode = 1;
            g_host.play_running = 0;
            g_host.play_sel = 0;
            play_load_games(&g_host);
            if (g_host.play_count != 2) return 151;
            if (strcmp(g_host.play_games[0].name, "Asphalt 4") != 0) return 152;
            if (strcmp(g_host.play_games[0].publisher, "Gameloft") != 0) return 153;
            /* 2 games, then Add More and the Expose full firmware tile */
            if (play_total(&g_host) != 4) return 154;
            play_move(&g_host, -1);
            if (g_host.play_sel != 3) return 155;
            play_move(&g_host, 1);
            if (g_host.play_sel != 0) return 156;
            char rvx[600], req[700], dst[700];
            snprintf(rvx, sizeof rvx, "%s/fake-launcher.rvx", pdrive);
            write_file_atomic(rvx, "RVX-launcher\n");
            setenv("VPOD_PLAY_RVX", rvx, 1);
            play_activate(&g_host);
            if (!g_host.play_running) return 157;
            snprintf(req, sizeof req, "%s/Reprise/Data/Extensions/play-launcher/request", pdrive);
            snprintf(dst, sizeof dst, "%s/Reprise/Extensions/play-launcher.rvx", pdrive);
            if (read_small_text(req, cmd, sizeof cmd) <= 0 || !strstr(cmd, "22020")) return 158;
            if (access(dst, R_OK) != 0) return 159;
            g_host.play_running = 0;
            g_host.play_sel = g_host.play_count;
            play_activate(&g_host);
            if (!g_host.gm_open) return 160;
            get_more_back(&g_host);
            render_shell(&g_host);
            if (g_host.canvas[g_host.screen_rect.y * WIN_W + g_host.screen_rect.x] == g_host.panel_argb[0]) return 161;
            unsetenv("VPOD_PLAY_RVX");
            if (savef[0]) setenv("VPOD_FOLDER", savef, 1);
            else unsetenv("VPOD_FOLDER");
            g_host.play_mode = 0;
            g_host.play_running = 0;
            play_clear_icons(&g_host);
            g_host.play_count = 0;
            g_host.folder_path = NULL;
            snprintf(cmd, sizeof cmd, "rm -rf %s", pdrive);
            int cleanup_rc = system(cmd);
            (void)cleanup_rc;
        }
        unlink(tool);
        unlink(logp);
        g_host.catalog_tool = "vpod-install-ctl";
    }
    /* Trackpad virtual wheel: 96 counts/turn mapped to the 0..119 wire positions, sectors, taps. */
    {
        VirtualWheel w;
        InputAction acts[32];
        int n;
        for (int r = 0; r < 96; r++) {
            int wire = wire_pos_from_raw96(r);
            if (wire < 0 || wire >= 120) return 87;
            if ((wire * 96) / 120 != r) return 88;
        }
        if (wire_pos_from_raw96(0) != 0 || wire_pos_from_raw96(24) != 30 ||
            wire_pos_from_raw96(48) != 60 || wire_pos_from_raw96(72) != 90) return 89;
        double qx, qy; int oc, sec;
        trackpad_map(0.5, 0.5, 1.6, &qx, &qy, &oc, &sec);
        if (!oc || sec != 0) return 90;
        trackpad_map(0.5, 0.2, 1.6, &qx, &qy, &oc, &sec); if (oc || sec != 1) return 91;
        trackpad_map(0.8, 0.5, 1.6, &qx, &qy, &oc, &sec); if (oc || sec != 2) return 92;
        trackpad_map(0.5, 0.8, 1.6, &qx, &qy, &oc, &sec); if (oc || sec != 3) return 93;
        trackpad_map(0.2, 0.5, 1.6, &qx, &qy, &oc, &sec); if (oc || sec != 4) return 94;
        /* Right edge -> bottom edge clockwise: 90 deg = 24 counts, wire 30 -> 60, lift. */
        g_host.key_log_len = 0;
        n = trackpad_contact_down(&w, 0.8, 0.5, 1.6, acts); apply_actions(&g_host, acts, n);
        n = trackpad_contact_move(&w, 0.5, 0.8, 1.6, acts); apply_actions(&g_host, acts, n);
        n = trackpad_contact_up(&w, acts); apply_actions(&g_host, acts, n);
        if (strncmp(g_host.key_log, "@1e", 3) != 0) return 95;
        if (!strstr(g_host.key_log, "@3c") || g_host.key_log[g_host.key_log_len - 1] != '&') return 96;
        /* Tap on the virtual centre selects; tap on the top sector presses Menu. */
        g_host.key_log_len = 0;
        n = trackpad_contact_down(&w, 0.5, 0.5, 1.6, acts); apply_actions(&g_host, acts, n);
        n = trackpad_contact_up(&w, acts); apply_actions(&g_host, acts, n);
        if (g_host.key_log_len != 2 || g_host.key_log[0] != '\n' || g_host.key_log[1] != 0) return 97;
        g_host.key_log_len = 0;
        n = trackpad_contact_down(&w, 0.5, 0.2, 1.6, acts); apply_actions(&g_host, acts, n);
        n = trackpad_contact_up(&w, acts); apply_actions(&g_host, acts, n);
        if (strncmp(g_host.key_log, "@00&Mm", 6) != 0) return 98;
        /* Mouse lock: relative motion moves a virtual finger around the virtual wheel. */
        g_host.key_log_len = 0;
        vwheel_relative_begin(&w);
        n = vwheel_relative_move(&w, 60, 0, acts); apply_actions(&g_host, acts, n);
        n = vwheel_relative_move(&w, -60, 60, acts); apply_actions(&g_host, acts, n);
        if (strncmp(g_host.key_log, "@1e", 3) != 0) return 99;
        if (!strstr(g_host.key_log, "@3c")) return 100;
        vwheel_press(&w);
        g_host.key_log_len = 0;
        n = vwheel_release(&w, acts); apply_actions(&g_host, acts, n);
        if (strncmp(g_host.key_log, "&Pp", 3) != 0) return 101;
    }
    /* Optional visual evidence: VPOD_SELFTEST_RENDER=<prefix> writes PPM frames. */
    {
        const char *prefix = getenv("VPOD_SELFTEST_RENDER");
        if (prefix && *prefix) {
            int saved_store = g_host.store_build;
            char path[512];
            g_host.system = SYS_REPRISE; g_host.store_build = 0; g_host.dev_unlocked = 0;
            g_host.accurate_mode = 0; g_host.hold_on = 0;
            g_host.battery_passthrough = 1; g_host.batt_present = 1;
            g_host.batt_percent = 80; g_host.batt_charging = 1;
            g_host.host_volume_pct = 70; g_host.host_muted = 0;
            g_host.gm_open = 0; g_host.quick_menu_open = 0;
            g_host.trackpad_wheel_active = 0; g_host.mouse_lock_active = 0;
            render_shell(&g_host);
            snprintf(path, sizeof path, "%s-toolbar.ppm", prefix);
            write_ppm(path, g_host.canvas);
            g_host.sys_press = 1;
            render_shell(&g_host);
            snprintf(path, sizeof path, "%s-toolbar-pressed.ppm", prefix);
            write_ppm(path, g_host.canvas);
            g_host.sys_press = 0;
            g_host.accurate_mode = 1;
            render_shell(&g_host);
            snprintf(path, sizeof path, "%s-accurate.ppm", prefix);
            write_ppm(path, g_host.canvas);
            g_host.accurate_mode = 0;
            g_host.quick_menu_open = 1; g_host.quick_menu_sel = 4;
            render_shell(&g_host);
            snprintf(path, sizeof path, "%s-quickmenu.ppm", prefix);
            write_ppm(path, g_host.canvas);
            /* Storage row: label matches the chosen location; cycling lands
             * back on the app-owned default in a headless run. */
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
     * row swaps the body and persists. The earlier blocks cleared the settings
     * path, so this check takes its own file like they do. */
    {
        char lbl[64], body[1200], sp2[1024];
        snprintf(sp2, sizeof sp2, "/tmp/vpod-host-selftest-reprise-%ld.conf", (long)getpid());
        unlink(sp2);
        snprintf(g_host.settings_path, sizeof g_host.settings_path, "%s", sp2);
        g_host.system = SYS_REPRISE;
        g_host.repriseos = 1;
        /* locked Store build: no RepriseOS toggle; unlocked: one row more */
        if (g_host.store_build && !g_host.dev_unlocked &&
            quick_menu_count(&g_host) != 14) return 123;
        g_host.dev_unlocked = 1;
        if (quick_menu_count(&g_host) != 14) return 124;
        quick_menu_label(&g_host, calendar_row_index(&g_host), lbl, sizeof lbl);
        if (strcmp(lbl, "CALENDAR: IMPORT") != 0) return 133;
        /* Regular vPod has no Play row; the vPod Play variety shows its own. */
        quick_menu_label(&g_host, play_row_index(&g_host), lbl, sizeof lbl);
        if (strcmp(lbl, "PLAY: OFF") == 0) return 148;
        g_host.play_mode = 1;
        if (quick_menu_count(&g_host) != 15) return 151;
        quick_menu_label(&g_host, play_row_index(&g_host), lbl, sizeof lbl);
        if (strncmp(lbl, "PLAY: ", 6) != 0) return 152;
        g_host.play_mode = 0;
        if (!g_host.store_build) {
            quick_menu_label(&g_host, update_row_index(&g_host), lbl, sizeof lbl);
            if (strcmp(lbl, "UPDATE: REPRISEO") != 0) return 149;
        }
        quick_menu_label(&g_host, quick_menu_count(&g_host) - 2, lbl, sizeof lbl);
        if (strcmp(lbl, "REPRISEOS: ON") != 0) return 125;
        if (quick_menu_activate(&g_host, quick_menu_count(&g_host) - 2, 0) != 0 ||
            g_host.repriseos != 0 ||
            settings_get_bool(g_host.settings_path, "repriseos", 1) != 0) return 126;
        quick_menu_label(&g_host, quick_menu_count(&g_host) - 2, lbl, sizeof lbl);
        if (strcmp(lbl, "REPRISEOS: OFF") != 0) return 127;
        resolve_body(&g_host, body, sizeof body);
        if (!strstr(body, "osos.bin")) return 128;
        /* The selector never offers the stock firmware as its own row. */
        g_host.system = SYS_OSOS;
        cycle_system(&g_host);
        if (g_host.system == SYS_OSOS) return 129;
        g_host.system = SYS_REPRISE;
        g_host.repriseos = 1;
        resolve_body(&g_host, body, sizeof body);
        if (!strstr(body, "reprise.bin")) return 130;
        unlink(sp2);
        snprintf(g_host.settings_path, sizeof g_host.settings_path, "%s",
                 getenv("VPOD_SETTINGS_FILE") ? getenv("VPOD_SETTINGS_FILE") : "");
    }
            g_host.quick_menu_open = 0;
            memset(&g_host.gm_all[0], 0, sizeof g_host.gm_all[0]);
            g_host.gm_all_count = 1;
            snprintf(g_host.gm_all[0].kind, sizeof g_host.gm_all[0].kind, "clickwheel");
            snprintf(g_host.gm_all[0].id, sizeof g_host.gm_all[0].id, "22020");
            snprintf(g_host.gm_all[0].name, sizeof g_host.gm_all[0].name, "Asphalt 4: Elite Racing");
            snprintf(g_host.gm_all[0].version, sizeof g_host.gm_all[0].version, "1.0");
            snprintf(g_host.gm_all[0].state, sizeof g_host.gm_all[0].state, "installed");
            g_host.gm_kind = -1;
            g_host.gm_sel = 0;
            g_host.gm_top = 0;
            g_host.gm_confirm = 0;
            g_host.gm_status[0] = '\0';
            gm_refresh(&g_host);
            g_host.gm_open = 1;
            render_shell(&g_host);
            snprintf(path, sizeof path, "%s-getmore.ppm", prefix);
            write_ppm(path, g_host.canvas);
            /* One group's items, then the after-install notice. */
            get_more_enter_kind(&g_host, 0);
            render_shell(&g_host);
            snprintf(path, sizeof path, "%s-getmore-items.ppm", prefix);
            write_ppm(path, g_host.canvas);
            snprintf(g_host.gm_status, sizeof g_host.gm_status,
                     "Asphalt 4: Elite Racing INSTALL - VPOD RESTARTED");
            render_shell(&g_host);
            snprintf(path, sizeof path, "%s-getmore-notice.ppm", prefix);
            write_ppm(path, g_host.canvas);
            g_host.gm_status[0] = '\0';
            g_host.gm_open = 0;
            g_host.store_build = saved_store;
            render_shell(&g_host);
        }
    }

    /* Window materials follow the desktop theme: kdeglobals window/button/
     * selection colors override the neutral palette, no hardcoded paint. */
    {
        char home_backup[512];
        const char *home = getenv("HOME");
        snprintf(home_backup, sizeof home_backup, "%s", home ? home : "");
        char tmpdir[] = "/tmp/vpod-theme-selftest.XXXXXX";
        if (!mkdtemp(tmpdir)) return 114;
        char kpath[600];
        snprintf(kpath, sizeof kpath, "%s/.config", tmpdir);
        mkdir(kpath, 0755);
        snprintf(kpath, sizeof kpath, "%s/.config/kdeglobals", tmpdir);
        FILE *kf = fopen(kpath, "w");
        if (!kf) { rmdir(tmpdir); return 115; }
        /* A Windows-95-flavored scheme: gray window, black text, navy selection. */
        fprintf(kf,
                "[General]\nColorScheme=Boring\n"
                "[Colors:Window]\nBackgroundNormal=192,192,192\nForegroundNormal=0,0,0\n"
                "[Colors:Button]\nBackgroundNormal=200,200,200\n"
                "[Colors:Selection]\nBackgroundNormal=0,0,128\n");
        fclose(kf);
        setenv("HOME", tmpdir, 1);
        theme_read_desktop();
        Palette themed, plain;
        palette_set(&plain, 0);
        palette_follow_desktop(&themed);
        if (themed.c[P_BG_TOP] != argb(255, 192, 192, 192)) { unsetenv("HOME"); theme_read_desktop(); return 116; }
        if (themed.c[P_TEXT] != argb(255, 0, 0, 0)) { unsetenv("HOME"); theme_read_desktop(); return 117; }
        if (themed.c[P_ACCENT] != argb(255, 0, 0, 128)) { unsetenv("HOME"); theme_read_desktop(); return 118; }
        /* The wheel ring fills with the theme's own button color. */
        if (themed.c[P_WHEEL_TOP] != argb(255, 200, 200, 200) ||
            themed.c[P_WHEEL_BOT] != argb(255, 200, 200, 200)) { unsetenv("HOME"); theme_read_desktop(); return 123; }
        /* The LCD still paints at the same spot over the themed shell. */
        render_shell(&g_host);
        if (g_host.canvas[g_host.screen_rect.y * WIN_W + g_host.screen_rect.x] !=
            g_host.panel_argb[0]) { unsetenv("HOME"); theme_read_desktop(); return 119; }
        /* The guest frame pixel must be untouched by the theme overlay. */
        if (themed.c[P_BG_TOP] == plain.c[P_BG_TOP]) { unsetenv("HOME"); theme_read_desktop(); return 120; }
        if (home_backup[0]) setenv("HOME", home_backup, 1);
        else unsetenv("HOME");
        theme_read_desktop();
        snprintf(kpath, sizeof kpath, "rm -rf %s", tmpdir);
        int rc = system(kpath);
        (void)rc;
    }

    {
        int wrc = selftest_wave1();
        if (wrc != 0) {
            printf("vpod-host self-test: wave 1 check %d failed\n", wrc);
            return wrc;
        }
        g_host.gaming_extras = 1;
    }

    printf("vpod-host self-test: PASS (shell=%dx%d, system=%s, mode=%s, store=%d, theme=%s, hold=left, wheel=absolute, quickmenu=ok, drive=folder, storage=store-row, battery=passthrough, toolbar=hold+sys+volume+battery+settings+plus, getmore=catalog+restart-notice, trackpad=virtual-wheel, mouse_lock=optin)\n",
           WIN_W, WIN_H, SYS_NAMES[g_host.system],
           g_host.accurate_mode ? "accurate" : "performance",
           g_host.store_build,
           g_host.theme_dark ? "dark" : "light");
    return 0;
}

static void print_usage(void) {
    printf("vpod-host (Linux desktop host)\n"
           "  --self-test             verify shell rasterizer, theme, input and caps\n"
           "  --system NAME           select iPod Classic (reprise, default), rockbox, podbox, rockpod;\n"
           "                          osos means iPod Classic with the stock firmware\n"
           "  --play                  start in the vPod Play game shelf (same as VPOD_PLAY=1)\n"
           "  --mode performance|accurate\n"
           "  --sync SRC MNT          import audio into MNT and rebuild iTunesDB\n"
           "  --import SRC MNT        same as --sync, with the guest stopped\n"
           "  --youtube VERB [ARG]    invoke YouTube Music host bridge\n"
           "  --get-more VERB [ARG]   invoke extension catalog host bridge\n"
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
           "  VPOD_THEME=light|dark   override automatic GTK/Plasma detection\n"
           "  VPOD_STORE_BUILD=1      Rockbox UI Simulator store flavour\n"
           "  VPOD_BATTERY_PASSTHROUGH=0|1  host battery/charging passthrough (default 1)\n"
           "  VPOD_SETTINGS_FILE=PATH settings file (default $XDG_CONFIG_HOME/vpod/settings.conf)\n"
           "  VPOD_HOST_POWER_DIR=DIR power supplies read instead of /sys/class/power_supply\n"
           "  VPOD_PLAY=1              start in the vPod Play shelf\n"
           "  VPOD_PLAY_RVX=PATH      play-launcher.rvx used by Play launches\n");
}

#ifdef VPOD_USE_SDL2
static void refresh_theme(HostState *h, int now_ms) {
    if (now_ms - h->theme_checked_ms < 2000) return;
    h->theme_checked_ms = now_ms;
    if (h->theme_follow) {
        /* The desktop theme colors can change without a light/dark flip;
         * re-read them alongside the mode detection. render_shell rebuilds
         * the palette from the cache on its next pass. */
        theme_read_desktop();
        return;
    }
    int target = detect_desktop_dark();
    if (target != h->theme_target) h->theme_target = target;
}

static void host_set_status(HostState *h, const char *fmt, ...) {
    char msg[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    snprintf(h->gm_status, sizeof h->gm_status, "%s", msg);
    if (h->play_mode && !h->play_running)
        snprintf(h->play_status, sizeof h->play_status, "%s", msg);
    fprintf(stderr, "vpod-host: %s\n", msg);
}

static void handle_drop_file(HostState *h, const char *path) {
    if (!h || !path || !*path) return;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    const char *ext = strrchr(base, '.');
    const char *drive = (h->folder_path && *h->folder_path) ? h->folder_path : h->disk_path;
    char out[4096];
    if (ext && (strcasecmp(ext, ".zip") == 0 || strcasecmp(ext, ".ipg") == 0)) {
        if (gm_tool2(h, "--install-file", path, NULL, out, sizeof out) == 0) {
            if (drive && *drive) {
                if (h->runner_pid > 0) stop_runner(h);
                gm_tool2(h, "--apply", NULL, NULL, out, sizeof out);
                if (h->play_mode && !h->play_running) play_load_games(h);
                else start_runner(h);
            }
            host_set_status(h, "Installed %s.", base);
        } else {
            host_set_status(h, "Could not install %s.", base);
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
            host_set_status(h, "Imported calendar %s.", base);
        } else {
            if (fi) fclose(fi);
            if (fo) fclose(fo);
            host_set_status(h, "Could not import %s.", base);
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
            host_set_status(h, "Imported RepriseOS firmware.");
        } else {
            if (fi) fclose(fi);
            if (fo) fclose(fo);
            host_set_status(h, "Could not import reprise.bin.");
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
        if (down) { h->quick_menu_open = !h->quick_menu_open; h->gm_open = 0; h->quick_menu_sel = 0; }
        return;
    default: return;
    }
    if (ch) send_key(h, ch);
}

static int run_sdl2_ui(HostState *h) {
#ifdef SDL_HINT_TOUCH_MOUSE_EVENTS
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#endif
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "vpod-host: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_DisableScreenSaver();
    const char *win_title = h->store_build ? "Rockbox UI Simulator" : "vPod";
    SDL_Window *win = SDL_CreateWindow(win_title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       WIN_W, WIN_H, SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, WIN_W, WIN_H);
    SDL_EventState(SDL_SYSWMEVENT, SDL_IGNORE);
    SDL_Cursor *arrow_cursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
    SDL_Cursor *move_cursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZEALL);
    SDL_Cursor *shown_cursor = arrow_cursor;
    h->win = win;
    evdev_open_pads();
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
        evdev_poll_pads(h);
        gx_poll(h, (int)now);
        mpris_poll(h, (int)now);
        play_poll_status(h, (int)now);
        gm_poll(h);
        if (h->np_dirty) { np_resolve(h); mpris_publish(h); }
        {
            static uint32_t last_power_ms;
            if (now - last_power_ms >= 1000u) {
                last_power_ms = now;
                host_power_publish(h);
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
                if (h->gaming_extras) gx_activate(h, GXR_REWIND);
                continue;
            }
            if (ev.type == SDL_KEYDOWN) {
                if (ev.key.repeat) continue; /* one key press = one step */
                if (h->trackpad_wheel_active || h->mouse_lock_active) {
                    /* Any key releases Trackpad Wheel Mode / Mouse Lock. */
                    capture_end(h);
                    continue;
                }
                if (h->gx_open) {
                    switch (ev.key.keysym.sym) {
                    case SDLK_w: case SDLK_UP:
                        h->gx_sel = (h->gx_sel + GXR_COUNT - 1) % GXR_COUNT;
                        break;
                    case SDLK_s: case SDLK_DOWN:
                        h->gx_sel = (h->gx_sel + 1) % GXR_COUNT;
                        break;
                    case SDLK_RETURN: case SDLK_SPACE:
                        gx_activate(h, h->gx_sel);
                        break;
                    case SDLK_ESCAPE: case SDLK_BACKSPACE: case SDLK_F10:
                        h->gx_open = 0;
                        break;
                    case SDLK_q: quit = 1; break;
                    default: break;
                    }
                    continue;
                }
                if (h->gm_open) {
                    switch (ev.key.keysym.sym) {
                    case SDLK_w: case SDLK_UP:
                        if (h->gm_confirm) break;
                        if (h->gm_count > 0) { h->gm_sel = (h->gm_sel + h->gm_count - 1) % h->gm_count; gm_refresh(h); }
                        break;
                    case SDLK_s: case SDLK_DOWN:
                        if (h->gm_confirm) break;
                        if (h->gm_count > 0) { h->gm_sel = (h->gm_sel + 1) % h->gm_count; gm_refresh(h); }
                        break;
                    case SDLK_RETURN: case SDLK_SPACE:
                        if (h->gm_confirm) get_more_commit(h);
                        else get_more_activate(h, h->gm_sel);
                        break;
                    case SDLK_ESCAPE: case SDLK_BACKSPACE: case SDLK_F10:
                        if (h->gm_confirm) get_more_cancel(h);
                        else get_more_back(h);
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
                if (h->play_mode && h->play_running && !h->game_life) {
                    if (ev.key.keysym.sym == SDLK_ESCAPE) play_exit_game(h);
                    else if (ev.key.keysym.sym == SDLK_q) quit = 1;
                    continue;
                }
                if (h->play_mode && !h->play_running) {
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
                case SDLK_h:                  toggle_hold(h); break;
                case SDLK_g:
                    if (h->gaming_extras) {
                        h->gx_open = 1;
                        h->gx_sel = 0;
                        gx_read_state(h);
                    }
                    break;
                case SDLK_F10:                h->quick_menu_open = 1; h->quick_menu_sel = 0; break;
                case SDLK_q: quit = 1; break;
                default: break;
                }
            } else if (ev.type == SDL_KEYUP) {
                if (h->quick_menu_open || h->gm_open || h->trackpad_wheel_active || h->mouse_lock_active) continue;
                switch (ev.key.keysym.sym) {
                case SDLK_a: case SDLK_LEFT:  send_key(h, 'b'); break;
                case SDLK_d: case SDLK_RIGHT: send_key(h, 'f'); break;
                case SDLK_RETURN:             send_key(h, 0); break;
                case SDLK_SPACE:              send_key(h, 'p'); break;
                case SDLK_BACKSPACE: case SDLK_ESCAPE: send_key(h, 'm'); break;
                default: break;
                }
            } else if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                capture_end(h);
            } else if (ev.type == SDL_MOUSEWHEEL) {
                if (h->trackpad_wheel_active || h->mouse_lock_active) continue;
                int dir = ev.wheel.y > 0 ? 'q' : (ev.wheel.y < 0 ? 'e' : 0);
                if (!dir && ev.wheel.preciseY != 0.0f)
                    dir = ev.wheel.preciseY > 0 ? 'q' : 'e';
                if (h->quick_menu_open && dir) {
                    int n = quick_menu_count(h);
                    h->quick_menu_sel = (dir == 'q') ? (h->quick_menu_sel + n - 1) % n
                                                     : (h->quick_menu_sel + 1) % n;
                    continue;
                }
                if (h->play_mode && !h->play_running && dir) {
                    play_move(h, dir == 'q' ? -1 : 1);
                    continue;
                }
                if (dir) send_key(h, (unsigned char)dir);
            } else if (ev.type == SDL_FINGERDOWN || ev.type == SDL_FINGERMOTION || ev.type == SDL_FINGERUP) {
                /* Touch screens: circular drags drive the wheel, tap selects. */
                if (h->trackpad_wheel_active || h->mouse_lock_active) continue;
                int fx = (int)lrintf(ev.tfinger.x * (float)WIN_W);
                int fy = (int)lrintf(ev.tfinger.y * (float)WIN_H);
                int fid = (int)ev.tfinger.fingerId;
                if (ev.type == SDL_FINGERDOWN) {
                    if (h->touch_finger < 0) {
                        h->touch_finger = fid;
                        host_pointer_down(h, fx, fy, 1);
                    }
                } else if (ev.type == SDL_FINGERMOTION) {
                    if (fid == h->touch_finger) host_pointer_move(h, fx, fy);
                } else if (fid == h->touch_finger) {
                    host_pointer_up(h, fx, fy);
                    h->touch_finger = -1;
                }
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_RIGHT) {
                if (h->trackpad_wheel_active || h->mouse_lock_active) { capture_end(h); continue; }
                h->quick_menu_open = !h->quick_menu_open;
                h->gm_open = 0;
                h->quick_menu_sel = 0;
                if (h->dragging_wheel && h->wheel_moved) send_key(h, '&');
                h->dragging_wheel = 0; h->wheel_moved = 0; h->show_touch = 0; h->press_sector = 0;
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                if (h->trackpad_wheel_active) continue; /* touchpad contacts/clicks drive the wheel */
                if (h->mouse_lock_active) { vwheel_press(&h->vwheel); continue; }
                host_pointer_down(h, ev.button.x, ev.button.y, take_touchpad_click());
            } else if (ev.type == SDL_MOUSEMOTION) {
                if (h->trackpad_wheel_active) continue;
                if (h->mouse_lock_active) {
                    if (h->capture_skip_motion) { h->capture_skip_motion = 0; continue; }
                    InputAction acts[24];
                    int n = vwheel_relative_move(&h->vwheel, ev.motion.xrel, ev.motion.yrel, acts);
                    apply_actions(h, acts, n);
                    continue;
                }
                host_pointer_move(h, ev.motion.x, ev.motion.y);
                /* The firmware pill is a drag handle: move cursor over it or while dragging. */
                SDL_Cursor *want = (h->sys_press || h->dragging_window ||
                                    in_rect(h->btn_sys, ev.motion.x, ev.motion.y))
                                   ? move_cursor : arrow_cursor;
                if (want && want != shown_cursor) { SDL_SetCursor(want); shown_cursor = want; }
            } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                if (h->trackpad_wheel_active) continue;
                if (h->mouse_lock_active) {
                    InputAction acts[8];
                    int n = vwheel_release(&h->vwheel, acts);
                    apply_actions(h, acts, n);
                    continue;
                }
                host_pointer_up(h, ev.button.x, ev.button.y);
            }
            if (h->want_quit) { quit = 1; break; }
        }

        render_shell(h);
        SDL_UpdateTexture(tex, NULL, h->canvas, WIN_W * (int)sizeof(uint32_t));
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
        SDL_Delay(8);
    }
    capture_end(h);
    if (gpad) { SDL_GameControllerClose(gpad); gpad = NULL; }
    evdev_close_pads();
    h->win = NULL;
    stop_runner(h);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    if (arrow_cursor) SDL_FreeCursor(arrow_cursor);
    if (move_cursor) SDL_FreeCursor(move_cursor);
    SDL_EnableScreenSaver();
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
        } else if (strcmp(argv[i], "--youtube") == 0 && i + 1 < argc) {
            char out[4096];
            int rc = ext_run(g_host.youtube_ctl, argv[i + 1], (i + 2 < argc) ? argv[i + 2] : NULL, out, sizeof out);
            fputs(out, stdout);
            return rc;
        } else if (strcmp(argv[i], "--get-more") == 0 && i + 1 < argc) {
            char out[8192];
            const char *verb = argv[++i];
            const char *a1 = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i] : NULL;
            const char *a2 = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i] : NULL;
            int rc = gm_tool2(&g_host, verb, a1, a2, out, sizeof out);
            fputs(out, stdout);
            /* The runner reads extensions and games at boot: say when that is. */
            if (rc == 0 && strcmp(verb, "--list") != 0)
                fprintf(stderr, "vpod-host: done - the change takes effect when the guest restarts\n");
            return rc;
        } else if (strcmp(argv[i], "--folder") == 0 && i + 1 < argc) {
            setenv("VPOD_FOLDER", argv[++i], 1);
        } else if (strcmp(argv[i], "--play") == 0) {
            g_host.play_mode = 1;
            g_host.play_running = 0;
            if (!g_host.store_build) g_host.system = SYS_REPRISE;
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
    /* The drive watcher may still be stopping the guest and explaining on
     * stderr; let it finish its lines before the headless host exits. */
    while (g_host.drive_watch_active) usleep(50000);
    return 0;
#endif
}
