/*
 * inni-pcm-sink.c — InniLib 2.0 audio sink, mic/FM capture source, and
 * CPU/power helper for vPod on Innioasis Y1 (Nugget Linux 6.18.56).
 *
 * Pure C, links directly against InniLib 2.0 (libinni.a / innilib.h) with
 * zero dependency on aplay, libasound, or BlueALSA:
 *   - Wired output:   InniLib pure-C ALSA PCM (/dev/snd/pcmC0D0p)
 *   - Bluetooth:      InniLib userspace A2DP SBC/AAC + AVRCP Absolute Volume
 *   - Mic / FM:       InniLib recording & MT6627 FM tuner APIs
 *   - CPU / Power:    InniLib MT6572 dual-core governor & sleep/wake APIs
 *
 * Usage:
 *   inni-pcm-sink [sample_rate]          Read S16_LE stereo PCM on stdin -> wired/BT
 *   inni-pcm-sink --capture              Record 44.1 kHz S16_LE stereo PCM -> stdout
 *   inni-pcm-sink --fm-capture           Stream MT6627 FM tuner PCM -> stdout
 *   inni-pcm-sink --cpu <guest|idle>     Switch MT6572 CPU profile for vPod
 *   inni-pcm-sink --power <sleep|wake|poweroff|reboot>
 */
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "innilib.h"

#define VPOD_BT_STATE_FILE "/mnt/sdcard/.vpod/state/bt-enabled"
#define VPOD_FM_STATE_FILE "/mnt/sdcard/.vpod/state/fm-freq-khz"

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static bool file_flag_enabled(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    char buf[16] = {0};
    bool on = (fgets(buf, sizeof(buf), f) != NULL && buf[0] == '1');
    fclose(f);
    return on;
}

static unsigned int read_fm_khz(void)
{
    FILE *f = fopen(VPOD_FM_STATE_FILE, "r");
    if (!f)
        return 0;
    unsigned int khz = 0;
    if (fscanf(f, "%u", &khz) != 1)
        khz = 0;
    fclose(f);
    return khz;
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

static int run_capture(void)
{
    int16_t buf[1024];

    if (file_flag_enabled(VPOD_BT_STATE_FILE)) {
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

static int run_playback(unsigned long sample_rate)
{
    int16_t buf[2048]; /* 1024 stereo frames (~23 ms @ 44.1 kHz) */
    bool bt_inited = false;
    bool wired_open = false;
    bool wake_held = false;

    if (file_flag_enabled(VPOD_BT_STATE_FILE)) {
        inni_bt_init();
        inni_bt_set_enabled(true);
        bt_inited = true;
    }

    while (!g_stop) {
        ssize_t got = read_full(STDIN_FILENO, buf, sizeof(buf));
        if (got <= 0)
            break;

        bool want_bt = bt_inited && (inni_bt_is_connected() || inni_bt_a2dp_is_streaming());
        if (want_bt) {
            if (wired_open) {
                inni_audio_set_dma_running(false);
                inni_audio_close();
                wired_open = false;
            }
            if (!wake_held) {
                inni_audio_wake_lock(true);
                wake_held = true;
            }
            if (inni_bt_a2dp_is_streaming())
                inni_bt_a2dp_write_pcm(buf, (size_t)got, sample_rate);
            continue;
        }

        if (!wired_open) {
            if (inni_audio_open(sample_rate) == 0) {
                inni_audio_set_dma_running(true);
                wired_open = true;
                if (!wake_held) {
                    inni_audio_wake_lock(true);
                    wake_held = true;
                }
            }
        }
        if (wired_open)
            (void)inni_audio_write_pcm(buf, (size_t)got);
    }

    if (wired_open) {
        inni_audio_set_dma_running(false);
        inni_audio_close();
    }
    if (wake_held)
        inni_audio_wake_lock(false);
    return 0;
}

int main(int argc, char **argv)
{
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    inni_init();

    if (argc >= 2 && strcmp(argv[1], "--capture") == 0)
        return run_capture();
    if (argc >= 2 && strcmp(argv[1], "--fm-capture") == 0)
        return run_fm_capture();
    if (argc >= 3 && strcmp(argv[1], "--cpu") == 0)
        return run_cpu_cmd(argv[2]);
    if (argc >= 3 && strcmp(argv[1], "--power") == 0)
        return run_power_cmd(argv[2]);

    unsigned long rate = 44100;
    if (argc >= 2) {
        unsigned long parsed = strtoul(argv[1], NULL, 10);
        if (parsed >= 8000 && parsed <= 96000)
            rate = parsed;
    }
    return run_playback(rate);
}
