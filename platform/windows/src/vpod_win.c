/* Native Win32 iPod Classic simulator host on the OS window material.
 *
 * The window is raw system acrylic (DWM system backdrop on Windows 11,
 * SetWindowCompositionAttribute acrylic with the icy-blue recipe tint on
 * Windows 10, solid FallbackColor when transparency is off or Battery Saver
 * is on). The 320x240 guest panel, toolbar pills and wheel input surface
 * draw straight on that material — no painted iPod body.
 *
 * Consumes the shared firmware/runner IPF1/IPE1 frame stream over a Win32 named
 * pipe (\\.\pipe\vpod-frames.fifo or FRAMES_FIFO), sends the shared key-byte
 * protocol to the runner stdin pipe, drives WASAPI PCM audio output, and keeps
 * absent hardware capabilities (FM radio, raw USB gadget) inactive.
 */
#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Shared .vpod-store contract helpers (same header the runner and
 * podium-library include, so every side finds the same names). */
#include "../../../firmware/runner/vpod-store.h"
#include "../../../firmware/poc/vpod-calendar.h"

#include "vpod_battery.h"
#include "vpod_extensions.h"
#include "vpod_forks.h"
#include "vpod_gaming.h"
#include "vpod_input.h"
#include "vpod_install.h"
#include "vpod_media.h"
#include "vpod_play.h"
#include "vpod_smtc.h"
#include "vpod_sync.h"
#include "vpod_wasapi.h"
#include "vpod_win32_shim.h"

/* Artwork decoding for the vPod Play shelf (single-header, no runtime DLL). */
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif
#ifndef DWMSBT_MAINWINDOW
#define DWMSBT_MAINWINDOW 2 /* Mica */
#endif
#ifndef DWMSBT_TRANSIENTWINDOW
#define DWMSBT_TRANSIENTWINDOW 3 /* Acrylic */
#endif
#ifndef DWMSBT_NONE
#define DWMSBT_NONE 1
#endif

/* Owner's window-material recipe (2026-12-30 23:36Z), mapped onto this Win32
 * host: WinUI 3's DesktopAcrylicController (Kind = Thin, TintOpacity ~0.05,
 * LuminosityOpacity ~0.15, icy-blue tint 220,240,255) is not available to a
 * plain GDI host, so the same material comes from DWM: the system acrylic
 * backdrop on Windows 11 22H2+, and SetWindowCompositionAttribute
 * ACCENT_ENABLE_ACRYLICBLURBEHIND with the recipe tint on Windows 10. When
 * Windows transparency is off or Battery Saver is engaged the window falls
 * back to the recipe's solid FallbackColor. The luminosity layer has no
 * Windows 10 equivalent; the recipe documents the gap. */
#ifndef VPOD_ACCENT_DISABLED
#define VPOD_ACCENT_DISABLED 0
#endif
#ifndef VPOD_ACCENT_ACRYLIC
#define VPOD_ACCENT_ACRYLIC 4 /* ACCENT_ENABLE_ACRYLICBLURBEHIND */
#endif
#ifndef WCA_ACCENT_POLICY
#define WCA_ACCENT_POLICY 19
#endif

typedef struct {
    int   AccentState;
    int   AccentFlags;
    UINT  GradientColor;
    int   AnimationId;
} VpodAccentPolicy;

typedef struct {
    DWORD Attribute;
    PVOID Data;
    SIZE_T SizeOfData;
} VpodCompositionAttribData;

/* Icy-blue recipe tint at TintOpacity ~0.05, as an ABGR gradient color. */
#define VPOD_ACRYLIC_TINT ((13u << 24) | (255u << 16) | (240u << 8) | 220u)

#define PANEL_W 320
#define PANEL_H 240
#define FRAME_MAGIC 0x31465049u /* "IPF1" */
#define EVENT_MAGIC 0x31455049u /* "IPE1" */
#define EVENT_VOLUME     2u
#define EVENT_BACKLIGHT  3u
#define EVENT_AUDIO_RATE 5u
#define EVENT_GAME_LIFE  7u
#define EVENT_CLICKER    8u
#define EVENT_TRACK      9u  /* FRAMEOUT_EVENT_TRACK: the guest opened a track */
#define EVENT_PLAYSTATE 10u  /* FRAMEOUT_EVENT_PLAYSTATE: 1 playing, 0 stopped */
#define WM_VPOD_TRACK (WM_APP + 3)
#define WM_VPOD_PLAYSTATE (WM_APP + 4)
#define WM_VPOD_GAME_LIFE (WM_APP + 5)

#ifndef VPOD_STORE_BUILD
#define VPOD_STORE_BUILD 0
#endif

#define WIN_W 456
#define WIN_H 744
#define PI_D  3.14159265358979323846
#define TIMER_POWER 1
#define TIMER_DRIVE 2
#define TIMER_GAMING 3
#define TIMER_INSTALL 4
#define TIMER_MEDIA_RELEASE 5
#define TIMER_GAMEPAD 6
#define WM_VPOD_MEDIA (WM_APP + 1)
#define WM_VPOD_INSTALL_DONE (WM_APP + 2)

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
    HWND           hwnd;
    HANDLE         runner_proc;
    HANDLE         key_wr;
    HANDLE         audio_rd;
    HANDLE         frame_thread;
    HANDLE         audio_thread;
    volatile LONG  running;

    CRITICAL_SECTION fb_lock;
    uint32_t       fb[PANEL_W * PANEL_H]; /* BGRA for StretchDIBits */
    int            has_frame;

    VpodWasapi    *wasapi;
    VpodExtBridge  ext;
    VpodSystem     system;
    int            accurate_mode; /* 0 = Performance (default), 1 = Accurate */
    int            store_build;   /* 1 = Rockbox UI Simulator store flavour */
    int            dev_unlocked;  /* 1 = firmware zip imported via Developer Menu */
    int            hold_on;
    volatile LONG  backlight_level;
    int            backdrop_acrylic;
    int            material_solid; /* 1 = FallbackColor fill (transparency off / Battery Saver / no acrylic) */
    int            material_light; /* last read AppsUseLightTheme */
    int            battery_passthrough; /* 1 = pass host battery/charging (default) */
    int            repriseos;     /* 1 = iPod Classic boots RepriseOS (default), 0 = stock firmware */
    char           settings_path[512];
    char           storage_location[1024]; /* user-chosen store location, "" = app-owned */
    char           storage_note[256];      /* why a chosen location was not used */
    char           drive_watch_path[1024]; /* store drive the guest is using */
    char           drive_watch_pad[8];
    char           power_dir[512];
    char           power_json[512];
    char           power_supply[512];

    /* Layout rects (top-down client coordinates) */
    VpodToolbar    tb;
    RECT           body_rect;
    RECT           screen_rect;
    POINT          wheel_center;
    int            wheel_r;
    int            center_r;

    /* Interaction state (capacitive @xx wheel + anywhere-on-body drag) */
    int            dragging_wheel;
    int            dragging_volume;
    int            wheel_moved;
    int            wheel_down_x;
    int            wheel_down_y;
    int            wheel_down_pos;
    int            wheel_pos;
    int            press_sector;   /* 0 none, 1 menu, 2 next, 3 play, 4 prev, 5 center */
    double         touch_angle;
    int            show_touch;

    /* Toolbar volume/battery and host input modes */
    int            host_volume_pct;        /* 0..100 host output volume (persisted) */
    int            host_muted;
    VpodBatteryReading battery;
    int            battery_valid;
    int            trackpad_wheel_enabled; /* persisted, default 1 */
    int            mouse_lock_enabled;     /* persisted, default 0 */
    int            cap_mode;               /* 0 none, 1 Trackpad Wheel Mode, 2 Mouse Lock */
    int            cap_cursor_hidden;
    POINT          cap_cursor;
    int            capture_skip;
    int            touch_id;               /* active touch screen pointer id, 0 none */
    int            action_delay_ms;
    VpodVirtualWheel vwheel;
    VpodPressDrag  sys_press;  /* firmware-name handle: click or window drag */
    VpodGetMoreRow gm_rows[128];
    int            gm_count;

    /* vPod Play games shelf */
    int            play_mode;       /* 1 = games-centric Play mode is active */
    int            play_running;    /* 1 = a game was launched from the shelf */
    int            play_sel;
    int            play_top;
    int            play_count;
    VpodPlayGame   play_games[VPOD_PLAY_MAX_GAMES];
    uint32_t       play_icon[96 * 72];
    int            play_icon_valid;
    char           play_icon_id[48];
    char           play_launch_name[64];
    char           play_status[128];   /* play-launcher status file text */
    int            play_expose;        /* Expose Full Firmware in Play (default off) */

    /* Gaming Extras (C06-C09, docs/GAMING-EXTRAS.md) */
    int            gaming_extras;      /* persisted switch; ON in Play, off in vPod */
    VpodGamingState gaming;
    int            gaming_valid;
    unsigned       gaming_seq;
    int            gaming_rewind_held;

    /* Now Playing / media keys (C17, docs/MEDIA-INTEGRATION.md) */
    int            media_active;
    int            media_playing;
    int            media_has_track;
    int            media_ready;
    VpodMediaTrack media_track;
    int            pending_release_byte;
    int            nowplaying_refresh;

    /* Sleep suppression (C19) */
    int            sleep_held;
    int            game_life;
    int            clicker_on;
    VpodGamepadState gpad;

    /* Numeric install progress (C12) */
    volatile LONG  install_phase;
    int            install_remove;
    int            install_job;        /* 0 none, 1 change, 2 install file, 3 update all */
    int            install_pct;
    long long      install_bytes_done;
    long long      install_bytes_total;
    int            install_eta_sec;
    char           install_progress_path[700];
    int            install_started_ms;
    volatile LONG  install_result;
    long long      install_total;
    char           install_subject[64];
    char           install_kind[12];
    char           install_id[48];
    char           install_path[700];
    char           install_error[256];
    HANDLE         install_thread;
    int            install_was_running;

    /* Storage onboarding (C20), fork backups and runtime scratch */
    int            onboarded;
    char           runner_tmp[512];
    char           fork_backup_note[128];
} AppState;

static AppState g_app;

static void layout_toolbar(AppState *a);
static void capture_end(AppState *a);
static void show_get_more_at(AppState *a, POINT screen_pt);
static void show_quick_menu_at(AppState *a, POINT screen_pt, int include_quit);
static void play_reload(AppState *a);
static void play_enter(AppState *a, int on);
static void play_select(AppState *a, int delta);
static void play_launch_selected(AppState *a);
static void play_launch_selected(AppState *a);
static void play_back_to_shelf(AppState *a);
static void play_add_more(AppState *a);
static void play_key(AppState *a, WPARAM wp);
static int play_pointer_down(AppState *a, int x, int y);
static void paint_play_shelf(AppState *a, HDC hdc);
static void gm_drive_folder(AppState *a, char *out, size_t cap);
static void play_seed_usb_debug(AppState *a, const char *drive);
static void play_poll_status(AppState *a);
static void gm_update_all(AppState *a);
static void choose_storage_location(AppState *a);
static void media_publish(AppState *a);
static void sleep_suppress(AppState *a, int on);

static int is_store_build(void) {
    const char *env = getenv("VPOD_STORE_BUILD");
    if (env && *env) return (strcmp(env, "1") == 0 || _stricmp(env, "true") == 0);
    return VPOD_STORE_BUILD != 0;
}

static int system_allowed(const AppState *a, VpodSystem s) {
    if (!a->store_build || a->dev_unlocked) return 1;
    return s != SYS_REPRISE && s != SYS_OSOS;
}

static void init_layout(AppState *a) {
    SetRect(&a->body_rect,    24, 58, WIN_W - 24, WIN_H - 18);
    SetRect(&a->screen_rect, (WIN_W - PANEL_W) / 2, 92,
            (WIN_W - PANEL_W) / 2 + PANEL_W, 92 + PANEL_H);
    a->wheel_center.x = WIN_W / 2;
    a->wheel_center.y = 540;
    a->wheel_r = 124;
    a->center_r = 45;
}

static RECT rect_of(VpodRect r) {
    RECT out = { r.x, r.y, r.x + r.w, r.y + r.h };
    return out;
}

static int measure_ui_text_w(const char *s) {
    if (!s || !*s) return 0;
    HDC dc = GetDC(NULL);
    if (!dc) return (int)strlen(s) * 7;
    HFONT f = CreateFontA(-12, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0,
                          DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                          "Segoe UI Variable Text");
    HGDIOBJ old = SelectObject(dc, f);
    SIZE sz = { 0, 0 };
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz);
    SelectObject(dc, old);
    DeleteObject(f);
    ReleaseDC(NULL, dc);
    return (int)sz.cx;
}

/* UTF-8 middle dot from vpod_sys_label drawn through the ANSI GDI text path. */
static void sys_label_ansi(char *dst, size_t cap, const AppState *a) {
    char u[64];
    vpod_sys_label(u, sizeof u, SYS_NAMES[a->system], a->accurate_mode, a->cap_mode != 0);
    size_t j = 0;
    for (size_t i = 0; u[i] && j + 1 < cap; i++) {
        if ((unsigned char)u[i] == 0xC2 && (unsigned char)u[i + 1] == 0xB7) {
            dst[j++] = (char)0xB7;
            i++;
        } else {
            dst[j++] = u[i];
        }
    }
    dst[j] = '\0';
}

static int get_more_supported(const AppState *a) {
    return a->system == SYS_REPRISE && (!a->store_build || a->dev_unlocked);
}

static void layout_toolbar(AppState *a) {
    char label[64];
    sys_label_ansi(label, sizeof label, a);
    vpod_toolbar_layout(&a->tb, WIN_W, measure_ui_text_w(label) + 10, get_more_supported(a));
}

/* Personalization registry values under HKCU\...\Themes\Personalize. */
static DWORD reg_read_dword(const char *value, DWORD fallback) {
    HKEY key;
    if (RegOpenKeyExA(HKEY_CURRENT_USER,
                      "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return fallback;
    DWORD v = fallback, size = sizeof v, type = 0;
    LONG rc = RegQueryValueExA(key, value, NULL, &type, (BYTE *)&v, &size);
    RegCloseKey(key);
    return (rc == ERROR_SUCCESS && type == REG_DWORD) ? v : fallback;
}

/* Battery Saver proxy: Windows engages it automatically on battery at a low
 * charge; the power-broadcast path re-runs this whenever power state moves. */
static int battery_saver_on(void) {
    SYSTEM_POWER_STATUS ps;
    if (!GetSystemPowerStatus(&ps)) return 0;
    return ps.ACLineStatus == 0 && ps.BatteryLifePercent != 255 &&
           ps.BatteryLifePercent <= 20;
}

/* SetWindowCompositionAttribute (undocumented, loaded dynamically) drives the
 * Windows 10 acrylic; absent on builds before it, the caller falls back. */
static void set_window_accent(HWND hwnd, int state) {
    HMODULE u = GetModuleHandleA("user32.dll");
    if (!u) return;
    typedef BOOL (WINAPI *SetCompAttrFn)(HWND, VpodCompositionAttribData *);
    SetCompAttrFn fn = (SetCompAttrFn)(void (*)(void))
        GetProcAddress(u, "SetWindowCompositionAttribute");
    if (!fn) return;
    VpodAccentPolicy pol;
    memset(&pol, 0, sizeof pol);
    pol.AccentState = state;
    pol.AccentFlags = 2;
    pol.GradientColor = VPOD_ACRYLIC_TINT;
    VpodCompositionAttribData data;
    memset(&data, 0, sizeof data);
    data.Attribute = WCA_ACCENT_POLICY;
    data.Data = &pol;
    data.SizeOfData = sizeof pol;
    fn(hwnd, &data);
}

/* The window material itself: raw Thin acrylic on Windows 11, accent acrylic
 * with the recipe tint on Windows 10, solid FallbackColor when transparency
 * is off or Battery Saver is on, and theme-aware chrome either way. */
static void apply_window_material(AppState *a) {
    HWND hwnd = a->hwnd;
    if (!hwnd) return;
    a->material_light = (int)reg_read_dword("AppsUseLightTheme", 1);
    BOOL dark = a->material_light ? FALSE : TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    DWORD corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof corner);
    MARGINS m = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(hwnd, &m);

    int transparency = (int)reg_read_dword("EnableTransparency", 1);
    if (!transparency || battery_saver_on()) {
        /* FallbackColor path per the recipe. */
        DWORD none = DWMSBT_NONE;
        DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &none, sizeof none);
        set_window_accent(hwnd, VPOD_ACCENT_DISABLED);
        a->material_solid = 1;
        InvalidateRect(hwnd, NULL, TRUE);
        return;
    }
    DWORD acrylic = DWMSBT_TRANSIENTWINDOW;
    if (SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE,
                                        &acrylic, sizeof acrylic))) {
        set_window_accent(hwnd, VPOD_ACCENT_DISABLED); /* Win11: DWM owns the material */
        a->material_solid = 0;
    } else {
        /* Windows 10: accent acrylic with the recipe tint; the black client
         * wash lets it show. Older builds without the attribute fall back. */
        a->material_solid = 0;
        set_window_accent(hwnd, VPOD_ACCENT_ACRYLIC);
    }
    InvalidateRect(hwnd, NULL, TRUE);
}

static void send_byte(AppState *a, unsigned char b) {
    if (!a->key_wr || a->key_wr == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(a->key_wr, &b, 1, &wr, NULL);
}

static void send_touch_pos(AppState *a, int pos) {
    if (!a->key_wr || a->key_wr == INVALID_HANDLE_VALUE) return;
    char msg[4];
    snprintf(msg, sizeof msg, "@%02x", pos & 0x7f);
    DWORD wr = 0;
    WriteFile(a->key_wr, msg, 3, &wr, NULL);
}

/* Position 0..119 clockwise from 12 o'clock, matching the runner's capacitive pad. */
static int touch_pos_from_xy(const AppState *a, int x, int y) {
    double dx = (double)(x - a->wheel_center.x);
    double dy = (double)(y - a->wheel_center.y);
    double ang = atan2(dx, -dy) * 180.0 / PI_D;
    if (ang < 0.0) ang += 360.0;
    int pos = (int)(ang / 3.0 + 0.5);
    if (pos >= 120) pos -= 120;
    if (pos < 0) pos += 120;
    return pos;
}

static void toggle_hold(AppState *a) {
    a->hold_on = !a->hold_on;
    send_byte(a, 'H');
    if (a->hold_on) {
        if (a->dragging_wheel && a->wheel_moved) send_byte(a, '&');
        a->dragging_wheel = 0;
        a->wheel_moved = 0;
        a->show_touch = 0;
        a->press_sector = 0;
    }
    InvalidateRect(a->hwnd, NULL, FALSE);
}

static int hit_sector(const AppState *a, int x, int y) {
    double dx = (double)(x - a->wheel_center.x);
    double dy = (double)(y - a->wheel_center.y);
    double d = hypot(dx, dy);
    if (d <= a->center_r) return 5;
    if (d > a->wheel_r)   return 0;
    double deg = atan2(dy, dx) * 180.0 / PI_D;
    if (deg >= -135.0 && deg < -45.0) return 1; /* Menu (top) */
    if (deg >= -45.0  && deg < 45.0)  return 2; /* Next (right) */
    if (deg >= 45.0   && deg < 135.0) return 3; /* Play (bottom) */
    return 4;                                   /* Prev (left) */
}

static void rgb565_to_bgra(const uint8_t *src, uint32_t *dst, size_t count) {
    for (size_t i = 0; i < count; i++) {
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

static int read_exact(HANDLE h, void *buf, DWORD len) {
    uint8_t *p = (uint8_t *)buf;
    DWORD off = 0;
    while (off < len) {
        DWORD got = 0;
        if (!ReadFile(h, p + off, len - off, &got, NULL) || got == 0) return 0;
        off += got;
    }
    return 1;
}

static DWORD WINAPI frame_reader_proc(LPVOID arg) {
    AppState *a = (AppState *)arg;
    char pipe_name[256];
    const char *env_fifo = getenv("FRAMES_FIFO");
    vpod_win_fifo_path(env_fifo ? env_fifo : "frames.fifo", pipe_name, sizeof pipe_name);

    uint8_t hdr[16];
    uint8_t payload[PANEL_W * PANEL_H * 2];
    while (InterlockedCompareExchange(&a->running, 1, 1) == 1) {
        HANDLE hp = CreateFileA(pipe_name, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (hp == INVALID_HANDLE_VALUE) {
            Sleep(50);
            continue;
        }
        while (InterlockedCompareExchange(&a->running, 1, 1) == 1 && read_exact(hp, hdr, 16)) {
            uint32_t magic = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8)
                           | ((uint32_t)hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
            if (magic == EVENT_MAGIC) {
                uint16_t kind = (uint16_t)hdr[4] | ((uint16_t)hdr[5] << 8);
                uint32_t val  = (uint32_t)hdr[8] | ((uint32_t)hdr[9] << 8)
                              | ((uint32_t)hdr[10] << 16) | ((uint32_t)hdr[11] << 24);
                if (kind == EVENT_AUDIO_RATE && a->wasapi) vpod_wasapi_set_rate(a->wasapi, val);
                if (kind == EVENT_VOLUME && a->wasapi)     vpod_wasapi_set_volume(a->wasapi, val);
                if (kind == EVENT_BACKLIGHT) {
                    /* Desktop hosts keep 100% simulated backlight and show a hint when <= 8/32. */
                    InterlockedExchange(&a->backlight_level, (LONG)(val & 0xffu));
                    InvalidateRect(a->hwnd, &a->screen_rect, FALSE);
                }
                if (kind == EVENT_GAME_LIFE) {
                    int prev = a->game_life;
                    int cur = val ? 1 : 0;
                    a->game_life = cur;
                    PostMessageA(a->hwnd, WM_VPOD_GAME_LIFE, (WPARAM)cur, (LPARAM)prev);
                }
                if (kind == EVENT_CLICKER) {
                    int on = val ? 1 : 0;
                    if (a->clicker_on && !on && a->dragging_wheel) {
                        send_byte(a, '&');
                        a->wheel_pos = -1;
                    }
                    a->clicker_on = on;
                }
                if (kind == EVENT_TRACK) PostMessageA(a->hwnd, WM_VPOD_TRACK, 0, 0);
                if (kind == EVENT_PLAYSTATE) PostMessageA(a->hwnd, WM_VPOD_PLAYSTATE, val ? 1 : 0, 0);
                continue;
            }
            if (magic != FRAME_MAGIC) continue;
            if (!read_exact(hp, payload, sizeof payload)) break;
            EnterCriticalSection(&a->fb_lock);
            rgb565_to_bgra(payload, a->fb, PANEL_W * PANEL_H);
            a->has_frame = 1;
            LeaveCriticalSection(&a->fb_lock);
            InvalidateRect(a->hwnd, &a->screen_rect, FALSE);
        }
        CloseHandle(hp);
    }
    return 0;
}

static DWORD WINAPI audio_reader_proc(LPVOID arg) {
    AppState *a = (AppState *)arg;
    int16_t buf[1024 * 2];
    while (InterlockedCompareExchange(&a->running, 1, 1) == 1 && a->audio_rd) {
        DWORD got = 0;
        if (!ReadFile(a->audio_rd, buf, sizeof buf, &got, NULL) || got < 4) break;
        if (a->wasapi) vpod_wasapi_write(a->wasapi, buf, got / 4u);
    }
    return 0;
}

static void stop_runner(AppState *a) {
    sleep_suppress(a, 0);
    if (a->key_wr && a->key_wr != INVALID_HANDLE_VALUE) {
        send_byte(a, 'Z');
        CloseHandle(a->key_wr);
        a->key_wr = NULL;
    }
    if (a->audio_rd) { CloseHandle(a->audio_rd); a->audio_rd = NULL; }
    if (a->runner_proc) {
        WaitForSingleObject(a->runner_proc, 1000);
        TerminateProcess(a->runner_proc, 0);
        CloseHandle(a->runner_proc);
        a->runner_proc = NULL;
    }
}

static void ensure_dir_win(const char *path) {
    if (!path || !*path) return;
    char tmp[MAX_PATH];
    snprintf(tmp, sizeof tmp, "%s", path);
    size_t n = strlen(tmp);
    while (n > 1 && (tmp[n - 1] == '\\' || tmp[n - 1] == '/')) tmp[--n] = '\0';
    for (char *p = tmp; *p; p++) {
        if (*p == '\\' || *p == '/') {
            if (p == tmp || (p == tmp + 2 && tmp[1] == ':')) continue;
            char saved = *p;
            *p = '\0';
            CreateDirectoryA(tmp, NULL);
            *p = saved;
        }
    }
    CreateDirectoryA(tmp, NULL);
}

static void ensure_parent_dir(const char *path) {
    char dir[600];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '\\');
    if (!slash) slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        ensure_dir_win(dir);
    }
}

static void exe_dir(char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    char exe[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, exe, sizeof exe);
    if (n == 0 || n >= sizeof exe) return;
    char *slash = strrchr(exe, '\\');
    if (!slash) return;
    *slash = '\0';
    snprintf(out, cap, "%s", exe);
}

/* Seed the drive with the body and bundled extensions so RepriseOS loads
 * extensions (including play-launcher) from the drive. Existing files keep
 * their content; only missing files are copied. */
static void seed_reprise_drive(const char *drive, const char *body_path,
                               const char *data_dir) {
    if (!drive || !*drive) return;
    char dir[700], dst[700];
    snprintf(dir, sizeof dir, "%s\\Reprise\\Firmware", drive);
    ensure_dir_win(dir);
    snprintf(dst, sizeof dst, "%s\\reprise.bin", dir);
    if (body_path && *body_path && GetFileAttributesA(body_path) != INVALID_FILE_ATTRIBUTES)
        CopyFileA(body_path, dst, FALSE);

    snprintf(dir, sizeof dir, "%s\\Reprise\\Extensions", drive);
    ensure_dir_win(dir);
    char exe[600];
    exe_dir(exe, sizeof exe);
    const char *srcs[2];
    char s1[700], s2[700];
    int n = 0;
    if (data_dir && *data_dir) {
        snprintf(s1, sizeof s1, "%s\\extensions", data_dir);
        srcs[n++] = s1;
    }
    if (exe[0]) {
        snprintf(s2, sizeof s2, "%s\\extensions", exe);
        srcs[n++] = s2;
    }
    for (int k = 0; k < n; k++) {
        char pattern[760];
        snprintf(pattern, sizeof pattern, "%s\\*.rvx", srcs[k]);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            char target[900], removed[900];
            snprintf(target, sizeof target, "%s\\%s", dir, fd.cFileName);
            snprintf(removed, sizeof removed, "%s\\Reprise\\Extensions.removed\\%s",
                     drive, fd.cFileName);
            if (GetFileAttributesA(target) == INVALID_FILE_ATTRIBUTES &&
                GetFileAttributesA(removed) == INVALID_FILE_ATTRIBUTES) {
                char src[900];
                snprintf(src, sizeof src, "%s\\%s", srcs[k], fd.cFileName);
                CopyFileA(src, target, TRUE);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
}

static void resolve_battery_paths(AppState *a) {
    const char *env = getenv("VPOD_SETTINGS_FILE");
    if (env && *env) {
        snprintf(a->settings_path, sizeof a->settings_path, "%s", env);
    } else {
        const char *appdata = getenv("APPDATA");
        if (appdata && *appdata)
            snprintf(a->settings_path, sizeof a->settings_path, "%s\\vPod\\settings.ini", appdata);
        else
            snprintf(a->settings_path, sizeof a->settings_path, "vPod\\settings.ini");
    }
    const char *data_dir = getenv("VPOD_DATA_DIR");
    if (data_dir && *data_dir) {
        snprintf(a->power_dir, sizeof a->power_dir, "%s\\power", data_dir);
    } else {
        const char *local = getenv("LOCALAPPDATA");
        if (local && *local)
            snprintf(a->power_dir, sizeof a->power_dir, "%s\\vPod\\power", local);
        else
            snprintf(a->power_dir, sizeof a->power_dir, "vPod\\power");
    }
    snprintf(a->power_json, sizeof a->power_json, "%s\\power.json", a->power_dir);
    snprintf(a->power_supply, sizeof a->power_supply, "%s\\power_supply", a->power_dir);
}

/* ---------- Unified storage location (.vpod-store contract) ----------
 *
 * The user picks a drive (a microSD card included, whatever filesystem
 * Windows mounts it as: FAT32, exFAT, NTFS) or a folder on it. The chosen
 * folder itself becomes the iPod drive; vPod keeps its metadata in
 * <location>\.vpod-store behind the vpod-owned marker. Older
 * <location>\.vpod-store\drive installs keep their nested drive. A fresh
 * start is never automatic; erasing stays a clearly-asked choice in setup,
 * never a host side effect here. See the storage-choice contract note. */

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
    if (!path || !*path) return -1;
    char tmp[1300], line[512];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *out = fopen(tmp, "wb");
    if (!out) return -1;
    FILE *in = fopen(path, "rb");
    size_t kl = strlen(key);
    if (in) {
        while (fgets(line, sizeof line, in)) {
            if (strncmp(line, key, kl) == 0 && line[kl] == '=') continue;
            fputs(line, out);
        }
        fclose(in);
    }
    fprintf(out, "%s=%s\n", key, val ? val : "");
    int ok = (fclose(out) == 0);
    if (!ok || MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING) == 0) {
        DeleteFileA(tmp);
        return -1;
    }
    return 0;
}

/* Claim (or reuse) the store at `location`; the drive path goes in `drive`.
 * Never writes outside .vpod-store. Returns 0, or -1 and records why in the
 * app's storage note (shown when the user asks) when unusable. */
static int storage_claim(AppState *a, const char *location, char *drive, size_t cap) {
    if (store_claim(location, drive, cap) == 0) {
        a->storage_note[0] = '\0';
        return 0;
    }
    if (errno == EEXIST)
        snprintf(a->storage_note, sizeof a->storage_note,
                 "%s holds a .vpod-store that vPod did not create; refusing to touch it", location);
    else if (errno == ENOTDIR)
        snprintf(a->storage_note, sizeof a->storage_note, "%s is not a folder", location);
    else
        snprintf(a->storage_note, sizeof a->storage_note, "%s: %s", location, strerror(errno));
    return -1;
}

/* Forward the store drive to the runner as VDISK with backslash separators,
 * the form every Windows tool prints back to the user. */
static void storage_set_vdisk_env(const char *drive) {
    char win[MAX_PATH * 2];
    snprintf(win, sizeof win, "%s", drive);
    for (char *p = win; *p; p++)
        if (*p == '/') *p = '\\';
    vpod_win_setenv("VDISK", win, 1);
}

static void battery_publish(AppState *a) {
    SYSTEM_POWER_STATUS ps;
    int ok = GetSystemPowerStatus(&ps);
    VpodBatteryReading r;
    vpod_battery_map(ok ? (int)ps.ACLineStatus : 255,
                     ok ? (int)ps.BatteryFlag : 255,
                     ok ? (int)ps.BatteryLifePercent : 255, &r);
    ensure_dir_win(a->power_dir);
    char acdir[560];
    snprintf(acdir, sizeof acdir, "%s\\AC", a->power_supply);
    ensure_dir_win(acdir);
    a->battery = r;
    a->battery_valid = 1;
    vpod_battery_publish(a->power_json, a->power_supply, a->battery_passthrough, &r);
    vpod_win_setenv("PODIUM_POWER_JSON", a->power_json, 1);
    vpod_win_setenv("PODIUM_POWER_SUPPLY_DIR", a->power_supply, 1);
}

/* ---------- Wave 1 host adapters ---------- */

/* vPod's own data folder (settings beside it under %APPDATA%). */
static void vpod_data_dir(char *out, size_t cap) {
    if (!out || !cap) return;
    const char *dd = getenv("VPOD_DATA_DIR");
    if (dd && *dd) { snprintf(out, cap, "%s", dd); return; }
    const char *local = getenv("LOCALAPPDATA");
    if (local && *local) { snprintf(out, cap, "%s\\vPod", local); return; }
    snprintf(out, cap, "vPod");
}

/* The machine stays awake while a guest runs so the guest's own idle state
 * (backlight off, then its idle status/time frame) stays readable on screen
 * instead of the system sleeping the display or the machine (C19). */
static void sleep_suppress(AppState *a, int on) {
    if (on) {
        if (SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED) != 0)
            a->sleep_held = 1;
    } else if (a->sleep_held) {
        SetThreadExecutionState(ES_CONTINUOUS);
        a->sleep_held = 0;
    }
}

/* Publish the guest's Now Playing state to the Windows media surface (C17).
 * Without metadata the fallback is vPod / vPod Play, per the contract. */
static void media_publish(AppState *a) {
    if (!a->media_ready) return;
    if (!a->media_playing && !a->media_has_track) { vpod_smtc_clear(); return; }
    const char *fallback = a->play_mode ? "vPod Play" : "vPod";
    const char *title = (a->media_has_track && a->media_track.title[0]) ? a->media_track.title : fallback;
    const char *artist = a->media_has_track ? a->media_track.artist : "";
    const char *album = a->media_has_track ? a->media_track.album : "";
    vpod_smtc_set_metadata(title, artist, album);
    vpod_smtc_set_playing(a->media_playing);
}

/* Re-read $RUNNER_TMP/nowplaying and look the track up in the drive's own
 * iTunesDB (read-only). */
static void media_refresh_track(AppState *a) {
    a->media_has_track = 0;
    a->media_track.title[0] = a->media_track.artist[0] = a->media_track.album[0] = '\0';
    char path[600];
    snprintf(path, sizeof path, "%snowplaying", a->runner_tmp[0] ? a->runner_tmp : "");
    FILE *f = fopen(path, "rb");
    if (f) {
        char text[600];
        size_t n = fread(text, 1, sizeof text - 1, f);
        fclose(f);
        text[n] = '\0';
        char vpath[512];
        int serial = 0;
        if (vpod_media_parse_nowplaying(text, vpath, sizeof vpath, &serial) == 0 && vpath[0]) {
            char drive[MAX_PATH];
            gm_drive_folder(a, drive, sizeof drive);
            if (vpod_media_lookup(drive, vpath, &a->media_track) == 0)
                a->media_has_track = 1;
            else
                snprintf(a->media_track.title, sizeof a->media_track.title, "%s", "vPod");
        }
    }
    media_publish(a);
}

/* A media command the OS media surface issued: route it through the shared
 * table to the guest's input bytes (Click Wheel press + release, or the
 * Mikey centre click in the background). */
static void media_command(AppState *a, int command) {
    unsigned char out[4];
    unsigned char release = 0;
    int n = vpod_media_command_bytes(command, a->media_active, a->media_playing, out, &release);
    if (n <= 0) return;
    send_byte(a, out[0]);
    if (release) {
        a->pending_release_byte = release;
        SetTimer(a->hwnd, TIMER_MEDIA_RELEASE, 85, NULL);
    }
}

static void on_media_key(int command, void *user) {
    AppState *a = (AppState *)user;
    if (a && a->hwnd) PostMessageA(a->hwnd, WM_VPOD_MEDIA, (WPARAM)command, 0);
}

/* ---------- Gaming Extras ---------- */

static void gaming_cmd_paths(AppState *a, char *cmd, size_t ccap, char *tmp, size_t tcap) {
    char base[600];
    snprintf(base, sizeof base, "%s", a->runner_tmp[0] ? a->runner_tmp : "");
    snprintf(cmd, ccap, "%sgx.cmd", base);
    snprintf(tmp, tcap, "%sgx.cmd.tmp", base);
}

/* One command per atomically renamed file: write gx.cmd.tmp, then move it on
 * top of gx.cmd; the runner ignores a repeated sequence number. */
static void gaming_send(AppState *a, const char *verb, const char *arg) {
    if (!a->gaming_extras) return;
    char cmd[600], tmp[620];
    gaming_cmd_paths(a, cmd, sizeof cmd, tmp, sizeof tmp);
    char line[96];
    a->gaming_seq++;
    if (vpod_gaming_cmd(line, sizeof line, a->gaming_seq, verb, arg) < 0) return;
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    fwrite(line, 1, strlen(line), f);
    fclose(f);
    MoveFileExA(tmp, cmd, MOVEFILE_REPLACE_EXISTING);
}

static void gaming_read_state(AppState *a) {
    char path[620];
    snprintf(path, sizeof path, "%sgx.state", a->runner_tmp[0] ? a->runner_tmp : "");
    FILE *f = fopen(path, "rb");
    if (!f) { a->gaming_valid = 0; return; }
    char text[1024];
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    VpodGamingState st;
    if (vpod_gaming_parse_state(text, &st) == 0) {
        a->gaming = st;
        a->gaming_valid = 1;
    }
    InvalidateRect(a->hwnd, &a->screen_rect, FALSE);
}

/* ---------- Rockbox fork folders (C23) ---------- */

static void forks_settle(AppState *a, const char *drive) {
    if (!drive || !*drive) return;
    char ddir[400], root[520];
    vpod_data_dir(ddir, sizeof ddir);
    snprintf(root, sizeof root, "%s\\rockbox", ddir);
    static const char *const forks[VPOD_FORK_COUNT] = { "rockbox", "podbox", "rockpod" };
    for (int i = 0; i < VPOD_FORK_COUNT; i++) {
        const char *folder = vpod_forks_folder(forks[i]);
        if (!folder) continue;
        char fdir[900];
        snprintf(fdir, sizeof fdir, "%s\\%s", drive, folder);
        DWORD attr = GetFileAttributesA(fdir);
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            char sig[32];
            int unchanged = 0;
            int r = vpod_forks_backup(forks[i], fdir, root, sig, sizeof sig, &unchanged);
            if (r == 1) snprintf(a->fork_backup_note, sizeof a->fork_backup_note,
                                 "%s backed up (%s)", forks[i], sig);
        } else if (vpod_forks_backup_exists(forks[i], root)) {
            /* A missing fork folder comes back from its own backup. */
            vpod_forks_restore(forks[i], root, fdir);
        }
    }
}

/* ---------- vPod Play: USB-debug on by default (C15) ---------- */

static void play_seed_usb_debug(AppState *a, const char *drive) {
    (void)a;
    if (!drive || !*drive) return;
    char dir[900];
    snprintf(dir, sizeof dir, "%s\\Reprise\\Data\\Extensions\\usb-debug\\.settings", drive);
    ensure_dir_win(dir);
    unsigned char on[6], off[6];
    vpod_play_usbdebug_settings(on, off);
    char p[960];
    snprintf(p, sizeof p, "%s\\0003", dir);
    FILE *f = fopen(p, "wb");
    if (f) { fwrite(on, 1, 6, f); fclose(f); }
    snprintf(p, sizeof p, "%s\\0002", dir);
    f = fopen(p, "wb");
    if (f) { fwrite(off, 1, 6, f); fclose(f); }
}

/* Watch the play-launcher's status file: "exit" means the guest left the game
 * (its ResetAfterGame hook), which returns vPod Play to the shelf (C14). */
static void play_poll_status(AppState *a) {
    if (!a->play_mode) return;
    char drive[MAX_PATH];
    gm_drive_folder(a, drive, sizeof drive);
    char path[900];
    snprintf(path, sizeof path, "%s\\Reprise\\Data\\Extensions\\play-launcher\\status", drive);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char text[160];
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    if (strcmp(text, a->play_status) != 0) {
        snprintf(a->play_status, sizeof a->play_status, "%s", text);
        InvalidateRect(a->hwnd, &a->screen_rect, FALSE);
    }
    if (a->play_running && vpod_play_status_exit(text)) {
        stop_runner(a);
        a->play_running = 0;
        a->play_status[0] = '\0';
        play_reload(a);
        InvalidateRect(a->hwnd, NULL, FALSE);
    }
}

static void start_runner(AppState *a) {
    stop_runner(a);
    const char *runner = getenv("VPOD_RUNNER");
    if (!runner || !*runner) runner = "vpod-runner.exe";
    const char *disk = getenv("VPOD_DISK");
    const char *folder = getenv("VPOD_FOLDER");
    const char *data_dir = getenv("VPOD_DATA_DIR");
    /* The RepriseOS toggle swaps the iPod Classic body: RepriseOS on, the
     * stock firmware off. Forks always boot their own body. */
    const char *body_file = (a->system == SYS_REPRISE && !a->repriseos)
                                ? "osos.bin" : SYS_FILES[a->system];
    char body[MAX_PATH];
    if (data_dir && *data_dir)
        snprintf(body, sizeof body, "%s\\%s", data_dir, body_file);
    else
        snprintf(body, sizeof body, "%s", body_file);

    /* Prefer folder-backed VDISK unless VPOD_DISK points to an existing regular file. */
    int use_disk_image = 0;
    if (!folder || !*folder) {
        if (disk && *disk) {
            DWORD attr = GetFileAttributesA(disk);
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY))
                use_disk_image = 1;
            else if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY))
                folder = disk;
        }
    }
    char default_folder[MAX_PATH];
    static char store_drive[STORE_PATH];
    int explicit_folder = folder && *folder;
    if (!use_disk_image) {
        if (!explicit_folder) {
            const char *profile = getenv("USERPROFILE");
            if (profile && *profile)
                snprintf(default_folder, sizeof default_folder, "%s\\Music\\vPod", profile);
            else
                snprintf(default_folder, sizeof default_folder, "vPodDrive");
            folder = default_folder;
            /* The user's storage choice replaces the app-owned default: the
             * chosen folder is the drive; metadata stays in .vpod-store
             * (legacy nested drives keep working). */
            if (a->storage_location[0]) {
                if (storage_claim(a, a->storage_location, store_drive, sizeof store_drive) == 0) {
                    ensure_dir_win(store_drive);
                    storage_set_vdisk_env(store_drive);
                    snprintf(a->drive_watch_path, sizeof a->drive_watch_path, "%s", store_drive);
                    folder = NULL; /* VDISK already pointed at the store drive */
                }
                /* else: keep the app-owned default; the reason sits in a->storage_note. */
            }
        }
        if (folder) {
            ensure_dir_win(folder);
            vpod_win_setenv("VDISK", folder, 1);
            snprintf(a->drive_watch_path, sizeof a->drive_watch_path, "%s", folder);
        }
    } else {
        vpod_win_unsetenv("VDISK");
        a->drive_watch_path[0] = '\0';
    }

    const char *mode_str = a->accurate_mode ? "accurate" : "performance";
    const char *active_drive = getenv("VDISK");
    if (active_drive && *active_drive && a->system == SYS_REPRISE && a->repriseos)
        seed_reprise_drive(active_drive, body, data_dir);

    /* Runner scratch dir: gx.cmd / gx.state / nowplaying live here. */
    {
        char ddir[400];
        vpod_data_dir(ddir, sizeof ddir);
        snprintf(a->runner_tmp, sizeof a->runner_tmp, "%s\\tmp\\", ddir);
        ensure_dir_win(a->runner_tmp);
        vpod_win_setenv("RUNNER_TMP", a->runner_tmp, 1);
    }
    /* Gaming Extras: the runner turns the capability on with the env; the
     * host drives it through gx.cmd and reads gx.state. */
    if (a->gaming_extras) {
        char ddir[400], gdir[600];
        vpod_data_dir(ddir, sizeof ddir);
        char tag[32];
        snprintf(tag, sizeof tag, "%s", SYS_FILES[a->system]);
        char *dot = strrchr(tag, '.');
        if (dot) *dot = '\0';
        snprintf(gdir, sizeof gdir, "%s\\gaming\\%s", ddir, tag);
        ensure_dir_win(gdir);
        vpod_win_setenv("VPOD_GAMING_EXTRAS", "1", 1);
        vpod_win_setenv("VPOD_GAMING_DIR", gdir, 1);
        vpod_win_setenv("VPOD_GAMING_GAME", tag, 1);
        SetTimer(a->hwnd, TIMER_GAMING, 500, NULL);
    } else {
        vpod_win_unsetenv("VPOD_GAMING_EXTRAS");
        KillTimer(a->hwnd, TIMER_GAMING);
    }
    if (active_drive && *active_drive) {
        forks_settle(a, active_drive);
        if (a->play_mode) play_seed_usb_debug(a, active_drive);
    }

    vpod_win_setenv("VPOD_MACHINE", "classic", 1);
    vpod_win_setenv("VPOD_EMU_MODE", mode_str, 1);
    vpod_win_setenv("VPOD_MODE", mode_str, 1);
    vpod_win_setenv("VPOD_CLASSIC_RAM_MB", a->accurate_mode ? "64" : "96", 1);
    vpod_win_setenv("FRAMES_FIFO", "\\\\.\\pipe\\vpod-frames.fifo", 1);
    vpod_win_setenv("AUDIO_OUT", "-", 1);
    /* Film sound clock: WASAPI shared 50 ms buffer + ring/device. */
    vpod_win_setenv("VPOD_AV_LAG_MS", "80", 0);
    battery_publish(a);

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE in_rd = NULL, in_wr = NULL, out_rd = NULL, out_wr = NULL;
    if (!CreatePipe(&in_rd, &in_wr, &sa, 0)) return;
    if (!CreatePipe(&out_rd, &out_wr, &sa, 0)) {
        CloseHandle(in_rd); CloseHandle(in_wr);
        return;
    }
    SetHandleInformation(in_wr, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_rd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    memset(&pi, 0, sizeof pi);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput  = in_rd;
    si.hStdOutput = out_wr;
    si.hStdError  = GetStdHandle(STD_ERROR_HANDLE);

    char cmd[1024];
    if (use_disk_image)
        snprintf(cmd, sizeof cmd, "\"%s\" \"%s\" \"%s\"", runner, body, disk);
    else
        snprintf(cmd, sizeof cmd, "\"%s\" \"%s\"", runner, body);
    BOOL ok = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(in_rd);
    CloseHandle(out_wr);
    if (!ok) {
        CloseHandle(in_wr);
        CloseHandle(out_rd);
        return;
    }
    CloseHandle(pi.hThread);
    a->runner_proc = pi.hProcess;
    a->key_wr = in_wr;
    a->audio_rd = out_rd;
    if (a->hold_on) send_byte(a, 'H');
    a->audio_thread = CreateThread(NULL, 0, audio_reader_proc, a, 0, NULL);
    sleep_suppress(a, 1);
    a->gaming_valid = 0;
    a->media_playing = 0;
    a->game_life = 0;
    a->clicker_on = 1;
    a->has_frame = 0;
}

static void draw_round_rect(HDC hdc, RECT r, int rad, COLORREF fill, COLORREF stroke) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pn = CreatePen(PS_SOLID, 1, stroke);
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ op = SelectObject(hdc, pn);
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, rad, rad);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pn);
}

static void draw_speaker_icon(HDC hdc, int cx, int cy, int muted, COLORREF color) {
    HBRUSH br = CreateSolidBrush(color);
    HGDIOBJ ob = SelectObject(hdc, br);
    POINT body[4] = { { cx - 7, cy - 2 }, { cx - 4, cy - 2 }, { cx - 4, cy + 2 }, { cx - 7, cy + 2 } };
    Polygon(hdc, body, 4);
    POINT cone[4] = { { cx - 4, cy - 2 }, { cx + 1, cy - 6 }, { cx + 1, cy + 6 }, { cx - 4, cy + 2 } };
    Polygon(hdc, cone, 4);
    SelectObject(hdc, ob);
    DeleteObject(br);
    HPEN pn = CreatePen(PS_SOLID, 2, color);
    HGDIOBJ op = SelectObject(hdc, pn);
    if (muted) {
        MoveToEx(hdc, cx + 3, cy - 4, NULL); LineTo(hdc, cx + 9, cy + 4);
        MoveToEx(hdc, cx + 9, cy - 4, NULL); LineTo(hdc, cx + 3, cy + 4);
    } else {
        Arc(hdc, cx + 1, cy - 4, cx + 7, cy + 4, cx + 2, cy - 3, cx + 2, cy + 3);
        Arc(hdc, cx + 1, cy - 6, cx + 10, cy + 6, cx + 3, cy - 5, cx + 3, cy + 5);
    }
    SelectObject(hdc, op);
    DeleteObject(pn);
}

static void draw_sliders_icon(HDC hdc, int cx, int cy, COLORREF color) {
    static const int ys[3] = { -5, 0, 5 };
    static const int kx[3] = { -3, 3, -1 };
    HPEN pn = CreatePen(PS_SOLID, 2, color);
    HGDIOBJ op = SelectObject(hdc, pn);
    for (int i = 0; i < 3; i++) {
        MoveToEx(hdc, cx - 6, cy + ys[i], NULL);
        LineTo(hdc, cx + 7, cy + ys[i]);
    }
    SelectObject(hdc, op);
    DeleteObject(pn);
    HBRUSH br = CreateSolidBrush(color);
    HGDIOBJ ob = SelectObject(hdc, br);
    HGDIOBJ on = SelectObject(hdc, GetStockObject(NULL_PEN));
    for (int i = 0; i < 3; i++) {
        int kx0 = cx + kx[i];
        Ellipse(hdc, kx0 - 2, cy + ys[i] - 2, kx0 + 3, cy + ys[i] + 3);
    }
    SelectObject(hdc, on);
    SelectObject(hdc, ob);
    DeleteObject(br);
}

static void draw_battery_icon(HDC hdc, int x, int y, int present, int percent, int charging, COLORREF color) {
    HPEN pn = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ op = SelectObject(hdc, pn);
    HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, x, y, x + 9, y + 8);
    HBRUSH solid = CreateSolidBrush(color);
    HGDIOBJ on = SelectObject(hdc, solid);
    Rectangle(hdc, x + 9, y + 2, x + 11, y + 6);
    if (present && percent > 0) {
        int w = (percent * 5 + 50) / 100;
        if (w < 1) w = 1;
        if (w > 5) w = 5;
        Rectangle(hdc, x + 2, y + 2, x + 2 + w, y + 6);
    }
    SelectObject(hdc, on);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(solid);
    DeleteObject(pn);
    if (charging) {
        HBRUSH bolt = CreateSolidBrush(RGB(255, 196, 64));
        HGDIOBJ bo = SelectObject(hdc, bolt);
        HGDIOBJ bn = SelectObject(hdc, GetStockObject(NULL_PEN));
        POINT pts[4] = { { x + 6, y + 1 }, { x + 3, y + 5 }, { x + 5, y + 5 }, { x + 4, y + 8 } };
        Polygon(hdc, pts, 4);
        SelectObject(hdc, bn);
        SelectObject(hdc, bo);
        DeleteObject(bolt);
    }
}

static void draw_plus_icon(HDC hdc, int cx, int cy, COLORREF color) {
    HPEN pn = CreatePen(PS_SOLID, 2, color);
    HGDIOBJ op = SelectObject(hdc, pn);
    MoveToEx(hdc, cx - 5, cy, NULL); LineTo(hdc, cx + 6, cy);
    MoveToEx(hdc, cx, cy - 5, NULL); LineTo(hdc, cx, cy + 6);
    SelectObject(hdc, op);
    DeleteObject(pn);
}

/* Chrome colors that follow the Windows app theme (AppsUseLightTheme), the
 * way the OS window material expects its content to blend. */
static void win_palette(AppState *a, COLORREF *text, COLORREF *dim,
                        COLORREF *face, COLORREF *edge, COLORREF *ring,
                        COLORREF *accent, COLORREF *fallback) {
    int light = a->material_light;
    *text = light ? RGB(23, 27, 34) : RGB(236, 240, 246);
    *dim = light ? RGB(96, 104, 114) : RGB(150, 158, 168);
    *face = light ? RGB(255, 255, 255) : RGB(42, 46, 54);
    *edge = light ? RGB(214, 218, 224) : RGB(96, 104, 116);
    *ring = light ? RGB(120, 128, 138) : RGB(150, 158, 168);
    *accent = GetSysColor(COLOR_HIGHLIGHT);
    *fallback = light ? RGB(220, 240, 255) : RGB(32, 36, 44);
}

/* Linear blend of two chrome colors for pressed pill states. */
static COLORREF mix_color(COLORREF a, COLORREF b, int pct) {
    int r = (int)GetRValue(a) + ((int)GetRValue(b) - (int)GetRValue(a)) * pct / 100;
    int g = (int)GetGValue(a) + ((int)GetGValue(b) - (int)GetGValue(a)) * pct / 100;
    int bl = (int)GetBValue(a) + ((int)GetBValue(b) - (int)GetBValue(a)) * pct / 100;
    return RGB(r, g, bl);
}

/* Outline-only rounded rect: a hairline on the material, no fill behind it. */
static void stroke_round_rect(HDC hdc, RECT r, int rad, COLORREF color) {
    HPEN pn = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ op = SelectObject(hdc, pn);
    HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, rad, rad);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(pn);
}

/* Outline-only ellipse, for the wheel input surface on the material. */
static void stroke_circle(HDC hdc, int cx, int cy, int r, COLORREF color) {
    HPEN pn = CreatePen(PS_SOLID, 1, color);
    HGDIOBJ op = SelectObject(hdc, pn);
    HGDIOBJ ob = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Ellipse(hdc, cx - r, cy - r, cx + r, cy + r);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(pn);
}

/* Progress card (C12): subject, phase, a determinate percent bar and any
 * error text, all drawn over the guest panel so an install is never silent. */
static void paint_install_card(AppState *a, HDC hdc) {
    COLORREF text, dim, face, edge, ring, accent, fallback;
    win_palette(a, &text, &dim, &face, &edge, &ring, &accent, &fallback);
    RECT panel = a->screen_rect;
    draw_round_rect(hdc, panel, 6, face, edge);
    char label[160];
    int pct = a->install_phase == VPOD_INSTALL_FAILED ? -1 : a->install_pct;
    vpod_install_label(a->install_phase, a->install_subject, a->install_remove, pct, label, sizeof label);
    if (a->install_phase == VPOD_INSTALL_STAGING || a->install_phase == VPOD_INSTALL_APPLYING) {
        char bstr[48], estr[48];
        vpod_install_format_bytes(a->install_bytes_done, a->install_bytes_total, bstr, sizeof bstr);
        vpod_install_format_eta(a->install_eta_sec, estr, sizeof estr);
        if (bstr[0] || estr[0]) {
            size_t len = strlen(label);
            snprintf(label + len, sizeof label - len, "%s%s%s%s",
                     bstr[0] ? " \xC2\xB7 " : "", bstr,
                     estr[0] ? " \xC2\xB7 " : "", estr);
        }
    }
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, text);
    RECT tr = { panel.left + 18, panel.top + 60, panel.right - 18, panel.top + 96 };
    DrawTextA(hdc, label, -1, &tr, DT_CENTER | DT_WORDBREAK);
    RECT bar = { panel.left + 40, panel.top + 120, panel.right - 40, panel.top + 132 };
    draw_round_rect(hdc, bar, 6, edge, edge);
    int p = a->install_pct;
    if (p < 0) p = 0;
    if (p > 100) p = 100;
    if (p > 0 && a->install_phase != VPOD_INSTALL_FAILED) {
        RECT fill = bar;
        fill.right = bar.left + (bar.right - bar.left) * p / 100;
        if (fill.right > fill.left) draw_round_rect(hdc, fill, 6, accent, accent);
    }
    char num[16];
    snprintf(num, sizeof num, "%d%%", p);
    RECT nr = { panel.left, bar.bottom + 6, panel.right, bar.bottom + 26 };
    SetTextColor(hdc, dim);
    DrawTextA(hdc, num, -1, &nr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (a->install_phase == VPOD_INSTALL_FAILED && a->install_error[0]) {
        SetTextColor(hdc, text);
        RECT er = { panel.left + 18, bar.bottom + 30, panel.right - 18, panel.bottom - 12 };
        DrawTextA(hdc, a->install_error, -1, &er, DT_CENTER | DT_WORDBREAK);
    }
}

/* Play is a games-first shell: while a game is starting the guest's own boot
 * GUI is not painted (C14); the card names the game instead. */
static void paint_play_starting(AppState *a, HDC hdc) {
    COLORREF text, dim, face, edge, ring, accent, fallback;
    win_palette(a, &text, &dim, &face, &edge, &ring, &accent, &fallback);
    RECT panel = a->screen_rect;
    draw_round_rect(hdc, panel, 6, face, edge);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, text);
    char line[96];
    snprintf(line, sizeof line, "Starting %s\xE2\x80\xA6",
             a->play_launch_name[0] ? a->play_launch_name : "game");
    RECT tr = { panel.left + 16, panel.top + 80, panel.right - 16, panel.top + 110 };
    DrawTextA(hdc, line, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    char st[128];
    vpod_play_status_line(a->play_status, st, sizeof st);
    SetTextColor(hdc, dim);
    RECT sr = { panel.left + 16, panel.top + 116, panel.right - 16, panel.top + 150 };
    DrawTextA(hdc, st[0] ? st : "Waiting for the game to launch", -1, &sr, DT_CENTER | DT_WORDBREAK);
}

static void paint_window(AppState *a, HDC hdc) {
    RECT cr;
    GetClientRect(a->hwnd, &cr);
    COLORREF text, dim, face, edge, ring, accent, fallback;
    win_palette(a, &text, &dim, &face, &edge, &ring, &accent, &fallback);
    /* Acrylic: the black wash is transparent to DWM inside the extended
     * frame, so the system material shows through. FallbackColor: the
     * recipe's solid tint when transparency is off or Battery Saver is on. */
    HBRUSH bg = CreateSolidBrush(a->material_solid ? fallback : RGB(0, 0, 0));
    FillRect(hdc, &cr, bg);
    DeleteObject(bg);

    SetBkMode(hdc, TRANSPARENT);
    HFONT ui_font = CreateFontA(-12, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0,
                                DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI Variable Text");
    HGDIOBJ old_font = SelectObject(hdc, ui_font);

    /* Top toolbar (macOS parity): HOLD, system pill, "+" Get More, host
     * volume slider, battery pill, settings/sliders and close. The controls
     * sit straight on the window material; no band is painted behind them. */
    layout_toolbar(a);
    VpodToolbar *tb = &a->tb;

    /* Left HOLD pill switch */
    RECT hold_r = rect_of(tb->hold);
    draw_round_rect(hdc, hold_r, 14, face, edge);
    SetTextColor(hdc, text);
    RECT hold_lbl = { hold_r.left + 8, hold_r.top, hold_r.left + 52, hold_r.bottom };
    DrawTextA(hdc, "HOLD", -1, &hold_lbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT hold_track = { hold_r.left + 50, hold_r.top + 8, hold_r.right - 8, hold_r.bottom - 8 };
    draw_round_rect(hdc, hold_track, 14,
                    a->hold_on ? accent : dim, edge);
    int knob_cx = a->hold_on ? (hold_track.right - 7) : (hold_track.left + 7);
    int knob_cy = (hold_track.top + hold_track.bottom) / 2;
    {
        HBRUSH knob_br = CreateSolidBrush(face);
        HPEN knob_pn = CreatePen(PS_SOLID, 1, edge);
        HGDIOBJ kob = SelectObject(hdc, knob_br);
        HGDIOBJ kop = SelectObject(hdc, knob_pn);
        Ellipse(hdc, knob_cx - 5, knob_cy - 5, knob_cx + 5, knob_cy + 5);
        SelectObject(hdc, kob);
        SelectObject(hdc, kop);
        DeleteObject(knob_br);
        DeleteObject(knob_pn);
    }

    /* System selector pill: iPod Classic / iPod Classic · Acc / Press any key to release.
     * Held down it brightens: the pill is also the window drag handle. */
    RECT sys_r = rect_of(tb->sys);
    int held = a->sys_press.active;
    draw_round_rect(hdc, sys_r, 14, held ? mix_color(face, accent, 30) : face,
                    held ? mix_color(edge, accent, 60) : edge);
    SetTextColor(hdc, text);
    char sys_label[64];
    sys_label_ansi(sys_label, sizeof sys_label, a);
    RECT sys_text = sys_r;
    if (a->cap_mode) {
        DrawTextA(hdc, sys_label, -1, &sys_text,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        sys_text.right -= 12;
        DrawTextA(hdc, sys_label, -1, &sys_text,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        int chx = sys_r.right - 12, chy = (sys_r.top + sys_r.bottom) / 2;
        HPEN cp = CreatePen(PS_SOLID, 2, dim);
        HGDIOBJ cop = SelectObject(hdc, cp);
        MoveToEx(hdc, chx - 4, chy - 2, NULL); LineTo(hdc, chx + 1, chy + 2);
        MoveToEx(hdc, chx - 1, chy + 2, NULL); LineTo(hdc, chx + 4, chy - 2);
        SelectObject(hdc, cop);
        DeleteObject(cp);
    }

    /* "+" Get More (only when the guest firmware supports it) */
    if (tb->plus_visible) {
        RECT plus_r = rect_of(tb->plus);
        draw_round_rect(hdc, plus_r, 10, face, edge);
        draw_plus_icon(hdc, (plus_r.left + plus_r.right) / 2, (plus_r.top + plus_r.bottom) / 2,
                       text);
    }

    /* Mute button + inline host volume slider */
    RECT mute_r = rect_of(tb->mute);
    draw_round_rect(hdc, mute_r, 10, face, edge);
    draw_speaker_icon(hdc, (mute_r.left + mute_r.right) / 2, (mute_r.top + mute_r.bottom) / 2,
                      a->host_muted || a->host_volume_pct <= 0, text);
    RECT vol_r = rect_of(tb->vol_track);
    draw_round_rect(hdc, vol_r, 6, edge, edge);
    if (a->host_volume_pct > 0 && !a->host_muted) {
        RECT fill = vol_r;
        fill.right = vol_r.left + (vol_r.right - vol_r.left) * a->host_volume_pct / 100;
        if (fill.right > fill.left)
            draw_round_rect(hdc, fill, 6, accent, accent);
    }
    {
        int vx = vol_r.left + (vol_r.right - vol_r.left) * (a->host_muted ? 0 : a->host_volume_pct) / 100;
        int vcy = (vol_r.top + vol_r.bottom) / 2;
        HBRUSH kb = CreateSolidBrush(face);
        HPEN kp = CreatePen(PS_SOLID, 1, edge);
        HGDIOBJ kob = SelectObject(hdc, kb);
        HGDIOBJ kop = SelectObject(hdc, kp);
        Ellipse(hdc, vx - 5, vcy - 5, vx + 5, vcy + 5);
        SelectObject(hdc, kob);
        SelectObject(hdc, kop);
        DeleteObject(kb);
        DeleteObject(kp);
    }

    /* Battery pill: host battery % / AC / OFF (toggles passthrough) */
    RECT bat_r = rect_of(tb->battery);
    draw_round_rect(hdc, bat_r, 14, face, edge);
    char bat_lbl[16];
    int bat_present = a->battery_valid && a->battery.present;
    int bat_pct = a->battery_valid ? a->battery.percent : 0;
    int bat_charging = a->battery_valid && a->battery.charging;
    vpod_battery_label(bat_lbl, sizeof bat_lbl, a->battery_passthrough, bat_present, bat_pct);
    draw_battery_icon(hdc, bat_r.left + 4, (bat_r.top + bat_r.bottom) / 2 - 4,
                      a->battery_passthrough && bat_present, bat_pct,
                      a->battery_passthrough && bat_charging, text);
    {
        HFONT small_font = CreateFontA(-10, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0,
                                       DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                                       "Segoe UI Variable Text");
        HGDIOBJ old_small = SelectObject(hdc, small_font);
        RECT bat_text = { bat_r.left + 17, bat_r.top, bat_r.right - 3, bat_r.bottom };
        DrawTextA(hdc, bat_lbl, -1, &bat_text,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(hdc, old_small);
        DeleteObject(small_font);
    }

    /* Settings / sliders (opens the Quick Menu) */
    RECT set_r = rect_of(tb->settings);
    draw_round_rect(hdc, set_r, 10, face, edge);
    draw_sliders_icon(hdc, (set_r.left + set_r.right) / 2, (set_r.top + set_r.bottom) / 2,
                      text);

    /* Close */
    RECT close_r = rect_of(tb->close);
    draw_round_rect(hdc, close_r, 10, face, edge);
    SetTextColor(hdc, dim);
    DrawTextA(hdc, "X", -1, &close_r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* No painted iPod body: the window material is the shell. The 320x240
     * guest panel and the wheel input surface sit straight on it. */

    /* Hairline around the guest panel, in theme chrome colors */
    RECT bezel = a->screen_rect;
    InflateRect(&bezel, 3, 3);
    stroke_round_rect(hdc, bezel, 6, edge);

    if (a->install_phase != VPOD_INSTALL_IDLE) {
        paint_install_card(a, hdc);
    } else if (a->play_mode && !a->play_running) {
        paint_play_shelf(a, hdc);
    } else if (a->play_mode && a->play_running && !a->play_expose &&
               !a->game_life && !vpod_play_status_launched(a->play_status)) {
        paint_play_starting(a, hdc);
    } else {
    EnterCriticalSection(&a->fb_lock);
    if (a->has_frame) {
        BITMAPINFO bmi;
        memset(&bmi, 0, sizeof bmi);
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = PANEL_W;
        bmi.bmiHeader.biHeight = -PANEL_H;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(hdc, COLORONCOLOR);
        StretchDIBits(hdc, a->screen_rect.left, a->screen_rect.top, PANEL_W, PANEL_H,
                      0, 0, PANEL_W, PANEL_H, a->fb, &bmi, DIB_RGB_COLORS, SRCCOPY);
    } else {
        HBRUSH blk = CreateSolidBrush(RGB(0, 0, 0));
        FillRect(hdc, &a->screen_rect, blk);
        DeleteObject(blk);
        SetTextColor(hdc, dim);
        RECT tr = a->screen_rect;
        DrawTextA(hdc, a->store_build ? "Starting Rockbox UI Simulator..." : "Starting iPod Classic...",
                  -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    LeaveCriticalSection(&a->fb_lock);
    }

    /* Non-phone desktop host keeps simulated backlight at 100%, showing a low-level hint. */
    LONG bl = InterlockedCompareExchange(&a->backlight_level, 0, 0);
    if (bl > 0 && bl <= 8 && !(a->play_mode && !a->play_running)) {
        RECT hint = { a->screen_rect.left + 84, a->screen_rect.bottom - 20,
                      a->screen_rect.right - 84, a->screen_rect.bottom - 4 };
        draw_round_rect(hdc, hint, 8, RGB(28, 24, 16), RGB(214, 176, 86));
        SetTextColor(hdc, RGB(255, 224, 132));
        DrawTextA(hdc, "BACKLIGHT LOW", -1, &hint, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    /* Gaming Extras status pill (paused / rewind span), between the guest
     * panel and the wheel: the host's own chrome, never over the guest UI. */
    if (a->gaming_extras && a->gaming_valid) {
        char summary[96];
        vpod_gaming_summary(&a->gaming, summary, sizeof summary);
        if (summary[0]) {
            RECT pill = { a->wheel_center.x - 92, a->screen_rect.bottom + 16,
                          a->wheel_center.x + 92, a->screen_rect.bottom + 42 };
            draw_round_rect(hdc, pill, 13, face, edge);
            SetTextColor(hdc, text);
            DrawTextA(hdc, summary, -1, &pill, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    /* Click wheel input surface: hairline ring and center Select on the
     * material, glyphs in theme text; a tinted fill only marks the press. */
    int cx = a->wheel_center.x, cy = a->wheel_center.y, r = a->wheel_r, cr_in = a->center_r;
    if (a->press_sector != 5) stroke_circle(hdc, cx, cy, cr_in, ring);
    else {
        HBRUSH cen_br = CreateSolidBrush(accent);
        HGDIOBJ ob = SelectObject(hdc, cen_br);
        Ellipse(hdc, cx - cr_in, cy - cr_in, cx + cr_in, cy + cr_in);
        SelectObject(hdc, ob);
        DeleteObject(cen_br);
    }
    stroke_circle(hdc, cx, cy, r, ring);

    /* Wheel glyphs */
    SetTextColor(hdc, dim);
    RECT lbl_menu = { cx - 40, cy - r + 14, cx + 40, cy - r + 38 };
    RECT lbl_play = { cx - 40, cy + r - 38, cx + 40, cy + r - 14 };
    RECT lbl_prev = { cx - r + 10, cy - 12, cx - r + 52, cy + 12 };
    RECT lbl_next = { cx + r - 52, cy - 12, cx + r - 10, cy + 12 };
    DrawTextA(hdc, "MENU", -1, &lbl_menu, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextA(hdc, ">||",  -1, &lbl_play, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextA(hdc, "|<<",  -1, &lbl_prev, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextA(hdc, ">>|",  -1, &lbl_next, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* Capacitive finger indicator during circular wheel drag */
    if (a->show_touch) {
        int tx = cx + (int)(cos(a->touch_angle) * (r - 36));
        int ty = cy + (int)(sin(a->touch_angle) * (r - 36));
        HBRUSH tb = CreateSolidBrush(accent);
        HGDIOBJ ob = SelectObject(hdc, tb);
        Ellipse(hdc, tx - 7, ty - 7, tx + 7, ty + 7);
        SelectObject(hdc, ob);
        DeleteObject(tb);
    }

    SelectObject(hdc, old_font);
    DeleteObject(ui_font);
}

static void toggle_battery_passthrough(AppState *a) {
    a->battery_passthrough = !a->battery_passthrough;
    vpod_battery_setting_save(a->settings_path, a->battery_passthrough);
    battery_publish(a);
    InvalidateRect(a->hwnd, NULL, FALSE);
}

static void apply_host_volume(AppState *a) {
    if (a->wasapi)
        vpod_wasapi_set_host_volume(a->wasapi, a->host_muted ? 0.0f : (float)a->host_volume_pct / 100.0f);
}

static void set_host_volume_pct(AppState *a, int pct, int persist) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    a->host_volume_pct = pct;
    if (pct > 0) a->host_muted = 0;
    apply_host_volume(a);
    if (persist) vpod_settings_set_int(a->settings_path, "host_volume", pct);
    InvalidateRect(a->hwnd, NULL, FALSE);
}

static void toggle_host_mute(AppState *a) {
    a->host_muted = !a->host_muted;
    apply_host_volume(a);
    InvalidateRect(a->hwnd, NULL, FALSE);
}

static void set_host_volume_from_x(AppState *a, int x, int persist) {
    int span = a->tb.vol_track.w > 1 ? a->tb.vol_track.w - 1 : 1;
    set_host_volume_pct(a, (x - a->tb.vol_track.x) * 100 / span, persist);
}

/* 1 = precision touchpad, 2 = regular mouse, 0 = unknown/other. Dynamic lookup
 * keeps the host loadable where GetCurrentInputMessageSource is absent. */
static int current_input_source(void) {
    static int resolved = 0;
    static BOOL (WINAPI *fn)(INPUT_MESSAGE_SOURCE *) = NULL;
    if (!resolved) {
        resolved = 1;
        HMODULE u = GetModuleHandleA("user32.dll");
        if (u) fn = (BOOL (WINAPI *)(INPUT_MESSAGE_SOURCE *))(void (*)(void))GetProcAddress(u, "GetCurrentInputMessageSource");
    }
    if (!fn) return 0;
    INPUT_MESSAGE_SOURCE src;
    memset(&src, 0, sizeof src);
    if (!fn(&src)) return 0;
    if (src.deviceType == IMDT_TOUCHPAD) return 1;
    if (src.deviceType == IMDT_MOUSE) return 2;
    return 0;
}

static void register_touchpad_capable(void) {
    HMODULE u = GetModuleHandleA("user32.dll");
    if (!u) return;
    typedef BOOL (WINAPI *RegFn)(BOOL);
    RegFn fn = (RegFn)(void (*)(void))GetProcAddress(u, MAKEINTRESOURCEA(2688));
    if (!fn) fn = (RegFn)(void (*)(void))GetProcAddress(u, "RegisterTouchpadCapableThread");
    if (fn) fn(TRUE);
}

/* The folder drive the catalog tool writes into, and VDISK for the runner. */
static void gm_drive_folder(AppState *a, char *out, size_t cap) {
    const char *vdisk = getenv("VDISK");
    if (vdisk && *vdisk) { snprintf(out, cap, "%s", vdisk); return; }
    const char *folder = getenv("VPOD_FOLDER");
    if (folder && *folder) {
        snprintf(out, cap, "%s", folder);
        vpod_win_setenv("VDISK", out, 1);
        return;
    }
    if (a->storage_location[0]) {
        static char store[STORE_PATH];
        if (storage_claim(a, a->storage_location, store, sizeof store) == 0) {
            snprintf(out, cap, "%s", store);
            vpod_win_setenv("VDISK", out, 1);
            return;
        }
    }
    const char *profile = getenv("USERPROFILE");
    if (profile && *profile) snprintf(out, cap, "%s\\Music\\vPod", profile);
    else snprintf(out, cap, "vPodDrive");
    vpod_win_setenv("VDISK", out, 1);
}

/* Numeric install progress (C12): the catalog tool's stage/apply run on a
 * worker thread while the host paints a determinate percent from the
 * downloaded payload bytes and the phase, then restarts the guest. */
typedef struct {
    AppState *a;
    int   job;        /* 1 catalog change, 2 install from file, 3 update all */
    int   remove;
    char  kind[12];
    char  id[48];
    char  path[700];
    char  drive[MAX_PATH];
} InstallJob;

static InstallJob g_job;

static void install_tick(AppState *a);
static void install_finish(AppState *a);

static DWORD WINAPI install_worker_proc(LPVOID arg) {
    (void)arg;
    AppState *a = g_job.a;
    char out[1024];
    out[0] = '\0';
    int rc;
    InterlockedExchange(&a->install_phase, VPOD_INSTALL_STAGING);
    if (g_job.job == 1)
        rc = vpod_ext_catalog_cmd2(&a->ext, g_job.remove ? "--remove" : "--stage", g_job.kind, g_job.id, out, sizeof out);
    else if (g_job.job == 2)
        rc = vpod_ext_catalog_cmd2(&a->ext, "--install-file", g_job.path, NULL, out, sizeof out);
    else
        rc = vpod_ext_catalog_cmd2(&a->ext, "--update-all", NULL, NULL, out, sizeof out);
    if (rc == 0 && g_job.job == 3) {
        int staged = 0;
        const char *tab = strchr(out, '\t');
        if (tab) staged = atoi(tab + 1);
        if (staged <= 0) {
            snprintf(a->install_error, sizeof a->install_error, "Everything is already up to date.");
            InterlockedExchange(&a->install_result, 2); /* nothing to do */
            PostMessageA(a->hwnd, WM_VPOD_INSTALL_DONE, 0, 0);
            return 0;
        }
        snprintf(a->install_subject, sizeof a->install_subject, "%d item%s", staged, staged == 1 ? "" : "s");
    }
    if (rc == 0) {
        InterlockedExchange(&a->install_phase, VPOD_INSTALL_APPLYING);
        rc = vpod_ext_catalog_cmd2(&a->ext, "--apply", g_job.drive, NULL, out, sizeof out);
    }
    if (rc != 0) {
        const char *why = strncmp(out, "error\t", 6) == 0 ? out + 6
                        : "Could not apply the change. Check the network connection and try again.";
        snprintf(a->install_error, sizeof a->install_error, "%s", why);
        InterlockedExchange(&a->install_result, -1);
        InterlockedExchange(&a->install_phase, VPOD_INSTALL_FAILED);
    } else {
        InterlockedExchange(&a->install_result, 0);
    }
    PostMessageA(a->hwnd, WM_VPOD_INSTALL_DONE, 0, 0);
    return 0;
}

static void install_begin(AppState *a, int job, const char *kind, const char *id,
                          int remove, const char *name, const char *path, long long total_bytes) {
    if (a->install_phase != VPOD_INSTALL_IDLE) return;
    a->install_job = job;
    a->install_remove = remove;
    snprintf(a->install_kind, sizeof a->install_kind, "%s", kind ? kind : "");
    snprintf(a->install_id, sizeof a->install_id, "%s", id ? id : "");
    snprintf(a->install_subject, sizeof a->install_subject, "%s", name ? name : "");
    snprintf(a->install_path, sizeof a->install_path, "%s", path ? path : "");
    a->install_total = total_bytes;
    a->install_pct = 0;
    a->install_bytes_done = -1;
    a->install_bytes_total = -1;
    a->install_eta_sec = -1;
    {
        char ddir[400];
        vpod_data_dir(ddir, sizeof ddir);
        snprintf(a->install_progress_path, sizeof a->install_progress_path, "%s\\install-progress", ddir);
        DeleteFileA(a->install_progress_path);
        vpod_win_setenv("VPOD_PROGRESS_FILE", a->install_progress_path, 1);
    }
    a->install_error[0] = '\0';
    a->install_result = -1;
    a->install_was_running = a->runner_proc != NULL;
    a->install_started_ms = (int)GetTickCount();
    stop_runner(a);
    g_job.a = a;
    g_job.job = job;
    g_job.remove = remove;
    snprintf(g_job.kind, sizeof g_job.kind, "%s", a->install_kind);
    snprintf(g_job.id, sizeof g_job.id, "%s", a->install_id);
    snprintf(g_job.path, sizeof g_job.path, "%s", a->install_path);
    gm_drive_folder(a, g_job.drive, sizeof g_job.drive);
    InterlockedExchange(&a->install_phase, VPOD_INSTALL_STAGING);
    SetTimer(a->hwnd, TIMER_INSTALL, 100, NULL);
    InvalidateRect(a->hwnd, NULL, FALSE);
    a->install_thread = CreateThread(NULL, 0, install_worker_proc, NULL, 0, NULL);
}

static void install_tick(AppState *a) {
    int phase = a->install_phase;
    if (phase == VPOD_INSTALL_IDLE || phase == VPOD_INSTALL_FAILED ||
        phase == VPOD_INSTALL_DONE || phase == VPOD_INSTALL_RESTARTING) return;
    int elapsed = (int)GetTickCount() - a->install_started_ms;
    long long have = 0;
    int parsed = 0;
    if (a->install_progress_path[0]) {
        FILE *pf = fopen(a->install_progress_path, "r");
        if (pf) {
            char line[256] = "";
            if (fgets(line, sizeof line, pf)) {
                VpodInstallRecord rec;
                if (vpod_install_parse_record(line, &rec)) {
                    a->install_pct = rec.percent;
                    a->install_bytes_done = rec.bytes_done;
                    a->install_bytes_total = rec.bytes_total;
                    a->install_eta_sec = rec.eta_seconds;
                    parsed = 1;
                }
            }
            fclose(pf);
        }
    }
    if (parsed) {
        InvalidateRect(a->hwnd, &a->screen_rect, FALSE);
        return;
    }
    if (phase == VPOD_INSTALL_STAGING && a->install_total > 0 && a->install_id[0]) {
        char ddir[400], p[900];
        vpod_data_dir(ddir, sizeof ddir);
        const char *ext = strcmp(a->install_kind, "extension") == 0 ? "rvx" : "zip";
        snprintf(p, sizeof p, "%s\\staged\\%s.%s", ddir, a->install_id, ext);
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExA(p, GetFileExInfoStandard, &fa))
            have = ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    }
    int pct = vpod_install_percent(phase, have, a->install_total, elapsed);
    if (pct >= 0) {
        a->install_pct = pct;
        InvalidateRect(a->hwnd, &a->screen_rect, FALSE);
    }
}

static void install_finish(AppState *a) {
    KillTimer(a->hwnd, TIMER_INSTALL);
    if (a->install_thread) {
        WaitForSingleObject(a->install_thread, 1000);
        CloseHandle(a->install_thread);
        a->install_thread = NULL;
    }
    int rc = a->install_result;
    if (rc == 0) {
        InterlockedExchange(&a->install_phase, VPOD_INSTALL_RESTARTING);
        a->install_pct = 95;
        InvalidateRect(a->hwnd, NULL, FALSE);
        if (a->install_was_running) start_runner(a);
        a->install_pct = 100;
        InterlockedExchange(&a->install_phase, VPOD_INSTALL_DONE);
        InvalidateRect(a->hwnd, NULL, FALSE);
        char msg[700];
        if (a->install_remove)
            snprintf(msg, sizeof msg, a->install_was_running ? "Removed %s \xE2\x80\x94 vPod restarted."
                                                             : "Removed %s.", a->install_subject);
        else
            snprintf(msg, sizeof msg, a->install_was_running
                     ? "Installed %s \xE2\x80\x94 vPod restarted to finish.\n\nYour music and settings are kept."
                     : "Installed %s.", a->install_subject);
        MessageBoxA(a->hwnd, msg, "Get More", MB_OK | MB_ICONINFORMATION);
    } else if (rc == 2) {
        if (a->install_was_running) start_runner(a);
        a->install_pct = 100;
        MessageBoxA(a->hwnd, a->install_error, "Update Installed Homebrew", MB_OK | MB_ICONINFORMATION);
    } else {
        InterlockedExchange(&a->install_phase, VPOD_INSTALL_FAILED);
        InvalidateRect(a->hwnd, NULL, FALSE);
        char msg[700];
        const char *what = a->install_remove ? "remove" : (a->install_job == 3 ? "update" : "install");
        snprintf(msg, sizeof msg, "Could not %s %s:\n%s", what, a->install_subject,
                 a->install_error[0] ? a->install_error : "Check the network connection and try again.");
        MessageBoxA(a->hwnd, msg, "Get More", MB_OK | MB_ICONWARNING);
    }
    if (a->play_mode && !a->play_running) play_reload(a);
    InterlockedExchange(&a->install_phase, VPOD_INSTALL_IDLE);
    a->install_job = 0;
    InvalidateRect(a->hwnd, NULL, FALSE);
}

/* Ask before anything changes (docs/GUEST-RESTART-NOTICES.md), then show
 * the progress card while the catalog tool stages and applies the change. */
static void gm_change(AppState *a, const char *kind, const char *id, int remove, const char *name) {
    char q[900];
    if (remove)
        snprintf(q, sizeof q, "Remove %s?\n\nvPod will restart after removing it.\n\n"
                 "Choose OK to remove and restart, or Cancel to leave it for later.", name);
    else
        snprintf(q, sizeof q, "Install %s?\n\nvPod will restart to finish installing it. "
                 "Your music and settings are kept.\n\n"
                 "Choose OK to install and restart, or Cancel to leave it for later.", name);
    if (MessageBoxA(a->hwnd, q, "Get More", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    long long bytes = 0;
    for (int i = 0; i < a->gm_count; i++)
        if (strcmp(a->gm_rows[i].id, id) == 0 && strcmp(a->gm_rows[i].kind, kind) == 0)
            bytes = a->gm_rows[i].bytes;
    install_begin(a, 1, kind, id, remove, name, NULL, bytes);
}

/* Games > Install from File...: pick an unencrypted zip or .ipg bundle,
 * check it the way the RepriseOS homebrew installer accepts a package,
 * ask, then install it with the progress card. */
static void gm_install_path(AppState *a, const char *file) {
    char out[1024];
    if (vpod_ext_catalog_cmd2(&a->ext, "--inspect-file", file, NULL, out, sizeof out) != 0) {
        const char *why = strncmp(out, "error\t", 6) == 0 ? out + 6
                          : "That file is not a zip or .ipg game bundle.";
        MessageBoxA(a->hwnd, why, "Install from File", MB_OK | MB_ICONWARNING);
        return;
    }
    char kind[16] = "", id[48] = "", name[64] = "";
    if (sscanf(out, "ok\t%15[^\t]\t%47[^\t]\t%63[^\n]", kind, id, name) != 3) {
        MessageBoxA(a->hwnd, "That file is not a zip or .ipg game bundle.",
                    "Install from File", MB_OK | MB_ICONWARNING);
        return;
    }
    char q[900];
    snprintf(q, sizeof q, "Install %s?\n\nvPod will restart to finish installing it. "
             "Your music and settings are kept.\n\n"
             "Choose OK to install and restart, or Cancel to leave it for later.", name);
    if (MessageBoxA(a->hwnd, q, "Install from File", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    long long bytes = 0;
    if (GetFileAttributesExA(file, GetFileExInfoStandard, &fa))
        bytes = ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    install_begin(a, 2, kind, id, 0, name, file, bytes);
}

static void gm_install_file(AppState *a) {
    char file[MAX_PATH];
    file[0] = '\0';
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = a->hwnd;
    ofn.lpstrFilter = "Game bundles (*.zip;*.ipg)\0*.zip;*.ipg\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = sizeof file;
    ofn.lpstrTitle = "Install a Game from a File";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameA(&ofn)) return;
    gm_install_path(a, file);
}

/* Update every installed RepriseOS extension, game and app that has a newer
 * version in the catalog (C11): the catalog tool stages each one and the
 * host applies the whole set behind the same progress card. */
static void gm_update_all(AppState *a) {
    if (a->install_phase != VPOD_INSTALL_IDLE) return;
    if (a->store_build) {
        MessageBoxA(a->hwnd,
                    "Online updates are off in the Store edition. Reprise Games and game zips are imported from Developer Menu or vPod Play > Add More.",
                    "Update Installed Homebrew", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (MessageBoxA(a->hwnd,
                    "Update every installed RepriseOS extension, game and app that has a newer version in the catalog?\n\n"
                    "vPod stops the guest while the files update and restarts it afterwards.",
                    "Update Installed Homebrew", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    install_begin(a, 3, "extension", "", 0, "homebrew", NULL, 0);
}

/* Import Calendar (.ics)...: pick a local calendar, stop the guest, copy it
 * into <drive>/Calendars/<own name>.ics with the shared C helper, then start
 * the guest again. */
static void calendar_import_path(AppState *a, const char *file) {
    char drive[MAX_PATH];
    gm_drive_folder(a, drive, sizeof drive);
    int was_running = a->runner_proc != NULL;
    stop_runner(a);
    char saved[160] = "", err[256] = "";
    int rc = vpod_calendar_import_file(drive, file, saved, sizeof saved, err, sizeof err);
    if (was_running) start_runner(a);
    if (rc != 0) {
        char msg[700];
        snprintf(msg, sizeof msg, "Could not import calendar:\n%.500s",
                 err[0] ? err : "That file is not a valid .ics calendar.");
        MessageBoxA(a->hwnd, msg, "Calendars", MB_OK | MB_ICONWARNING);
    } else {
        char msg[700];
        snprintf(msg, sizeof msg, was_running
                 ? "Imported %s \xE2\x80\x94 vPod restarted to show it in Calendars."
                 : "Imported %s into Calendars on the vPod drive.", saved);
        MessageBoxA(a->hwnd, msg, "Calendars", MB_OK | MB_ICONINFORMATION);
    }
}

static void calendar_import_file(AppState *a) {
    char file[MAX_PATH];
    file[0] = '\0';
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = a->hwnd;
    ofn.lpstrFilter = "Calendar files (*.ics)\0*.ics\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = sizeof file;
    ofn.lpstrTitle = "Import Calendar (.ics)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameA(&ofn)) return;
    calendar_import_path(a, file);
}

static void handle_drop_file(AppState *a, const char *path) {
    if (!path || !*path) return;
    const char *base = strrchr(path, '\\');
    const char *alt = strrchr(path, '/');
    if (alt && (!base || alt > base)) base = alt;
    base = base ? base + 1 : path;
    const char *ext = strrchr(base, '.');
    if (ext && (_stricmp(ext, ".zip") == 0 || _stricmp(ext, ".ipg") == 0)) {
        gm_install_path(a, path);
        return;
    }
    if (ext && _stricmp(ext, ".ics") == 0) {
        calendar_import_path(a, path);
        return;
    }
    if (_stricmp(base, "reprise.bin") == 0) {
        char dir[600], dst[760];
        const char *dd = getenv("VPOD_DATA_DIR");
        if (dd && *dd) snprintf(dir, sizeof dir, "%s", dd);
        else exe_dir(dir, sizeof dir);
        if (!dir[0]) return;
        if (MessageBoxA(a->hwnd,
                        "Replace reprise.bin with the dropped firmware file and restart?",
                        "Import Firmware", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
        int was_running = a->runner_proc != NULL;
        stop_runner(a);
        snprintf(dst, sizeof dst, "%s\\reprise.bin", dir);
        if (!CopyFileA(path, dst, FALSE)) {
            MessageBoxA(a->hwnd, "Could not copy reprise.bin into the vPod data folder.",
                        "Import Firmware", MB_OK | MB_ICONWARNING);
            if (was_running) start_runner(a);
            return;
        }
        if (a->store_build) a->dev_unlocked = 1;
        a->system = SYS_REPRISE;
        a->repriseos = 1;
        if (a->play_mode && !a->play_running) play_reload(a);
        else if (was_running) start_runner(a);
        InvalidateRect(a->hwnd, NULL, FALSE);
        return;
    }
    MessageBoxA(a->hwnd, "Drop a .zip or .ipg game, a .ics calendar, or reprise.bin.",
                "Unsupported File", MB_OK | MB_ICONINFORMATION);
}

typedef struct {
    WORD  wButtons;
    BYTE  bLeftTrigger;
    BYTE  bRightTrigger;
    SHORT sThumbLX;
    SHORT sThumbLY;
    SHORT sThumbRX;
    SHORT sThumbRY;
} VpodXInputGamepad;

typedef struct {
    DWORD             dwPacketNumber;
    VpodXInputGamepad Gamepad;
} VpodXInputState;

static void gamepad_poll(AppState *a) {
    typedef DWORD (WINAPI *GetStateFn)(DWORD, VpodXInputState *);
    static int resolved = 0;
    static GetStateFn fn = NULL;
    if (!resolved) {
        resolved = 1;
        HMODULE mod = LoadLibraryA("xinput1_4.dll");
        if (!mod) mod = LoadLibraryA("xinput9_1_0.dll");
        if (mod) fn = (GetStateFn)(void (*)(void))GetProcAddress(mod, "XInputGetState");
    }
    if (!fn) return;
    VpodXInputState st;
    memset(&st, 0, sizeof st);
    if (fn(0, &st) != ERROR_SUCCESS) {
        memset(&a->gpad, 0, sizeof a->gpad);
        return;
    }
    VpodGamepadAction acts[16];
    int n = vpod_gamepad_step(&a->gpad, st.Gamepad.wButtons,
                              st.Gamepad.bLeftTrigger, st.Gamepad.sThumbRX,
                              st.Gamepad.sThumbRY, acts, 16);
    for (int i = 0; i < n; i++) {
        if (acts[i].kind == VPOD_PAD_ACT_QUICK_MENU) {
            POINT pt = { a->body_rect.left + 20, a->body_rect.top + 20 };
            ClientToScreen(a->hwnd, &pt);
            show_quick_menu_at(a, pt, 1);
        } else if (acts[i].kind == VPOD_PAD_ACT_REWIND_BACK) {
            if (a->gaming_extras && a->runner_proc) gaming_send(a, "rewind", "back");
        } else if (acts[i].kind == VPOD_PAD_ACT_BYTE) {
            if (a->play_mode && !a->play_running) {
                if (acts[i].value == 'q') play_select(a, -1);
                else if (acts[i].value == 'e') play_select(a, 1);
                else if (acts[i].value == '\n') play_launch_selected(a);
                else if (acts[i].value == 'M') play_enter(a, 0);
            } else if (!a->hold_on) {
                send_byte(a, (unsigned char)acts[i].value);
            }
        }
    }
}

/* ---------- vPod Play games shelf ---------- */

static int play_casecmp(const char *a, const char *b)
{
    while (*a && *b) {
        int ca = (unsigned char)*a, cb = (unsigned char)*b;
        if (ca >= 'A' && ca <= 'Z') ca += 'a' - 'A';
        if (cb >= 'A' && cb <= 'Z') cb += 'a' - 'A';
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static int play_cmp(const void *x, const void *y)
{
    const VpodPlayGame *a = (const VpodPlayGame *)x;
    const VpodPlayGame *b = (const VpodPlayGame *)y;
    return play_casecmp(a->name, b->name);
}

static void play_metadata_path(char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    const char *env = getenv("VPOD_GAMES_METADATA");
    if (env && *env) { snprintf(out, cap, "%s", env); return; }
    char exe[600];
    exe_dir(exe, sizeof exe);
    char probe[760];
    if (exe[0]) {
        snprintf(probe, sizeof probe, "%s\\games\\clickwheel-games\\metadata.json", exe);
        if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) { snprintf(out, cap, "%s", probe); return; }
    }
    snprintf(probe, sizeof probe, "games\\clickwheel-games\\metadata.json");
    if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) snprintf(out, cap, "%s", probe);
}

static void play_rvx_source(char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    const char *env = getenv("VPOD_PLAY_RVX");
    if (env && *env) { snprintf(out, cap, "%s", env); return; }
    char exe[600];
    exe_dir(exe, sizeof exe);
    if (exe[0]) {
        snprintf(out, cap, "%s\\play-launcher.rvx", exe);
        if (GetFileAttributesA(out) != INVALID_FILE_ATTRIBUTES) return;
    }
    snprintf(out, cap, "play-launcher.rvx");
}

static void play_load_icon(AppState *a, const VpodPlayGame *g)
{
    a->play_icon_valid = 0;
    a->play_icon_id[0] = '\0';
    if (!g || !g->icon[0]) return;
    int w = 0, h = 0, comp = 0;
    unsigned char *rgba = stbi_load(g->icon, &w, &h, &comp, 4);
    if (!rgba || w <= 0 || h <= 0) { if (rgba) stbi_image_free(rgba); return; }
    const int DW = 96, DH = 72;
    for (int y = 0; y < DH; y++)
        for (int x = 0; x < DW; x++)
            a->play_icon[y * DW + x] = 0xff20242cu; /* neutral letterbox */
    double sw = (double)DW / (double)w, sh = (double)DH / (double)h;
    double scale = sw < sh ? sw : sh;
    int dw = (int)(w * scale + 0.5), dh = (int)(h * scale + 0.5);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int ox = (DW - dw) / 2, oy = (DH - dh) / 2;
    for (int y = 0; y < dh; y++) {
        for (int x = 0; x < dw; x++) {
            int sx = x * w / dw, sy = y * h / dh;
            const unsigned char *p = rgba + ((size_t)sy * (size_t)w + (size_t)sx) * 4;
            a->play_icon[(oy + y) * DW + ox + x] =
                0xff000000u | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
        }
    }
    stbi_image_free(rgba);
    a->play_icon_valid = 1;
    snprintf(a->play_icon_id, sizeof a->play_icon_id, "%s", g->id);
}

static RECT play_rect(int x, int y, int w, int h) { RECT r = { x, y, x + w, y + h }; return r; }
static RECT play_list_rect(const AppState *a)
{
    return play_rect(a->screen_rect.left + 6, a->screen_rect.top + 30, 128, a->screen_rect.bottom - a->screen_rect.top - 62);
}
static RECT play_detail_rect(const AppState *a)
{
    return play_rect(a->screen_rect.left + 140, a->screen_rect.top + 30,
                     a->screen_rect.right - a->screen_rect.left - 146,
                     a->screen_rect.bottom - a->screen_rect.top - 62);
}
static RECT play_add_rect(const AppState *a)
{
    return play_rect(a->screen_rect.right - 94, a->screen_rect.bottom - 26, 88, 20);
}

static void play_clamp(AppState *a)
{
    if (a->play_count <= 0) { a->play_sel = 0; a->play_top = 0; return; }
    if (a->play_sel >= a->play_count) a->play_sel = a->play_count - 1;
    if (a->play_sel < 0) a->play_sel = 0;
    const int visible = 8;
    if (a->play_top > a->play_sel) a->play_top = a->play_sel;
    if (a->play_sel >= a->play_top + visible) a->play_top = a->play_sel - visible + 1;
    if (a->play_top < 0) a->play_top = 0;
}

static void play_reload(AppState *a)
{
    char drive[MAX_PATH];
    gm_drive_folder(a, drive, sizeof drive);
    char dir[700];
    snprintf(dir, sizeof dir, "%s\\Reprise\\Games", drive);
    int count = 0;
    WIN32_FIND_DATAA fd;
    char pattern[760];
    snprintf(pattern, sizeof pattern, "%s\\*", dir);
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            if (count >= VPOD_PLAY_MAX_GAMES) break;
            char bundle[760];
            snprintf(bundle, sizeof bundle, "%s\\%s", dir, fd.cFileName);
            VpodPlayGame g;
            if (vpod_play_read_bundle(bundle, fd.cFileName, &g) == 0)
                a->play_games[count++] = g;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (count > 1) qsort(a->play_games, (size_t)count, sizeof a->play_games[0], play_cmp);
    a->play_count = count;
    char meta[760];
    play_metadata_path(meta, sizeof meta);
    if (meta[0] && count > 0) vpod_play_enrich(a->play_games, count, meta);
    play_clamp(a);
    if (count > 0) play_load_icon(a, &a->play_games[a->play_sel]);
    else { a->play_icon_valid = 0; a->play_icon_id[0] = '\0'; }
}

static void play_stage_request(AppState *a, const VpodPlayGame *g)
{
    char drive[MAX_PATH];
    gm_drive_folder(a, drive, sizeof drive);
    char dir[760], path[900];
    snprintf(dir, sizeof dir, "%s\\Reprise\\Data\\Extensions\\play-launcher", drive);
    ensure_dir_win(dir);
    /* Drop the previous boot's status so an old "exit" never ends this one. */
    snprintf(path, sizeof path, "%s\\status", dir);
    DeleteFileA(path);
    a->play_status[0] = '\0';
    snprintf(path, sizeof path, "%s\\request", dir);
    FILE *f = fopen(path, "wb");
    if (f) { fprintf(f, "%s\n", g->id); fclose(f); }
    play_seed_usb_debug(a, drive);
    snprintf(dir, sizeof dir, "%s\\Reprise\\Extensions", drive);
    ensure_dir_win(dir);
    char src[700], dst[900];
    play_rvx_source(src, sizeof src);
    snprintf(dst, sizeof dst, "%s\\play-launcher.rvx", dir);
    if (src[0] && GetFileAttributesA(src) != INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA(dst) == INVALID_FILE_ATTRIBUTES)
        CopyFileA(src, dst, TRUE);
    /* The companion extension keeps USB Debug on after a guest settings reset. */
    char exed[600];
    exe_dir(exed, sizeof exed);
    snprintf(src, sizeof src, "%s\\play-usb-debug.rvx", exed);
    snprintf(dst, sizeof dst, "%s\\play-usb-debug.rvx", dir);
    if (exed[0] && GetFileAttributesA(src) != INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA(dst) == INVALID_FILE_ATTRIBUTES)
        CopyFileA(src, dst, TRUE);
}

static void play_enter(AppState *a, int on)
{
    vpod_settings_set_bool(a->settings_path, "play_mode", on ? 1 : 0);
    if (on) {
        stop_runner(a);
        a->play_mode = 1;
        a->play_running = 0;
        a->play_status[0] = '\0';
        a->play_launch_name[0] = '\0';
        {
            char drive[MAX_PATH];
            gm_drive_folder(a, drive, sizeof drive);
            play_seed_usb_debug(a, drive);
        }
        play_reload(a);
        InvalidateRect(a->hwnd, NULL, FALSE);
    } else {
        a->play_mode = 0;
        a->play_running = 0;
        start_runner(a);
        InvalidateRect(a->hwnd, NULL, FALSE);
    }
}

static void play_launch_selected(AppState *a)
{
    if (a->play_count <= 0) {
        MessageBoxA(a->hwnd, "No games installed yet. Choose Add More to install a game zip.",
                    "vPod Play", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (a->system != SYS_REPRISE) {
        int can_classic = 0;
        if (!a->store_build) {
            can_classic = 1;
        } else {
            char probe[760];
            const char *dd = getenv("VPOD_DATA_DIR");
            if (dd && *dd) {
                snprintf(probe, sizeof probe, "%s\\reprise.bin", dd);
                if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) can_classic = 1;
                snprintf(probe, sizeof probe, "%s\\osos.bin", dd);
                if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) can_classic = 1;
            }
            if (can_classic) a->dev_unlocked = 1;
        }
        if (!can_classic) {
            MessageBoxA(a->hwnd,
                        "Import a firmware zip from Quick Menu > Developer Menu first, then open vPod Play again.",
                        "vPod Play", MB_OK | MB_ICONINFORMATION);
            return;
        }
        a->system = SYS_REPRISE;
        a->repriseos = 1;
    }
    VpodPlayGame g = a->play_games[a->play_sel];
    play_stage_request(a, &g);
    snprintf(a->play_launch_name, sizeof a->play_launch_name, "%s", g.name);
    a->play_running = 1;
    start_runner(a);
    InvalidateRect(a->hwnd, NULL, FALSE);
}

static void play_back_to_shelf(AppState *a)
{
    stop_runner(a);
    a->play_running = 0;
    play_reload(a);
    InvalidateRect(a->hwnd, NULL, FALSE);
}

static void play_add_more(AppState *a)
{
    if (a->store_build) {
        gm_install_file(a);
    } else {
        POINT pt = { a->screen_rect.left, a->screen_rect.bottom };
        ClientToScreen(a->hwnd, &pt);
        show_get_more_at(a, pt);
    }
    if (a->play_mode && !a->play_running) { play_reload(a); InvalidateRect(a->hwnd, NULL, FALSE); }
}

static void play_select(AppState *a, int delta)
{
    if (a->play_count <= 0) return;
    a->play_sel = (a->play_sel + delta + a->play_count) % a->play_count;
    play_clamp(a);
    play_load_icon(a, &a->play_games[a->play_sel]);
    InvalidateRect(a->hwnd, NULL, FALSE);
}

static void play_key(AppState *a, WPARAM wp)
{
    switch (wp) {
    case 'W': case VK_UP:    play_select(a, -1); break;
    case 'S': case VK_DOWN:  play_select(a, 1); break;
    case VK_RETURN:          play_launch_selected(a); break;
    case ' ':                play_add_more(a); break;
    case VK_BACK: case VK_ESCAPE: play_enter(a, 0); break;
    default: break;
    }
}

static int play_pointer_down(AppState *a, int x, int y)
{
    if (!a->play_mode || a->play_running) return 0;
    POINT pt = { x, y };
    RECT sr = { a->screen_rect.left, a->screen_rect.top, a->screen_rect.right, a->screen_rect.bottom };
    if (!PtInRect(&sr, pt)) return 0;
    RECT add = play_add_rect(a);
    if (PtInRect(&add, pt)) { play_add_more(a); return 1; }
    RECT list = play_list_rect(a);
    if (PtInRect(&list, pt)) {
        int row = (y - list.top) / 20;
        int index = a->play_top + row;
        if (index >= 0 && index < a->play_count) {
            if (index == a->play_sel) play_launch_selected(a);
            else { a->play_sel = index; play_clamp(a); play_load_icon(a, &a->play_games[a->play_sel]); InvalidateRect(a->hwnd, NULL, FALSE); }
        }
        return 1;
    }
    RECT detail = play_detail_rect(a);
    if (PtInRect(&detail, pt)) { play_launch_selected(a); return 1; }
    return 1;
}

static void paint_play_shelf(AppState *a, HDC hdc)
{
    COLORREF text, dim, face, edge, ring, accent, fallback;
    win_palette(a, &text, &dim, &face, &edge, &ring, &accent, &fallback);
    RECT panel = a->screen_rect;
    draw_round_rect(hdc, panel, 6, face, edge);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, text);
    RECT title = { panel.left + 10, panel.top + 5, panel.left + 180, panel.top + 25 };
    DrawTextA(hdc, "vPod Play", -1, &title, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    char count[32];
    snprintf(count, sizeof count, "%d game%s", a->play_count, a->play_count == 1 ? "" : "s");
    RECT cr = { panel.left + 180, panel.top + 5, panel.right - 10, panel.top + 25 };
    SetTextColor(hdc, dim);
    DrawTextA(hdc, count, -1, &cr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    RECT list = play_list_rect(a);
    RECT detail = play_detail_rect(a);
    if (a->play_count <= 0) {
        RECT msg = { panel.left + 24, panel.top + 70, panel.right - 24, panel.top + 140 };
        SetTextColor(hdc, dim);
        DrawTextA(hdc, "No games installed yet.\r\nChoose Add More to install a game zip.", -1, &msg,
                  DT_CENTER | DT_WORDBREAK);
    } else {
        const int visible = 8, row_h = 20;
        for (int row = 0; row < visible; row++) {
            int index = a->play_top + row;
            if (index >= a->play_count) break;
            RECT rr = play_rect(list.left, list.top + row * row_h, list.right - list.left, row_h - 2);
            int selected = index == a->play_sel;
            if (selected) draw_round_rect(hdc, rr, 6, accent, accent);
            SetTextColor(hdc, selected ? RGB(255, 255, 255) : text);
            char line[160];
            snprintf(line, sizeof line, "%s%s%s", a->play_games[index].name,
                     a->play_games[index].version[0] ? "  " : "",
                     a->play_games[index].version);
            RECT tr = { rr.left + 6, rr.top, rr.right - 4, rr.bottom };
            DrawTextA(hdc, line, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        const VpodPlayGame *g = &a->play_games[a->play_sel];
        RECT icon_r = play_rect(detail.left, detail.top, 96, 72);
        draw_round_rect(hdc, icon_r, 6, mix_color(face, edge, 40), edge);
        if (a->play_icon_valid && strcmp(a->play_icon_id, g->id) == 0) {
            BITMAPINFO bmi;
            memset(&bmi, 0, sizeof bmi);
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = 96;
            bmi.bmiHeader.biHeight = -72;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(hdc, COLORONCOLOR);
            StretchDIBits(hdc, icon_r.left, icon_r.top, 96, 72, 0, 0, 96, 72,
                          a->play_icon, &bmi, DIB_RGB_COLORS, SRCCOPY);
        } else {
            SetTextColor(hdc, dim);
            DrawTextA(hdc, "No artwork", -1, &icon_r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        int tx = detail.left;
        RECT nr = { tx, icon_r.bottom + 4, detail.right, icon_r.bottom + 36 };
        SetTextColor(hdc, text);
        DrawTextA(hdc, g->name, -1, &nr, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
        RECT dr = { tx, icon_r.bottom + 38, detail.right, icon_r.bottom + 54 };
        SetTextColor(hdc, dim);
        char devline[180];
        snprintf(devline, sizeof devline, "%s%s%s", g->developer[0] ? g->developer : "Unknown developer",
                 g->released[0] ? " - " : "", g->released);
        DrawTextA(hdc, devline, -1, &dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT dsr = { tx, icon_r.bottom + 56, detail.right, detail.bottom };
        if (g->version[0]) {
            char vline[64];
            snprintf(vline, sizeof vline, "Version %s", g->version);
            DrawTextA(hdc, vline, -1, &dr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        DrawTextA(hdc, g->description, -1, &dsr, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
    }

    RECT add = play_add_rect(a);
    draw_round_rect(hdc, add, 8, mix_color(face, edge, 35), edge);
    SetTextColor(hdc, text);
    DrawTextA(hdc, "Add More", -1, &add, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RECT hint = { panel.left + 10, panel.bottom - 26, add.left - 6, panel.bottom };
    SetTextColor(hdc, dim);
    DrawTextA(hdc, "Enter: Play   Space: Add More   Esc: Back", -1, &hint,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void show_get_more_at(AppState *a, POINT screen_pt) {
    if (!get_more_supported(a)) return;
    char drive[MAX_PATH];
    gm_drive_folder(a, drive, sizeof drive);
    /* Refresh the online catalogs first so newly listed RepriseOS homebrew
     * games appear without waiting for the cache TTL. Best effort: offline
     * keeps the cached catalog. */
    char ignore[64];
    vpod_ext_catalog_cmd2(&a->ext, "--refresh-catalog", NULL, NULL, ignore, sizeof ignore);
    char text[32768];
    text[0] = '\0';
    if (vpod_ext_catalog_cmd2(&a->ext, "--list", "all", NULL, text, sizeof text) != 0) text[0] = '\0';
    int count = vpod_get_more_parse(text, a->gm_rows, 128);
    a->gm_count = count;
    int updates = vpod_get_more_update_count(a->gm_rows, count);
    HMENU menu = CreatePopupMenu();
    AppendMenuA(menu, MF_STRING | MF_DISABLED, 0, "Choose an item to install or remove it");
    /* Games is ONE combined list of RepriseOS homebrew and click-wheel
     * archive games sorted by name; Apps and Extensions are their own groups. */
    static const char *const kinds[3] = { "games", "app", "extension" };
    static const char *const titles[3] = { "Games", "Apps", "Extensions" };
    int game_idx[128];
    int game_n = 0;
    for (int i = 0; i < count && game_n < 128; i++)
        if (strcmp(a->gm_rows[i].kind, "game") == 0 || strcmp(a->gm_rows[i].kind, "clickwheel") == 0)
            game_idx[game_n++] = i;
    for (int i = 1; i < game_n; i++) {
        int v = game_idx[i], j = i - 1;
        while (j >= 0 && _stricmp(a->gm_rows[game_idx[j]].name, a->gm_rows[v].name) > 0) {
            game_idx[j + 1] = game_idx[j];
            j--;
        }
        game_idx[j + 1] = v;
    }
    for (int k = 0; k < 3; k++) {
        HMENU sub = CreatePopupMenu();
        int n = 0;
        if (k == 0) {
            for (int g = 0; g < game_n; g++) {
                int i = game_idx[g];
                char title[160];
                const char *suffix = strcmp(a->gm_rows[i].state, "update") == 0 ? "  [Update available]"
                                   : (strcmp(a->gm_rows[i].state, "staged") == 0 ? "  \xE2\x80\x94 Restart needed" : "");
                snprintf(title, sizeof title, "%s  %s%s", a->gm_rows[i].name, a->gm_rows[i].version, suffix);
                UINT flags = MF_STRING | ((strcmp(a->gm_rows[i].state, "installed") == 0 ||
                                           strcmp(a->gm_rows[i].state, "update") == 0) ? MF_CHECKED : 0);
                AppendMenuA(sub, flags, 400 + i, title);
                n++;
            }
            if (n == 0) {
                AppendMenuA(sub, MF_STRING | MF_DISABLED, 0,
                            "The catalog could not be reached \xE2\x80\x94 check the network connection");
            } else {
                AppendMenuA(sub, MF_SEPARATOR, 0, NULL);
            }
            AppendMenuA(sub, MF_STRING, 490, "Install from File\xE2\x80\xA6");
            n++;
        } else {
            for (int i = 0; i < count; i++) {
                if (strcmp(a->gm_rows[i].kind, kinds[k]) != 0) continue;
                char title[160];
                const char *suffix = strcmp(a->gm_rows[i].state, "update") == 0 ? "  [Update available]"
                                   : (strcmp(a->gm_rows[i].state, "staged") == 0 ? "  \xE2\x80\x94 Restart needed" : "");
                snprintf(title, sizeof title, "%s  %s%s", a->gm_rows[i].name, a->gm_rows[i].version, suffix);
                UINT flags = MF_STRING | ((strcmp(a->gm_rows[i].state, "installed") == 0 ||
                                           strcmp(a->gm_rows[i].state, "update") == 0) ? MF_CHECKED : 0);
                AppendMenuA(sub, flags, 400 + i, title);
                n++;
            }
        }
        if (n > 0) AppendMenuA(menu, MF_POPUP, (UINT_PTR)sub, titles[k]);
        else DestroyMenu(sub);
    }
    if (!a->store_build) {
        char uptitle[96];
        if (updates > 0) snprintf(uptitle, sizeof uptitle, "Update Installed Homebrew (%d available)\xE2\x80\xA6", updates);
        else snprintf(uptitle, sizeof uptitle, "Update Installed Homebrew\xE2\x80\xA6");
        AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuA(menu, MF_STRING, 491, uptitle);
    }
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                             screen_pt.x, screen_pt.y, 0, a->hwnd, NULL);
    DestroyMenu(menu);
    if (cmd == 490) { gm_install_file(a); return; }
    if (cmd == 491) { gm_update_all(a); return; }
    if (cmd >= 400 && cmd < 400 + count) {
        int idx = cmd - 400;
        int remove = strcmp(a->gm_rows[idx].state, "installed") == 0;
        gm_change(a, a->gm_rows[idx].kind, a->gm_rows[idx].id, remove, a->gm_rows[idx].name);
    }
}

/* The Quick Menu's "Storage Location...": a folder dialog over every drive
 * Windows shows (a microSD card included, whatever filesystem it carries).
 * The claim writes only .vpod-store metadata; the runner restarts onto the
 * chosen folder (or a legacy nested store drive) right away. */
static void choose_storage_location(AppState *a) {
    BROWSEINFOA bi;
    char display[MAX_PATH], picked[MAX_PATH];
    memset(&bi, 0, sizeof bi);
    bi.hwndOwner = a->hwnd;
    bi.pszDisplayName = display;
    bi.lpszTitle = "This folder becomes the vPod drive; vPod keeps its metadata in .vpod-store inside it.\n"
                   "Existing files are visible to the guest, so pick a dedicated folder, not your Music library.\n"
                   "Pick a drive (a microSD card included) or a folder on it:";
#ifndef BIF_USENEWUI
#define BIF_USENEWUI (BIF_EDITBOX | BIF_NEWDIALOGSTYLE)
#endif
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_USENEWUI;
    LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
    if (!pidl) return;
    int ok = SHGetPathFromIDListA(pidl, picked);
    CoTaskMemFree(pidl);
    if (!ok) {
        MessageBoxA(a->hwnd, "That location is not a folder on this PC.",
                    "Storage Location", MB_OK | MB_ICONWARNING);
        return;
    }
    char drive[STORE_PATH];
    if (storage_claim(a, picked, drive, sizeof drive) != 0) {
        char msg[600];
        snprintf(msg, sizeof msg, "Could not use that location:\n%s\n\nNothing was changed.",
                 a->storage_note);
        MessageBoxA(a->hwnd, msg, "Storage Location", MB_OK | MB_ICONWARNING);
        return;
    }
    snprintf(a->storage_location, sizeof a->storage_location, "%s", picked);
    settings_set_str(a->settings_path, "storage_location", a->storage_location);
    start_runner(a);
    InvalidateRect(a->hwnd, NULL, FALSE);
    char msg[900];
    snprintf(msg, sizeof msg,
             "vPod now uses %s.\nThe folder itself is the drive; vPod keeps metadata in .vpod-store inside it "
             "and files already there are visible to the guest.\nTo go back to vPod's own folder, open the "
             "Quick Menu and pick Use Default vPod Folder.", drive);
    MessageBoxA(a->hwnd, msg, "Storage Location saved", MB_OK | MB_ICONINFORMATION);
}

/* The recovery dialog for a drive place that is gone (card ejected, stick
 * unplugged, folder deleted): re-pick a folder, fall back to vPod's own
 * folder, or carry on. Nothing is erased and the firmware choice is
 * untouched. Returns 1 when a guest was started here. */
static int recover_drive_if_needed(AppState *a, int at_boot) {
    char drive[STORE_PATH];
    if (!a->storage_location[0]) return 0;
    if (storage_claim(a, a->storage_location, drive, sizeof drive) == 0) return 0;
    int res = MessageBoxA(a->hwnd,
        "The folder or card that held vPod's library is no longer there - "
        "it was ejected, unplugged, moved, or deleted.\n\n"
        "vPod stopped cleanly and nothing outside vPod's store was touched.\n\n"
        "Yes: choose another folder. No: use vPod's own folder. "
        "Cancel: leave vPod as it is.",
        "vPod's drive is gone", MB_YESNOCANCEL | MB_ICONWARNING);
    if (res == IDYES) {
        choose_storage_location(a);
    } else if (res == IDNO) {
        a->storage_location[0] = '\0';
        settings_set_str(a->settings_path, "storage_location", "");
        start_runner(a);
    } else if (at_boot) {
        start_runner(a);
    }
    return a->runner_proc ? 1 : 0;
}

/* One 2 s tick: the store drive the guest is using must still be there.
 * Gone means stop the guest the normal way and offer the recovery dialog. */
static void drive_watch_tick(AppState *a) {
    if (!a->runner_proc || !a->drive_watch_path[0]) return;
    if (GetFileAttributesA(a->drive_watch_path) != INVALID_FILE_ATTRIBUTES) return;
    a->drive_watch_path[0] = '\0';
    stop_runner(a);
    if (!recover_drive_if_needed(a, 0) && !a->runner_proc)
        MessageBoxA(a->hwnd,
            "vPod stopped. Set up its drive again to continue "
            "(Quick Menu > Storage Location...).",
            "vPod stopped", MB_OK | MB_ICONINFORMATION);
}

/* Forward-declared menu action: pick a drive or a folder for vPod's store
 * (the Quick Menu's "Storage Location..."). Lives before show_quick_menu_at
 * but after the store helpers. */
static void choose_storage_location(AppState *a);

static int pick_zip_file(HWND owner, const char *title, char *out, size_t cap)
{
    if (!out || cap < 2) return 0;
    out[0] = '\0';
    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = "Firmware or game zip (*.zip)\0*.zip\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = out;
    ofn.nMaxFile = (DWORD)cap;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameA(&ofn) ? 1 : 0;
}

static void show_quick_menu_at(AppState *a, POINT screen_pt, int include_quit) {
    HMENU menu = CreatePopupMenu();
    /* One iPod Classic row: the stock firmware is not offered here, the
     * RepriseOS toggle below decides what it boots. */
    for (int i = 0; i < SYS_COUNT; i++) {
        if (!system_allowed(a, (VpodSystem)i)) continue;
        if ((VpodSystem)i == SYS_OSOS) continue;
        UINT flags = MF_STRING | ((int)a->system == i ? MF_CHECKED : 0);
        AppendMenuA(menu, flags, 100 + i, SYS_NAMES[i]);
    }
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    if (a->system == SYS_REPRISE && (!a->store_build || a->dev_unlocked)) {
        /* Same visibility as Linux: hidden in locked Store builds, shown
         * once the Developer Menu unlocked firmware import. */
        AppendMenuA(menu, MF_STRING | (a->repriseos ? MF_CHECKED : 0), 214,
                    "RepriseOS (stock Classic firmware when off)");
    }
    AppendMenuA(menu, MF_STRING | (a->accurate_mode ? MF_CHECKED : 0), 205,
                "Accurate Mode (64 MB strict)");
    AppendMenuA(menu, MF_STRING | (a->hold_on ? MF_CHECKED : 0), 206, "Hold Switch");
    AppendMenuA(menu, MF_STRING | (a->trackpad_wheel_enabled ? MF_CHECKED : 0), 208,
                "Trackpad Wheel Mode");
    AppendMenuA(menu, MF_STRING | (a->mouse_lock_enabled ? MF_CHECKED : 0), 209, "Mouse Lock");
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    /* vPod Play is its own variety (started with VPOD_PLAY=1 or --play): the
     * regular vPod Quick Menu has no vPod Play row. */
    if (a->play_mode) {
        AppendMenuA(menu, MF_STRING | MF_CHECKED, 217, "Leave vPod Play (full vPod)");
        if (a->play_running)
            AppendMenuA(menu, MF_STRING, 218, "Back to vPod Play Shelf");
        AppendMenuA(menu, MF_STRING | (a->play_expose ? MF_CHECKED : 0), 219,
                    "Expose Full Firmware in Play");
    }
    AppendMenuA(menu, MF_STRING | (a->gaming_extras ? MF_CHECKED : 0), 220,
                "Gaming Extras (save states, pause, rewind)");
    if (a->gaming_extras) {
        HMENU gx = CreatePopupMenu();
        AppendMenuA(gx, MF_STRING, 221, a->gaming.paused ? "Resume" : "Pause");
        AppendMenuA(gx, MF_STRING, 222, "Quick Save");
        AppendMenuA(gx, MF_STRING, 223, "Quick Load");
        AppendMenuA(gx, MF_STRING, 224, "Save Slot 1");
        AppendMenuA(gx, MF_STRING, 225, "Load Slot 1");
        AppendMenuA(gx, MF_STRING, 226, "Save Slot 2");
        AppendMenuA(gx, MF_STRING, 227, "Load Slot 2");
        AppendMenuA(gx, MF_STRING, 228, "Save Slot 3");
        AppendMenuA(gx, MF_STRING, 229, "Load Slot 3");
        AppendMenuA(gx, MF_SEPARATOR, 0, NULL);
        AppendMenuA(gx, MF_STRING, 230, "Step Back");
        AppendMenuA(gx, MF_STRING, 231, "Step Forward");
        AppendMenuA(gx, MF_STRING | (a->gaming_rewind_held ? MF_CHECKED : 0), 232, "Rewind Hold");
        AppendMenuA(menu, MF_POPUP, (UINT_PTR)gx, "Gaming Extras");
    }
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuA(menu, MF_STRING, 200, "Sync Folder to iTunesDB...");
    AppendMenuA(menu, MF_STRING, 201, "YouTube Music (Host Bridge)");
    AppendMenuA(menu, MF_STRING, 202, "Get More\xE2\x80\xA6");
    AppendMenuA(menu, MF_STRING, 216, "Import Calendar (.ics)...");
    AppendMenuA(menu, MF_STRING, 203, "Update RepriseOS & Extensions\xE2\x80\xA6");
    if (!a->store_build)
        AppendMenuA(menu, MF_STRING, 233, "Update Installed Homebrew\xE2\x80\xA6");
    AppendMenuA(menu, MF_STRING | (a->backdrop_acrylic ? MF_CHECKED : 0), 204, "Acrylic Backdrop");
    AppendMenuA(menu, MF_STRING | (a->battery_passthrough ? MF_CHECKED : 0), 207,
                "Battery Status Passthrough");
    AppendMenuA(menu, MF_STRING, 212, "Storage Location...");
    if (a->storage_location[0])
        AppendMenuA(menu, MF_STRING, 213, "Use Default vPod Folder");
    if (a->store_build) {
        HMENU dev = CreatePopupMenu();
        AppendMenuA(dev, MF_STRING, 210, "Install Firmware Zip (OSOS 2.0.5 / Rockbox)...");
        AppendMenuA(dev, MF_STRING, 211, "Import Reprise Games Zip...");
        AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuA(menu, MF_POPUP, (UINT_PTR)dev, "Developer Menu");
    }
    if (include_quit) {
        AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuA(menu, MF_STRING, 299, "Quit");
    }
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                             screen_pt.x, screen_pt.y, 0, a->hwnd, NULL);
    DestroyMenu(menu);

    if (cmd >= 100 && cmd < 100 + SYS_COUNT) {
        a->system = (VpodSystem)(cmd - 100);
        start_runner(a);
        InvalidateRect(a->hwnd, NULL, FALSE);
    } else if (cmd == 200) {
        const char *src = getenv("VPOD_SYNC_SRC");
        const char *mnt = getenv("VPOD_SYNC_MNT");
        if (!mnt || !*mnt) mnt = getenv("VPOD_FOLDER");
        if (!src || !*src || !mnt || !*mnt) {
            MessageBoxA(a->hwnd,
                        "Set VPOD_SYNC_SRC and VPOD_SYNC_MNT (or VPOD_FOLDER) to choose what to sync.",
                        "Sync Folder to iTunesDB", MB_OK | MB_ICONINFORMATION);
        } else if (MessageBoxA(a->hwnd,
                               "The iPod stops while the library updates.\n\nContinue?",
                               "Sync Folder to iTunesDB",
                               MB_YESNO | MB_ICONQUESTION) == IDYES) {
            /* The library rewrite needs the guest stopped: it reads the
             * database at boot and may write it back mid-sync. */
            stop_runner(a);
            int n = vpod_sync_folder(src, mnt, getenv("VPOD_TOOLS_DIR"));
            start_runner(a);
            InvalidateRect(a->hwnd, NULL, FALSE);
            if (n >= 0) {
                char msg[96];
                snprintf(msg, sizeof msg, "Library updated: %d track(s).", n);
                MessageBoxA(a->hwnd, msg, "Sync Folder to iTunesDB",
                            MB_OK | MB_ICONINFORMATION);
            } else {
                MessageBoxA(a->hwnd, "Could not update the library.",
                            "Sync Folder to iTunesDB", MB_OK | MB_ICONWARNING);
            }
        }
    } else if (cmd == 201) {
        char out[512];
        vpod_ext_youtube_cmd(&a->ext, "auth-state", NULL, out, sizeof out);
    } else if (cmd == 202) {
        show_get_more_at(a, screen_pt);
    } else if (cmd == 203) {
        if (a->store_build) {
            MessageBoxA(a->hwnd,
                        "Online updates are off in the Store edition. Use Developer Menu > Install Firmware Zip to import firmware.\n\nReprise Games and game zips are imported from Developer Menu or vPod Play > Add More.",
                        "Update RepriseOS & Extensions", MB_OK | MB_ICONINFORMATION);
        } else if (MessageBoxA(a->hwnd,
                               "Update RepriseOS and the vPod extensions from GitHub now?\n\nvPod stops the guest while the files update and keeps a backup.",
                               "Update RepriseOS & Extensions",
                               MB_YESNO | MB_ICONQUESTION) == IDYES) {
            char drive[MAX_PATH];
            gm_drive_folder(a, drive, sizeof drive);
            int was_running = a->runner_proc != NULL;
            int was_play_game = a->play_mode && a->play_running;
            stop_runner(a);
            char out[2048];
            out[0] = '\0';
            int rc = vpod_ext_catalog_cmd(&a->ext, "--update-reprise", drive, out, sizeof out);
            if (was_play_game) {
                a->play_running = 0;
                play_reload(a);
            } else if (was_running) {
                start_runner(a);
            } else if (a->play_mode) {
                play_reload(a);
            }
            InvalidateRect(a->hwnd, NULL, FALSE);
            if (rc == 0) {
                MessageBoxA(a->hwnd,
                            "RepriseOS and the vPod extensions are up to date.\n\nThe new files apply the next time the iPod starts.",
                            "Update RepriseOS & Extensions", MB_OK | MB_ICONINFORMATION);
            } else {
                char msg[900];
                const char *why = out[0] ? out : "Check the network connection and try again.";
                snprintf(msg, sizeof msg, "Could not update:\n%s", why);
                MessageBoxA(a->hwnd, msg, "Update RepriseOS & Extensions",
                            MB_OK | MB_ICONWARNING);
            }
        }
    } else if (cmd == 217) {
        play_enter(a, !a->play_mode);
    } else if (cmd == 218) {
        play_back_to_shelf(a);
    } else if (cmd == 219) {
        a->play_expose = !a->play_expose;
        vpod_settings_set_bool(a->settings_path, "play_expose", a->play_expose);
        InvalidateRect(a->hwnd, NULL, FALSE);
    } else if (cmd == 220) {
        /* Gaming Extras switch: takes effect the next time the guest starts. */
        a->gaming_extras = !a->gaming_extras;
        vpod_gaming_setting_save(a->settings_path, a->gaming_extras);
        start_runner(a);
        InvalidateRect(a->hwnd, NULL, FALSE);
        MessageBoxA(a->hwnd, a->gaming_extras
                    ? "Gaming Extras is on: save states, pause and rewind are available from the Quick Menu and apply now."
                    : "Gaming Extras is off. It applies the next time the iPod starts.",
                    "Gaming Extras", MB_OK | MB_ICONINFORMATION);
    } else if (cmd >= 221 && cmd <= 232) {
        if (cmd == 221) gaming_send(a, a->gaming.paused ? "resume" : "pause", NULL);
        else if (cmd == 222) gaming_send(a, "save", "quick");
        else if (cmd == 223) gaming_send(a, "load", "quick");
        else if (cmd == 224) gaming_send(a, "save", "slot1");
        else if (cmd == 225) gaming_send(a, "load", "slot1");
        else if (cmd == 226) gaming_send(a, "save", "slot2");
        else if (cmd == 227) gaming_send(a, "load", "slot2");
        else if (cmd == 228) gaming_send(a, "save", "slot3");
        else if (cmd == 229) gaming_send(a, "load", "slot3");
        else if (cmd == 230) gaming_send(a, "rewind", "back");
        else if (cmd == 231) gaming_send(a, "rewind", "fwd");
        else if (cmd == 232) {
            a->gaming_rewind_held = !a->gaming_rewind_held;
            gaming_send(a, "rewind", a->gaming_rewind_held ? "on" : "off");
            InvalidateRect(a->hwnd, NULL, FALSE);
        }
    } else if (cmd == 233) {
        gm_update_all(a);
    } else if (cmd == 204) {
        a->backdrop_acrylic = !a->backdrop_acrylic;
        /* Acrylic off = the FallbackColor solid from the recipe. */
        if (!a->backdrop_acrylic) {
            DWORD none = DWMSBT_NONE;
            DwmSetWindowAttribute(a->hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &none, sizeof none);
            set_window_accent(a->hwnd, VPOD_ACCENT_DISABLED);
            a->material_solid = 1;
            InvalidateRect(a->hwnd, NULL, TRUE);
        } else {
            apply_window_material(a);
        }
    } else if (cmd == 214) {
        /* The RepriseOS toggle: what iPod Classic boots. A restart applies
         * it, like a system switch. */
        a->repriseos = !a->repriseos;
        vpod_settings_set_bool(a->settings_path, "repriseos", a->repriseos);
        start_runner(a);
        InvalidateRect(a->hwnd, NULL, FALSE);
    } else if (cmd == 205) {
        a->accurate_mode = !a->accurate_mode;
        start_runner(a);
        InvalidateRect(a->hwnd, NULL, FALSE);
    } else if (cmd == 206) {
        toggle_hold(a);
    } else if (cmd == 207) {
        toggle_battery_passthrough(a);
    } else if (cmd == 208) {
        a->trackpad_wheel_enabled = !a->trackpad_wheel_enabled;
        vpod_settings_set_bool(a->settings_path, "trackpad_wheel", a->trackpad_wheel_enabled);
        if (!a->trackpad_wheel_enabled && a->cap_mode == 1) capture_end(a);
    } else if (cmd == 209) {
        a->mouse_lock_enabled = !a->mouse_lock_enabled;
        vpod_settings_set_bool(a->settings_path, "mouse_lock", a->mouse_lock_enabled);
        if (!a->mouse_lock_enabled && a->cap_mode == 2) capture_end(a);
    } else if (cmd == 210) {
        char zip[MAX_PATH];
        const char *env = getenv("VPOD_FIRMWARE_ZIP");
        int ok = 0;
        if (env && *env) { snprintf(zip, sizeof zip, "%s", env); ok = 1; }
        else ok = pick_zip_file(a->hwnd, "Install Firmware Zip (OSOS 2.0.5 / Rockbox)", zip, sizeof zip);
        if (ok) {
            char out[1024];
            out[0] = '\0';
            if (vpod_ext_catalog_cmd(&a->ext, "--install-firmware", zip, out, sizeof out) == 0) {
                a->dev_unlocked = 1;
                if (a->play_mode && !a->play_running) {
                    play_reload(a);
                    InvalidateRect(a->hwnd, NULL, FALSE);
                }
                if (MessageBoxA(a->hwnd,
                                "Firmware installed.\n\nIt runs when the guest restarts. Restart now?",
                                "Developer Menu",
                                MB_YESNO | MB_ICONINFORMATION) == IDYES) {
                    if (a->play_mode) play_enter(a, 0);
                    else start_runner(a);
                }
            } else {
                char msg[900];
                const char *why = strncmp(out, "error\t", 6) == 0 ? out + 6 : "That zip does not hold a supported firmware file.";
                snprintf(msg, sizeof msg, "Could not install the firmware:\n%s", why);
                MessageBoxA(a->hwnd, msg, "Developer Menu", MB_OK | MB_ICONWARNING);
            }
        }
    } else if (cmd == 211) {
        char zip[MAX_PATH];
        const char *env = getenv("VPOD_GAMES_ZIP");
        int ok = 0;
        if (env && *env) { snprintf(zip, sizeof zip, "%s", env); ok = 1; }
        else ok = pick_zip_file(a->hwnd, "Import Reprise Games Zip", zip, sizeof zip);
        if (ok) {
            char drive[MAX_PATH];
            gm_drive_folder(a, drive, sizeof drive);
            char out[1024];
            out[0] = '\0';
            if (vpod_ext_catalog_cmd(&a->ext, "--install-games", zip, out, sizeof out) == 0) {
                if (a->play_mode && !a->play_running) {
                    play_reload(a);
                    InvalidateRect(a->hwnd, NULL, FALSE);
                }
                if (MessageBoxA(a->hwnd,
                                "Games imported.\n\nThey appear when the guest restarts. Restart now?",
                                "Developer Menu",
                                MB_YESNO | MB_ICONINFORMATION) == IDYES) {
                    if (a->play_mode) play_enter(a, 0);
                    else start_runner(a);
                }
            } else {
                char msg[900];
                const char *why = strncmp(out, "error\t", 6) == 0 ? out + 6 : "That zip does not hold a game bundle.";
                snprintf(msg, sizeof msg, "Could not import the games:\n%s", why);
                MessageBoxA(a->hwnd, msg, "Developer Menu", MB_OK | MB_ICONWARNING);
            }
        }
    } else if (cmd == 216) {
        calendar_import_file(a);
    } else if (cmd == 212) {
        choose_storage_location(a);
    } else if (cmd == 213) {
        a->storage_location[0] = '\0';
        a->storage_note[0] = '\0';
        settings_set_str(a->settings_path, "storage_location", "");
        start_runner(a);
        InvalidateRect(a->hwnd, NULL, FALSE);
        MessageBoxA(a->hwnd, "vPod is back on its own drive folder.\n"
                    "Everything in the previous location is untouched.",
                    "Storage Location", MB_OK | MB_ICONINFORMATION);
    } else if (cmd == 299) {
        PostMessageA(a->hwnd, WM_CLOSE, 0, 0);
    }
}

static void show_system_menu(AppState *a) {
    layout_toolbar(a);
    POINT pt = { a->tb.sys.x, a->tb.sys.y + a->tb.sys.h };
    ClientToScreen(a->hwnd, &pt);
    show_quick_menu_at(a, pt, 0);
}

static void apply_actions(AppState *a, const VpodInputAction *acts, int n) {
    static const unsigned char dn[5] = { 0, 'M', 'F', 'P', 'B' };
    static const unsigned char up[5] = { 0, 'm', 'f', 'p', 'b' };
    for (int i = 0; i < n; i++) {
        switch (acts[i].kind) {
        case VPOD_ACT_TOUCH_POS:
            send_touch_pos(a, acts[i].value);
            break;
        case VPOD_ACT_TOUCH_LIFT:
            send_byte(a, '&');
            break;
        case VPOD_ACT_SELECT:
            send_byte(a, '\n');
            Sleep(a->action_delay_ms);
            send_byte(a, 0);
            break;
        case VPOD_ACT_SECTOR:
            if (acts[i].value >= 1 && acts[i].value <= 4) {
                send_byte(a, dn[acts[i].value]);
                Sleep(a->action_delay_ms);
                send_byte(a, up[acts[i].value]);
            }
            break;
        default:
            break;
        }
    }
}

static void capture_center_screen(AppState *a, POINT *out) {
    POINT c = { WIN_W / 2, WIN_H / 2 };
    ClientToScreen(a->hwnd, &c);
    *out = c;
}

/* QEMU-style click-to-capture: Trackpad Wheel Mode (mode 1) or the opt-in
 * Mouse Lock (mode 2) hides and confines the pointer and maps relative
 * motion onto the virtual click wheel. Any key, right-click, focus loss or a
 * real mouse move (trackpad mode) releases it. */
static void capture_begin(AppState *a, int mode) {
    if (a->cap_mode) return;
    GetCursorPos(&a->cap_cursor);
    RECT cr;
    GetClientRect(a->hwnd, &cr);
    MapWindowPoints(a->hwnd, NULL, (POINT *)&cr, 2);
    ClipCursor(&cr);
    POINT c;
    capture_center_screen(a, &c);
    SetCursorPos(c.x, c.y);
    ShowCursor(FALSE);
    a->cap_cursor_hidden = 1;
    vpod_vwheel_relative_begin(&a->vwheel);
    a->cap_mode = mode;
    a->capture_skip = 1;
    a->dragging_wheel = 0;
    a->dragging_volume = 0;
    a->wheel_moved = 0;
    a->press_sector = 0;
    a->show_touch = 0;
    InvalidateRect(a->hwnd, NULL, FALSE);
}

static void capture_end(AppState *a) {
    if (!a->cap_mode) return;
    if (a->vwheel.ring_active) send_byte(a, '&');
    ClipCursor(NULL);
    if (a->cap_cursor_hidden) {
        ShowCursor(TRUE);
        a->cap_cursor_hidden = 0;
    }
    SetCursorPos(a->cap_cursor.x, a->cap_cursor.y);
    vpod_vwheel_reset(&a->vwheel);
    a->cap_mode = 0;
    InvalidateRect(a->hwnd, NULL, FALSE);
}

static void abort_pointer(AppState *a) {
    if (a->press_sector == 5) send_byte(a, 0);
    else if (a->dragging_wheel && a->wheel_moved) send_byte(a, '&');
    vpod_press_reset(&a->sys_press);
    a->dragging_volume = 0;
    a->press_sector = 0;
    a->dragging_wheel = 0;
    a->wheel_moved = 0;
    a->show_touch = 0;
    ReleaseCapture();
    InvalidateRect(a->hwnd, NULL, FALSE);
}

static void app_pointer_down(AppState *a, int x, int y, int from_touch) {
    layout_toolbar(a);
    VpodToolbar *tb = &a->tb;
    RECT hr = rect_of(tb->hold), sr = rect_of(tb->sys), mr = rect_of(tb->mute),
         br = rect_of(tb->battery), str = rect_of(tb->settings), pr = rect_of(tb->plus),
         cr = rect_of(tb->close), tr = rect_of(tb->toolbar);
    POINT pt = { x, y };
    if (PtInRect(&cr, pt)) { PostMessageA(a->hwnd, WM_CLOSE, 0, 0); return; }
    if (PtInRect(&hr, pt)) { toggle_hold(a); return; }
    if (PtInRect(&sr, pt)) {
        if (from_touch) { show_system_menu(a); return; }
        /* Mouse: wait for the release so a drag can move the window instead. */
        vpod_press_down(&a->sys_press, x, y);
        SetCapture(a->hwnd);
        InvalidateRect(a->hwnd, NULL, FALSE);
        return;
    }
    if (tb->plus_visible && PtInRect(&pr, pt)) {
        POINT sp = { pr.left, pr.bottom };
        ClientToScreen(a->hwnd, &sp);
        show_get_more_at(a, sp);
        return;
    }
    if (PtInRect(&str, pt)) {
        POINT sp = { str.left, str.bottom };
        ClientToScreen(a->hwnd, &sp);
        show_quick_menu_at(a, sp, 0);
        return;
    }
    if (PtInRect(&br, pt)) { toggle_battery_passthrough(a); return; }
    if (PtInRect(&mr, pt)) { toggle_host_mute(a); return; }
    if (x >= tb->vol_track.x - 2 && x < tb->vol_track.x + tb->vol_track.w + 2 &&
        y >= mr.top && y < mr.bottom) {
        a->dragging_volume = 1;
        set_host_volume_from_x(a, x, 0);
        return;
    }
    if (!from_touch && PtInRect(&tr, pt)) {
        ReleaseCapture();
        SendMessageA(a->hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        return;
    }
    if (a->play_mode && !a->play_running) { play_pointer_down(a, x, y); return; }
    if (a->hold_on) return;
    int s = hit_sector(a, x, y);
    if (s == 5) {
        a->press_sector = 5;
        send_byte(a, '\n');
        SetCapture(a->hwnd);
        InvalidateRect(a->hwnd, NULL, FALSE);
    } else if (PtInRect(&a->body_rect, pt)) {
        /* Capacitive wheel on ring or anywhere on body (touch friendly). */
        a->press_sector = (s >= 1 && s <= 4) ? s : 0;
        a->dragging_wheel = 1;
        a->wheel_moved = 0;
        a->wheel_down_x = x;
        a->wheel_down_y = y;
        a->wheel_down_pos = touch_pos_from_xy(a, x, y);
        a->wheel_pos = a->wheel_down_pos;
        a->touch_angle = atan2((double)(y - a->wheel_center.y),
                               (double)(x - a->wheel_center.x));
        a->show_touch = 1;
        SetCapture(a->hwnd);
        InvalidateRect(a->hwnd, NULL, FALSE);
    } else if (!from_touch) {
        ReleaseCapture();
        SendMessageA(a->hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    }
}

static void app_pointer_move(AppState *a, int x, int y) {
    if (a->dragging_volume) {
        set_host_volume_from_x(a, x, 0);
        return;
    }
    if (a->sys_press.active) {
        if (vpod_press_move(&a->sys_press, x, y)) {
            /* Hand the drag to the native move loop (the pill's press state
             * stays lit until the loop returns). */
            ReleaseCapture();
            SendMessageA(a->hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            vpod_press_reset(&a->sys_press);
            InvalidateRect(a->hwnd, NULL, FALSE);
        }
        return;
    }
    if (a->dragging_wheel && !a->hold_on) {
        if (!a->clicker_on) return;
        if (!a->wheel_moved &&
            abs(x - a->wheel_down_x) + abs(y - a->wheel_down_y) >= 3) {
            a->wheel_moved = 1;
            a->press_sector = 0;
            send_touch_pos(a, a->wheel_down_pos);
            a->wheel_pos = a->wheel_down_pos;
        }
        if (a->wheel_moved) {
            int pos = touch_pos_from_xy(a, x, y);
            a->touch_angle = atan2((double)(y - a->wheel_center.y),
                                   (double)(x - a->wheel_center.x));
            if (pos != a->wheel_pos) {
                a->wheel_pos = pos;
                send_touch_pos(a, pos);
            }
            InvalidateRect(a->hwnd, NULL, FALSE);
        }
    }
}

static void app_pointer_up(AppState *a, int x, int y) {
    if (a->dragging_volume) {
        set_host_volume_from_x(a, x, 1);
        a->dragging_volume = 0;
        return;
    }
    if (a->sys_press.active) {
        int click = vpod_press_up(&a->sys_press);
        ReleaseCapture();
        InvalidateRect(a->hwnd, NULL, FALSE);
        if (click) {
            layout_toolbar(a);
            RECT sr = rect_of(a->tb.sys);
            POINT pt = { x, y };
            if (PtInRect(&sr, pt)) show_system_menu(a);
        }
        return;
    }
    ReleaseCapture();
    if (a->press_sector == 5) {
        send_byte(a, 0);
    } else if (a->dragging_wheel) {
        if (a->wheel_moved) {
            send_byte(a, '&');
        } else if (a->press_sector >= 1 && a->press_sector <= 4) {
            static const unsigned char dn[5] = { 0, 'M', 'F', 'P', 'B' };
            static const unsigned char up[5] = { 0, 'm', 'f', 'p', 'b' };
            send_byte(a, dn[a->press_sector]);
            Sleep(a->action_delay_ms);
            send_byte(a, up[a->press_sector]);
        }
    }
    a->press_sector = 0;
    a->dragging_wheel = 0;
    a->wheel_moved = 0;
    a->show_touch = 0;
    InvalidateRect(a->hwnd, NULL, FALSE);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    AppState *a = &g_app;
    switch (msg) {
    case WM_TIMER:
        if (wp == TIMER_POWER) battery_publish(a);
        if (wp == TIMER_DRIVE) { drive_watch_tick(a); if (a->play_mode) play_poll_status(a); }
        if (wp == TIMER_GAMING) { gaming_read_state(a); if (a->play_mode) play_poll_status(a); }
        if (wp == TIMER_INSTALL) install_tick(a);
        if (wp == TIMER_GAMEPAD) gamepad_poll(a);
        if (wp == TIMER_MEDIA_RELEASE) {
            KillTimer(hwnd, TIMER_MEDIA_RELEASE);
            if (a->pending_release_byte) {
                send_byte(a, (unsigned char)a->pending_release_byte);
                a->pending_release_byte = 0;
            }
        }
        return 0;
    case WM_HOTKEY: {
        int command = vpod_smtc_hotkey_command((unsigned)wp);
        if (command) media_command(a, command);
        return 0;
    }
    case WM_VPOD_MEDIA:
        media_command(a, (int)wp);
        return 0;
    case WM_VPOD_TRACK:
        media_refresh_track(a);
        return 0;
    case WM_VPOD_PLAYSTATE:
        a->media_playing = wp ? 1 : 0;
        media_publish(a);
        return 0;
    case WM_VPOD_GAME_LIFE:
        if (wp != 0 && a->play_mode && a->play_running)
            InvalidateRect(hwnd, &a->screen_rect, FALSE);
        else if (wp == 0 && lp != 0 && a->play_mode && a->play_running && !a->play_expose)
            play_back_to_shelf(a);
        return 0;
    case WM_DROPFILES: {
        HDROP hdrop = (HDROP)wp;
        char path[MAX_PATH];
        path[0] = '\0';
        UINT got = DragQueryFileA(hdrop, 0, path, sizeof path);
        DragFinish(hdrop);
        if (got > 0 && path[0]) handle_drop_file(a, path);
        return 0;
    }
    case WM_VPOD_INSTALL_DONE:
        install_finish(a);
        return 0;
    case WM_ACTIVATE:
        a->media_active = (LOWORD(wp) != WA_INACTIVE) ? 1 : 0;
        return 0;
    case WM_SETTINGCHANGE:
        /* Windows theme or transparency setting moved: re-read the material. */
        apply_window_material(a);
        return 0;
    case WM_POWERBROADCAST:
        /* Battery Saver engages/releases with the power state. */
        apply_window_material(a);
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        paint_window(a, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_RBUTTONUP: {
        if (a->cap_mode) { capture_end(a); return 0; }
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ClientToScreen(hwnd, &pt);
        show_quick_menu_at(a, pt, 1);
        return 0;
    }
    case WM_CONTEXTMENU: {
        if (a->cap_mode) { capture_end(a); return 0; }
        POINT pt;
        if (GET_X_LPARAM(lp) == -1 && GET_Y_LPARAM(lp) == -1) {
            pt.x = a->body_rect.left + 20;
            pt.y = a->body_rect.top + 20;
            ClientToScreen(hwnd, &pt);
        } else {
            pt.x = GET_X_LPARAM(lp);
            pt.y = GET_Y_LPARAM(lp);
        }
        show_quick_menu_at(a, pt, 1);
        return 0;
    }
    case WM_SETCURSOR: {
        if (LOWORD(lp) == HTCLIENT && !a->cap_mode) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            layout_toolbar(a);
            RECT sr = rect_of(a->tb.sys);
            if (PtInRect(&sr, pt)) {
                SetCursor(LoadCursor(NULL, IDC_SIZEALL));
                return TRUE;
            }
        }
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        int src = current_input_source();
        if (a->cap_mode) {
            if (a->cap_mode == 1 && src == 2) {
                /* A regular mouse click takes over from Trackpad Wheel Mode. */
                capture_end(a);
                app_pointer_down(a, x, y, 0);
                return 0;
            }
            vpod_vwheel_press(&a->vwheel);
            return 0;
        }
        layout_toolbar(a);
        RECT tr = rect_of(a->tb.toolbar);
        POINT pt = { x, y };
        if (!PtInRect(&tr, pt) && !a->hold_on && PtInRect(&a->body_rect, pt)) {
            if (src == 1 && a->trackpad_wheel_enabled) { capture_begin(a, 1); return 0; }
            if (src == 2 && a->mouse_lock_enabled) { capture_begin(a, 2); return 0; }
        }
        app_pointer_down(a, x, y, 0);
        return 0;
    }
    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (a->cap_mode) {
            if (a->cap_mode == 1 && current_input_source() == 2) {
                capture_end(a);
                app_pointer_move(a, x, y);
                return 0;
            }
            POINT c;
            capture_center_screen(a, &c);
            int dx = x - WIN_W / 2, dy = y - WIN_H / 2;
            SetCursorPos(c.x, c.y);
            if (a->capture_skip) { a->capture_skip = 0; return 0; }
            if (dx != 0 || dy != 0) {
                VpodInputAction acts[24];
                int n = vpod_vwheel_relative_move(&a->vwheel, (double)dx, (double)dy, acts);
                apply_actions(a, acts, n);
            }
            return 0;
        }
        app_pointer_move(a, x, y);
        return 0;
    }
    case WM_LBUTTONUP: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (a->cap_mode) {
            VpodInputAction acts[8];
            int n = vpod_vwheel_release(&a->vwheel, acts);
            apply_actions(a, acts, n);
            return 0;
        }
        app_pointer_up(a, x, y);
        return 0;
    }
    case WM_POINTERDOWN:
    case WM_POINTERUPDATE:
    case WM_POINTERUP: {
        UINT32 pid = GET_POINTERID_WPARAM(wp);
        POINTER_INFO pi;
        if (!GetPointerInfo(pid, &pi)) return 0;
        if (pi.pointerType != PT_TOUCH) return DefWindowProcA(hwnd, msg, wp, lp);
        POINT pt = pi.ptPixelLocation;
        ScreenToClient(hwnd, &pt);
        if (msg == WM_POINTERDOWN) {
            if (a->touch_id == 0 && !a->cap_mode) {
                a->touch_id = (int)pid;
                app_pointer_down(a, pt.x, pt.y, 1);
            }
        } else if (msg == WM_POINTERUPDATE) {
            if ((UINT32)a->touch_id == pid) app_pointer_move(a, pt.x, pt.y);
        } else if ((UINT32)a->touch_id == pid) {
            app_pointer_up(a, pt.x, pt.y);
            a->touch_id = 0;
        }
        return 0;
    }
    case WM_POINTERCAPTURECHANGED:
        if (a->touch_id) {
            a->touch_id = 0;
            abort_pointer(a);
        }
        return 0;
    case WM_MOUSEWHEEL: {
        short delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (a->play_mode && !a->play_running) { play_select(a, delta > 0 ? -1 : 1); return 0; }
        if (a->hold_on) return 0;
        if (delta > 0) send_byte(a, 'q');
        else if (delta < 0) send_byte(a, 'e');
        return 0;
    }
    case WM_KEYDOWN:
        if (a->cap_mode) { capture_end(a); return 0; }
        if (wp == 'H') {
            if ((lp & (1L << 30)) == 0) toggle_hold(a);
            return 0;
        }
        if (wp == VK_F10) {
            POINT pt = { a->body_rect.left + 20, a->body_rect.top + 20 };
            ClientToScreen(hwnd, &pt);
            show_quick_menu_at(a, pt, 1);
            return 0;
        }
        if (a->play_mode && !a->play_running) {
            if ((lp & (1L << 30)) == 0) play_key(a, wp);
            return 0;
        }
        if (a->hold_on) return 0;
        if ((lp & (1L << 30)) != 0) return 0; /* 1 key press = 1 step */
        switch (wp) {
        case 'W': case VK_UP:     send_byte(a, 'q'); break;
        case 'S': case VK_DOWN:   send_byte(a, 'e'); break;
        case 'A': case VK_LEFT:   send_byte(a, 'B'); break;
        case 'D': case VK_RIGHT:  send_byte(a, 'F'); break;
        case VK_RETURN:           send_byte(a, '\n'); break;
        case VK_SPACE:            send_byte(a, 'P'); break;
        case VK_BACK: case VK_ESCAPE: send_byte(a, 'M'); break;
        default: break;
        }
        return 0;
    case WM_KEYUP:
        if (a->hold_on) return 0;
        switch (wp) {
        case 'A': case VK_LEFT:   send_byte(a, 'b'); break;
        case 'D': case VK_RIGHT:  send_byte(a, 'f'); break;
        case VK_RETURN:           send_byte(a, 0); break;
        case VK_SPACE:            send_byte(a, 'p'); break;
        case VK_BACK: case VK_ESCAPE: send_byte(a, 'm'); break;
        default: break;
        }
        return 0;
    case WM_KILLFOCUS:
        capture_end(a);
        if (a->touch_id) { a->touch_id = 0; abort_pointer(a); }
        if (a->sys_press.active) {
            vpod_press_reset(&a->sys_press);
            ReleaseCapture();
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_DESTROY:
        capture_end(a);
        KillTimer(hwnd, TIMER_POWER);
        KillTimer(hwnd, TIMER_DRIVE);
        KillTimer(hwnd, TIMER_GAMING);
        KillTimer(hwnd, TIMER_INSTALL);
        KillTimer(hwnd, TIMER_MEDIA_RELEASE);
        KillTimer(hwnd, TIMER_GAMEPAD);
        vpod_smtc_shutdown();
        InterlockedExchange(&a->running, 0);
        stop_runner(a);
        vpod_wasapi_close(a->wasapi);
        a->wasapi = NULL;
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE hprev, LPSTR cmdline, int show) {
    (void)hprev;
    memset(&g_app, 0, sizeof g_app);
    InitializeCriticalSection(&g_app.fb_lock);
    init_layout(&g_app);
    g_app.store_build = is_store_build();
    vpod_win_setenv("VPOD_STORE_BUILD", g_app.store_build ? "1" : "0", 1);
    g_app.system = g_app.store_build ? SYS_ROCKBOX : SYS_REPRISE;
    g_app.accurate_mode = 0; /* Performance (Augmented) default */
    g_app.backlight_level = 32;
    {
        /* Packaged builds keep firmware and extensions beside the exe. */
        const char *dd = getenv("VPOD_DATA_DIR");
        if (!dd || !*dd) {
            char ed[600], probe[760];
            exe_dir(ed, sizeof ed);
            int have = 0;
            if (ed[0]) {
                snprintf(probe, sizeof probe, "%s\\reprise.bin", ed);
                if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) have = 1;
                snprintf(probe, sizeof probe, "%s\\osos.bin", ed);
                if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) have = 1;
                snprintf(probe, sizeof probe, "%s\\rockbox.bin", ed);
                if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) have = 1;
            }
            if (have) vpod_win_setenv("VPOD_DATA_DIR", ed, 1);
        }
    }
    resolve_battery_paths(&g_app);
    ensure_parent_dir(g_app.settings_path);
    {
        /* Storage choice: VPOD_DRIVE_LOCATION (explicit) then the saved one. */
        const char *loc = getenv("VPOD_DRIVE_LOCATION");
        if (loc && *loc)
            snprintf(g_app.storage_location, sizeof g_app.storage_location, "%s", loc);
        else
            settings_get_str(g_app.settings_path, "storage_location",
                             g_app.storage_location, sizeof g_app.storage_location);
    }
    g_app.trackpad_wheel_enabled = vpod_settings_get_bool(g_app.settings_path, "trackpad_wheel", 1);
    g_app.mouse_lock_enabled = vpod_settings_get_bool(g_app.settings_path, "mouse_lock", 0);
    /* The RepriseOS toggle: iPod Classic boots RepriseOS (default) or the
     * stock firmware. */
    g_app.repriseos = vpod_settings_get_bool(g_app.settings_path, "repriseos", 1);
    g_app.play_mode = vpod_settings_get_bool(g_app.settings_path, "play_mode", 0);
    {
        /* vPod Play is its own variety: its launcher starts vPod with
         * VPOD_PLAY=1 or --play; the regular app never shows a Play row. */
        const char *play_env = getenv("VPOD_PLAY");
        int play_launch = (play_env && *play_env &&
                           (strcmp(play_env, "1") == 0 || _stricmp(play_env, "true") == 0)) ||
                          (cmdline && strstr(cmdline, "--play") != NULL);
        if (play_launch) g_app.play_mode = 1;
    }
    g_app.play_expose = vpod_settings_get_bool(g_app.settings_path, "play_expose", 0);
    g_app.gaming_extras = vpod_gaming_setting_get(g_app.settings_path, g_app.play_mode);
    g_app.onboarded = vpod_settings_get_int(g_app.settings_path, "onboarded", -1) > 0;
    g_app.host_volume_pct = vpod_settings_get_int(g_app.settings_path, "host_volume", 100);
    if (g_app.host_volume_pct < 0) g_app.host_volume_pct = 0;
    if (g_app.host_volume_pct > 100) g_app.host_volume_pct = 100;
    g_app.action_delay_ms = 40;
    g_app.game_life = 0;
    g_app.clicker_on = 1;
    register_touchpad_capable();
    g_app.battery_passthrough = vpod_battery_setting_load(g_app.settings_path);
    {
        const char *bp = getenv("VPOD_BATTERY_PASSTHROUGH");
        if (bp && *bp)
            g_app.battery_passthrough = !(bp[0] == '0' || bp[0] == 'f' || bp[0] == 'F' ||
                                          bp[0] == 'n' || bp[0] == 'N');
    }
    /* Absent hardware (FM radio, raw USB gadget) stays inactive on Windows */
    vpod_ext_init(&g_app.ext,
                  VPOD_CAP_DISPLAY | VPOD_CAP_TOUCH_WHEEL | VPOD_CAP_KEYBOARD |
                  VPOD_CAP_AUDIO_OUT | VPOD_CAP_STORAGE | VPOD_CAP_CHARGING);

    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = "VpodClassicWindow";
    RegisterClassA(&wc);

    int sx = (GetSystemMetrics(SM_CXSCREEN) - WIN_W) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - WIN_H) / 2;
    const char *title = g_app.store_build ? "Rockbox UI Simulator" : "vPod";
    g_app.hwnd = CreateWindowExA(
        WS_EX_APPWINDOW, "VpodClassicWindow", title,
        WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
        sx, sy, WIN_W, WIN_H, NULL, NULL, hinst, NULL);
    if (!g_app.hwnd) return 1;
    DragAcceptFiles(g_app.hwnd, TRUE);

    apply_window_material(&g_app);
    SetTimer(g_app.hwnd, TIMER_POWER, 1000, NULL);
    SetTimer(g_app.hwnd, TIMER_DRIVE, 2000, NULL);
    SetTimer(g_app.hwnd, TIMER_GAMEPAD, 16, NULL);
    ShowWindow(g_app.hwnd, show);
    UpdateWindow(g_app.hwnd);
    g_app.media_active = 1;
    g_app.media_ready = (vpod_smtc_init(g_app.hwnd, on_media_key, &g_app) == 0);
    /* First run: ask where the library lives before the guest boots (C20). */
    if (!g_app.onboarded && !getenv("VPOD_DRIVE_LOCATION") && !getenv("VPOD_SETTINGS_FILE")) {
        int r = MessageBoxA(g_app.hwnd,
            "Where should vPod keep the iPod's library and settings?\n\n"
            "Yes: choose a folder or a memory card now (it becomes the drive; existing files are kept).\n"
            "No: use vPod's own folder under Music.\n\n"
            "You can change this any time from the Quick Menu's Storage Location.",
            "Welcome to vPod", MB_YESNO | MB_ICONQUESTION);
        if (r == IDYES) choose_storage_location(&g_app);
        vpod_settings_set_bool(g_app.settings_path, "onboarded", 1);
        g_app.onboarded = 1;
    }

    g_app.wasapi = vpod_wasapi_open(44100u);
    apply_host_volume(&g_app);
    InterlockedExchange(&g_app.running, 1);
    g_app.frame_thread = CreateThread(NULL, 0, frame_reader_proc, &g_app, 0, NULL);
    /* A saved drive that is gone (card out, folder moved) gets one clear
     * dialog before the guest boots on the app-owned folder. */
    if (g_app.play_mode) {
        recover_drive_if_needed(&g_app, 1);
        if (!g_app.runner_proc) play_reload(&g_app);
    } else if (!recover_drive_if_needed(&g_app, 1)) {
        start_runner(&g_app);
    }

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    DeleteCriticalSection(&g_app.fb_lock);
    return 0;
}

#endif /* _WIN32 */
