/*
 * inni-pcm-sink.c — InniLib 2.0 audio sink, radio daemon, mic/FM capture
 * source, and CPU/power helper for vPod on Innioasis Y1 (Linux 6.18.56).
 *
 * Pure C, links directly against InniLib 2.0 (libinni.a / innilib.h) with
 * zero dependency on aplay, libasound, BlueALSA, BlueZ or amixer:
 *   - Wired output:   InniLib pure-C ALSA PCM (/dev/snd/pcmC0D0p)
 *   - Bluetooth:      InniLib userspace A2DP SBC/AAC + AVRCP Absolute Volume
 *   - FM tuner:       InniLib MT6627 FM tuner (routes audio to the DAC)
 *   - Mic / FM:       InniLib recording & MT6627 FM tuner APIs
 *   - CPU / Power:    InniLib MT6572 dual-core governor & sleep/wake APIs
 *
 * Usage:
 *   inni-pcm-sink [sample_rate]          Read S16_LE stereo PCM on stdin -> wired/BT
 *   inni-pcm-sink --radio-daemon         Own Bluetooth, FM and audio output;
 *                                        serve controls on /tmp/vpod/radio.sock
 *   inni-pcm-sink --capture              Record 44.1 kHz S16_LE stereo PCM -> stdout
 *   inni-pcm-sink --fm-capture           Stream MT6627 FM tuner PCM -> stdout
 *   inni-pcm-sink --cpu <guest|idle>     Switch MT6572 CPU profile for vPod
 *   inni-pcm-sink --power <sleep|wake|poweroff|reboot>
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "innilib.h"

#define VPOD_ROOT_DEFAULT "/mnt/sdcard/.vpod"
#define VPOD_RUN_DEFAULT "/tmp/vpod"
#define VPOD_FM_DEFAULT_KHZ 87500
#define VPOD_FM_MIN_KHZ 87500
#define VPOD_FM_MAX_KHZ 108000
#define VPOD_FM_VOLUME_DEFAULT 176

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

/* ---------------------------------------------------------------- paths */

static const char *vpod_root(void)
{
    const char *env = getenv("PODIUM_DATA_DIR");
    return (env && *env) ? env : VPOD_ROOT_DEFAULT;
}

static const char *vpod_run_dir(void)
{
    const char *env = getenv("PODIUM_RUN_DIR");
    return (env && *env) ? env : VPOD_RUN_DEFAULT;
}

static void vpod_path(char *out, size_t size, const char *rel)
{
    snprintf(out, size, "%s/%s", vpod_root(), rel);
}

static void vpod_run_path(char *out, size_t size, const char *rel)
{
    snprintf(out, size, "%s/%s", vpod_run_dir(), rel);
}

static void vpod_ensure_dirs(void)
{
    char path[512];

    mkdir(vpod_root(), 0777);
    vpod_path(path, sizeof path, "state");
    mkdir(path, 0777);
    vpod_path(path, sizeof path, "accessory");
    mkdir(path, 0777);
    vpod_path(path, sizeof path, "logs");
    mkdir(path, 0777);
    mkdir(vpod_run_dir(), 0777);
}

static ssize_t read_full(int fd, void *buf, size_t n)
{
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < n && !g_stop) {
        ssize_t r = read(fd, p + got, n - got);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (r == 0)
            break;
        got += (size_t)r;
    }
    return (ssize_t)got;
}

static int write_all(int fd, const void *buf, size_t n)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < n && !g_stop) {
        ssize_t w = write(fd, p + sent, n - sent);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        sent += (size_t)w;
    }
    return 0;
}

static void sleep_ms(unsigned ms)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    while (nanosleep(&ts, &ts) < 0 && errno == EINTR && !g_stop)
        ;
}

static void trim_line(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' ||
                     s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
}

static bool read_text_file(const char *path, char *buf, size_t size)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    bool ok = (fgets(buf, (int)size, f) != NULL);
    fclose(f);
    if (!ok) {
        if (size)
            buf[0] = 0;
        return false;
    }
    trim_line(buf);
    return true;
}

static int read_int_file(const char *path, int def)
{
    char buf[48];
    if (!read_text_file(path, buf, sizeof buf))
        return def;
    char *end = NULL;
    long v = strtol(buf, &end, 10);
    if (end == buf)
        return def;
    return (int)v;
}

static bool write_text_file(const char *path, const char *text)
{
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.new.%ld", path, (long)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f)
        return false;
    bool ok = (fputs(text, f) != EOF);
    if (fclose(f) != 0)
        ok = false;
    if (ok) {
        if (rename(tmp, path) != 0)
            ok = false;
    }
    if (!ok)
        unlink(tmp);
    return ok;
}

static bool vpod_write_file(const char *rel, const char *text)
{
    char path[512];
    vpod_ensure_dirs();
    vpod_path(path, sizeof path, rel);
    return write_text_file(path, text);
}

static void vpod_write_int(const char *rel, int value)
{
    char text[32];
    snprintf(text, sizeof text, "%d\n", value);
    vpod_write_file(rel, text);
}

static bool file_flag_enabled(const char *path)
{
    char buf[16];
    return read_text_file(path, buf, sizeof buf) && buf[0] == '1';
}

/* ------------------------------------------------------- radio state */

static pthread_mutex_t g_audio_mtx = PTHREAD_MUTEX_INITIALIZER;
static bool g_fm_powered = false;
static int g_fm_khz = VPOD_FM_DEFAULT_KHZ;
static int g_fm_vol15 = 10;
static int g_fm_vol_cb = -325;
static int g_last_rssi = -1;
static int g_last_stereo = -1;
static bool g_wired_open = false;
static unsigned long g_wired_rate = 44100;
static bool g_wake_held = false;
static bool g_stream_active = false;

static void fm_freq_store(int khz)
{
    char text[32];

    if (khz < VPOD_FM_MIN_KHZ || khz > VPOD_FM_MAX_KHZ)
        khz = VPOD_FM_DEFAULT_KHZ;
    g_fm_khz = khz;
    snprintf(text, sizeof text, "%d\n", khz);
    vpod_write_file("state/fm-freq-khz", text);
    vpod_write_file("fm-frequency", text);
}

static void fm_accessory_store(bool accessory_on)
{
    char path[512], first[32] = "", second[32] = "", want[32], text[64];
    const char *onword = accessory_on ? "on" : "off";

    vpod_ensure_dirs();
    vpod_path(path, sizeof path, "accessory/fm");
    FILE *f = fopen(path, "r");
    if (f) {
        if (fgets(first, sizeof first, f)) {
            trim_line(first);
            if (fgets(second, sizeof second, f))
                trim_line(second);
        }
        fclose(f);
    }
    snprintf(want, sizeof want, "%d", g_fm_khz);
    if (!strcmp(first, onword) && !strcmp(second, want))
        return;
    snprintf(text, sizeof text, "%s\n%d\n", onword, g_fm_khz);
    write_text_file(path, text);
}

static bool fm_jack_present(void)
{
    const char *env = getenv("PODIUM_DOCK_JACK");
    if (env && *env)
        return atoi(env) != 0;

    char buf[64];
    const char *file = getenv("PODIUM_JACK_FILE");
    if (!file || !*file)
        file = "/run/podium/headphones";
    if (read_text_file(file, buf, sizeof buf))
        return atoi(buf) != 0;

    /* Fallback to the switch class, as the Y2 helper does. */
    if (read_text_file("/sys/class/switch/h2w/state", buf, sizeof buf)) {
        long v = strtol(buf, NULL, 10);
        if (v > 0 && ((v & 0x2) || (v & 0x4)))
            return true;
    }
    return false;
}

static bool fm_tuner_available(void)
{
    if (access("/dev/fm", F_OK) == 0 || access("/dev/stpfm", F_OK) == 0 ||
        access("/dev/radio0", F_OK) == 0)
        return true;
    return access("/mnt/sdcard/.system/bt/mtk_fm_drv.ko", F_OK) == 0;
}

static void fm_mode_read(char *out, size_t size)
{
    char path[512], buf[64];

    vpod_path(path, sizeof path, "fm-mode");
    if (read_text_file(path, buf, sizeof buf) && buf[0]) {
        if (!strcmp(buf, "alt") || !strncmp(buf, "iridium", 7)) {
            snprintf(out, size, "alt");
            return;
        }
        if (!strcmp(buf, "on") || !strncmp(buf, "native", 6)) {
            snprintf(out, size, "on");
            return;
        }
        if (!strcmp(buf, "off")) {
            snprintf(out, size, "off");
            return;
        }
    }
    vpod_path(path, sizeof path, "mode");
    if (read_text_file(path, buf, sizeof buf) && !strncmp(buf, "rockbox", 7))
        snprintf(out, size, "alt");
    else
        snprintf(out, size, "on");
}

/* Keep the guest accessory's switch in step with the menu's FM Radio mode. */
static void fm_reconcile(void)
{
    char mode[16];

    fm_mode_read(mode, sizeof mode);
    bool on = !strcmp(mode, "on") && fm_jack_present() && fm_tuner_available();
    fm_accessory_store(on);
}

static int fm_volume_level_from_file(void)
{
    char path[512];
    int level;

    vpod_path(path, sizeof path, "accessory/fm-volume");
    level = read_int_file(path, VPOD_FM_VOLUME_DEFAULT);
    if (level < 0 || level > 256)
        level = VPOD_FM_VOLUME_DEFAULT;
    return level;
}

static int fm_volume_cb_for_level(int level)
{
    if (level <= 0)
        return -740;
    if (level >= 256)
        return 0;
    double db = 20.0 * log10((double)level / 256.0);
    int cb = (int)lround(db * 100.0);
    if (cb < -740)
        cb = -740;
    if (cb > -5)
        cb = 0;
    return cb;
}

static void daemon_close_wired_locked(void)
{
    if (g_wired_open) {
        inni_audio_set_dma_running(false);
        inni_audio_close();
        g_wired_open = false;
    }
}

static void daemon_wake_sync_locked(void)
{
    bool want = g_stream_active || g_fm_powered;
    if (want != g_wake_held) {
        inni_audio_wake_lock(want);
        g_wake_held = want;
    }
}

static void fm_update_rds_locked(bool force)
{
    int rssi = 0, stereo = 0;
    char text[1024], stations[512], path[512];
    size_t used = 0, pos = 0;

    if (!g_fm_powered)
        return;
    rssi = inni_fm_get_rssi();
    if (rssi < 0)
        rssi = 0;
    if (rssi > 255)
        rssi = 255;
    stereo = inni_fm_is_stereo() ? 1 : 0;
    if (!force && rssi == g_last_rssi && stereo == g_last_stereo)
        return;
    g_last_rssi = rssi;
    g_last_stereo = stereo;
    used = (size_t)snprintf(text, sizeof text, "rssi %d\nstereo %d\n", rssi, stereo);
    stations[0] = 0;
    vpod_path(path, sizeof path, "fm-stations");
    FILE *f = fopen(path, "r");
    if (f) {
        char line[64];
        while (fgets(line, sizeof line, f) && pos + 40 < sizeof stations) {
            unsigned khz = 0, level = 0;
            if (sscanf(line, "%u\t%u", &khz, &level) == 2 ||
                sscanf(line, "%u %u", &khz, &level) == 2) {
                pos += (size_t)snprintf(stations + pos, sizeof stations - pos,
                                        "station %u %u\n", khz, level);
            }
        }
        fclose(f);
    }
    if (used < sizeof text - 1)
        snprintf(text + used, sizeof text - used, "%s", stations);
    vpod_path(path, sizeof path, "accessory/rds");
    write_text_file(path, text);
}

static int fm_power_locked(bool on)
{
    if (on) {
        if (!fm_tuner_available())
            return -1;
        if (!fm_jack_present())
            return -2;
        if (!g_fm_powered) {
            int level = fm_volume_level_from_file();
            daemon_close_wired_locked();
            g_fm_vol15 = (level * 15 + 128) / 256;
            g_fm_vol_cb = fm_volume_cb_for_level(level);
            inni_audio_set_fm_volume_cb(g_fm_vol_cb);
            if (inni_fm_power(true) != 0)
                return -3;
            inni_fm_set_mute(false);
            inni_fm_tune(g_fm_khz * 1000);
            inni_fm_set_volume(g_fm_vol15);
            g_fm_powered = true;
            g_last_rssi = -1;
            g_last_stereo = -1;
            vpod_write_int("state/fm-powered", 1);
            daemon_wake_sync_locked();
            fm_update_rds_locked(true);
        }
        return 0;
    }
    if (g_fm_powered) {
        inni_fm_set_mute(true);
        inni_fm_power(false);
        g_fm_powered = false;
        vpod_write_int("state/fm-powered", 0);
        daemon_wake_sync_locked();
    }
    return 0;
}

static int fm_tune_locked(int khz)
{
    if (khz < VPOD_FM_MIN_KHZ || khz > VPOD_FM_MAX_KHZ)
        khz = VPOD_FM_DEFAULT_KHZ;
    if (g_fm_powered) {
        inni_fm_tune(khz * 1000);
        int hz = inni_fm_get_freq();
        if (hz >= VPOD_FM_MIN_KHZ * 1000 && hz <= VPOD_FM_MAX_KHZ * 1000)
            khz = (hz + 500) / 1000;
    }
    fm_freq_store(khz);
    {
        char mode[16];
        fm_mode_read(mode, sizeof mode);
        fm_accessory_store(!strcmp(mode, "on") && fm_jack_present() && fm_tuner_available());
    }
    fm_update_rds_locked(true);
    return g_fm_khz;
}

/* --------------------------------------------------------- Bluetooth */

static void bt_format_addr(const uint8_t bd[6], char out[18])
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
             bd[5], bd[4], bd[3], bd[2], bd[1], bd[0]);
}

static bool bt_parse_addr(const char *text, uint8_t out[6])
{
    unsigned a[6];
    char tail;

    if (sscanf(text, "%2x:%2x:%2x:%2x:%2x:%2x%c",
               &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &tail) != 6)
        return false;
    for (int i = 0; i < 6; i++) {
        if (a[i] > 0xFFu)
            return false;
        out[5 - i] = (uint8_t)a[i];
    }
    return true;
}

static void sanitize_field(char *s)
{
    for (; *s; s++) {
        if (*s == '\t' || *s == '\r' || *s == '\n')
            *s = ' ';
    }
}

static bool bt_is_ready_state(void)
{
    enum inni_bt_state st = inni_bt_get_state();
    return st == INNI_BT_STATE_IDLE || st == INNI_BT_STATE_SCANNING ||
           st == INNI_BT_STATE_CONNECTING || st == INNI_BT_STATE_CONNECTED ||
           st == INNI_BT_STATE_STREAMING;
}

static bool bt_wait_ready(int max_ms)
{
    for (int waited = 0; waited <= max_ms; waited += 50) {
        if (g_stop)
            return false;
        if (!inni_bt_is_enabled())
            return false;
        enum inni_bt_state st = inni_bt_get_state();
        if (st == INNI_BT_STATE_ERROR)
            return false;
        if (bt_is_ready_state())
            return true;
        sleep_ms(50);
    }
    return false;
}

static int bt_power_on(void)
{
    inni_bt_init();
    inni_bt_set_enabled(true);
    vpod_write_int("state/bt-enabled", 1);
    if (!bt_wait_ready(5000)) {
        inni_bt_set_enabled(false);
        vpod_write_int("state/bt-enabled", 0);
        return -1;
    }
    return 0;
}

static void bt_power_off(void)
{
    inni_bt_set_enabled(false);
    vpod_write_int("state/bt-enabled", 0);
}

/* ---------------------------------------------------------- protocol */

static void reply_str(int fd, const char *s)
{
    (void)write_all(fd, s, strlen(s));
}

static void reply_error(int fd, const char *why)
{
    char buf[320];
    snprintf(buf, sizeof buf, "error\t%s\n", why);
    reply_str(fd, buf);
}

static void reply_ok(int fd)
{
    reply_str(fd, "ok\n");
}

static void reply_progress(int fd, int pct, const char *what)
{
    char buf[256];
    if (what && *what)
        snprintf(buf, sizeof buf, "@progress %d %s\n", pct, what);
    else
        snprintf(buf, sizeof buf, "@progress %d\n", pct);
    reply_str(fd, buf);
}

/* True while the caller is still reading; a cancelled busy page closes its
 * socket, so a long scan/connect can stop waiting at once. */
static bool ctl_client_alive(int fd)
{
    char c;
    ssize_t r = recv(fd, &c, 1, MSG_PEEK | MSG_DONTWAIT);
    if (r == 0)
        return false;
    if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
        return false;
    return true;
}

static void bt_print_list(int fd)
{
    struct inni_bt_device devs[INNI_BT_MAX_DEVICES];
    int n = inni_bt_get_devices(devs, INNI_BT_MAX_DEVICES);

    for (int i = 0; i < n; i++) {
        char addr[18], name[80], flags[4] = "-";
        bool any = false;
        bt_format_addr(devs[i].bdaddr, addr);
        snprintf(name, sizeof name, "%s", devs[i].name);
        sanitize_field(name);
        if (!name[0])
            snprintf(name, sizeof name, "Bluetooth Device");
        flags[0] = 0;
        if (devs[i].connected) {
            strcat(flags, "C");
            any = true;
        }
        if (devs[i].paired) {
            strcat(flags, "P");
            any = true;
        }
        if (!any)
            snprintf(flags, sizeof flags, "-");
        char line[256];
        snprintf(line, sizeof line, "%s\t%s\taudio\t%s\n", addr, flags, name);
        reply_str(fd, line);
    }
}

static void bt_print_state(int fd)
{
    bool on = inni_bt_is_enabled();
    char line[256];

    snprintf(line, sizeof line, "power\t%s\n", on ? "on" : "off");
    reply_str(fd, line);
    if (on && inni_bt_is_connected()) {
        uint8_t bd[6] = {0};
        char addr[18] = "00:00:00:00:00:00";
        const char *name = inni_bt_get_connected_name();
        char clean[80];
        if (inni_bt_get_active_bdaddr(bd))
            bt_format_addr(bd, addr);
        snprintf(clean, sizeof clean, "%s", name ? name : "");
        sanitize_field(clean);
        if (!clean[0])
            snprintf(clean, sizeof clean, "Bluetooth Device");
        snprintf(line, sizeof line, "connected %s %s\n", addr, clean);
        reply_str(fd, line);
    }
}

static void daemon_fm_state(int fd)
{
    char mode[16], line[128];
    int jack, avail, powered, khz, rssi = 0, stereo = 0;

    fm_reconcile();
    jack = fm_jack_present() ? 1 : 0;
    if (!jack) {
        pthread_mutex_lock(&g_audio_mtx);
        fm_power_locked(false);
        pthread_mutex_unlock(&g_audio_mtx);
    }
    avail = fm_tuner_available() ? 1 : 0;
    fm_mode_read(mode, sizeof mode);
    pthread_mutex_lock(&g_audio_mtx);
    powered = g_fm_powered ? 1 : 0;
    khz = g_fm_khz;
    if (g_fm_powered) {
        rssi = inni_fm_get_rssi();
        stereo = inni_fm_is_stereo() ? 1 : 0;
        fm_update_rds_locked(false);
    }
    pthread_mutex_unlock(&g_audio_mtx);

    snprintf(line, sizeof line, "available\t%d\n", avail);
    reply_str(fd, line);
    snprintf(line, sizeof line, "jack\t%d\n", jack);
    reply_str(fd, line);
    snprintf(line, sizeof line, "mode\t%s\n", mode);
    reply_str(fd, line);
    if (avail) {
        snprintf(line, sizeof line, "powered\t%d\n", powered);
        reply_str(fd, line);
        snprintf(line, sizeof line, "khz\t%d\n", khz);
        reply_str(fd, line);
        if (powered) {
            snprintf(line, sizeof line, "signal\t%d\n", rssi);
            reply_str(fd, line);
            snprintf(line, sizeof line, "stereo\t%d\n", stereo);
            reply_str(fd, line);
        }
    }
    reply_str(fd, "capture\tplughw:0,2\n");
}

static void daemon_handle_ctl(int fd, char *req)
{
    char *parts[8];
    int np = 0;
    char *p = req;

    while (np < 8) {
        parts[np++] = p;
        char *tab = strchr(p, '\t');
        if (!tab)
            break;
        *tab = 0;
        p = tab + 1;
    }
    for (int i = 0; i < np; i++) {
        parts[i][strcspn(parts[i], "\r\n")] = 0;
    }
    if (np == 0 || !parts[0][0]) {
        reply_error(fd, "missing command");
        return;
    }
    const char *verb = parts[0];
    const char *a1 = np > 1 ? parts[1] : "";

    if (!strcmp(verb, "bt-state")) {
        bt_print_state(fd);
        return;
    }
    if (!strcmp(verb, "bt-list")) {
        bt_print_list(fd);
        return;
    }
    if (!strcmp(verb, "bt-power")) {
        if (!strcmp(a1, "on")) {
            if (bt_power_on() != 0) {
                reply_error(fd, "Bluetooth is not available");
                return;
            }
            reply_ok(fd);
        } else if (!strcmp(a1, "off")) {
            bt_power_off();
            reply_ok(fd);
        } else {
            reply_error(fd, "use bt-power on or off");
        }
        return;
    }
    if (!strcmp(verb, "bt-scan")) {
        int secs = atoi(a1);
        if (secs <= 0 || secs > 30)
            secs = 8;
        if (!inni_bt_is_enabled()) {
            if (bt_power_on() != 0) {
                reply_error(fd, "Bluetooth is not available");
                return;
            }
        }
        if (!bt_wait_ready(4000)) {
            reply_error(fd, "Bluetooth is not ready");
            return;
        }
        if (!inni_bt_is_scanning() && inni_bt_start_scan() != 0) {
            reply_error(fd, "Could not start scanning");
            return;
        }
        reply_progress(fd, 5, "Scanning for devices");
        int elapsed = 0;
        while (elapsed < secs * 1000 && !g_stop && ctl_client_alive(fd)) {
            sleep_ms(200);
            elapsed += 200;
            if (elapsed % 1000 == 0)
                reply_progress(fd, 5 + elapsed * 85 / (secs * 1000), "Scanning for devices");
        }
        if (!ctl_client_alive(fd))
            return;
        for (int i = 0; i < 40 && !g_stop && ctl_client_alive(fd) && inni_bt_is_scanning(); i++) {
            sleep_ms(100);
            if (i % 4 == 0)
                reply_progress(fd, 90 + i / 4, "Finishing scan");
        }
        if (!ctl_client_alive(fd))
            return;
        reply_progress(fd, 100, "Scan complete");
        reply_ok(fd);
        return;
    }
    if (!strcmp(verb, "bt-connect")) {
        uint8_t bd[6];
        if (!bt_parse_addr(a1, bd)) {
            reply_error(fd, "Invalid Bluetooth address");
            return;
        }
        if (!inni_bt_is_enabled()) {
            if (bt_power_on() != 0) {
                reply_error(fd, "Bluetooth is not available");
                return;
            }
        }
        if (!bt_wait_ready(4000)) {
            reply_error(fd, "Bluetooth is not ready");
            return;
        }
        uint8_t active[6] = {0};
        if (inni_bt_is_connected() && inni_bt_get_active_bdaddr(active) &&
            memcmp(active, bd, 6) == 0) {
            reply_ok(fd);
            return;
        }
        if (inni_bt_is_connected()) {
            inni_bt_disconnect();
            for (int i = 0; i < 20 && inni_bt_is_connected(); i++)
                sleep_ms(50);
        }
        inni_bt_connect_device(bd);
        reply_progress(fd, 15, "Connecting");
        /* Real headphones can take more than 9 seconds to reconnect. Stay
         * inside the 30 second menu timeout and the 35 second runner limit. */
        for (int waited = 0; waited < 20000 && !g_stop && ctl_client_alive(fd); waited += 100) {
            sleep_ms(100);
            if (inni_bt_is_connected() && inni_bt_get_active_bdaddr(active) &&
                memcmp(active, bd, 6) == 0) {
                reply_progress(fd, 100, "Connected");
                reply_ok(fd);
                return;
            }
            if (!inni_bt_is_enabled() || inni_bt_get_state() == INNI_BT_STATE_ERROR)
                break;
            if (waited % 1000 == 0)
                reply_progress(fd, 15 + waited * 80 / 20000, "Connecting");
        }
        reply_error(fd, "The device did not connect");
        return;
    }
    if (!strcmp(verb, "bt-disconnect")) {
        if (inni_bt_is_connected())
            inni_bt_disconnect();
        for (int i = 0; i < 60 && inni_bt_is_connected(); i++)
            sleep_ms(50);
        if (inni_bt_is_connected()) {
            reply_error(fd, "The device did not disconnect");
            return;
        }
        reply_ok(fd);
        return;
    }
    if (!strcmp(verb, "bt-forget")) {
        uint8_t bd[6];
        if (!bt_parse_addr(a1, bd)) {
            reply_error(fd, "Invalid Bluetooth address");
            return;
        }
        inni_bt_forget_device(bd);
        sleep_ms(100);
        reply_ok(fd);
        return;
    }
    if (!strcmp(verb, "bt-codec")) {
        int codec = inni_bt_get_active_device_codec();
        const char *name = codec == INNI_BT_CODEC_AAC ? "aac" :
                           codec == INNI_BT_CODEC_SBC_XQ ? "sbc-xq" : "sbc";
        char line[64];
        snprintf(line, sizeof line, "codec\t%s\n", name);
        reply_str(fd, line);
        return;
    }
    if (!strcmp(verb, "bt-set-codec")) {
        int codec = !strcmp(a1, "aac") || !strcmp(a1, "2") ? INNI_BT_CODEC_AAC :
                    !strcmp(a1, "sbc-xq") || !strcmp(a1, "1") ? INNI_BT_CODEC_SBC_XQ :
                    INNI_BT_CODEC_SBC;
        inni_bt_set_active_device_codec(codec);
        reply_ok(fd);
        return;
    }
    if (!strcmp(verb, "bt-route-sync") || !strcmp(verb, "bt-route-watch")) {
        reply_ok(fd);
        return;
    }

    if (!strcmp(verb, "fm-state")) {
        daemon_fm_state(fd);
        return;
    }
    if (!strcmp(verb, "fm-jack")) {
        reply_str(fd, fm_jack_present() ? "1\n" : "0\n");
        return;
    }
    if (!strcmp(verb, "fm-mode")) {
        char mode[16];
        if (a1[0]) {
            if (!strcmp(a1, "off") || !strcmp(a1, "on") || !strcmp(a1, "alt")) {
                if (!strcmp(a1, "on")) {
                    char boot[64], path[512];
                    vpod_path(path, sizeof path, "mode");
                    if (read_text_file(path, boot, sizeof boot) &&
                        !strncmp(boot, "rockbox", 7)) {
                        reply_error(fd, "The iPod Radio screen is not available in Rockbox");
                        return;
                    }
                }
                if (!strcmp(a1, "on")) {
                    /* Alt player stops before On attaches the remote. */
                }
                char text[16];
                snprintf(text, sizeof text, "%s\n", a1);
                pthread_mutex_lock(&g_audio_mtx);
                fm_power_locked(false);
                vpod_write_file("fm-mode", text);
                fm_reconcile();
                pthread_mutex_unlock(&g_audio_mtx);
                snprintf(mode, sizeof mode, "%s", a1);
            } else {
                reply_error(fd, "use fm-mode off, on or alt");
                return;
            }
        } else {
            fm_reconcile();
            fm_mode_read(mode, sizeof mode);
        }
        char line[32];
        snprintf(line, sizeof line, "mode\t%s\n", mode);
        reply_str(fd, line);
        return;
    }
    if (!strcmp(verb, "fm-open")) {
        char mode[16], path[512];
        fm_mode_read(mode, sizeof mode);
        if (strcmp(mode, "alt")) {
            reply_error(fd, "FM mode is not Alt");
            return;
        }
        if (!fm_tuner_available()) {
            reply_error(fd, "No FM tuner was found on this player");
            return;
        }
        if (!fm_jack_present()) {
            reply_error(fd, "Plug in headphones to listen to FM radio");
            return;
        }
        vpod_run_path(path, sizeof path, "fm-request");
        int f = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (f < 0) {
            reply_error(fd, "could not ask the player to start FM radio");
            return;
        }
        close(f);
        reply_ok(fd);
        return;
    }
    if (!strcmp(verb, "fm-power")) {
        if (!strcmp(a1, "on")) {
            pthread_mutex_lock(&g_audio_mtx);
            int r = fm_power_locked(true);
            pthread_mutex_unlock(&g_audio_mtx);
            if (r == -1) {
                reply_error(fd, "No FM tuner was found on this player");
                return;
            }
            if (r == -2) {
                reply_error(fd, "Plug in headphones to listen to FM radio");
                return;
            }
            if (r != 0) {
                reply_error(fd, "Could not start the radio");
                return;
            }
            reply_ok(fd);
        } else if (!strcmp(a1, "off")) {
            pthread_mutex_lock(&g_audio_mtx);
            fm_power_locked(false);
            pthread_mutex_unlock(&g_audio_mtx);
            reply_ok(fd);
        } else {
            reply_error(fd, "use fm-power on or off");
        }
        return;
    }
    if (!strcmp(verb, "fm-tune")) {
        int khz = atoi(a1);
        if (khz < VPOD_FM_MIN_KHZ || khz > VPOD_FM_MAX_KHZ) {
            reply_error(fd, "Use a frequency from 87.5 to 108.0 MHz");
            return;
        }
        pthread_mutex_lock(&g_audio_mtx);
        int got = fm_tune_locked(khz);
        pthread_mutex_unlock(&g_audio_mtx);
        char line[48];
        snprintf(line, sizeof line, "khz\t%d\nok\n", got);
        reply_str(fd, line);
        return;
    }
    if (!strcmp(verb, "fm-seek")) {
        bool up = strcmp(a1, "down") != 0;
        int hz = -1;
        pthread_mutex_lock(&g_audio_mtx);
        if (!g_fm_powered) {
            pthread_mutex_unlock(&g_audio_mtx);
            reply_error(fd, "The tuner is off");
            return;
        }
        hz = inni_fm_seek(g_fm_khz * 1000, up);
        if (hz < VPOD_FM_MIN_KHZ * 1000 || hz > VPOD_FM_MAX_KHZ * 1000) {
            pthread_mutex_unlock(&g_audio_mtx);
            reply_error(fd, "No station was found.");
            return;
        }
        int got = fm_tune_locked((hz + 500) / 1000);
        pthread_mutex_unlock(&g_audio_mtx);
        char line[48];
        snprintf(line, sizeof line, "khz\t%d\nok\n", got);
        reply_str(fd, line);
        return;
    }
    if (!strcmp(verb, "fm-scan")) {
        struct { int khz, rssi; } top[16];
        int ntop = 0;
        int old_khz;

        pthread_mutex_lock(&g_audio_mtx);
        if (!g_fm_powered) {
            pthread_mutex_unlock(&g_audio_mtx);
            reply_error(fd, "The tuner is off");
            return;
        }
        old_khz = g_fm_khz;
        inni_fm_set_mute(true);
        for (int khz = VPOD_FM_MIN_KHZ; khz <= VPOD_FM_MAX_KHZ && !g_stop; khz += 100) {
            inni_fm_tune(khz * 1000);
            sleep_ms(5);
            int rssi = inni_fm_get_rssi();
            if (rssi < 0)
                rssi = 0;
            if (rssi > 255)
                rssi = 255;
            if (rssi < 12)
                continue;
            int pos = ntop;
            while (pos > 0 && top[pos - 1].rssi < rssi)
                pos--;
            if (pos >= 16)
                continue;
            if (ntop < 16)
                ntop++;
            for (int j = ntop - 1; j > pos; j--)
                top[j] = top[j - 1];
            top[pos].khz = khz;
            top[pos].rssi = rssi;
        }
        inni_fm_tune(old_khz * 1000);
        inni_fm_set_mute(false);
        inni_fm_set_volume(g_fm_vol15);
        inni_audio_set_fm_volume_cb(g_fm_vol_cb);

        char stations[1024];
        size_t used = 0;
        for (int i = 0; i < ntop; i++) {
            int r = snprintf(stations + used, sizeof stations - used, "%d\t%d\n",
                             top[i].khz, top[i].rssi);
            if (r > 0)
                used += (size_t)r;
            if (used >= sizeof stations - 24)
                break;
        }
        stations[used] = 0;
        vpod_write_file("fm-stations", stations);
        fm_freq_store(old_khz);
        fm_update_rds_locked(true);
        pthread_mutex_unlock(&g_audio_mtx);

        for (int i = 0; i < ntop; i++) {
            char line[48];
            int r = snprintf(line, sizeof line, "%d\t%d\n", top[i].khz, top[i].rssi);
            if (r > 0)
                (void)write_all(fd, line, (size_t)r);
        }
        reply_ok(fd);
        return;
    }
    if (!strcmp(verb, "fm-stations")) {
        char path[512], line[128];
        vpod_path(path, sizeof path, "fm-stations");
        FILE *f = fopen(path, "r");
        if (f) {
            while (fgets(line, sizeof line, f)) {
                unsigned khz = 0, rssi = 0;
                if (sscanf(line, "%u%*[\t ]%u", &khz, &rssi) == 2) {
                    char out[64];
                    snprintf(out, sizeof out, "%u\t%u\n", khz, rssi);
                    reply_str(fd, out);
                }
            }
            fclose(f);
        }
        return;
    }
    if (!strcmp(verb, "fm-volume")) {
        int level = atoi(a1);
        if (level < 0)
            level = 0;
        if (level > 256)
            level = 256;
        pthread_mutex_lock(&g_audio_mtx);
        g_fm_vol15 = (level * 15 + 128) / 256;
        g_fm_vol_cb = fm_volume_cb_for_level(level);
        inni_audio_set_fm_volume_cb(g_fm_vol_cb);
        if (g_fm_powered)
            inni_fm_set_volume(g_fm_vol15);
        pthread_mutex_unlock(&g_audio_mtx);
        reply_ok(fd);
        return;
    }
    if (!strcmp(verb, "fm-location")) {
        char path[512], cur[64], line[128];
        vpod_path(path, sizeof path, "fm-location");
        if (a1[0]) {
            snprintf(cur, sizeof cur, "%.48s", a1);
            sanitize_field(cur);
            char text[64];
            snprintf(text, sizeof text, "%s\n", cur);
            write_text_file(path, text);
            snprintf(line, sizeof line, "location\t%s\n", cur);
            reply_str(fd, line);
            reply_ok(fd);
        } else {
            if (!read_text_file(path, cur, sizeof cur) || !cur[0])
                snprintf(cur, sizeof cur, "auto");
            snprintf(line, sizeof line, "%s\n", cur);
            reply_str(fd, line);
        }
        return;
    }
    if (!strcmp(verb, "fm-location-search") || !strcmp(verb, "fm-rds-lookup")) {
        reply_error(fd, "Online station info is not available on this player");
        return;
    }

    if (!strcmp(verb, "acc-state")) {
        char line[128], mode[16];
        fm_reconcile();
        fm_mode_read(mode, sizeof mode);
        snprintf(line, sizeof line, "mic\toff\nfm\t%s\nfreq\t%d\n",
                 (!strcmp(mode, "on") && fm_jack_present() && fm_tuner_available()) ? "on" : "off",
                 g_fm_khz);
        reply_str(fd, line);
        snprintf(line, sizeof line, "mic_source\tinternal\nmic_available\t0\nfm_available\t%d\n",
                 fm_tuner_available() ? 1 : 0);
        reply_str(fd, line);
        return;
    }
    if (!strcmp(verb, "acc-fm")) {
        if (!strcmp(a1, "on") && (!fm_jack_present() || !fm_tuner_available())) {
            reply_error(fd, "FM needs headphones and a tuner");
            return;
        }
        fm_accessory_store(!strcmp(a1, "on"));
        reply_ok(fd);
        return;
    }
    if (!strcmp(verb, "acc-mic") || !strcmp(verb, "mic-source")) {
        reply_ok(fd);
        return;
    }

    if (!strcmp(verb, "route")) {
        if (a1[0]) {
            if (!strcmp(a1, "default") || !strcmp(a1, "automatic")) {
                vpod_write_file("audio-route", "");
            } else {
                char text[128];
                snprintf(text, sizeof text, "%s\n", a1);
                vpod_write_file("audio-route", text);
            }
            reply_ok(fd);
            return;
        }
        uint8_t bd[6];
        char addr[18], line[256];
        char path[512], stored[160];
        vpod_path(path, sizeof path, "audio-route");
        stored[0] = 0;
        read_text_file(path, stored, sizeof stored);
        if ((!stored[0] || !strcmp(stored, "default")) &&
            inni_bt_is_enabled() && inni_bt_is_connected() && inni_bt_get_active_bdaddr(bd)) {
            bt_format_addr(bd, addr);
            snprintf(line, sizeof line, "bluealsa:DEV=%s,PROFILE=a2dp\n", addr);
            reply_str(fd, line);
        } else if (stored[0]) {
            snprintf(line, sizeof line, "%s\n", stored);
            reply_str(fd, line);
        } else {
            reply_str(fd, "default\n");
        }
        return;
    }
    if (!strcmp(verb, "wireless-state")) {
        reply_str(fd, "idle\n");
        return;
    }
    if (!strcmp(verb, "wireless-cached") || !strcmp(verb, "bt-identity-list")) {
        return;
    }
    if (!strcmp(verb, "wireless-refresh") || !strcmp(verb, "wireless-stop")) {
        reply_ok(fd);
        return;
    }
    if (!strcmp(verb, "wireless-list")) {
        reply_error(fd, "No wireless receivers were found");
        return;
    }
    if (!strcmp(verb, "wireless-start")) {
        reply_error(fd, "Wireless audio is not available on this player");
        return;
    }
    if (!strcmp(verb, "usb-state")) {
        reply_str(fd, "Guest\toff\tguest\tvideo\t-\n");
        return;
    }
    if (!strcmp(verb, "usb-cable-state")) {
        reply_str(fd, "ask\t0\npref\tguest\nanswer\t\nphase\tidle\nprogress\t0\nbattery\t-1\n");
        return;
    }
    if (!strcmp(verb, "usb-prefer") || !strcmp(verb, "usb-connect-now")) {
        reply_ok(fd);
        return;
    }
    if (!strcmp(verb, "present")) {
        char boot[64], path[512], guest[64];
        vpod_path(path, sizeof path, "mode");
        if (!read_text_file(path, boot, sizeof boot) || !boot[0])
            snprintf(boot, sizeof boot, "ipod");
        if (!strncmp(boot, "rockbox", 7))
            snprintf(guest, sizeof guest, "rockbox");
        else
            snprintf(guest, sizeof guest, "ipod");
        char line[96];
        snprintf(line, sizeof line, "computer\t%s\n", guest);
        reply_str(fd, line);
        return;
    }
    if (!strcmp(verb, "version")) {
        reply_str(fd, "vpod-y1\n");
        return;
    }
    if (!strcmp(verb, "features")) {
        reply_str(fd, "remote\tyes\nwireless\tno\nyoutube\tno\n");
        return;
    }
    if (!strcmp(verb, "power-quick-menu")) {
        reply_ok(fd);
        return;
    }
    if (!strcmp(verb, "audio-routes")) {
        reply_str(fd, "default\tAutomatic\t1\n");
        return;
    }
    if (!strncmp(verb, "wifi-", 5) || !strcmp(verb, "youtube") ||
        !strncmp(verb, "usb-identity", 12) || !strcmp(verb, "alt")) {
        reply_error(fd, "Not available on this player");
        return;
    }

    reply_error(fd, "unknown command");
}

/* ----------------------------------------------------- audio daemon */

static ssize_t client_read(int fd, void *buf, size_t n)
{
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;
    for (;;) {
        if (g_stop)
            return 0;
        int pr = poll(&pfd, 1, 250);
        if (pr < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (pr == 0)
            continue;
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
            return 0;
        ssize_t r = recv(fd, buf, n, 0);
        if (r < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            return -1;
        }
        return r;
    }
}

static void serve_stream(int fd, unsigned long rate)
{
    int16_t buf[2048];

    g_stream_active = true;
    for (;;) {
        ssize_t got = client_read(fd, buf, sizeof buf);
        if (got <= 0)
            break;
        pthread_mutex_lock(&g_audio_mtx);
        bool bt_want = inni_bt_is_enabled() &&
                       (inni_bt_is_connected() || inni_bt_a2dp_is_streaming());
        if (g_fm_powered) {
            daemon_close_wired_locked();
        } else if (bt_want) {
            daemon_close_wired_locked();
            if (inni_bt_a2dp_is_streaming())
                inni_bt_a2dp_write_pcm(buf, (size_t)got, rate);
        } else {
            if (g_wired_open && g_wired_rate != rate) {
                inni_audio_set_dma_running(false);
                inni_audio_close();
                g_wired_open = false;
            }
            if (!g_wired_open) {
                if (inni_audio_open(rate) == 0) {
                    inni_audio_set_dma_running(true);
                    g_wired_open = true;
                    g_wired_rate = rate;
                }
            }
            if (g_wired_open)
                (void)inni_audio_write_pcm(buf, (size_t)got);
        }
        daemon_wake_sync_locked();
        pthread_mutex_unlock(&g_audio_mtx);
    }
    pthread_mutex_lock(&g_audio_mtx);
    g_stream_active = false;
    daemon_close_wired_locked();
    daemon_wake_sync_locked();
    pthread_mutex_unlock(&g_audio_mtx);
}

static int daemon_audio_listen_fd = -1;

static void *audio_thread_main(void *arg)
{
    (void)arg;
    for (;;) {
        struct pollfd pfd;
        pfd.fd = daemon_audio_listen_fd;
        pfd.events = POLLIN;
        int pr = poll(&pfd, 1, 250);
        if (g_stop)
            break;
        if (pr <= 0) {
            if (pr < 0 && errno == EINTR)
                continue;
            if (pr == 0)
                continue;
            break;
        }
        int cfd = accept(daemon_audio_listen_fd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR)
                continue;
            sleep_ms(50);
            continue;
        }
        char line[64];
        size_t len = 0;
        bool header_ok = false;
        while (len + 1 < sizeof line) {
            char c;
            ssize_t r = recv(cfd, &c, 1, 0);
            if (r <= 0)
                break;
            if (c == '\n') {
                header_ok = true;
                break;
            }
            line[len++] = c;
        }
        line[len] = 0;
        unsigned long rate = 44100;
        if (header_ok && !strncmp(line, "STREAM ", 7)) {
            unsigned long parsed = strtoul(line + 7, NULL, 10);
            if (parsed >= 8000 && parsed <= 192000)
                rate = parsed;
            (void)write_all(cfd, "ok\n", 3);
            serve_stream(cfd, rate);
        }
        close(cfd);
    }
    return NULL;
}

static int listen_local(const char *path)
{
    struct sockaddr_un addr;
    int fd;

    unlink(path);
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof addr.sun_path) {
        close(fd);
        return -1;
    }
    snprintf(addr.sun_path, sizeof addr.sun_path, "%s", path);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        close(fd);
        return -1;
    }
    chmod(path, 0666);
    if (listen(fd, 8) != 0) {
        close(fd);
        unlink(path);
        return -1;
    }
    return fd;
}

static bool daemon_alive(const char *sock_path)
{
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return false;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof addr.sun_path) {
        close(fd);
        return false;
    }
    snprintf(addr.sun_path, sizeof addr.sun_path, "%s", sock_path);
    bool ok = (connect(fd, (struct sockaddr *)&addr, sizeof addr) == 0);
    close(fd);
    return ok;
}

static int run_radio_daemon(void)
{
    char ctl_sock[512], audio_sock[512], pid_path[512];
    const char *env;

    vpod_ensure_dirs();
    env = getenv("PODIUM_RADIO_SOCK");
    if (env && *env)
        snprintf(ctl_sock, sizeof ctl_sock, "%s", env);
    else
        vpod_run_path(ctl_sock, sizeof ctl_sock, "radio.sock");
    env = getenv("PODIUM_AUDIO_SOCK");
    if (env && *env)
        snprintf(audio_sock, sizeof audio_sock, "%s", env);
    else
        vpod_run_path(audio_sock, sizeof audio_sock, "audio.sock");
    vpod_run_path(pid_path, sizeof pid_path, "radio-daemon.pid");

    if (daemon_alive(ctl_sock))
        return 0;

    int ctl_fd = listen_local(ctl_sock);
    if (ctl_fd < 0) {
        fprintf(stderr, "radio-daemon: cannot listen on %s: %s\n", ctl_sock, strerror(errno));
        return 1;
    }
    daemon_audio_listen_fd = listen_local(audio_sock);
    if (daemon_audio_listen_fd < 0) {
        fprintf(stderr, "radio-daemon: cannot listen on %s: %s\n", audio_sock, strerror(errno));
        close(ctl_fd);
        unlink(ctl_sock);
        return 1;
    }
    {
        char pidtext[32];
        snprintf(pidtext, sizeof pidtext, "%ld\n", (long)getpid());
        write_text_file(pid_path, pidtext);
    }

    char path[512], buf[64];
    vpod_path(path, sizeof path, "state/fm-freq-khz");
    int khz = read_int_file(path, -1);
    if (khz < VPOD_FM_MIN_KHZ || khz > VPOD_FM_MAX_KHZ) {
        vpod_path(path, sizeof path, "fm-frequency");
        khz = read_int_file(path, VPOD_FM_DEFAULT_KHZ);
        if (khz < VPOD_FM_MIN_KHZ || khz > VPOD_FM_MAX_KHZ)
            khz = VPOD_FM_DEFAULT_KHZ;
    }
    g_fm_khz = khz;
    {
        int level = fm_volume_level_from_file();
        g_fm_vol15 = (level * 15 + 128) / 256;
        g_fm_vol_cb = fm_volume_cb_for_level(level);
    }

    pthread_mutex_lock(&g_audio_mtx);
    g_fm_powered = false;
    vpod_write_int("state/fm-powered", 0);
    fm_reconcile();
    pthread_mutex_unlock(&g_audio_mtx);

    inni_bt_init();
    vpod_path(path, sizeof path, "state/bt-enabled");
    if (read_text_file(path, buf, sizeof buf) && buf[0] == '1')
        inni_bt_set_enabled(true);

    pthread_t audio_th;
    pthread_create(&audio_th, NULL, audio_thread_main, NULL);

    int last_jack = -1;
    unsigned tick = 0;
    while (!g_stop) {
        struct pollfd pfd;
        pfd.fd = ctl_fd;
        pfd.events = POLLIN;
        int pr = poll(&pfd, 1, 250);
        if (g_stop)
            break;
        if (pr > 0 && (pfd.revents & POLLIN)) {
            int cfd = accept(ctl_fd, NULL, NULL);
            if (cfd >= 0) {
                struct timeval tv;
                tv.tv_sec = 2;
                tv.tv_usec = 0;
                setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
                char req[1024];
                size_t len = 0;
                while (len + 1 < sizeof req) {
                    ssize_t r = recv(cfd, req + len, sizeof req - 1 - len, 0);
                    if (r <= 0)
                        break;
                    len += (size_t)r;
                    req[len] = 0;
                    if (memchr(req, '\n', len))
                        break;
                }
                req[len] = 0;
                if (len > 0)
                    daemon_handle_ctl(cfd, req);
                close(cfd);
            }
        } else if (pr < 0 && errno != EINTR) {
            sleep_ms(20);
        }

        int jack = fm_jack_present() ? 1 : 0;
        if (jack != last_jack) {
            last_jack = jack;
            pthread_mutex_lock(&g_audio_mtx);
            if (!jack)
                fm_power_locked(false);
            fm_reconcile();
            pthread_mutex_unlock(&g_audio_mtx);
        }
        if (++tick % 2 == 0) {
            pthread_mutex_lock(&g_audio_mtx);
            if (g_fm_powered) {
                if (!fm_jack_present())
                    fm_power_locked(false);
                else
                    fm_update_rds_locked(false);
            }
            pthread_mutex_unlock(&g_audio_mtx);
        }
    }

    close(ctl_fd);
    unlink(ctl_sock);
    close(daemon_audio_listen_fd);
    unlink(audio_sock);
    unlink(pid_path);
    g_stop = 1;
    pthread_join(audio_th, NULL);

    pthread_mutex_lock(&g_audio_mtx);
    if (g_fm_powered)
        fm_power_locked(false);
    daemon_close_wired_locked();
    g_stream_active = false;
    daemon_wake_sync_locked();
    pthread_mutex_unlock(&g_audio_mtx);

    if (inni_bt_is_enabled()) {
        inni_bt_set_enabled(false);
        for (int i = 0; i < 40 && inni_bt_get_state() != INNI_BT_STATE_OFF; i++)
            sleep_ms(25);
    }
    return 0;
}

/* ------------------------------------------------- legacy commands */

static unsigned int read_fm_khz(void)
{
    char path[512], buf[32];
    vpod_path(path, sizeof path, "state/fm-freq-khz");
    if (!read_text_file(path, buf, sizeof buf))
        return 0;
    return (unsigned int)strtoul(buf, NULL, 10);
}

static int run_capture(void)
{
    int16_t buf[1024];
    char path[512];

    vpod_path(path, sizeof path, "state/bt-enabled");
    if (file_flag_enabled(path)) {
        inni_bt_init();
        inni_bt_set_enabled(true);
        if (inni_bt_is_connected()) {
            inni_bt_start_mic();
            while (!g_stop) {
                ssize_t n = inni_bt_read_mic_pcm(buf, sizeof(buf));
                if (n > 0 && write_all(STDOUT_FILENO, buf, (size_t)n) < 0)
                    break;
                if (n <= 0)
                    usleep(5000);
            }
            inni_bt_stop_mic();
            return 0;
        }
    }

    if (!inni_audio_rec_start(INNI_REC_SOURCE_INTERNAL_MIC, 44100))
        return 1;
    inni_audio_set_recording_pga_db(18);
    while (!g_stop) {
        ssize_t n = inni_audio_rec_read(buf, sizeof(buf));
        if (n > 0 && write_all(STDOUT_FILENO, buf, (size_t)n) < 0)
            break;
        if (n <= 0)
            usleep(5000);
    }
    inni_audio_rec_stop();
    return 0;
}

static int run_fm_capture(void)
{
    int16_t buf[1024];
    unsigned int cur_khz = read_fm_khz();
    if (cur_khz < 76000u || cur_khz > 108000u)
        cur_khz = 87500u;

    if (inni_fm_power(true) != 0)
        return 1;
    inni_fm_set_mute(false);
    inni_fm_set_volume(15);
    inni_fm_tune((int)(cur_khz * 1000u));

    if (!inni_audio_rec_start(INNI_REC_SOURCE_LINE_FM, 44100)) {
        inni_fm_power(false);
        return 1;
    }

    int poll_cnt = 0;
    while (!g_stop) {
        if (++poll_cnt >= 20) {
            poll_cnt = 0;
            unsigned int next_khz = read_fm_khz();
            if (next_khz >= 76000u && next_khz <= 108000u && next_khz != cur_khz) {
                cur_khz = next_khz;
                inni_fm_tune((int)(cur_khz * 1000u));
            }
        }
        ssize_t n = inni_audio_rec_read(buf, sizeof(buf));
        if (n > 0 && write_all(STDOUT_FILENO, buf, (size_t)n) < 0)
            break;
        if (n <= 0)
            usleep(5000);
    }

    inni_audio_rec_stop();
    inni_fm_set_mute(true);
    inni_fm_power(false);
    return 0;
}

static int run_cpu_cmd(const char *mode)
{
    if (strcmp(mode, "guest") == 0) {
        inni_cpu_set_dual_core(true);
        inni_cpu_set_mode(INNI_CPU_MODE_DYNAMIC);
        return 0;
    }
    if (strcmp(mode, "idle") == 0) {
        inni_cpu_set_mode(INNI_CPU_MODE_DYNAMIC);
        return 0;
    }
    return 1;
}

static int run_power_cmd(const char *cmd)
{
    if (strcmp(cmd, "sleep") == 0) {
        inni_display_enter_early_suspend();
        inni_power_set_idle_sleep(true);
        return 0;
    }
    if (strcmp(cmd, "wake") == 0) {
        inni_power_set_idle_sleep(false);
        inni_display_exit_early_suspend();
        return 0;
    }
    if (strcmp(cmd, "poweroff") == 0) {
        inni_sys_poweroff();
    }
    if (strcmp(cmd, "reboot") == 0) {
        inni_sys_reboot();
    }
    return 1;
}

/* ------------------------------------------------- playback client */

static int connect_audio_daemon(char *sock_path, size_t sock_size)
{
    const char *env = getenv("PODIUM_AUDIO_SOCK");
    struct sockaddr_un addr;
    int fd;

    if (env && *env)
        snprintf(sock_path, sock_size, "%s", env);
    else
        vpod_run_path(sock_path, sock_size, "audio.sock");
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof addr.sun_path) {
        close(fd);
        return -1;
    }
    snprintf(addr.sun_path, sizeof addr.sun_path, "%s", sock_path);
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int run_playback(unsigned long sample_rate)
{
    int16_t buf[2048];
    char sock_path[512];
    int fd = connect_audio_daemon(sock_path, sizeof sock_path);

    if (fd < 0) {
        /* A launcher or helper normally starts the daemon first. */
        vpod_ensure_dirs();
        char exe[512], link[512];
        ssize_t n = readlink("/proc/self/exe", link, sizeof link - 1);
        if (n > 0) {
            link[n] = 0;
            char *slash = strrchr(link, '/');
            if (slash) {
                *slash = 0;
                snprintf(exe, sizeof exe, "%s/inni-pcm-sink", link);
            } else {
                snprintf(exe, sizeof exe, "%s/bin/inni-pcm-sink", vpod_root());
            }
        } else {
            snprintf(exe, sizeof exe, "%s/bin/inni-pcm-sink", vpod_root());
        }
        pid_t pid = fork();
        if (pid == 0) {
            setsid();
            char logpath[512];
            vpod_path(logpath, sizeof logpath, "logs/radio-daemon.log");
            int lf = open(logpath, O_WRONLY | O_CREAT | O_APPEND, 0666);
            if (lf >= 0) {
                dup2(lf, STDIN_FILENO);
                dup2(lf, STDOUT_FILENO);
                dup2(lf, STDERR_FILENO);
                if (lf > 2)
                    close(lf);
            }
            execl(exe, "inni-pcm-sink", "--radio-daemon", (char *)NULL);
            _exit(127);
        }
        for (int i = 0; i < 30 && fd < 0; i++) {
            usleep(100000);
            fd = connect_audio_daemon(sock_path, sizeof sock_path);
        }
    }
    if (fd < 0)
        return 1;

    char header[48];
    int hlen = snprintf(header, sizeof header, "STREAM %lu\n", sample_rate);
    if (write_all(fd, header, (size_t)hlen) < 0 || read_full(fd, header, 3) != 3 ||
        strncmp(header, "ok\n", 3) != 0) {
        close(fd);
        return 1;
    }

    while (!g_stop) {
        ssize_t got = read_full(STDIN_FILENO, buf, sizeof buf);
        if (got <= 0)
            break;
        if (write_all(fd, buf, (size_t)got) < 0)
            break;
    }
    close(fd);
    return 0;
}

int main(int argc, char **argv)
{
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    if (argc >= 2 && strcmp(argv[1], "--radio-daemon") == 0)
        return run_radio_daemon();
    if (argc >= 2 && strcmp(argv[1], "--capture") == 0)
        return run_capture();
    if (argc >= 2 && strcmp(argv[1], "--fm-capture") == 0)
        return run_fm_capture();
    if (argc >= 3 && strcmp(argv[1], "--cpu") == 0)
        return run_cpu_cmd(argv[2]);
    if (argc >= 3 && strcmp(argv[1], "--power") == 0) {
        inni_init();
        return run_power_cmd(argv[2]);
    }

    unsigned long rate = 44100;
    if (argc >= 2) {
        unsigned long parsed = strtoul(argv[1], NULL, 10);
        if (parsed >= 8000 && parsed <= 96000)
            rate = parsed;
    }
    return run_playback(rate);
}
