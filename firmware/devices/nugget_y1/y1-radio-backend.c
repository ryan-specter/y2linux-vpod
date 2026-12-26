/*
 * y1-radio-backend.c -- liby1 Wi-Fi & Bluetooth backend for podium-radio on
 * Innioasis Y1 (Nugget OS).
 *
 * Implements the tab-separated podium-radio-ctl protocol directly in-process
 * using liby1's MT6572 CONNSYS Wi-Fi (y1_wifi_*) and Bluetooth (y1_bt_*) APIs,
 * keeping the radio state and scan results alive across menu refreshes.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "liby1.h"

#define Y1_VPOD_DIR      "/mnt/sdcard/.vpod"
#define Y1_ACC_DIR       "/mnt/sdcard/.vpod/accessory"
#define Y1_STATE_DIR     "/mnt/sdcard/.vpod/state"
#define Y1_BT_STATE_FILE "/mnt/sdcard/.vpod/state/bt-enabled"
#define Y1_PRESENT_FILE  "/mnt/sdcard/.vpod/usb-present"
#define Y1_UPSCALE_FILE  "/mnt/sdcard/.vpod/state/upscale"
#define Y1_ENHANCE_FILE  "/mnt/sdcard/.vpod/state/enhance"

static void state_read_line(const char *path, char *buf, size_t sz, const char *def)
{
    FILE *f = fopen(path, "r");
    if (f) {
        if (fgets(buf, (int)sz, f)) {
            buf[strcspn(buf, "\r\n")] = 0;
            fclose(f);
            if (buf[0])
                return;
        } else {
            fclose(f);
        }
    }
    snprintf(buf, sz, "%s", def ? def : "");
}

static int state_write_lines(const char *path, const char *l1, const char *l2)
{
    mkdir(Y1_VPOD_DIR, 0755);
    mkdir(Y1_ACC_DIR, 0755);
    mkdir(Y1_STATE_DIR, 0755);
    FILE *f = fopen(path, "w");
    if (!f)
        return -1;
    fprintf(f, "%s\n", l1 ? l1 : "");
    if (l2)
        fprintf(f, "%s\n", l2);
    fclose(f);
    return 0;
}

static int find_proc_pids(const char *target, pid_t *pids, int max_pids)
{
    DIR *d = opendir("/proc");
    if (!d)
        return 0;
    int count = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && count < max_pids) {
        if (!isdigit((unsigned char)de->d_name[0]))
            continue;
        pid_t pid = (pid_t)atoi(de->d_name);
        if (pid <= 1 || pid == getpid())
            continue;
        char path[64], comm[64];
        snprintf(path, sizeof(path), "/proc/%d/comm", (int)pid);
        FILE *f = fopen(path, "r");
        if (!f)
            continue;
        if (fgets(comm, sizeof(comm), f)) {
            comm[strcspn(comm, "\r\n")] = 0;
            /* /proc/<pid>/comm is truncated to TASK_COMM_LEN-1 (15) bytes */
            if (strncmp(comm, target, 15) == 0 &&
                (strlen(target) >= 15 || comm[strlen(target)] == '\0'))
                pids[count++] = pid;
        }
        fclose(f);
    }
    closedir(d);
    return count;
}

static void spawn_system_shutdown(bool do_reboot)
{
    pid_t pid = fork();
    if (pid != 0)
        return;
    setsid();
    signal(SIGTERM, SIG_IGN);
    signal(SIGHUP, SIG_IGN);
    signal(SIGINT, SIG_IGN);

    usleep(600000);

    pid_t pids[16];
    int n = find_proc_pids("podium-emulator", pids, 16);
    for (int i = 0; i < n; i++)
        kill(pids[i], SIGTERM);
    n = find_proc_pids("podium-conduit", pids, 16);
    for (int i = 0; i < n; i++)
        kill(pids[i], SIGTERM);

    /* Wait up to 6 s for runner-nugget_y1 to flush disk and exit cleanly */
    for (int i = 0; i < 60; i++) {
        if (find_proc_pids("runner-nugget_y1", pids, 16) == 0)
            break;
        usleep(100000);
    }
    n = find_proc_pids("runner-nugget_y1", pids, 16);
    for (int i = 0; i < n; i++)
        kill(pids[i], SIGTERM);
    if (n > 0)
        usleep(500000);

    sync();
    if (do_reboot)
        y1_sys_reboot();
    else
        y1_sys_poweroff();
    _exit(0);
}

static bool g_wifi_inited = false;
static bool g_bt_inited = false;

static char g_saved_ssids[Y1_WIFI_MAX_NETWORKS][64];
static int  g_saved_count = 0;

static void ensure_wifi_init(void)
{
    if (!g_wifi_inited) {
        y1_wifi_init();
        g_wifi_inited = true;
    }
}

static void ensure_bt_init(void)
{
    if (!g_bt_inited) {
        y1_bt_init();
        g_bt_inited = true;
    }
}

static int parse_bdaddr(const char *str, uint8_t bd[6])
{
    unsigned int b[6];
    if (!str)
        return -1;
    if (sscanf(str, "%02x:%02x:%02x:%02x:%02x:%02x",
               &b[5], &b[4], &b[3], &b[2], &b[1], &b[0]) != 6)
        return -1;
    for (int i = 0; i < 6; i++)
        bd[i] = (uint8_t)b[i];
    return 0;
}

static void format_bdaddr(const uint8_t bd[6], char out[18])
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
             bd[5], bd[4], bd[3], bd[2], bd[1], bd[0]);
}

static int cmp_wifi_rssi_desc(const void *pa, const void *pb)
{
    const struct y1_wifi_network *a = (const struct y1_wifi_network *)pa;
    const struct y1_wifi_network *b = (const struct y1_wifi_network *)pb;
    if (b->rssi != a->rssi)
        return b->rssi - a->rssi;
    return strcmp(a->ssid, b->ssid);
}

static int ret_ok(char *out, size_t size)
{
    snprintf(out, size, "ok\n");
    return 0;
}

static int ret_err(char *out, size_t size, const char *msg)
{
    snprintf(out, size, "error\t%s\n", (msg && msg[0]) ? msg : "Operation failed");
    return 1;
}

int y1_radio_ctl_run(char *out, size_t size, const char *stdin_text,
                     const char *a, const char *b, const char *c)
{
    (void)c;
    if (!out || size == 0)
        return -1;
    out[0] = 0;
    if (!a || !a[0])
        return ret_err(out, size, "Missing command");

    /* ---------------- Wi-Fi ---------------- */
    if (strcmp(a, "wifi-state") == 0) {
        ensure_wifi_init();
        if (!y1_wifi_is_enabled()) {
            snprintf(out, size, "OFF\t\t\n");
            return 0;
        }
        enum y1_wifi_state st = y1_wifi_get_state();
        if (st == Y1_WIFI_STATE_OFF) {
            snprintf(out, size, "OFF\t\t\n");
        } else if (st == Y1_WIFI_STATE_CONNECTED) {
            char ssid[64] = "", ip[32] = "";
            y1_wifi_get_connected_ssid(ssid, sizeof(ssid));
            y1_wifi_get_ip(ip, sizeof(ip));
            snprintf(out, size, "COMPLETED\t%s\t%s\n", ssid, ip);
        } else {
            snprintf(out, size, "DISCONNECTED\t\t\n");
        }
        return 0;
    }

    if (strcmp(a, "wifi-power") == 0) {
        ensure_wifi_init();
        bool on = b && strcmp(b, "on") == 0;
        y1_wifi_set_enabled(on);
        if (on) {
            for (int i = 0; i < 40; i++) {
                enum y1_wifi_state st = y1_wifi_get_state();
                if (st != Y1_WIFI_STATE_OFF && st != Y1_WIFI_STATE_INIT)
                    break;
                usleep(200000);
            }
            if (y1_wifi_get_state() == Y1_WIFI_STATE_ERROR)
                return ret_err(out, size, y1_wifi_get_status_str());
        } else {
            usleep(200000);
        }
        return ret_ok(out, size);
    }

    if (strcmp(a, "wifi-scan") == 0) {
        ensure_wifi_init();
        if (!y1_wifi_is_enabled()) {
            y1_wifi_set_enabled(true);
            for (int i = 0; i < 30; i++) {
                enum y1_wifi_state st = y1_wifi_get_state();
                if (st != Y1_WIFI_STATE_OFF && st != Y1_WIFI_STATE_INIT)
                    break;
                usleep(200000);
            }
        }
        y1_wifi_start_scan();
        usleep(300000);
        for (int i = 0; i < 40 && y1_wifi_is_scanning(); i++)
            usleep(200000);

        struct y1_wifi_network nets[Y1_WIFI_MAX_NETWORKS];
        int n = y1_wifi_get_networks(nets, Y1_WIFI_MAX_NETWORKS);
        if (n > 1)
            qsort(nets, (size_t)n, sizeof(nets[0]), cmp_wifi_rssi_desc);

        size_t pos = 0;
        for (int i = 0; i < n; i++) {
            if (!nets[i].ssid[0])
                continue;
            /* Skip saved-only entries with no scan result (rssi == 0 and all-zero bssid) */
            bool has_bssid = false;
            for (int j = 0; j < 6; j++)
                if (nets[i].bssid[j] != 0)
                    has_bssid = true;
            if (!has_bssid && nets[i].rssi == 0 && !nets[i].connected)
                continue;

            int w = snprintf(out + pos, size - pos,
                             "%02X:%02X:%02X:%02X:%02X:%02X\t%d\t%d\t%s\n",
                             nets[i].bssid[0], nets[i].bssid[1], nets[i].bssid[2],
                             nets[i].bssid[3], nets[i].bssid[4], nets[i].bssid[5],
                             nets[i].rssi, nets[i].secured ? 1 : 0, nets[i].ssid);
            if (w <= 0 || (size_t)w >= size - pos)
                break;
            pos += (size_t)w;
        }
        return 0;
    }

    if (strcmp(a, "wifi-saved") == 0) {
        ensure_wifi_init();
        struct y1_wifi_network nets[Y1_WIFI_MAX_NETWORKS];
        int n = y1_wifi_get_networks(nets, Y1_WIFI_MAX_NETWORKS);
        g_saved_count = 0;
        size_t pos = 0;
        for (int i = 0; i < n && g_saved_count < Y1_WIFI_MAX_NETWORKS; i++) {
            if (!nets[i].saved || !nets[i].ssid[0])
                continue;
            int id = g_saved_count++;
            snprintf(g_saved_ssids[id], sizeof(g_saved_ssids[id]), "%s", nets[i].ssid);
            int w = snprintf(out + pos, size - pos, "%d\t%s\t%s\n",
                             id, nets[i].ssid, nets[i].connected ? "[CURRENT]" : "");
            if (w <= 0 || (size_t)w >= size - pos)
                break;
            pos += (size_t)w;
        }
        return 0;
    }

    if (strcmp(a, "wifi-join") == 0) {
        ensure_wifi_init();
        if (!b || !b[0])
            return ret_err(out, size, "Missing network name");
        const char *psk = stdin_text ? stdin_text : "";
        y1_wifi_connect(b, psk);
        for (int i = 0; i < 75; i++) {
            enum y1_wifi_state st = y1_wifi_get_state();
            if (st == Y1_WIFI_STATE_CONNECTED)
                return ret_ok(out, size);
            if (st == Y1_WIFI_STATE_ERROR)
                return ret_err(out, size, y1_wifi_get_status_str());
            usleep(200000);
        }
        return ret_err(out, size, y1_wifi_get_status_str());
    }

    if (strcmp(a, "wifi-online") == 0) {
        ensure_wifi_init();
        if (!y1_wifi_is_enabled())
            y1_wifi_set_enabled(true);
        for (int i = 0; i < 50; i++) {
            if (y1_wifi_get_state() == Y1_WIFI_STATE_CONNECTED)
                return ret_ok(out, size);
            usleep(200000);
        }
        return ret_err(out, size, y1_wifi_get_status_str());
    }

    if (strcmp(a, "wifi-forget") == 0) {
        ensure_wifi_init();
        if (!b || !b[0])
            return ret_err(out, size, "Missing network ID");
        int idx = atoi(b);
        if (idx >= 0 && idx < g_saved_count && g_saved_ssids[idx][0]) {
            y1_wifi_forget(g_saved_ssids[idx]);
            return ret_ok(out, size);
        }
        y1_wifi_forget(b);
        return ret_ok(out, size);
    }

    /* ---------------- Bluetooth ---------------- */
    if (strcmp(a, "bt-state") == 0) {
        ensure_bt_init();
        snprintf(out, size, "power\t%s\n", y1_bt_is_enabled() ? "on" : "off");
        return 0;
    }

    if (strcmp(a, "bt-power") == 0) {
        ensure_bt_init();
        bool on = b && strcmp(b, "on") == 0;
        y1_bt_set_enabled(on);
        state_write_lines(Y1_BT_STATE_FILE, on ? "1" : "0", NULL);
        if (on) {
            for (int i = 0; i < 35; i++) {
                enum y1_bt_state st = y1_bt_get_state();
                if (st != Y1_BT_STATE_OFF && st != Y1_BT_STATE_INIT)
                    break;
                usleep(200000);
            }
            if (y1_bt_get_state() == Y1_BT_STATE_ERROR)
                return ret_err(out, size, y1_bt_get_status_str());
        } else {
            usleep(200000);
        }
        return ret_ok(out, size);
    }

    if (strcmp(a, "bt-scan") == 0) {
        ensure_bt_init();
        int secs = (b && atoi(b) > 0) ? atoi(b) : 6;
        if (secs > 10)
            secs = 10;
        if (!y1_bt_is_enabled()) {
            y1_bt_set_enabled(true);
            for (int i = 0; i < 30; i++) {
                enum y1_bt_state st = y1_bt_get_state();
                if (st != Y1_BT_STATE_OFF && st != Y1_BT_STATE_INIT)
                    break;
                usleep(200000);
            }
        }
        y1_bt_start_scan();
        usleep(300000);
        for (int i = 0; i < secs * 5; i++) {
            if (!y1_bt_is_scanning() && i >= 10)
                break;
            usleep(200000);
        }
        return ret_ok(out, size);
    }

    if (strcmp(a, "bt-list") == 0) {
        ensure_bt_init();
        struct y1_bt_device devs[32];
        int n = y1_bt_get_devices(devs, 32);
        size_t pos = 0;
        for (int i = 0; i < n; i++) {
            char addr[18];
            format_bdaddr(devs[i].bdaddr, addr);
            char flags[4] = "";
            int fi = 0;
            if (devs[i].paired)    flags[fi++] = 'P';
            if (devs[i].connected) flags[fi++] = 'C';
            if (fi == 0)           flags[fi++] = '-';
            flags[fi] = 0;
            const char *name = devs[i].name[0] ? devs[i].name : addr;
            int w = snprintf(out + pos, size - pos, "%s\t%s\taudio\t%s\n",
                             addr, flags, name);
            if (w <= 0 || (size_t)w >= size - pos)
                break;
            pos += (size_t)w;
        }
        return 0;
    }

    if (strcmp(a, "bt-connect") == 0) {
        ensure_bt_init();
        uint8_t bd[6];
        if (parse_bdaddr(b, bd) != 0)
            return ret_err(out, size, "Invalid Bluetooth address");
        y1_bt_connect_device(bd);
        for (int i = 0; i < 75; i++) {
            if (y1_bt_is_connected())
                return ret_ok(out, size);
            enum y1_bt_state st = y1_bt_get_state();
            if (st == Y1_BT_STATE_CONNECTED || st == Y1_BT_STATE_STREAMING)
                return ret_ok(out, size);
            if (st == Y1_BT_STATE_ERROR)
                return ret_err(out, size, y1_bt_get_status_str());
            usleep(200000);
        }
        return ret_err(out, size, y1_bt_get_status_str());
    }

    if (strcmp(a, "bt-disconnect") == 0) {
        ensure_bt_init();
        y1_bt_disconnect();
        usleep(250000);
        return ret_ok(out, size);
    }

    if (strcmp(a, "bt-forget") == 0) {
        ensure_bt_init();
        uint8_t bd[6];
        if (parse_bdaddr(b, bd) != 0)
            return ret_err(out, size, "Invalid Bluetooth address");
        y1_bt_forget_device(bd);
        return ret_ok(out, size);
    }

    /* ---------------- USB Mode ---------------- */
    if (strcmp(a, "present") == 0) {
        char mode[32], guest[32];
        state_read_line(Y1_PRESENT_FILE, mode, sizeof(mode), "computer");
        state_read_line(Y1_VPOD_DIR "/mode", guest, sizeof(guest), "ipod");
        snprintf(out, size, "%s\t%s\n", mode, guest);
        return 0;
    }

    if (strcmp(a, "present-set") == 0) {
        if (!b || !b[0])
            return ret_err(out, size, "Missing USB mode");
        if (strcmp(b, "computer") != 0 && strcmp(b, "charge") != 0 &&
            strcmp(b, "dock") != 0 && strcmp(b, "serial") != 0 &&
            strcmp(b, "audio") != 0)
            return ret_err(out, size, "Unknown USB mode");
        if (strcmp(b, "audio") == 0)
            return ret_err(out, size, "USB audio gadget is not supported on Y1");
        if (state_write_lines(Y1_PRESENT_FILE, b, NULL) != 0)
            return ret_err(out, size, "Could not save USB mode");
        if (strcmp(b, "computer") == 0) {
            y1_usb_set_ipod_mode(false);
            y1_usb_attach_mass_storage();
        } else if (strcmp(b, "charge") == 0) {
            y1_usb_detach_mass_storage();
        }
        return ret_ok(out, size);
    }

    if (strcmp(a, "usb-state") == 0) {
        snprintf(out, size, "port\t%s\n",
                 y1_usb_is_storage_attached() ? "Nugget (USB Mass Storage)" : "Nugget (Charge)");
        return 0;
    }

    /* ---------------- Microphone & FM Radio ---------------- */
    if (strcmp(a, "acc-state") == 0) {
        char mic[16], fm[16], freq[32] = "98500", src[32];
        state_read_line(Y1_ACC_DIR "/mic", mic, sizeof(mic), "off");
        state_read_line(Y1_ACC_DIR "/fm", fm, sizeof(fm), "off");
        state_read_line(Y1_ACC_DIR "/mic-source", src, sizeof(src), "internal");
        FILE *ff = fopen(Y1_ACC_DIR "/fm", "r");
        if (ff) {
            char l1[32], l2[32];
            if (fgets(l1, sizeof(l1), ff) && fgets(l2, sizeof(l2), ff)) {
                l2[strcspn(l2, " \t\r\n")] = 0;
                if (l2[0])
                    snprintf(freq, sizeof(freq), "%s", l2);
            }
            fclose(ff);
        }
        snprintf(out, size,
                 "mic\t%s\nfm\t%s\nfreq\t%s\nmic_source\t%s\nmic_available\t1\nfm_available\t1\n",
                 mic, fm, freq, src);
        return 0;
    }

    if (strcmp(a, "acc-mic") == 0) {
        if (!b || (strcmp(b, "on") != 0 && strcmp(b, "off") != 0))
            return ret_err(out, size, "Usage: acc-mic on|off");
        if (state_write_lines(Y1_ACC_DIR "/mic", b, NULL) != 0)
            return ret_err(out, size, "Could not save microphone state");
        if (strcmp(b, "on") == 0) {
            char src[32];
            state_read_line(Y1_ACC_DIR "/mic-source", src, sizeof(src), "internal");
            state_write_lines(Y1_ACC_DIR "/mic-device",
                              strcmp(src, "bluetooth") == 0 ? "alsa:y1:bt-mic" : "alsa:y1:mic",
                              NULL);
        }
        return ret_ok(out, size);
    }

    if (strcmp(a, "mic-source") == 0) {
        if (b && b[0]) {
            if (strcmp(b, "internal") != 0 && strcmp(b, "bluetooth") != 0)
                return ret_err(out, size, "Unknown microphone source");
            if (state_write_lines(Y1_ACC_DIR "/mic-source", b, NULL) != 0)
                return ret_err(out, size, "Could not save microphone source");
            state_write_lines(Y1_ACC_DIR "/mic-device",
                              strcmp(b, "bluetooth") == 0 ? "alsa:y1:bt-mic" : "alsa:y1:mic",
                              NULL);
            return ret_ok(out, size);
        }
        char src[32];
        state_read_line(Y1_ACC_DIR "/mic-source", src, sizeof(src), "internal");
        snprintf(out, size, "%s\n", src);
        return 0;
    }

    if (strcmp(a, "mic-refresh") == 0) {
        char src[32];
        state_read_line(Y1_ACC_DIR "/mic-source", src, sizeof(src), "internal");
        state_write_lines(Y1_ACC_DIR "/mic-device",
                          strcmp(src, "bluetooth") == 0 ? "alsa:y1:bt-mic" : "alsa:y1:mic",
                          NULL);
        return ret_ok(out, size);
    }

    if (strcmp(a, "acc-fm") == 0) {
        if (!b || (strcmp(b, "on") != 0 && strcmp(b, "off") != 0))
            return ret_err(out, size, "Usage: acc-fm on|off");
        char prev[32] = "98500";
        FILE *ff = fopen(Y1_ACC_DIR "/fm", "r");
        if (ff) {
            char l1[32], l2[32];
            if (fgets(l1, sizeof(l1), ff) && fgets(l2, sizeof(l2), ff)) {
                l2[strcspn(l2, " \t\r\n")] = 0;
                if (l2[0])
                    snprintf(prev, sizeof(prev), "%s", l2);
            }
            fclose(ff);
        }
        if (state_write_lines(Y1_ACC_DIR "/fm", b, prev) != 0)
            return ret_err(out, size, "Could not save FM radio state");
        if (strcmp(b, "on") == 0)
            state_write_lines(Y1_ACC_DIR "/fm-device", "alsa:y1:fm", NULL);
        return ret_ok(out, size);
    }

    /* ---------------- Display / Audio Route ---------------- */
    if (strcmp(a, "upscale") == 0) {
        if (b && b[0]) {
            state_write_lines(Y1_UPSCALE_FILE, b, NULL);
            return ret_ok(out, size);
        }
        char v[16];
        state_read_line(Y1_UPSCALE_FILE, v, sizeof(v), "on");
        snprintf(out, size, "%s\n", v);
        return 0;
    }

    if (strcmp(a, "enhance") == 0) {
        if (b && b[0]) {
            state_write_lines(Y1_ENHANCE_FILE, b, NULL);
            return ret_ok(out, size);
        }
        char v[16];
        state_read_line(Y1_ENHANCE_FILE, v, sizeof(v), "on");
        snprintf(out, size, "%s\n", v);
        return 0;
    }

    if (strcmp(a, "route") == 0) {
        if (b && b[0])
            return ret_ok(out, size);
        snprintf(out, size, "%s\n", y1_bt_is_connected() ? "bluetooth" : "default");
        return 0;
    }

    /* ---------------- Guest / System Power ---------------- */
    if (strcmp(a, "guest-restart") == 0) {
        pid_t pids[8];
        int n = find_proc_pids("podium-emulator", pids, 8);
        if (n <= 0)
            return ret_err(out, size, "The player is not running");
        int sent = 0;
        for (int i = 0; i < n; i++) {
            if (kill(pids[i], SIGUSR1) == 0)
                sent++;
        }
        return sent ? ret_ok(out, size) : ret_err(out, size, "Could not restart the player");
    }

    if (strcmp(a, "guest-stop") == 0) {
        pid_t pids[8];
        int n = find_proc_pids("podium-emulator", pids, 8);
        if (n <= 0)
            return ret_err(out, size, "The player is not running");
        int sent = 0;
        for (int i = 0; i < n; i++) {
            if (kill(pids[i], SIGTERM) == 0)
                sent++;
        }
        return sent ? ret_ok(out, size) : ret_err(out, size, "Could not stop the player");
    }

    if (strcmp(a, "system-poweroff") == 0) {
        spawn_system_shutdown(false);
        return ret_ok(out, size);
    }

    if (strcmp(a, "system-reboot") == 0) {
        spawn_system_shutdown(true);
        return ret_ok(out, size);
    }

    /* Fallbacks for other Quick Menu verbs not applicable to Y1 */
    if (strcmp(a, "wireless-state") == 0) {
        snprintf(out, size, "off\n");
        return 0;
    }
    if (strcmp(a, "wireless-list") == 0) {
        return 0;
    }
    return ret_err(out, size, "Not supported on Y1");
}
