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

#define WIN_W 420
#define WIN_H 716
#define STEP_DEG 22.0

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
    int            backdrop_acrylic;

    /* Layout rects (top-down client coordinates) */
    RECT           btn_close;
    RECT           btn_sys;
    RECT           btn_mode;
    RECT           body_rect;
    RECT           screen_rect;
    POINT          wheel_center;
    int            wheel_r;
    int            center_r;

    /* Interaction state */
    int            dragging_wheel;
    int            press_sector;   /* 0 none, 1 menu, 2 next, 3 play, 4 prev, 5 center */
    double         last_angle;
    double         accum_deg;
    double         touch_angle;
    int            show_touch;
} AppState;

static AppState g_app;

static void init_layout(AppState *a) {
    SetRect(&a->btn_sys,    24, 14, 152, 42);
    SetRect(&a->btn_mode,   160, 14, 276, 42);
    SetRect(&a->btn_close,  WIN_W - 50, 14, WIN_W - 22, 42);
    SetRect(&a->body_rect,  24, 54, WIN_W - 24, WIN_H - 24);
    SetRect(&a->screen_rect, 50, 88, 50 + PANEL_W, 88 + PANEL_H);
    a->wheel_center.x = WIN_W / 2;
    a->wheel_center.y = 516;
    a->wheel_r = 122;
    a->center_r = 44;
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

static void send_release_timer(AppState *a, unsigned char rel) {
    send_byte(a, rel);
}

static double pt_angle(POINT c, int x, int y) {
    return atan2((double)(y - c.y), (double)(x - c.x));
}

static double norm_angle(double a) {
    const double pi = 3.14159265358979323846;
    while (a > pi)  a -= 2.0 * pi;
    while (a < -pi) a += 2.0 * pi;
    return a;
}

static int hit_sector(const AppState *a, int x, int y) {
    double dx = (double)(x - a->wheel_center.x);
    double dy = (double)(y - a->wheel_center.y);
    double d = hypot(dx, dy);
    if (d <= a->center_r) return 5;
    if (d > a->wheel_r)   return 0;
    double deg = atan2(dy, dx) * 180.0 / 3.14159265358979323846;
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
                if (kind == EVENT_BACKLIGHT) { /* desktop host keeps simulated 100%; hint drawn in UI */ }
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

static void start_runner(AppState *a) {
    stop_runner(a);
    const char *runner = getenv("VPOD_RUNNER");
    if (!runner || !*runner) runner = "vpod-runner.exe";
    const char *disk = getenv("VPOD_DISK");
    if (!disk || !*disk) disk = "disk.img";
    const char *data_dir = getenv("VPOD_DATA_DIR");
    char body[MAX_PATH];
    if (data_dir && *data_dir)
        snprintf(body, sizeof body, "%s\\%s", data_dir, SYS_FILES[a->system]);
    else
        snprintf(body, sizeof body, "%s", SYS_FILES[a->system]);

    vpod_win_setenv("VPOD_MACHINE", "classic", 1);
    vpod_win_setenv("VPOD_MODE", a->accurate_mode ? "accurate" : "performance", 1);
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
    snprintf(cmd, sizeof cmd, "\"%s\" \"%s\" \"%s\"", runner, body, disk);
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

    /* Top control bar: System selector, Mode toggle, Close button */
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
        DrawTextA(hdc, "Starting iPod Classic...", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    LeaveCriticalSection(&a->fb_lock);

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

static void show_system_menu(AppState *a) {
    HMENU menu = CreatePopupMenu();
    for (int i = 0; i < SYS_COUNT; i++) {
        UINT flags = MF_STRING | ((int)a->system == i ? MF_CHECKED : 0);
        AppendMenuA(menu, flags, 100 + i, SYS_NAMES[i]);
    }
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuA(menu, MF_STRING, 200, "Sync Folder to iTunesDB...");
    AppendMenuA(menu, MF_STRING, 201, "YouTube Music (Host Bridge)");
    AppendMenuA(menu, MF_STRING, 202, "Get More Extensions...");
    AppendMenuA(menu, MF_STRING, 203, "Check System Updates...");
    AppendMenuA(menu, MF_STRING | (a->backdrop_acrylic ? MF_CHECKED : 0), 204, "Acrylic Backdrop");
    POINT pt = { a->btn_sys.left, a->btn_sys.bottom };
    ClientToScreen(a->hwnd, &pt);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                             pt.x, pt.y, 0, a->hwnd, NULL);
    DestroyMenu(menu);

    if (cmd >= 100 && cmd < 100 + SYS_COUNT) {
        a->system = (VpodSystem)(cmd - 100);
        start_runner(a);
        InvalidateRect(a->hwnd, NULL, FALSE);
    } else if (cmd == 200) {
        const char *src = getenv("VPOD_SYNC_SRC");
        const char *mnt = getenv("VPOD_SYNC_MNT");
        if (src && mnt) vpod_sync_folder(src, mnt, getenv("VPOD_TOOLS_DIR"));
    } else if (cmd == 201) {
        char out[512];
        vpod_ext_youtube_cmd(&a->ext, "auth-state", NULL, out, sizeof out);
    } else if (cmd == 202) {
        char out[512];
        vpod_ext_catalog_cmd(&a->ext, "update", NULL, out, sizeof out);
    } else if (cmd == 203) {
        char out[512];
        vpod_ext_catalog_cmd(&a->ext, "update", NULL, out, sizeof out);
    } else if (cmd == 204) {
        a->backdrop_acrylic = !a->backdrop_acrylic;
        enable_mica_or_acrylic(a->hwnd, a->backdrop_acrylic);
    }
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
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        POINT pt = { x, y };
        if (PtInRect(&a->btn_close, pt)) { PostMessageA(hwnd, WM_CLOSE, 0, 0); return 0; }
        if (PtInRect(&a->btn_sys, pt))   { show_system_menu(a); return 0; }
        if (PtInRect(&a->btn_mode, pt)) {
            a->accurate_mode = !a->accurate_mode;
            start_runner(a);
            InvalidateRect(hwnd, &a->btn_mode, FALSE);
            return 0;
        }
        int s = hit_sector(a, x, y);
        if (s == 5) {
            a->press_sector = 5;
            send_byte(a, '\n');
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        } else if (s >= 1 && s <= 4) {
            a->press_sector = s;
            a->dragging_wheel = 1;
            a->last_angle = pt_angle(a->wheel_center, x, y);
            a->touch_angle = a->last_angle;
            a->accum_deg = 0.0;
            a->show_touch = 1;
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
        } else {
            /* Drag borderless simulator shell by empty area */
            ReleaseCapture();
            SendMessageA(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (a->dragging_wheel) {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            double ang = pt_angle(a->wheel_center, x, y);
            double delta = norm_angle(ang - a->last_angle);
            a->last_angle = ang;
            a->touch_angle = ang;
            a->accum_deg += delta * 180.0 / 3.14159265358979323846;
            while (fabs(a->accum_deg) >= STEP_DEG) {
                double dir = a->accum_deg > 0 ? 1.0 : -1.0;
                send_byte(a, dir > 0 ? 'e' : 'q');
                a->accum_deg -= dir * STEP_DEG;
                a->press_sector = 0; /* Drag overrides ring click */
            }
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        ReleaseCapture();
        if (a->press_sector == 5) {
            send_release_timer(a, 0);
        } else if (a->press_sector >= 1 && a->press_sector <= 4) {
            static const unsigned char dn[5] = { 0, 'M', 'F', 'P', 'B' };
            static const unsigned char up[5] = { 0, 'm', 'f', 'p', 'b' };
            send_byte(a, dn[a->press_sector]);
            Sleep(60);
            send_byte(a, up[a->press_sector]);
        }
        a->press_sector = 0;
        a->dragging_wheel = 0;
        a->show_touch = 0;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_MOUSEWHEEL: {
        short delta = GET_WHEEL_DELTA_WPARAM(wp);
        if (delta > 0) send_byte(a, 'q');
        else if (delta < 0) send_byte(a, 'e');
        return 0;
    }
    case WM_KEYDOWN:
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
    g_app.system = SYS_REPRISE;
    g_app.accurate_mode = 0; /* Performance (Augmented) default */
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
    g_app.hwnd = CreateWindowExA(
        WS_EX_APPWINDOW, "VpodClassicWindow", "vPod",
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
