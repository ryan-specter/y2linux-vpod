/*
 * y1-pcm-sink.c -- liby1 audio sink, capture source, and power/CPU helper for
 * podium-emulator & runner-nugget_y1 on Innioasis Y1 (Nugget OS).
 *
 * Modes:
 *   (default)           aplay-compatible S16_LE stereo PCM playback sink
 *                       (wired MT6572 AFE /dev/eac + BT A2DP, with idle
 *                        silence power-down for battery life)
 *   --cpu-turbo         Enable dual-core 1.3 GHz Turbo mode
 *   --cpu-restore       Restore dynamic CPU frequency scaling
 *   --record-mic        Stream 44.1 kHz stereo S16_LE internal mic PCM to stdout
 *   --record-bt-mic     Stream Bluetooth HFP mic PCM to stdout
 *   --record-fm <khz>   Power MT6627 FM tuner, tune live from accessory/fm,
 *                       and stream 44.1 kHz stereo S16_LE FM PCM to stdout
 */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "liby1.h"

#define Y1_BT_STATE_FILE "/mnt/sdcard/.vpod/state/bt-enabled"
#define Y1_FM_STATE_FILE "/mnt/sdcard/.vpod/accessory/fm"

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static unsigned long clamp_rate(unsigned long sr)
{
    switch (sr) {
    case 8000:
    case 11025:
    case 12000:
    case 16000:
    case 22050:
    case 24000:
    case 32000:
    case 44100:
    case 48000:
        return sr;
    default:
        return 44100;
    }
}

static bool bt_wanted_by_user(void)
{
    FILE *f = fopen(Y1_BT_STATE_FILE, "r");
    if (!f)
        return false;
    char buf[16] = "";
    bool on = (fgets(buf, sizeof(buf), f) != NULL && (buf[0] == '1' || strncmp(buf, "on", 2) == 0));
    fclose(f);
    return on;
}

static bool buffer_is_silent(const uint8_t *buf, size_t bytes)
{
    const uint32_t *w = (const uint32_t *)buf;
    size_t n = bytes / 4;
    for (size_t i = 0; i < n; i++) {
        if (w[i] != 0)
            return false;
    }
    return true;
}

static int write_all_stdout(const uint8_t *buf, size_t bytes)
{
    size_t off = 0;
    while (off < bytes && !g_stop) {
        ssize_t w = write(STDOUT_FILENO, buf + off, bytes - off);
        if (w > 0) {
            off += (size_t)w;
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else {
            return -1;
        }
    }
    return 0;
}

static int run_record_mic(bool bt_mic)
{
    uint8_t buf[4096];

    if (bt_mic) {
        y1_bt_init();
        y1_bt_set_enabled(true);
        y1_bt_start_mic();
        while (!g_stop) {
            ssize_t n = y1_bt_read_mic_pcm(buf, sizeof(buf));
            if (n > 0) {
                size_t aligned = (size_t)n & ~3u;
                if (aligned > 0 && write_all_stdout(buf, aligned) < 0)
                    break;
            } else {
                usleep(10000);
            }
        }
        y1_bt_stop_mic();
        return 0;
    }

    if (!y1_audio_rec_start(Y1_REC_SOURCE_INTERNAL_MIC, 44100)) {
        fprintf(stderr, "y1-pcm-sink: failed to start internal mic capture\n");
        return 1;
    }
    y1_audio_set_recording_pga_db(18);
    while (!g_stop) {
        ssize_t n = y1_audio_rec_read(buf, sizeof(buf));
        if (n > 0) {
            size_t aligned = (size_t)n & ~3u;
            if (aligned > 0 && write_all_stdout(buf, aligned) < 0)
                break;
        } else {
            usleep(5000);
        }
    }
    y1_audio_rec_stop();
    return 0;
}

static unsigned read_fm_freq_khz(unsigned fallback_khz)
{
    FILE *f = fopen(Y1_FM_STATE_FILE, "r");
    if (!f)
        return fallback_khz;
    char l1[32] = "", l2[32] = "";
    (void)fgets(l1, sizeof(l1), f);
    if (fgets(l2, sizeof(l2), f)) {
        unsigned khz = (unsigned)strtoul(l2, NULL, 10);
        if (khz >= 87500u && khz <= 108000u) {
            fclose(f);
            return khz;
        }
    }
    fclose(f);
    return fallback_khz;
}

static int run_record_fm(unsigned init_khz)
{
    uint8_t buf[4096];
    unsigned cur_khz = (init_khz >= 87500u && init_khz <= 108000u) ? init_khz : 98500u;

    if (y1_fm_power(true) != 0) {
        fprintf(stderr, "y1-pcm-sink: failed to power on MT6627 FM tuner\n");
        return 1;
    }
    y1_fm_set_mute(false);
    y1_fm_set_volume(15);
    y1_fm_tune((int)(cur_khz * 1000u));

    if (!y1_audio_rec_start(Y1_REC_SOURCE_LINE_FM, 44100)) {
        fprintf(stderr, "y1-pcm-sink: failed to start FM PCM capture\n");
        y1_fm_power(false);
        return 1;
    }

    int poll_cnt = 0;
    while (!g_stop) {
        if (++poll_cnt >= 16) {
            poll_cnt = 0;
            unsigned want_khz = read_fm_freq_khz(cur_khz);
            if (want_khz != cur_khz) {
                cur_khz = want_khz;
                y1_fm_tune((int)(cur_khz * 1000u));
            }
        }
        ssize_t n = y1_audio_rec_read(buf, sizeof(buf));
        if (n > 0) {
            size_t aligned = (size_t)n & ~3u;
            if (aligned > 0 && write_all_stdout(buf, aligned) < 0)
                break;
        } else {
            usleep(5000);
        }
    }

    y1_audio_rec_stop();
    y1_fm_set_mute(true);
    y1_fm_power(false);
    return 0;
}

static int usb_write_sysfs(const char *path, const char *val)
{
    FILE *f = fopen(path, "w");
    if (!f)
        return -1;
    fprintf(f, "%s\n", val ? val : "");
    fclose(f);
    return 0;
}

static int run_usb_ipod_takeover(const char *img_path)
{
    if (!img_path || access(img_path, R_OK) != 0)
        return 1;

    sync();
    usb_write_sysfs("/sys/class/android_usb/android0/enable", "0");

    if (access("/lib/modules/ipod_vpd.ko", F_OK) == 0 &&
        access("/sys/module/ipod_vpd", F_OK) != 0) {
        (void)!system("insmod /lib/modules/ipod_vpd.ko serial=YM8400001Y1 guid=000A270020160001 2>/dev/null");
    }

    usb_write_sysfs("/sys/class/android_usb/android0/idVendor", "05ac");
    usb_write_sysfs("/sys/class/android_usb/android0/idProduct", "1261");
    usb_write_sysfs("/sys/class/android_usb/android0/bcdDevice", "0002");
    usb_write_sysfs("/sys/class/android_usb/android0/iManufacturer", "Apple Inc.");
    usb_write_sysfs("/sys/class/android_usb/android0/iProduct", "iPod");
    usb_write_sysfs("/sys/class/android_usb/android0/iSerial", "000A270020160001");
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/bicr", "0");
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/nluns", "1");
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/luns", "1");
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/inquiry_string", "Apple   iPod            1.62");
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/lun0/ro", "0");
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/lun/ro", "0");
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/lun0/nofua", "1");
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/lun/nofua", "1");
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/lun1/file", "");
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/lun0/file", img_path);
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/lun/file", img_path);
    usb_write_sysfs("/sys/class/android_usb/android0/functions", "mass_storage");
    usb_write_sysfs("/sys/class/android_usb/android0/enable", "1");
    return 0;
}

static int run_usb_ipod_release(void)
{
    sync();
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/lun0/file", "");
    usb_write_sysfs("/sys/class/android_usb/android0/f_mass_storage/lun/file", "");
    usb_write_sysfs("/sys/class/android_usb/android0/enable", "0");
    if (access("/sys/module/ipod_vpd", F_OK) == 0)
        (void)!system("rmmod ipod_vpd 2>/dev/null");
    usb_write_sysfs("/sys/class/android_usb/android0/idVendor", "0e8d");
    usb_write_sysfs("/sys/class/android_usb/android0/idProduct", "0001");
    usb_write_sysfs("/sys/class/android_usb/android0/iManufacturer", "Innioasis");
    usb_write_sysfs("/sys/class/android_usb/android0/iProduct", "Y1 Player");
    return 0;
}

int main(int argc, char **argv)
{
    unsigned long sample_rate = 44100;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--cpu-turbo") == 0 || strcmp(argv[i], "--cpu-ipod") == 0) {
            /* Responsive dynamic scaling up to 1.3 GHz across both cores:
             * liby1's Y1_CPU_MODE_DYNAMIC sets powersave_bias=300 (30% throttle),
             * up_threshold=98, and sampling_rate=150ms, which starves the JIT.
             * Tune ondemand directly for fast ramp-up and idle power savings. */
            y1_cpu_set_dual_core(true);
            y1_cpu_set_mode(Y1_CPU_MODE_DYNAMIC);
            usb_write_sysfs("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", "ondemand");
            usb_write_sysfs("/sys/devices/system/cpu/cpu1/cpufreq/scaling_governor", "ondemand");
            usb_write_sysfs("/sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq", "598000");
            usb_write_sysfs("/sys/devices/system/cpu/cpu1/cpufreq/scaling_min_freq", "598000");
            usb_write_sysfs("/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq", "1300000");
            usb_write_sysfs("/sys/devices/system/cpu/cpu1/cpufreq/scaling_max_freq", "1300000");
            usb_write_sysfs("/sys/devices/system/cpu/cpufreq/ondemand/up_threshold", "45");
            usb_write_sysfs("/sys/devices/system/cpu/cpufreq/ondemand/sampling_rate", "20000");
            usb_write_sysfs("/sys/devices/system/cpu/cpufreq/ondemand/sampling_down_factor", "4");
            usb_write_sysfs("/sys/devices/system/cpu/cpufreq/ondemand/io_is_busy", "1");
            usb_write_sysfs("/sys/devices/system/cpu/cpufreq/ondemand/powersave_bias", "0");
            return 0;
        } else if (strcmp(argv[i], "--cpu-restore") == 0) {
            y1_cpu_set_mode(Y1_CPU_MODE_DYNAMIC);
            return 0;
        } else if (strcmp(argv[i], "--poweroff") == 0) {
            usleep(500000);
            sync();
            y1_sys_poweroff();
            return 0;
        } else if (strcmp(argv[i], "--reboot") == 0) {
            usleep(500000);
            sync();
            y1_sys_reboot();
            return 0;
        } else if (strcmp(argv[i], "--usb-ipod-takeover") == 0 && i + 1 < argc) {
            return run_usb_ipod_takeover(argv[++i]);
        } else if (strcmp(argv[i], "--usb-ipod-release") == 0) {
            return run_usb_ipod_release();
        } else if (strcmp(argv[i], "--record-mic") == 0) {
            return run_record_mic(false);
        } else if (strcmp(argv[i], "--record-bt-mic") == 0) {
            return run_record_mic(true);
        } else if (strcmp(argv[i], "--record-fm") == 0) {
            unsigned khz = (i + 1 < argc) ? (unsigned)strtoul(argv[++i], NULL, 10) : 98500u;
            return run_record_fm(khz);
        } else if ((strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "--rate") == 0) && i + 1 < argc) {
            sample_rate = clamp_rate(strtoul(argv[++i], NULL, 10));
        } else if ((strcmp(argv[i], "-t") == 0 || strcmp(argv[i], "-f") == 0 ||
                    strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "-B") == 0 ||
                    strcmp(argv[i], "-D") == 0) && i + 1 < argc) {
            i++; /* accepted for aplay CLI compatibility */
        }
    }

    /* Bring up Bluetooth A2DP auto-reconnect if the user enabled Bluetooth. */
    if (bt_wanted_by_user()) {
        y1_bt_init();
        y1_bt_set_enabled(true);
    }

    bool wired_open = false;
    bool wake_held = false;
    bool bt_mode = false;
    unsigned silent_bytes = 0;
    /* ~2.5 seconds of 44.1 kHz stereo S16LE silence powers down the DAC/amp */
    const unsigned silent_threshold = (unsigned)(sample_rate * 4u * 5u / 2u);
    uint8_t buf[4096];

    while (!g_stop) {
        ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));
        if (n == 0)
            break;
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        /* Keep 4-byte stereo S16LE frame alignment */
        size_t bytes = (size_t)n & ~3u;
        if (bytes == 0)
            continue;

        bool want_bt = y1_bt_is_connected() || y1_bt_a2dp_is_streaming();
        if (want_bt) {
            if (wired_open) {
                y1_audio_set_dma_running(false);
                y1_audio_close();
                wired_open = false;
            }
            if (!wake_held) {
                y1_audio_wake_lock(true);
                wake_held = true;
            }
            bt_mode = true;
            silent_bytes = 0;
            if (y1_bt_a2dp_is_streaming())
                y1_bt_a2dp_write_pcm(buf, bytes, sample_rate);
            continue;
        }

        if (bt_mode)
            bt_mode = false;

        if (buffer_is_silent(buf, bytes)) {
            if (silent_bytes < silent_threshold)
                silent_bytes += (unsigned)bytes;
            if (silent_bytes >= silent_threshold) {
                if (wired_open) {
                    y1_audio_set_dma_running(false);
                    y1_audio_close();
                    wired_open = false;
                }
                if (wake_held) {
                    y1_audio_wake_lock(false);
                    wake_held = false;
                }
                continue;
            }
        } else {
            silent_bytes = 0;
        }

        if (!wired_open) {
            if (y1_audio_open(sample_rate) == 0) {
                /* Runner already applies guest volume to PCM; keep HP amp at 0 dB unity. */
                y1_audio_set_hp_analog_gain(7, 7);
                y1_audio_set_dma_running(true);
                wired_open = true;
                if (!wake_held) {
                    y1_audio_wake_lock(true);
                    wake_held = true;
                }
            } else {
                usleep(20000);
                continue;
            }
        }

        size_t off = 0;
        while (off < bytes && !g_stop) {
            ssize_t w = y1_audio_write_pcm(buf + off, bytes - off);
            if (w > 0) {
                off += (size_t)w;
            } else if (w < 0 && errno == EINTR) {
                continue;
            } else {
                usleep(2000);
                break;
            }
        }
    }

    if (wired_open) {
        y1_audio_set_dma_running(false);
        y1_audio_close();
    }
    if (wake_held)
        y1_audio_wake_lock(false);
    return 0;
}
