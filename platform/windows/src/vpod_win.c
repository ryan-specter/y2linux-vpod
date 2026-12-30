/* Native Win32 / Windows 11 Mica-Acrylic iPod Classic simulator host for vPod.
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
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vpod_extensions.h"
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

    /* Layout rects (top-down client coordinates) */
    RECT           toolbar_rect;
    RECT           btn_hold;
    RECT           btn_sys;
    RECT           btn_mode;
    RECT           btn_close;
    RECT           body_rect;
    RECT           screen_rect;
    POINT          wheel_center;
    int            wheel_r;
    int            center_r;

    /* Interaction state (capacitive @xx wheel + anywhere-on-body drag) */
    int            dragging_wheel;
    int            wheel_moved;
    int            wheel_down_x;
    int            wheel_down_y;
    int            wheel_down_pos;
    int            wheel_pos;
    int            press_sector;   /* 0 none, 1 menu, 2 next, 3 play, 4 prev, 5 center */
    double         touch_angle;
    int            show_touch;
} AppState;

static AppState g_app;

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
    SetRect(&a->toolbar_rect, 10, 8, WIN_W - 10, 48);
    SetRect(&a->btn_hold,     18, 14, 110, 42);
    SetRect(&a->btn_sys,     118, 14, 250, 42);
    SetRect(&a->btn_mode,    258, 14, 396, 42);
    SetRect(&a->btn_close,   404, 14, 438, 42);
    SetRect(&a->body_rect,    24, 58, WIN_W - 24, WIN_H - 18);
    SetRect(&a->screen_rect, (WIN_W - PANEL_W) / 2, 92,
            (WIN_W - PANEL_W) / 2 + PANEL_W, 92 + PANEL_H);
    a->wheel_center.x = WIN_W / 2;
    a->wheel_center.y = 540;
    a->wheel_r = 124;
    a->center_r = 45;
}

static void enable_mica_or_acrylic(HWND hwnd, int prefer_acrylic) {
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    DWORD corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof corner);
    MARGINS m = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(hwnd, &m);
    DWORD backdrop = prefer_acrylic ? DWMSBT_TRANSIENTWINDOW : DWMSBT_MAINWINDOW;
    if (FAILED(DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof backdrop))) {
        backdrop = prefer_acrylic ? DWMSBT_MAINWINDOW : DWMSBT_TRANSIENTWINDOW;
        DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof backdrop);
    }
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
    InvalidateRect(a->hwnd, &a->btn_hold, FALSE);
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

static void start_runner(AppState *a) {
    stop_runner(a);
    const char *runner = getenv("VPOD_RUNNER");
    if (!runner || !*runner) runner = "vpod-runner.exe";
    const char *disk = getenv("VPOD_DISK");
    const char *folder = getenv("VPOD_FOLDER");
    const char *data_dir = getenv("VPOD_DATA_DIR");
    char body[MAX_PATH];
    if (data_dir && *data_dir)
        snprintf(body, sizeof body, "%s\\%s", data_dir, SYS_FILES[a->system]);
    else
        snprintf(body, sizeof body, "%s", SYS_FILES[a->system]);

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
    if (!use_disk_image) {
        if (!folder || !*folder) {
            const char *profile = getenv("USERPROFILE");
            if (profile && *profile)
                snprintf(default_folder, sizeof default_folder, "%s\\Music\\vPod", profile);
            else
                snprintf(default_folder, sizeof default_folder, "vPodDrive");
            folder = default_folder;
        }
        ensure_dir_win(folder);
        vpod_win_setenv("VDISK", folder, 1);
    } else {
        vpod_win_unsetenv("VDISK");
    }

    const char *mode_str = a->accurate_mode ? "accurate" : "performance";
    vpod_win_setenv("VPOD_MACHINE", "classic", 1);
    vpod_win_setenv("VPOD_EMU_MODE", mode_str, 1);
    vpod_win_setenv("VPOD_MODE", mode_str, 1);
    vpod_win_setenv("VPOD_CLASSIC_RAM_MB", a->accurate_mode ? "64" : "96", 1);
    vpod_win_setenv("FRAMES_FIFO", "\\\\.\\pipe\\vpod-frames.fifo", 1);
    vpod_win_setenv("AUDIO_OUT", "-", 1);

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

static void paint_window(AppState *a, HDC hdc) {
    RECT cr;
    GetClientRect(a->hwnd, &cr);
    /* Transparent zero-alpha wash lets Windows 11 Mica / Acrylic shine around shell */
    HBRUSH bg = CreateSolidBrush(RGB(18, 22, 28));
    FillRect(hdc, &cr, bg);
    DeleteObject(bg);

    SetBkMode(hdc, TRANSPARENT);
    HFONT ui_font = CreateFontA(-12, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0,
                                DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI Variable Text");
    HGDIOBJ old_font = SelectObject(hdc, ui_font);

    /* Top glass toolbar: Hold switch (left), System selector, Mode toggle, Close */
    draw_round_rect(hdc, a->toolbar_rect, 20, RGB(26, 31, 38), RGB(58, 66, 78));

    /* Left-toolbar Hold pill switch */
    draw_round_rect(hdc, a->btn_hold, 14, RGB(34, 40, 48), RGB(68, 78, 92));
    SetTextColor(hdc, RGB(236, 240, 246));
    RECT hold_lbl = { a->btn_hold.left + 8, a->btn_hold.top, a->btn_hold.left + 54, a->btn_hold.bottom };
    DrawTextA(hdc, "HOLD", -1, &hold_lbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT hold_track = { a->btn_hold.left + 54, a->btn_hold.top + 6, a->btn_hold.right - 8, a->btn_hold.bottom - 6 };
    draw_round_rect(hdc, hold_track, 14,
                    a->hold_on ? RGB(255, 159, 10) : RGB(78, 86, 98),
                    RGB(122, 130, 142));
    int knob_cx = a->hold_on ? (hold_track.right - 8) : (hold_track.left + 8);
    int knob_cy = (hold_track.top + hold_track.bottom) / 2;
    HBRUSH knob_br = CreateSolidBrush(RGB(248, 250, 252));
    HPEN knob_pn = CreatePen(PS_SOLID, 1, RGB(120, 128, 140));
    HGDIOBJ kob = SelectObject(hdc, knob_br);
    HGDIOBJ kop = SelectObject(hdc, knob_pn);
    Ellipse(hdc, knob_cx - 6, knob_cy - 6, knob_cx + 6, knob_cy + 6);
    SelectObject(hdc, kob);
    SelectObject(hdc, kop);
    DeleteObject(knob_br);
    DeleteObject(knob_pn);

    draw_round_rect(hdc, a->btn_sys, 14, RGB(34, 40, 48), RGB(68, 78, 92));
    SetTextColor(hdc, RGB(232, 238, 245));
    char sys_label[64];
    snprintf(sys_label, sizeof sys_label, "%s  \xE2\x96\xBE", SYS_NAMES[a->system]);
    DrawTextA(hdc, sys_label, -1, &a->btn_sys, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    COLORREF mode_bg = a->accurate_mode ? RGB(58, 48, 30) : RGB(24, 58, 42);
    COLORREF mode_bd = a->accurate_mode ? RGB(158, 128, 72) : RGB(58, 138, 96);
    draw_round_rect(hdc, a->btn_mode, 14, mode_bg, mode_bd);
    DrawTextA(hdc, a->accurate_mode ? "Accurate" : "Performance", -1,
              &a->btn_mode, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    draw_round_rect(hdc, a->btn_close, 14, RGB(42, 46, 54), RGB(80, 88, 98));
    SetTextColor(hdc, RGB(220, 226, 234));
    DrawTextA(hdc, "X", -1, &a->btn_close, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* Anodized iPod Classic body */
    draw_round_rect(hdc, a->body_rect, 46, RGB(224, 227, 231), RGB(142, 148, 156));
    RECT inner = a->body_rect;
    InflateRect(&inner, -3, -3);
    draw_round_rect(hdc, inner, 42, RGB(236, 238, 241), RGB(255, 255, 255));

    /* Screen bezel and crisp 320x240 panel */
    RECT bezel = a->screen_rect;
    InflateRect(&bezel, 7, 7);
    draw_round_rect(hdc, bezel, 10, RGB(24, 26, 30), RGB(8, 10, 12));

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
        SetTextColor(hdc, RGB(158, 166, 178));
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

    /* Click wheel outer ring */
    int cx = a->wheel_center.x, cy = a->wheel_center.y, r = a->wheel_r, cr_in = a->center_r;
    HBRUSH ring_br = CreateSolidBrush(RGB(246, 247, 249));
    HPEN ring_pn = CreatePen(PS_SOLID, 1, RGB(178, 184, 192));
    HGDIOBJ ob = SelectObject(hdc, ring_br);
    HGDIOBJ op = SelectObject(hdc, ring_pn);
    Ellipse(hdc, cx - r, cy - r, cx + r, cy + r);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(ring_br);
    DeleteObject(ring_pn);

    /* Recessed center button */
    HBRUSH cen_br = CreateSolidBrush(a->press_sector == 5 ? RGB(204, 212, 224) : RGB(222, 226, 232));
    HPEN cen_pn = CreatePen(PS_SOLID, 1, RGB(164, 170, 180));
    ob = SelectObject(hdc, cen_br);
    op = SelectObject(hdc, cen_pn);
    Ellipse(hdc, cx - cr_in, cy - cr_in, cx + cr_in, cy + cr_in);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(cen_br);
    DeleteObject(cen_pn);

    /* Wheel glyphs */
    SetTextColor(hdc, RGB(104, 110, 118));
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
        HBRUSH tb = CreateSolidBrush(RGB(38, 128, 242));
        ob = SelectObject(hdc, tb);
        Ellipse(hdc, tx - 7, ty - 7, tx + 7, ty + 7);
        SelectObject(hdc, ob);
        DeleteObject(tb);
    }

    SelectObject(hdc, old_font);
    DeleteObject(ui_font);
}

static void show_quick_menu_at(AppState *a, POINT screen_pt, int include_quit) {
    HMENU menu = CreatePopupMenu();
    for (int i = 0; i < SYS_COUNT; i++) {
        if (!system_allowed(a, (VpodSystem)i)) continue;
        UINT flags = MF_STRING | ((int)a->system == i ? MF_CHECKED : 0);
        AppendMenuA(menu, flags, 100 + i, SYS_NAMES[i]);
    }
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuA(menu, MF_STRING | (a->accurate_mode ? MF_CHECKED : 0), 205,
                "Accurate Mode (64 MB strict)");
    AppendMenuA(menu, MF_STRING | (a->hold_on ? MF_CHECKED : 0), 206, "Hold Switch");
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuA(menu, MF_STRING, 200, "Sync Folder to iTunesDB...");
    AppendMenuA(menu, MF_STRING, 201, "YouTube Music (Host Bridge)");
    AppendMenuA(menu, MF_STRING, 202, "Get More Extensions...");
    AppendMenuA(menu, MF_STRING, 203, "Check System Updates...");
    AppendMenuA(menu, MF_STRING | (a->backdrop_acrylic ? MF_CHECKED : 0), 204, "Acrylic Backdrop");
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
        if (src && mnt) vpod_sync_folder(src, mnt, getenv("VPOD_TOOLS_DIR"));
    } else if (cmd == 201) {
        char out[512];
        vpod_ext_youtube_cmd(&a->ext, "auth-state", NULL, out, sizeof out);
    } else if (cmd == 202 || cmd == 203) {
        char out[512];
        vpod_ext_catalog_cmd(&a->ext, "update", NULL, out, sizeof out);
    } else if (cmd == 204) {
        a->backdrop_acrylic = !a->backdrop_acrylic;
        enable_mica_or_acrylic(a->hwnd, a->backdrop_acrylic);
    } else if (cmd == 205) {
        a->accurate_mode = !a->accurate_mode;
        start_runner(a);
        InvalidateRect(a->hwnd, &a->btn_mode, FALSE);
    } else if (cmd == 206) {
        toggle_hold(a);
    } else if (cmd == 210) {
        const char *zip = getenv("VPOD_FIRMWARE_ZIP");
        if (zip && *zip) {
            char out[512];
            if (vpod_ext_catalog_cmd(&a->ext, "install-firmware", zip, out, sizeof out) == 0) {
                a->dev_unlocked = 1;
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
            vpod_ext_catalog_cmd(&a->ext, "install-games", zip, out, sizeof out);
        } else {
            MessageBoxA(a->hwnd,
                        "Set VPOD_GAMES_ZIP to a Reprise Games archive to import.",
                        "Developer Menu", MB_OK | MB_ICONINFORMATION);
        }
    } else if (cmd == 299) {
        PostMessageA(a->hwnd, WM_CLOSE, 0, 0);
    }
}

static void show_system_menu(AppState *a) {
    POINT pt = { a->btn_sys.left, a->btn_sys.bottom };
    ClientToScreen(a->hwnd, &pt);
    show_quick_menu_at(a, pt, 0);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    AppState *a = &g_app;
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        paint_window(a, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_RBUTTONUP: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ClientToScreen(hwnd, &pt);
        show_quick_menu_at(a, pt, 1);
        return 0;
    }
    case WM_CONTEXTMENU: {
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
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        POINT pt = { x, y };
        if (PtInRect(&a->btn_close, pt)) { PostMessageA(hwnd, WM_CLOSE, 0, 0); return 0; }
        if (PtInRect(&a->btn_hold, pt))  { toggle_hold(a); return 0; }
        if (PtInRect(&a->btn_sys, pt))   { show_system_menu(a); return 0; }
        if (PtInRect(&a->btn_mode, pt)) {
            a->accurate_mode = !a->accurate_mode;
            start_runner(a);
            InvalidateRect(hwnd, &a->btn_mode, FALSE);
            return 0;
        }
        if (PtInRect(&a->toolbar_rect, pt)) {
            ReleaseCapture();
            SendMessageA(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return 0;
        }
        if (a->hold_on) return 0;
        int s = hit_sector(a, x, y);
        if (s == 5) {
            a->press_sector = 5;
            send_byte(a, '\n');
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        } else if (PtInRect(&a->body_rect, pt)) {
            /* Capacitive wheel on ring or anywhere on body (MSI Claw 8 AI+ touch friendly). */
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
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        } else {
            ReleaseCapture();
            SendMessageA(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (a->dragging_wheel && !a->hold_on) {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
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
                InvalidateRect(hwnd, NULL, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP:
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
                Sleep(40);
                send_byte(a, up[a->press_sector]);
            }
        }
        a->press_sector = 0;
        a->dragging_wheel = 0;
        a->wheel_moved = 0;
        a->show_touch = 0;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_MOUSEWHEEL: {
        if (a->hold_on) return 0;
        short delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (delta > 0) send_byte(a, 'q');
        else if (delta < 0) send_byte(a, 'e');
        return 0;
    }
    case WM_KEYDOWN:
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
    case WM_DESTROY:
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
    /* Absent hardware (FM radio, raw USB gadget) stays inactive on Windows */
    vpod_ext_init(&g_app.ext,
                  VPOD_CAP_DISPLAY | VPOD_CAP_TOUCH_WHEEL | VPOD_CAP_KEYBOARD |
                  VPOD_CAP_AUDIO_OUT | VPOD_CAP_STORAGE);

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

    enable_mica_or_acrylic(g_app.hwnd, g_app.backdrop_acrylic);
    ShowWindow(g_app.hwnd, show);
    UpdateWindow(g_app.hwnd);

    g_app.wasapi = vpod_wasapi_open(44100u);
    InterlockedExchange(&g_app.running, 1);
    g_app.frame_thread = CreateThread(NULL, 0, frame_reader_proc, &g_app, 0, NULL);
    start_runner(&g_app);

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    DeleteCriticalSection(&g_app.fb_lock);
    return 0;
}

#endif /* _WIN32 */
