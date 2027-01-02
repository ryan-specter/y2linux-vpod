/* vPod Windows engine: shared Classic runner, frame/audio pipes, input and
 * host services behind the C ABI in vpod_engine.h. The WinUI 3 shell is the
 * native XAML front-end; this engine never draws. */
#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../firmware/runner/vpod-store.h"

#include "vpod_engine.h"
#include "vpod_battery.h"
#include "vpod_extensions.h"
#include "vpod_forks.h"
#include "vpod_gaming.h"
#include "vpod_input.h"
#include "vpod_install.h"
#include "vpod_media.h"
#include "vpod_play.h"
#include "vpod_smtc.h"
#include "vpod_wasapi.h"
#include "vpod_win32_shim.h"

#define FRAME_MAGIC 0x31465049u /* "IPF1" */
#define EVENT_MAGIC 0x31455049u /* "IPE1" */
#define EVENT_VOLUME 2u
#define EVENT_AUDIO_RATE 5u
#define EVENT_GAME_LIFE 7u
#define EVENT_CLICKER 8u
#define EVENT_TRACK 9u
#define EVENT_PLAYSTATE 10u

static const char *const SYS_NAMES[5] = {
    "iPod Classic", "OSOS", "Rockbox", "PodBox", "RockPod"
};
static const char *const SYS_FILES[5] = {
    "reprise.bin", "osos.bin", "rockbox.bin", "podbox.bin", "rockpod.bin"
};

struct VpodEngine {
    HANDLE        runner_proc;
    HANDLE        key_wr;
    HANDLE        audio_rd;
    HANDLE        frame_thread;
    HANDLE        audio_thread;
    volatile LONG running;

    CRITICAL_SECTION fb_lock;
    uint32_t      fb[VPOD_PANEL_W * VPOD_PANEL_H];
    int           has_frame;
    volatile LONG frame_seq;

    VpodWasapi   *wasapi;
    VpodExtBridge ext;
    int           system;
    int           store_build;
    int           hold;
    int           accurate;
    int           repriseos;
    int           play_mode;
    int           play_running;
    int           play_expose;
    int           game_life;
    int           clicker_on;
    int           gaming_extras;
    int           gaming_valid;
    int           gaming_rewind_held;
    VpodGamingState gaming;
    unsigned      gaming_seq;
    int           media_playing;
    int           media_has_track;
    int           media_ready;
    VpodMediaTrack media_track;
    int           battery_passthrough;
    VpodBatteryReading battery;
    int           battery_valid;
    int           volume_pct;
    int           muted;
    int           backlight;
    int           sleep_held;

    char          settings_path[512];
    char          data_dir[600];
    char          runner_tmp[600];
    char          drive[MAX_PATH];
    char          storage_location[1024];
    char          power_dir[512];
    char          power_json[512];
    char          power_supply[512];
    char          play_status[128];

    volatile LONG install_phase;
    volatile LONG install_result;
    int           install_job;
    int           install_remove;
    int           install_pct;
    long long     install_bytes_done;
    long long     install_bytes_total;
    int           install_eta_sec;
    char          install_progress_path[700];
    int           install_started_ms;
    long long     install_total;
    char          install_subject[64];
    char          install_kind[12];
    char          install_id[48];
    char          install_path[700];
    char          install_error[256];
    int           install_was_running;
    HANDLE        install_thread;
};

static void ensure_dir(const char *path) {
    if (!path || !*path) return;
    char tmp[MAX_PATH * 2];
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

static void exe_dir(char *out, size_t cap) {
    out[0] = '\0';
    char exe[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, exe, sizeof exe);
    if (!n || n >= sizeof exe) return;
    char *slash = strrchr(exe, '\\');
    if (slash) { *slash = '\0'; snprintf(out, cap, "%s", exe); }
}

static void engine_dirs(VpodEngine *e) {
    const char *env = getenv("VPOD_SETTINGS_FILE");
    if (env && *env) snprintf(e->settings_path, sizeof e->settings_path, "%s", env);
    else {
        const char *appdata = getenv("APPDATA");
        if (appdata && *appdata)
            snprintf(e->settings_path, sizeof e->settings_path, "%s\\vPod\\settings.ini", appdata);
        else snprintf(e->settings_path, sizeof e->settings_path, "vPod\\settings.ini");
    }
    char parent[600];
    snprintf(parent, sizeof parent, "%s", e->settings_path);
    char *slash = strrchr(parent, '\\');
    if (slash) { *slash = '\0'; ensure_dir(parent); }
    const char *dd = getenv("VPOD_DATA_DIR");
    if (dd && *dd) snprintf(e->data_dir, sizeof e->data_dir, "%s", dd);
    else {
        const char *local = getenv("LOCALAPPDATA");
        if (local && *local) snprintf(e->data_dir, sizeof e->data_dir, "%s\\vPod", local);
        else snprintf(e->data_dir, sizeof e->data_dir, "vPod");
    }
    snprintf(e->runner_tmp, sizeof e->runner_tmp, "%s\\tmp\\", e->data_dir);
    snprintf(e->power_dir, sizeof e->power_dir, "%s\\power", e->data_dir);
    snprintf(e->power_json, sizeof e->power_json, "%s\\power.json", e->power_dir);
    snprintf(e->power_supply, sizeof e->power_supply, "%s\\power_supply", e->power_dir);
}

static void send_byte(VpodEngine *e, unsigned char b) {
    if (!e->key_wr || e->key_wr == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(e->key_wr, &b, 1, &wr, NULL);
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

static void rgb565_to_bgra(const uint8_t *src, uint32_t *dst, size_t count) {
    for (size_t i = 0; i < count; i++) {
        uint16_t v = (uint16_t)src[i * 2] | ((uint16_t)src[i * 2 + 1] << 8);
        uint32_t r = (v >> 11) & 31u, g = (v >> 5) & 63u, b = v & 31u;
        r = (r << 3) | (r >> 2);
        g = (g << 2) | (g >> 4);
        b = (b << 3) | (b >> 2);
        dst[i] = 0xff000000u | (r << 16) | (g << 8) | b;
    }
}

static void sleep_suppress(VpodEngine *e, int on) {
    if (on) {
        if (SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED) != 0)
            e->sleep_held = 1;
    } else if (e->sleep_held) {
        SetThreadExecutionState(ES_CONTINUOUS);
        e->sleep_held = 0;
    }
}

static void engine_media_cb(int command, void *user) {
    VpodEngine *e = (VpodEngine *)user;
    if (!e) return;
    unsigned char out[4], rel = 0;
    int n = vpod_media_command_bytes(command, 1, e->media_playing, out, &rel);
    if (n <= 0) return;
    send_byte(e, out[0]);
    if (rel) { Sleep(85); send_byte(e, rel); }
}

static void media_publish(VpodEngine *e) {
    if (!e->media_ready) return;
    if (!e->media_playing && !e->media_has_track) { vpod_smtc_clear(); return; }
    const char *fallback = e->play_mode ? "vPod Play" : "vPod";
    const char *title = (e->media_has_track && e->media_track.title[0]) ? e->media_track.title : fallback;
    vpod_smtc_set_metadata(title, e->media_has_track ? e->media_track.artist : "",
                           e->media_has_track ? e->media_track.album : "");
    vpod_smtc_set_playing(e->media_playing);
}

static void media_refresh_track(VpodEngine *e) {
    e->media_has_track = 0;
    memset(&e->media_track, 0, sizeof e->media_track);
    char path[700];
    snprintf(path, sizeof path, "%snowplaying", e->runner_tmp);
    FILE *f = fopen(path, "rb");
    if (!f) { media_publish(e); return; }
    char text[600];
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    char vpath[512];
    int serial = 0;
    if (vpod_media_parse_nowplaying(text, vpath, sizeof vpath, &serial) == 0 && vpath[0]) {
        if (vpod_media_lookup(e->drive, vpath, &e->media_track) == 0) e->media_has_track = 1;
        else snprintf(e->media_track.title, sizeof e->media_track.title, "%s", "vPod");
    }
    media_publish(e);
}

static DWORD WINAPI engine_frame_proc(LPVOID arg) {
    VpodEngine *e = (VpodEngine *)arg;
    char pipe_name[256];
    const char *env_fifo = getenv("FRAMES_FIFO");
    vpod_win_fifo_path(env_fifo ? env_fifo : "frames.fifo", pipe_name, sizeof pipe_name);
    uint8_t hdr[16];
    uint8_t payload[VPOD_PANEL_W * VPOD_PANEL_H * 2];
    while (InterlockedCompareExchange(&e->running, 1, 1) == 1) {
        HANDLE hp = CreateFileA(pipe_name, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (hp == INVALID_HANDLE_VALUE) { Sleep(50); continue; }
        while (InterlockedCompareExchange(&e->running, 1, 1) == 1 && read_exact(hp, hdr, 16)) {
            uint32_t magic = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8) |
                             ((uint32_t)hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
            if (magic == EVENT_MAGIC) {
                uint16_t kind = (uint16_t)hdr[4] | ((uint16_t)hdr[5] << 8);
                uint32_t val = (uint32_t)hdr[8] | ((uint32_t)hdr[9] << 8) |
                               ((uint32_t)hdr[10] << 16) | ((uint32_t)hdr[11] << 24);
                if (kind == EVENT_AUDIO_RATE && e->wasapi) vpod_wasapi_set_rate(e->wasapi, val);
                if (kind == EVENT_VOLUME) {
                    if (e->wasapi) vpod_wasapi_set_volume(e->wasapi, val);
                    int pct = vpod_media_volume_percent(val);
                    if (pct != e->volume_pct) e->volume_pct = pct;
                }
                if (kind == 3) e->backlight = (int)(val & 0xffu);
                if (kind == EVENT_GAME_LIFE) e->game_life = val ? 1 : 0;
                if (kind == EVENT_CLICKER) e->clicker_on = val ? 1 : 0;
                if (kind == EVENT_TRACK) media_refresh_track(e);
                if (kind == EVENT_PLAYSTATE) { e->media_playing = val ? 1 : 0; media_publish(e); }
                continue;
            }
            if (magic != FRAME_MAGIC) continue;
            if (!read_exact(hp, payload, sizeof payload)) break;
            EnterCriticalSection(&e->fb_lock);
            rgb565_to_bgra(payload, e->fb, VPOD_PANEL_W * VPOD_PANEL_H);
            e->has_frame = 1;
            InterlockedIncrement(&e->frame_seq);
            LeaveCriticalSection(&e->fb_lock);
        }
        CloseHandle(hp);
    }
    return 0;
}

static DWORD WINAPI engine_audio_proc(LPVOID arg) {
    VpodEngine *e = (VpodEngine *)arg;
    int16_t buf[1024 * 2];
    while (InterlockedCompareExchange(&e->running, 1, 1) == 1 && e->audio_rd) {
        DWORD got = 0;
        if (!ReadFile(e->audio_rd, buf, sizeof buf, &got, NULL) || got < 4) break;
        if (e->wasapi) vpod_wasapi_write(e->wasapi, buf, got / 4u);
    }
    return 0;
}

static void engine_stop_guest(VpodEngine *e) {
    sleep_suppress(e, 0);
    if (e->key_wr && e->key_wr != INVALID_HANDLE_VALUE) {
        send_byte(e, 'Z');
        CloseHandle(e->key_wr);
        e->key_wr = NULL;
    }
    if (e->audio_rd) { CloseHandle(e->audio_rd); e->audio_rd = NULL; }
    if (e->runner_proc) {
        WaitForSingleObject(e->runner_proc, 1000);
        TerminateProcess(e->runner_proc, 0);
        CloseHandle(e->runner_proc);
        e->runner_proc = NULL;
    }
}

static void seed_reprise_drive(VpodEngine *e, const char *drive, const char *body) {
    char dir[900], dst[900];
    snprintf(dir, sizeof dir, "%s\\Reprise\\Firmware", drive);
    ensure_dir(dir);
    snprintf(dst, sizeof dst, "%s\\reprise.bin", dir);
    if (body && *body && GetFileAttributesA(body) != INVALID_FILE_ATTRIBUTES)
        CopyFileA(body, dst, FALSE);
    snprintf(dir, sizeof dir, "%s\\Reprise\\Extensions", drive);
    ensure_dir(dir);
    char exed[600], exts[700];
    exe_dir(exed, sizeof exed);
    snprintf(exts, sizeof exts, "%s\\extensions", e->data_dir);
    const char *srcs[2];
    char s1[760], s2[760];
    int n = 0;
    if (GetFileAttributesA(exts) != INVALID_FILE_ATTRIBUTES) { snprintf(s1, sizeof s1, "%s", exts); srcs[n++] = s1; }
    if (exed[0]) { snprintf(s2, sizeof s2, "%s\\extensions", exed); srcs[n++] = s2; }
    for (int k = 0; k < n; k++) {
        char pattern[800];
        snprintf(pattern, sizeof pattern, "%s\\*.rvx", srcs[k]);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            char target[1000], removed[1000], src[1000];
            snprintf(target, sizeof target, "%s\\%s", dir, fd.cFileName);
            snprintf(removed, sizeof removed, "%s\\Reprise\\Extensions.removed\\%s", drive, fd.cFileName);
            if (GetFileAttributesA(target) == INVALID_FILE_ATTRIBUTES &&
                GetFileAttributesA(removed) == INVALID_FILE_ATTRIBUTES) {
                snprintf(src, sizeof src, "%s\\%s", srcs[k], fd.cFileName);
                CopyFileA(src, target, TRUE);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
}

static void play_seed_usb_debug(const char *drive) {
    if (!drive || !*drive) return;
    char dir[900];
    snprintf(dir, sizeof dir, "%s\\Reprise\\Data\\Extensions\\usb-debug\\.settings", drive);
    ensure_dir(dir);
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

static void engine_forks_settle(VpodEngine *e) {
    if (!e->drive[0]) return;
    char root[700];
    snprintf(root, sizeof root, "%s\\rockbox", e->data_dir);
    static const char *const forks[VPOD_FORK_COUNT] = { "rockbox", "podbox", "rockpod" };
    for (int i = 0; i < VPOD_FORK_COUNT; i++) {
        const char *folder = vpod_forks_folder(forks[i]);
        if (!folder) continue;
        char fdir[900];
        snprintf(fdir, sizeof fdir, "%s\\%s", e->drive, folder);
        DWORD attr = GetFileAttributesA(fdir);
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
            char sig[32];
            int unchanged = 0;
            vpod_forks_backup(forks[i], fdir, root, sig, sizeof sig, &unchanged);
        } else if (vpod_forks_backup_exists(forks[i], root)) {
            vpod_forks_restore(forks[i], root, fdir);
        }
    }
}

static void engine_battery(VpodEngine *e) {
    SYSTEM_POWER_STATUS ps;
    int ok = GetSystemPowerStatus(&ps);
    VpodBatteryReading r;
    vpod_battery_map(ok ? (int)ps.ACLineStatus : 255, ok ? (int)ps.BatteryFlag : 255,
                     ok ? (int)ps.BatteryLifePercent : 255, &r);
    ensure_dir(e->power_dir);
    char acdir[600];
    snprintf(acdir, sizeof acdir, "%s\\AC", e->power_supply);
    ensure_dir(acdir);
    e->battery = r;
    e->battery_valid = 1;
    vpod_battery_publish(e->power_json, e->power_supply, e->battery_passthrough, &r);
    vpod_win_setenv("PODIUM_POWER_JSON", e->power_json, 1);
    vpod_win_setenv("PODIUM_POWER_SUPPLY_DIR", e->power_supply, 1);
}

static void engine_gaming_read(VpodEngine *e) {
    char path[700];
    snprintf(path, sizeof path, "%sgx.state", e->runner_tmp);
    FILE *f = fopen(path, "rb");
    if (!f) { e->gaming_valid = 0; return; }
    char text[1024];
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    VpodGamingState st;
    if (vpod_gaming_parse_state(text, &st) == 0) { e->gaming = st; e->gaming_valid = 1; }
}

static void engine_gaming_send(VpodEngine *e, const char *verb, const char *arg) {
    if (!e->gaming_extras) return;
    char line[96];
    e->gaming_seq++;
    if (vpod_gaming_cmd(line, sizeof line, e->gaming_seq, verb, arg) < 0) return;
    char tmp[720], cmd[720];
    snprintf(tmp, sizeof tmp, "%sgx.cmd.tmp", e->runner_tmp);
    snprintf(cmd, sizeof cmd, "%sgx.cmd", e->runner_tmp);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    fwrite(line, 1, strlen(line), f);
    fclose(f);
    MoveFileExA(tmp, cmd, MOVEFILE_REPLACE_EXISTING);
}

static void engine_play_request(VpodEngine *e, const VpodPlayGame *g) {
    char dir[900], path[960];
    snprintf(dir, sizeof dir, "%s\\Reprise\\Data\\Extensions\\play-launcher", e->drive);
    ensure_dir(dir);
    snprintf(path, sizeof path, "%s\\status", dir);
    DeleteFileA(path);
    e->play_status[0] = '\0';
    snprintf(path, sizeof path, "%s\\request", dir);
    FILE *f = fopen(path, "wb");
    if (f) { fprintf(f, "%s\n", g->id); fclose(f); }
    play_seed_usb_debug(e->drive);
    snprintf(dir, sizeof dir, "%s\\Reprise\\Extensions", e->drive);
    ensure_dir(dir);
    char src[800], dst[960], exed[600];
    const char *env = getenv("VPOD_PLAY_RVX");
    if (env && *env) snprintf(src, sizeof src, "%s", env);
    else { exe_dir(exed, sizeof exed); snprintf(src, sizeof src, "%s\\play-launcher.rvx", exed); }
    snprintf(dst, sizeof dst, "%s\\play-launcher.rvx", dir);
    if (GetFileAttributesA(src) != INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA(dst) == INVALID_FILE_ATTRIBUTES)
        CopyFileA(src, dst, TRUE);
    snprintf(src, sizeof src, "%s\\play-usb-debug.rvx", exed);
    snprintf(dst, sizeof dst, "%s\\play-usb-debug.rvx", dir);
    if (exed[0] && GetFileAttributesA(src) != INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA(dst) == INVALID_FILE_ATTRIBUTES)
        CopyFileA(src, dst, TRUE);
}

static void engine_play_poll(VpodEngine *e) {
    if (!e->play_mode) return;
    char path[960];
    snprintf(path, sizeof path, "%s\\Reprise\\Data\\Extensions\\play-launcher\\status", e->drive);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char text[160];
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    snprintf(e->play_status, sizeof e->play_status, "%s", text);
    if (e->play_running && vpod_play_status_exit(text)) {
        engine_stop_guest(e);
        e->play_running = 0;
        e->play_status[0] = '\0';
    }
}

static void engine_resolve_drive(VpodEngine *e) {
    e->drive[0] = '\0';
    const char *folder = getenv("VPOD_FOLDER");
    const char *vdisk = getenv("VDISK");
    if (vdisk && *vdisk) { snprintf(e->drive, sizeof e->drive, "%s", vdisk); return; }
    if (folder && *folder) { snprintf(e->drive, sizeof e->drive, "%s", folder); vpod_win_setenv("VDISK", e->drive, 1); return; }
    if (e->storage_location[0]) {
        static char store[STORE_PATH];
        if (store_claim(e->storage_location, store, sizeof store) == 0) {
            ensure_dir(store);
            snprintf(e->drive, sizeof e->drive, "%s", store);
            vpod_win_setenv("VDISK", e->drive, 1);
            return;
        }
    }
    const char *profile = getenv("USERPROFILE");
    if (profile && *profile) snprintf(e->drive, sizeof e->drive, "%s\\Music\\vPod", profile);
    else snprintf(e->drive, sizeof e->drive, "vPodDrive");
    ensure_dir(e->drive);
    vpod_win_setenv("VDISK", e->drive, 1);
}

static int engine_start(VpodEngine *e) {
    engine_stop_guest(e);
    const char *data_dir = getenv("VPOD_DATA_DIR");
    const char *body_file = (e->system == 0 && !e->repriseos) ? "osos.bin" : SYS_FILES[e->system];
    char body[MAX_PATH];
    if (data_dir && *data_dir) snprintf(body, sizeof body, "%s\\%s", data_dir, body_file);
    else {
        char exed[600];
        exe_dir(exed, sizeof exed);
        snprintf(body, sizeof body, "%s\\%s", exed, body_file);
        if (exed[0] && GetFileAttributesA(body) == INVALID_FILE_ATTRIBUTES)
            snprintf(body, sizeof body, "%s", body_file);
    }
    engine_resolve_drive(e);
    if (!e->drive[0]) return -1;

    ensure_dir(e->runner_tmp);
    vpod_win_setenv("RUNNER_TMP", e->runner_tmp, 1);
    vpod_win_setenv("VPOD_MACHINE", "classic", 1);
    vpod_win_setenv("VPOD_EMU_MODE", e->accurate ? "accurate" : "performance", 1);
    vpod_win_setenv("VPOD_MODE", e->accurate ? "accurate" : "performance", 1);
    vpod_win_setenv("VPOD_CLASSIC_RAM_MB", e->accurate ? "64" : "96", 1);
    vpod_win_setenv("FRAMES_FIFO", "\\\\.\\pipe\\vpod-frames.fifo", 1);
    vpod_win_setenv("AUDIO_OUT", "-", 1);
    /* Film sound clock: WASAPI shared 50 ms buffer + ring/device. */
    vpod_win_setenv("VPOD_AV_LAG_MS", "80", 0);
    engine_battery(e);

    if (e->system == 0 && e->repriseos) seed_reprise_drive(e, e->drive, body);
    engine_forks_settle(e);
    if (e->play_mode) play_seed_usb_debug(e->drive);

    if (e->gaming_extras) {
        char gdir[700], tag[32];
        snprintf(tag, sizeof tag, "%s", SYS_FILES[e->system]);
        char *dot = strrchr(tag, '.');
        if (dot) *dot = '\0';
        snprintf(gdir, sizeof gdir, "%s\\gaming\\%s", e->data_dir, tag);
        ensure_dir(gdir);
        vpod_win_setenv("VPOD_GAMING_EXTRAS", "1", 1);
        vpod_win_setenv("VPOD_GAMING_DIR", gdir, 1);
        vpod_win_setenv("VPOD_GAMING_GAME", tag, 1);
    } else {
        vpod_win_unsetenv("VPOD_GAMING_EXTRAS");
    }

    const char *runner = getenv("VPOD_RUNNER");
    if (!runner || !*runner) {
        char exed[600], cand[700];
        exe_dir(exed, sizeof exed);
        snprintf(cand, sizeof cand, "%s\\vpod-runner.exe", exed);
        if (exed[0] && GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES) runner = cand;
        else runner = "vpod-runner.exe";
    }

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE in_rd = NULL, in_wr = NULL, out_rd = NULL, out_wr = NULL;
    if (!CreatePipe(&in_rd, &in_wr, &sa, 0)) return -1;
    if (!CreatePipe(&out_rd, &out_wr, &sa, 0)) {
        CloseHandle(in_rd); CloseHandle(in_wr);
        return -1;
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
    si.hStdInput = in_rd;
    si.hStdOutput = out_wr;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    char cmd[1400];
    snprintf(cmd, sizeof cmd, "\"%s\" \"%s\"", runner, body);
    BOOL ok = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(in_rd);
    CloseHandle(out_wr);
    if (!ok) { CloseHandle(in_wr); CloseHandle(out_rd); return -1; }
    CloseHandle(pi.hThread);
    e->runner_proc = pi.hProcess;
    e->key_wr = in_wr;
    e->audio_rd = out_rd;
    EnterCriticalSection(&e->fb_lock);
    e->has_frame = 0;
    LeaveCriticalSection(&e->fb_lock);
    if (e->hold) send_byte(e, 'H');
    e->audio_thread = CreateThread(NULL, 0, engine_audio_proc, e, 0, NULL);
    sleep_suppress(e, 1);
    e->gaming_valid = 0;
    e->media_playing = 0;
    e->game_life = 0;
    e->clicker_on = 1;
    return 0;
}

static DWORD WINAPI engine_install_proc(LPVOID arg) {
    VpodEngine *e = (VpodEngine *)arg;
    char out[1024];
    out[0] = '\0';
    int rc;
    InterlockedExchange(&e->install_phase, VPOD_INSTALL_STAGING);
    if (e->install_job == 1)
        rc = vpod_ext_catalog_cmd2(&e->ext, e->install_remove ? "--remove" : "--stage",
                                   e->install_kind, e->install_id, out, sizeof out);
    else if (e->install_job == 2)
        rc = vpod_ext_catalog_cmd2(&e->ext, "--install-file", e->install_path, NULL, out, sizeof out);
    else if (e->install_job == 4)
        rc = vpod_ext_catalog_cmd2(&e->ext, "--update-reprise", e->drive, NULL, out, sizeof out);
    else
        rc = vpod_ext_catalog_cmd2(&e->ext, "--update-all", NULL, NULL, out, sizeof out);
    if (rc == 0 && e->install_job == 3) {
        int staged = 0;
        const char *tab = strchr(out, '\t');
        if (tab) staged = atoi(tab + 1);
        if (staged <= 0) {
            snprintf(e->install_error, sizeof e->install_error, "Everything is already up to date.");
            InterlockedExchange(&e->install_result, 2);
            InterlockedExchange(&e->install_phase, VPOD_INSTALL_DONE);
            return 0;
        }
        snprintf(e->install_subject, sizeof e->install_subject, "%d item%s", staged, staged == 1 ? "" : "s");
    }
    if (rc == 0 && e->install_job != 4) {
        InterlockedExchange(&e->install_phase, VPOD_INSTALL_APPLYING);
        rc = vpod_ext_catalog_cmd2(&e->ext, "--apply", e->drive, NULL, out, sizeof out);
    }
    if (rc != 0) {
        const char *why = strncmp(out, "error\t", 6) == 0 ? out + 6
                        : "Could not apply the change. Check the network connection and try again.";
        snprintf(e->install_error, sizeof e->install_error, "%s", why);
        InterlockedExchange(&e->install_result, -1);
        InterlockedExchange(&e->install_phase, VPOD_INSTALL_FAILED);
    } else {
        InterlockedExchange(&e->install_result, 0);
        InterlockedExchange(&e->install_phase, VPOD_INSTALL_RESTARTING);
    }
    return 0;
}

/* ---- public API ------------------------------------------------------- */

VPOD_ENGINE_API VpodEngine *vpod_engine_create(void) {
    VpodEngine *e = (VpodEngine *)calloc(1, sizeof(VpodEngine));
    if (!e) return NULL;
    InitializeCriticalSection(&e->fb_lock);
    engine_dirs(e);
    e->store_build = 0;
    {
        const char *sb = getenv("VPOD_STORE_BUILD");
        if (sb && *sb) e->store_build = (strcmp(sb, "1") == 0);
    }
    e->system = e->store_build ? 2 : 0;
    e->repriseos = vpod_settings_get_bool(e->settings_path, "repriseos", 1);
    e->play_mode = vpod_settings_get_bool(e->settings_path, "play_mode", 0);
    e->play_expose = vpod_settings_get_bool(e->settings_path, "play_expose", 0);
    e->gaming_extras = vpod_gaming_setting_get(e->settings_path, e->play_mode);
    e->battery_passthrough = vpod_battery_setting_load(e->settings_path);
    e->volume_pct = vpod_settings_get_int(e->settings_path, "host_volume", 100);
    if (e->volume_pct < 0) e->volume_pct = 0;
    if (e->volume_pct > 100) e->volume_pct = 100;
    e->backlight = 32;
    e->game_life = 0;
    e->clicker_on = 1;
    {
        const char *loc = getenv("VPOD_DRIVE_LOCATION");
        if (loc && *loc) snprintf(e->storage_location, sizeof e->storage_location, "%s", loc);
    }
    {
        char loc[1024] = "";
        FILE *sf = fopen(e->settings_path, "rb");
        if (sf) {
            char line[1200];
            while (fgets(line, sizeof line, sf)) {
                if (strncmp(line, "storage_location=", 17) == 0) {
                    char *v = line + 17;
                    size_t n = strlen(v);
                    while (n && (v[n - 1] == '\n' || v[n - 1] == '\r')) v[--n] = '\0';
                    snprintf(loc, sizeof loc, "%s", v);
                }
            }
            fclose(sf);
        }
        if (loc[0] && !e->storage_location[0]) snprintf(e->storage_location, sizeof e->storage_location, "%s", loc);
    }
    vpod_ext_init(&e->ext, VPOD_CAP_DISPLAY | VPOD_CAP_TOUCH_WHEEL | VPOD_CAP_KEYBOARD |
                          VPOD_CAP_AUDIO_OUT | VPOD_CAP_STORAGE | VPOD_CAP_CHARGING);
    e->wasapi = vpod_wasapi_open(44100u);
    if (e->wasapi) vpod_wasapi_set_host_volume(e->wasapi, (float)e->volume_pct / 100.0f);
    InterlockedExchange(&e->running, 1);
    e->frame_thread = CreateThread(NULL, 0, engine_frame_proc, e, 0, NULL);
    return e;
}

VPOD_ENGINE_API void vpod_engine_destroy(VpodEngine *e) {
    if (!e) return;
    vpod_smtc_shutdown();
    engine_stop_guest(e);
    InterlockedExchange(&e->running, 0);
    if (e->frame_thread) { WaitForSingleObject(e->frame_thread, 1000); CloseHandle(e->frame_thread); }
    if (e->audio_thread) { WaitForSingleObject(e->audio_thread, 1000); CloseHandle(e->audio_thread); }
    vpod_wasapi_close(e->wasapi);
    DeleteCriticalSection(&e->fb_lock);
    free(e);
}

VPOD_ENGINE_API int vpod_engine_start(VpodEngine *e) {
    return e ? engine_start(e) : -1;
}

VPOD_ENGINE_API void vpod_engine_stop(VpodEngine *e) {
    if (e) engine_stop_guest(e);
}

VPOD_ENGINE_API void vpod_engine_pump(VpodEngine *e) {
    if (!e) return;
    engine_battery(e);
    if (e->gaming_extras) engine_gaming_read(e);
    engine_play_poll(e);
    if (e->install_phase == VPOD_INSTALL_RESTARTING) {
        if (e->install_was_running) {
            e->install_was_running = 0;
            e->play_running = 0;
            engine_start(e);
        }
        e->install_pct = 100;
        InterlockedExchange(&e->install_phase, VPOD_INSTALL_DONE);
    }
    if (e->install_phase == VPOD_INSTALL_STAGING || e->install_phase == VPOD_INSTALL_APPLYING) {
        int phase = e->install_phase;
        int elapsed = (int)GetTickCount() - e->install_started_ms;
        long long have = 0;
        int parsed = 0;
        if (e->install_progress_path[0]) {
            FILE *pf = fopen(e->install_progress_path, "r");
            if (pf) {
                char line[256] = "";
                if (fgets(line, sizeof line, pf)) {
                    VpodInstallRecord rec;
                    if (vpod_install_parse_record(line, &rec)) {
                        e->install_pct = rec.percent;
                        e->install_bytes_done = rec.bytes_done;
                        e->install_bytes_total = rec.bytes_total;
                        e->install_eta_sec = rec.eta_seconds;
                        parsed = 1;
                    }
                }
                fclose(pf);
            }
        }
        if (!parsed) {
            if (phase == VPOD_INSTALL_STAGING && e->install_total > 0 && e->install_id[0]) {
                char p[900];
                const char *ext = strcmp(e->install_kind, "extension") == 0 ? "rvx" : "zip";
                snprintf(p, sizeof p, "%s\\staged\\%s.%s", e->data_dir, e->install_id, ext);
                WIN32_FILE_ATTRIBUTE_DATA fa;
                if (GetFileAttributesExA(p, GetFileExInfoStandard, &fa))
                    have = ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
            }
            int pct = vpod_install_percent(phase, have, e->install_total, elapsed);
            if (pct >= 0) e->install_pct = pct;
        }
    }
}

VPOD_ENGINE_API int vpod_engine_grab(VpodEngine *e, uint32_t *bgra, uint32_t *seq) {
    if (!e || !bgra) return 0;
    EnterCriticalSection(&e->fb_lock);
    int has = e->has_frame;
    if (has) memcpy(bgra, e->fb, sizeof e->fb);
    if (seq) *seq = (uint32_t)e->frame_seq;
    LeaveCriticalSection(&e->fb_lock);
    return has;
}

VPOD_ENGINE_API void vpod_engine_key(VpodEngine *e, int byte) {
    if (e) send_byte(e, (unsigned char)byte);
}

VPOD_ENGINE_API void vpod_engine_sector(VpodEngine *e, int sector) {
    if (!e) return;
    static const unsigned char dn[6] = { 0, 'M', 'F', 'P', 'B', 0 };
    static const unsigned char up[6] = { 0, 'm', 'f', 'p', 'b', 0 };
    if (sector == 5) {
        send_byte(e, '\n');
    } else if (sector >= 1 && sector <= 4) {
        send_byte(e, dn[sector]);
        Sleep(85);
        send_byte(e, up[sector]);
    }
}

VPOD_ENGINE_API void vpod_engine_touch(VpodEngine *e, int pos) {
    if (!e || !e->key_wr || e->key_wr == INVALID_HANDLE_VALUE) return;
    char msg[4];
    snprintf(msg, sizeof msg, "@%02x", pos & 0x7f);
    DWORD wr = 0;
    WriteFile(e->key_wr, msg, 3, &wr, NULL);
}

VPOD_ENGINE_API void vpod_engine_touch_lift(VpodEngine *e) {
    if (e) send_byte(e, '&');
}

VPOD_ENGINE_API void vpod_engine_status(VpodEngine *e, VpodEngineStatus *out) {
    if (!e || !out) return;
    memset(out, 0, sizeof *out);
    out->running = e->runner_proc != NULL;
    out->store_build = e->store_build;
    out->system = e->system;
    snprintf(out->system_label, sizeof out->system_label, "%s%s", SYS_NAMES[e->system],
             e->system == 0 && e->accurate ? " \xC2\xB7 Acc" : "");
    out->hold = e->hold;
    out->accurate = e->accurate;
    out->repriseos = e->repriseos;
    out->play_mode = e->play_mode;
    out->play_running = e->play_running;
    out->play_launched = vpod_play_status_launched(e->play_status);
    out->play_expose = e->play_expose;
    snprintf(out->play_status, sizeof out->play_status, "%s", e->play_status);
    out->backlight = e->backlight;
    out->playing = e->media_playing;
    out->has_track = e->media_has_track;
    if (e->media_has_track) {
        snprintf(out->title, sizeof out->title, "%s", e->media_track.title);
        snprintf(out->artist, sizeof out->artist, "%s", e->media_track.artist);
        snprintf(out->album, sizeof out->album, "%s", e->media_track.album);
    }
    out->battery_present = e->battery_valid && e->battery.present;
    out->battery_percent = e->battery_valid ? e->battery.percent : 0;
    out->battery_charging = e->battery_valid && e->battery.charging;
    out->battery_passthrough = e->battery_passthrough;
    out->gaming_enabled = e->gaming_extras;
    out->gaming_valid = e->gaming_valid;
    out->gaming_paused = e->gaming_valid && e->gaming.paused;
    out->rewind_frames = e->gaming_valid ? e->gaming.rewind_frames : 0;
    out->rewind_span_ms = e->gaming_valid ? e->gaming.rewind_span_ms : 0;
    if (e->gaming_valid) vpod_gaming_summary(&e->gaming, out->gaming_summary, sizeof out->gaming_summary);
    out->install_active = e->install_phase != VPOD_INSTALL_IDLE;
    out->install_phase = (int)e->install_phase;
    out->install_pct = e->install_pct;
    if (e->install_phase != VPOD_INSTALL_IDLE) {
        vpod_install_label((int)e->install_phase, e->install_subject, e->install_remove,
                           e->install_pct, out->install_label, sizeof out->install_label);
        char bstr[64], estr[64];
        vpod_install_format_bytes(e->install_bytes_done, e->install_bytes_total, bstr, sizeof bstr);
        vpod_install_format_eta(e->install_eta_sec, estr, sizeof estr);
        if (bstr[0] || estr[0]) {
            size_t len = strlen(out->install_label);
            snprintf(out->install_label + len, sizeof out->install_label - len,
                     "%s%s%s%s", bstr[0] ? " · " : "", bstr,
                     estr[0] ? " · " : "", estr);
        }
    }
    snprintf(out->install_error, sizeof out->install_error, "%s", e->install_error);
    out->volume_pct = e->volume_pct;
    out->muted = e->muted;
    out->media_ready = e->media_ready;
}

VPOD_ENGINE_API int vpod_engine_option(VpodEngine *e, const char *key, const char *value) {
    if (!e || !key) return -1;
    int v = value ? atoi(value) : -1;
    if (strcmp(key, "hold") == 0) {
        if (value) { e->hold = v ? 1 : 0; send_byte(e, 'H'); }
        return e->hold;
    }
    if (strcmp(key, "accurate") == 0) {
        if (value) { e->accurate = v ? 1 : 0; engine_start(e); }
        return e->accurate;
    }
    if (strcmp(key, "repriseos") == 0) {
        if (value) { e->repriseos = v ? 1 : 0; vpod_settings_set_bool(e->settings_path, "repriseos", e->repriseos); engine_start(e); }
        return e->repriseos;
    }
    if (strcmp(key, "gaming_extras") == 0) {
        if (value) {
            e->gaming_extras = v ? 1 : 0;
            vpod_gaming_setting_save(e->settings_path, e->gaming_extras);
            engine_start(e);
        }
        return e->gaming_extras;
    }
    if (strcmp(key, "play_mode") == 0) {
        if (value) {
            e->play_mode = v ? 1 : 0;
            vpod_settings_set_bool(e->settings_path, "play_mode", e->play_mode);
            e->play_running = 0;
            e->play_status[0] = '\0';
            if (e->play_mode) { engine_stop_guest(e); play_seed_usb_debug(e->drive); }
            else engine_start(e);
        }
        return e->play_mode;
    }
    if (strcmp(key, "play_expose") == 0) {
        if (value) { e->play_expose = v ? 1 : 0; vpod_settings_set_bool(e->settings_path, "play_expose", e->play_expose); }
        return e->play_expose;
    }
    if (strcmp(key, "volume") == 0) {
        if (value) {
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            e->volume_pct = v;
            vpod_settings_set_int(e->settings_path, "host_volume", v);
            if (e->wasapi) vpod_wasapi_set_host_volume(e->wasapi, e->muted ? 0.0f : (float)v / 100.0f);
        }
        return e->volume_pct;
    }
    if (strcmp(key, "muted") == 0) {
        if (value) {
            e->muted = v ? 1 : 0;
            if (e->wasapi) vpod_wasapi_set_host_volume(e->wasapi, e->muted ? 0.0f : (float)e->volume_pct / 100.0f);
        }
        return e->muted;
    }
    if (strcmp(key, "battery_passthrough") == 0) {
        if (value) { e->battery_passthrough = v ? 1 : 0; vpod_battery_setting_save(e->settings_path, e->battery_passthrough); engine_battery(e); }
        return e->battery_passthrough;
    }
    if (strcmp(key, "system") == 0) {
        if (value) {
            if (v < 0) v = 0;
            if (v > 4) v = 4;
            e->system = v;
            engine_start(e);
        }
        return e->system;
    }
    return -1;
}

VPOD_ENGINE_API int vpod_engine_gaming(VpodEngine *e, const char *verb, const char *arg) {
    if (!e || !verb) return -1;
    char probe[96];
    if (vpod_gaming_cmd(probe, sizeof probe, 1, verb, arg) < 0) return -1;
    engine_gaming_send(e, verb, arg);
    if (strcmp(verb, "rewind") == 0) e->gaming_rewind_held = (arg && strcmp(arg, "on") == 0);
    return 0;
}

static void play_metadata_path(VpodEngine *e, char *out, size_t cap) {
    (void)e;
    out[0] = '\0';
    const char *env = getenv("VPOD_GAMES_METADATA");
    if (env && *env) { snprintf(out, cap, "%s", env); return; }
    char exed[600], probe[800];
    exe_dir(exed, sizeof exed);
    if (exed[0]) {
        snprintf(probe, sizeof probe, "%s\\games\\clickwheel-games\\metadata.json", exed);
        if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) { snprintf(out, cap, "%s", probe); return; }
    }
}

static int play_casecmp(const char *a, const char *b) {
    while (*a && *b) {
        int ca = (unsigned char)*a++, cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca += 'a' - 'A';
        if (cb >= 'A' && cb <= 'Z') cb += 'a' - 'A';
        if (ca != cb) return ca - cb;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static int play_cmp(const void *x, const void *y) {
    return play_casecmp(((const VpodPlayGame *)x)->name, ((const VpodPlayGame *)y)->name);
}

VPOD_ENGINE_API int vpod_engine_play_list(VpodEngine *e, char *out, size_t cap) {
    if (!e || !out || cap == 0) return -1;
    out[0] = '\0';
    char dir[900], pattern[960];
    snprintf(dir, sizeof dir, "%s\\Reprise\\Games", e->drive);
    snprintf(pattern, sizeof pattern, "%s\\*", dir);
    VpodPlayGame games[VPOD_PLAY_MAX_GAMES];
    int count = 0;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            if (count >= VPOD_PLAY_MAX_GAMES) break;
            char bundle[960];
            snprintf(bundle, sizeof bundle, "%s\\%s", dir, fd.cFileName);
            VpodPlayGame g;
            if (vpod_play_read_bundle(bundle, fd.cFileName, &g) == 0) games[count++] = g;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (count > 1) qsort(games, (size_t)count, sizeof games[0], play_cmp);
    char meta[800];
    play_metadata_path(e, meta, sizeof meta);
    if (meta[0] && count > 0) vpod_play_enrich(games, count, meta);
    size_t used = 0;
    for (int i = 0; i < count && used + 2 < cap; i++) {
        int n = snprintf(out + used, cap - used, "%s\t%s\t%s\t%s\t%s\t%s\n",
                         games[i].id, games[i].name, games[i].version, games[i].developer,
                         games[i].released, games[i].description);
        if (n < 0 || (size_t)n >= cap - used) break;
        used += (size_t)n;
    }
    return count;
}

VPOD_ENGINE_API int vpod_engine_play_launch(VpodEngine *e, const char *id) {
    if (!e || !id || !*id) return -1;
    char dir[900], pattern[960];
    snprintf(dir, sizeof dir, "%s\\Reprise\\Games", e->drive);
    snprintf(pattern, sizeof pattern, "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return -2;
    int found = -1;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        char bundle[960];
        snprintf(bundle, sizeof bundle, "%s\\%s", dir, fd.cFileName);
        VpodPlayGame g;
        if (vpod_play_read_bundle(bundle, fd.cFileName, &g) == 0 && strcmp(g.id, id) == 0) {
            e->system = 0;
            e->repriseos = 1;
            engine_play_request(e, &g);
            e->play_running = 1;
            found = 0;
            break;
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    if (found != 0) return -2;
    return engine_start(e);
}

VPOD_ENGINE_API int vpod_engine_play_shelf(VpodEngine *e) {
    if (!e) return -1;
    engine_stop_guest(e);
    e->play_running = 0;
    e->play_status[0] = '\0';
    return 0;
}

VPOD_ENGINE_API int vpod_engine_catalog(VpodEngine *e, char *out, size_t cap) {
    if (!e || !out || cap == 0) return -1;
    out[0] = '\0';
    int rc = vpod_ext_catalog_cmd2(&e->ext, "--list", "all", NULL, out, cap);
    return rc == 0 ? 0 : -1;
}

VPOD_ENGINE_API int vpod_engine_install(VpodEngine *e, int job, const char *kind,
                                        const char *id, int remove,
                                        const char *name, const char *path) {
    if (!e || e->install_phase != VPOD_INSTALL_IDLE) return -1;
    e->install_job = job;
    e->install_remove = remove;
    snprintf(e->install_kind, sizeof e->install_kind, "%s", kind ? kind : "");
    snprintf(e->install_id, sizeof e->install_id, "%s", id ? id : "");
    snprintf(e->install_subject, sizeof e->install_subject, "%s", name ? name : "");
    snprintf(e->install_path, sizeof e->install_path, "%s", path ? path : "");
    e->install_total = 0;
    e->install_pct = 0;
    e->install_bytes_done = -1;
    e->install_bytes_total = -1;
    e->install_eta_sec = -1;
    snprintf(e->install_progress_path, sizeof e->install_progress_path, "%s\\install-progress", e->data_dir);
    DeleteFileA(e->install_progress_path);
    vpod_win_setenv("VPOD_PROGRESS_FILE", e->install_progress_path, 1);
    e->install_error[0] = '\0';
    e->install_result = -1;
    e->install_was_running = e->runner_proc != NULL;
    e->install_started_ms = (int)GetTickCount();
    engine_stop_guest(e);
    InterlockedExchange(&e->install_phase, VPOD_INSTALL_STAGING);
    e->install_thread = CreateThread(NULL, 0, engine_install_proc, e, 0, NULL);
    return 0;
}

VPOD_ENGINE_API int vpod_engine_set_storage(VpodEngine *e, const char *location) {
    if (!e) return -1;
    snprintf(e->storage_location, sizeof e->storage_location, "%s", location ? location : "");
    char tmp[1400];
    snprintf(tmp, sizeof tmp, "%s.tmp", e->settings_path);
    FILE *out = fopen(tmp, "wb");
    if (!out) return -1;
    FILE *in = fopen(e->settings_path, "rb");
    if (in) {
        char line[1200];
        while (fgets(line, sizeof line, in)) {
            if (strncmp(line, "storage_location=", 17) == 0) continue;
            fputs(line, out);
        }
        fclose(in);
    }
    fprintf(out, "storage_location=%s\n", e->storage_location);
    fclose(out);
    MoveFileExA(tmp, e->settings_path, MOVEFILE_REPLACE_EXISTING);
    engine_start(e);
    return 0;
}

VPOD_ENGINE_API int vpod_engine_storage(VpodEngine *e, char *out, size_t cap) {
    if (!e || !out || cap == 0) return -1;
    snprintf(out, cap, "%s", e->drive[0] ? e->drive : e->storage_location);
    return 0;
}

VPOD_ENGINE_API int vpod_engine_update_reprise(VpodEngine *e) {
    if (!e || e->install_phase != VPOD_INSTALL_IDLE) return -1;
    e->install_job = 4;
    e->install_remove = 0;
    snprintf(e->install_kind, sizeof e->install_kind, "extension");
    e->install_id[0] = '\0';
    snprintf(e->install_subject, sizeof e->install_subject, "RepriseOS");
    e->install_error[0] = '\0';
    e->install_result = -1;
    e->install_was_running = e->runner_proc != NULL;
    e->install_started_ms = (int)GetTickCount();
    engine_stop_guest(e);
    InterlockedExchange(&e->install_phase, VPOD_INSTALL_STAGING);
    e->install_thread = CreateThread(NULL, 0, engine_install_proc, e, 0, NULL);
    return 0;
}

VPOD_ENGINE_API void vpod_engine_install_ack(VpodEngine *e) {
    if (!e) return;
    if (e->install_phase == VPOD_INSTALL_DONE || e->install_phase == VPOD_INSTALL_FAILED) {
        if (e->install_thread) { WaitForSingleObject(e->install_thread, 500); CloseHandle(e->install_thread); e->install_thread = NULL; }
        e->install_pct = 0;
        InterlockedExchange(&e->install_phase, VPOD_INSTALL_IDLE);
    }
}

VPOD_ENGINE_API int vpod_engine_media_key(VpodEngine *e, int command) {
    if (!e) return -1;
    unsigned char out[4], rel = 0;
    int n = vpod_media_command_bytes(command, 1, e->media_playing, out, &rel);
    if (n <= 0) return 0;
    send_byte(e, out[0]);
    if (rel) { Sleep(85); send_byte(e, rel); }
    return n;
}

VPOD_ENGINE_API int vpod_engine_smtc_init(VpodEngine *e, void *hwnd) {
    if (!e) return -1;
    int rc = vpod_smtc_init(hwnd, engine_media_cb, e);
    e->media_ready = (rc == 0);
    return rc;
}

#endif /* _WIN32 */
