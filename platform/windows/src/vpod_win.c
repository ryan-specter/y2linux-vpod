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

#include "vpod_battery.h"
#include "vpod_extensions.h"
#include "vpod_input.h"
#include "vpod_sync.h"
#include "vpod_wasapi.h"
#include "vpod_win32_shim.h"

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

#ifndef VPOD_STORE_BUILD
#define VPOD_STORE_BUILD 0
#endif

#define WIN_W 456
#define WIN_H 744
#define PI_D  3.14159265358979323846
#define TIMER_POWER 1
#define TIMER_DRIVE 2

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
    VpodGetMoreRow gm_rows[10];
    int            gm_count;
} AppState;

static AppState g_app;

static void layout_toolbar(AppState *a);
static void capture_end(AppState *a);
static void show_get_more_at(AppState *a, POINT screen_pt);
static void show_quick_menu_at(AppState *a, POINT screen_pt, int include_quit);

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
    vpod_win_setenv("VPOD_MACHINE", "classic", 1);
    vpod_win_setenv("VPOD_EMU_MODE", mode_str, 1);
    vpod_win_setenv("VPOD_MODE", mode_str, 1);
    vpod_win_setenv("VPOD_CLASSIC_RAM_MB", a->accurate_mode ? "64" : "96", 1);
    vpod_win_setenv("FRAMES_FIFO", "\\\\.\\pipe\\vpod-frames.fifo", 1);
    vpod_win_setenv("AUDIO_OUT", "-", 1);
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

    /* Non-phone desktop host keeps simulated backlight at 100%, showing a low-level hint. */
    LONG bl = InterlockedCompareExchange(&a->backlight_level, 0, 0);
    if (bl > 0 && bl <= 8) {
        RECT hint = { a->screen_rect.left + 84, a->screen_rect.bottom - 20,
                      a->screen_rect.right - 84, a->screen_rect.bottom - 4 };
        draw_round_rect(hdc, hint, 8, RGB(28, 24, 16), RGB(214, 176, 86));
        SetTextColor(hdc, RGB(255, 224, 132));
        DrawTextA(hdc, "BACKLIGHT LOW", -1, &hint, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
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

static void show_get_more_at(AppState *a, POINT screen_pt) {
    if (!get_more_supported(a)) return;
    char tmp[MAX_PATH], tsv[MAX_PATH];
    if (!GetTempPathA(sizeof tmp, tmp)) return;
    snprintf(tsv, sizeof tsv, "%s\\vpod-get-more.tsv", tmp);
    DeleteFileA(tsv);
    char out[512];
    vpod_ext_catalog_cmd(&a->ext, "list", tsv, out, sizeof out);
    char text[8192];
    text[0] = '\0';
    FILE *f = fopen(tsv, "rb");
    if (f) {
        size_t n = fread(text, 1, sizeof text - 1, f);
        text[n] = '\0';
        fclose(f);
    }
    DeleteFileA(tsv);
    int count = vpod_get_more_parse(text, a->gm_rows, 10);
    a->gm_count = count;
    if (count == 0) {
        MessageBoxA(a->hwnd, "Check the network connection and try again.",
                    "The catalog is empty", MB_OK | MB_ICONINFORMATION);
        return;
    }
    HMENU menu = CreatePopupMenu();
    AppendMenuA(menu, MF_STRING | MF_DISABLED, 0, "Choose an item to install or update it");
    for (int i = 0; i < count; i++) {
        char title[128];
        snprintf(title, sizeof title, "%s  %s", a->gm_rows[i].name, a->gm_rows[i].version);
        UINT flags = MF_STRING | (strcmp(a->gm_rows[i].state, "Installed") == 0 ? MF_CHECKED : 0);
        AppendMenuA(menu, flags, 400 + i, title);
    }
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                             screen_pt.x, screen_pt.y, 0, a->hwnd, NULL);
    DestroyMenu(menu);
    if (cmd >= 400 && cmd < 400 + count) {
        int idx = cmd - 400;
        char id[48];
        snprintf(id, sizeof id, "%s", a->gm_rows[idx].id);
        int updated = strcmp(a->gm_rows[idx].state, "Update") == 0;
        char res[512];
        int rc = vpod_ext_catalog_cmd(&a->ext, "get", id, res, sizeof res);
        if (rc != 0) {
            char msg[600];
            if (res[0]) snprintf(msg, sizeof msg, "Could not change %s:\n%s", a->gm_rows[idx].name, res);
            else snprintf(msg, sizeof msg, "Could not change %s.", a->gm_rows[idx].name);
            MessageBoxA(a->hwnd, msg, "Get More", MB_OK | MB_ICONWARNING);
        } else {
            /* The item lands on the drive but the guest loads it only at
             * boot: say what happened and let the owner pick the moment. */
            char msg[600];
            snprintf(msg, sizeof msg, "%s %s.\n\nIt applies when the guest restarts. Restart now?",
                     a->gm_rows[idx].name, updated ? "updated" : "installed");
            if (MessageBoxA(a->hwnd, msg, "Get More",
                            MB_YESNO | MB_ICONINFORMATION) == IDYES)
                start_runner(a);
        }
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
    AppendMenuA(menu, MF_STRING, 200, "Sync Folder to iTunesDB...");
    AppendMenuA(menu, MF_STRING, 201, "YouTube Music (Host Bridge)");
    AppendMenuA(menu, MF_STRING, 202, "Get More\xE2\x80\xA6");
    AppendMenuA(menu, MF_STRING, 203, "Check System Updates\xE2\x80\xA6");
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
        char out[512];
        int rc = vpod_ext_catalog_cmd(&a->ext, "update", NULL, out, sizeof out);
        if (rc == 0) {
            MessageBoxA(a->hwnd,
                        "Update check finished. Anything new applies when the guest restarts.",
                        "Check System Updates", MB_OK | MB_ICONINFORMATION);
        } else {
            char msg[600];
            if (out[0]) snprintf(msg, sizeof msg, "Could not check for updates:\n%s", out);
            else snprintf(msg, sizeof msg, "Could not check for updates.");
            MessageBoxA(a->hwnd, msg, "Check System Updates", MB_OK | MB_ICONWARNING);
        }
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
        const char *zip = getenv("VPOD_FIRMWARE_ZIP");
        if (zip && *zip) {
            char out[512];
            if (vpod_ext_catalog_cmd(&a->ext, "install-firmware", zip, out, sizeof out) == 0) {
                a->dev_unlocked = 1;
                if (MessageBoxA(a->hwnd,
                                "Firmware installed.\n\nIt runs when the guest restarts. Restart now?",
                                "Developer Menu",
                                MB_YESNO | MB_ICONINFORMATION) == IDYES)
                    start_runner(a);
            } else {
                MessageBoxA(a->hwnd, "Could not install the firmware.",
                            "Developer Menu", MB_OK | MB_ICONWARNING);
            }
        } else {
            MessageBoxA(a->hwnd,
                        "Set VPOD_FIRMWARE_ZIP to a decrypted 2.0.5 firmware or Rockbox fork zip to install.",
                        "Developer Menu", MB_OK | MB_ICONINFORMATION);
        }
    } else if (cmd == 211) {
        const char *zip = getenv("VPOD_GAMES_ZIP");
        if (zip && *zip) {
            char out[512];
            if (vpod_ext_catalog_cmd(&a->ext, "install-games", zip, out, sizeof out) == 0) {
                if (MessageBoxA(a->hwnd,
                                "Games imported.\n\nThey appear when the guest restarts. Restart now?",
                                "Developer Menu",
                                MB_YESNO | MB_ICONINFORMATION) == IDYES)
                    start_runner(a);
            } else {
                MessageBoxA(a->hwnd, "Could not import the games.",
                            "Developer Menu", MB_OK | MB_ICONWARNING);
            }
        } else {
            MessageBoxA(a->hwnd,
                        "Set VPOD_GAMES_ZIP to a Reprise Games archive to import.",
                        "Developer Menu", MB_OK | MB_ICONINFORMATION);
        }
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
        if (wp == TIMER_DRIVE) drive_watch_tick(a);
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
        if (a->hold_on) return 0;
        short delta = GET_WHEEL_DELTA_WPARAM(wp);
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
    (void)hprev; (void)cmdline;
    memset(&g_app, 0, sizeof g_app);
    InitializeCriticalSection(&g_app.fb_lock);
    init_layout(&g_app);
    g_app.store_build = is_store_build();
    g_app.system = g_app.store_build ? SYS_ROCKBOX : SYS_REPRISE;
    g_app.accurate_mode = 0; /* Performance (Augmented) default */
    g_app.backlight_level = 32;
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
    g_app.host_volume_pct = vpod_settings_get_int(g_app.settings_path, "host_volume", 100);
    if (g_app.host_volume_pct < 0) g_app.host_volume_pct = 0;
    if (g_app.host_volume_pct > 100) g_app.host_volume_pct = 100;
    g_app.action_delay_ms = 40;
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

    apply_window_material(&g_app);
    SetTimer(g_app.hwnd, TIMER_POWER, 1000, NULL);
    SetTimer(g_app.hwnd, TIMER_DRIVE, 2000, NULL);
    ShowWindow(g_app.hwnd, show);
    UpdateWindow(g_app.hwnd);

    g_app.wasapi = vpod_wasapi_open(44100u);
    apply_host_volume(&g_app);
    InterlockedExchange(&g_app.running, 1);
    g_app.frame_thread = CreateThread(NULL, 0, frame_reader_proc, &g_app, 0, NULL);
    /* A saved drive that is gone (card out, folder moved) gets one clear
     * dialog before the guest boots on the app-owned folder. */
    if (!recover_drive_if_needed(&g_app, 1)) start_runner(&g_app);

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    DeleteCriticalSection(&g_app.fb_lock);
    return 0;
}

#endif /* _WIN32 */
