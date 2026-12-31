/* The FM radio remote accessory: the accessory side of the guest's SER0.
 *
 * The protocol is the accessory protocol (iAP): 0xFF 0x55 length lingo
 * command data checksum, the checksum making the payload's byte sum zero.
 * The radio remote identifies the way the real Apple iPod Radio Remote does:
 * IdentifyDeviceLingoes alone, mask 0x8D, options 0x0E, device ID 3 (it
 * predates IDPS). A car profile sends StartIDPS, IdentifyDeviceLingoes and
 * EndIDPS instead. The RF Tuner lingo (0x07) is the one that makes the firmware show its
 * Radio menu: the identification declares General (0x00) and RF Tuner (0x07)
 * in the lingo mask, and the tuner band/frequency/mode/status/RDS commands
 * follow (Table 3-93 lists their exact IDs).
 *
 * The tuner state lives in the platform's files, not here: this accessory
 * asks the platform's tuner to tune (acc.h's FM state file, which acc.c's
 * capture and the Wireless menu share) and reads the RDS file the platform's
 * radio daemon writes. Both paths keep working without this module.
 *
 * When the guest's UART model has an external accessory on its link
 * (/run/podium/uart-path, published by podium-iap), that accessory is in
 * charge and this one stays silent; otherwise this one answers.
 */
#include "dock.h"
#include "cable.h"
#include "usb_bridge.h"
#include "usb_role.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define DOCK_DIR_DEFAULT "/data/podium/accessory"
#define DOCK_POLL_MS 250u           /* the state files are re-read, at most */
/* The role poll reads the jack switch and the USB supplies from sysfs. At
 * 10 ms housekeeping it cost ~420 us per call (~8% of a core) while nothing
 * was attached; 20 Hz is still 12x faster than the 250 ms state refresh. */
#define DOCK_ROLE_POLL_MS 50u
#define DOCK_STEP_MS 350u            /* between two identification steps */
/* A guest can be booting while the cable is already in: it drops the first
 * identification while its accessory manager has not yet seen the resistor.
 * Retry the whole IDPS sequence until the guest answers anything. */
#define DOCK_RETRY_MS 1000u
#define DOCK_JACK_SWITCH "/sys/class/switch/h2w/state"
#define DOCK_HEADSET_BIT 0x02u      /* the standard h2w headphone bit */
#define DOCK_TX_MAX 1024u

/* RF tuner capabilities (Table 3-100, bit numbers). */
#define CAP_FM_BAND (1u << 1)       /* FM band EU/US */
#define CAP_POWER (1u << 8)         /* tuner power control */
#define CAP_NOTIFY (1u << 9)        /* status change notifications */
#define CAP_RES_100K (1u << 16)     /* FM resolution 100 kHz (bits 17:16 = 01) */
#define CAP_SEEK (1u << 18)         /* tuner seek */
#define CAP_SEEK_RSSI (1u << 19)    /* tuner seek with an RSSI threshold */
#define CAP_RDS (1u << 24)          /* RDS/RBDS */
#define CAP_RSSI (1u << 25)         /* RSSI */
#define CAP_STEREO (1u << 26)       /* stereo indicator */

/* Status bits (Table 3-127). */
#define STATUS_RDS_READY 0x01u
#define STATUS_RSSI 0x02u
#define STATUS_STEREO 0x04u

/* RDS data-ready bits: 1 << data type. RadioText's parsed type is 0x04
 * (bit 4 = 0x10); the Program Service Name's is 0x1E (bit 30). */
#define RDS_RT 0x00000010u
#define RDS_PSN 0x40000000u

/* The RDS data types the parsed mode uses (Table 3-140/3-143). */
#define RDS_TYPE_RT 0x04u
#define RDS_TYPE_PSN 0x1Eu
#define RDS_CHARSET_LATIN 0x00u

/* The band values (Table 3-109). */
#define BAND_FM_EU_US 0x01u
#define BAND_FM_JAPAN 0x02u
#define BAND_FM_WIDE 0x03u

/* The seek operations (Table 3-123): the analog seeks are 0x01-0x08, the
 * HD seeks 0x09-0x10 (this tuner has no HD radio, so it refuses those). */
#define SEEK_CANCEL 0x00u

/* ACK status values (Table 3-97). */
#define ACK_OK 0x00u
#define ACK_FAILED 0x02u
#define ACK_BAD_PARAM 0x04u

/* The general lingo and the lingo this accessory adds (Table 2-14). */
#define LINGO_GENERAL 0x00u
#define LINGO_SIMPLE_REMOTE 0x02u
#define LINGO_DISPLAY_REMOTE 0x03u
#define LINGO_RF_TUNER 0x07u
/* A car's head unit and a docking station are accessories too, and their
 * 30-pin language is the advanced remote lingo (4): after the
 * identification they ask the device who it is and then show and drive the
 * playing track. The profile is chosen by the owner (docs/CAR-STEREOS.md). */
#define LINGO_ADVANCED_REMOTE 0x04u

/* General lingo commands. */
#define GC_ACK 0x02u
#define GC_IDENTIFY_DEVICE_LINGOES 0x13u
#define GC_GET_DEV_AUTH_INFO 0x14u
#define GC_RET_DEV_AUTH_INFO 0x15u
#define GC_ACK_DEV_AUTH_INFO 0x16u
#define GC_GET_DEV_AUTH_SIG  0x17u
#define GC_RET_DEV_AUTH_SIG  0x18u
#define GC_ACK_DEV_AUTH_STAT 0x19u
#define GC_GET_ACCESSORY_INFO 0x27u
#define GC_RET_ACCESSORY_INFO 0x28u
#define GC_REQUEST_LINGO_VERSION 0x0Fu
#define GC_RETURN_LINGO_VERSION 0x10u
#define GC_START_IDPS 0x38u
#define GC_END_IDPS 0x3Bu

/* The General lingo requests a car's head unit sends after the identification,
 * and the returns the device answers with (Table 3-13). A car asks who the
 * device is before it shows anything, so an accessory without these answers
 * leaves the head unit on "iPod not connected". */
#define CAR_GET_CURRENT_MODE 0x03u
#define CAR_RET_CURRENT_MODE 0x04u
#define CAR_GET_DEVICE_NAME 0x07u
#define CAR_RET_DEVICE_NAME 0x08u
#define CAR_GET_SOFTWARE_VERSION 0x09u
#define CAR_RET_SOFTWARE_VERSION 0x0Au
#define CAR_GET_MODEL_NUMBER 0x0Du
#define CAR_RET_MODEL_NUMBER 0x0Eu
#define CAR_GET_IPOD_OPTIONS 0x24u
#define CAR_RET_IPOD_OPTIONS 0x25u

/* The mode request: the command is the device's "request mode" (0x01) and
 * its argument is the mode, 0x04 for the advanced remote. The device switches
 * modes only on this command — the mask alone does not select a mode. */
#define CAR_REQUEST_MODE 0x01u
#define CAR_MODE_AIR 0x04u      /* 0x02 would ask for the simple mode instead */

/* The device's protocol-version answer (0x10): mode, major, minor. */
#define CAR_RET_PROTOCOL_VERSION 0x10u

/* RF tuner lingo commands (Table 3-93). */
#define RC_GET_TUNER_CAPS 0x01u
#define RC_RET_TUNER_CAPS 0x02u
#define RC_GET_TUNER_CTRL 0x03u
#define RC_RET_TUNER_CTRL 0x04u
#define RC_SET_TUNER_CTRL 0x05u
#define RC_GET_TUNER_BAND 0x06u
#define RC_RET_TUNER_BAND 0x07u
#define RC_SET_TUNER_BAND 0x08u
#define RC_GET_TUNER_FREQ 0x09u
#define RC_RET_TUNER_FREQ 0x0Au
#define RC_SET_TUNER_FREQ 0x0Bu
#define RC_GET_TUNER_MODE 0x0Cu
#define RC_RET_TUNER_MODE 0x0Du
#define RC_SET_TUNER_MODE 0x0Eu
#define RC_GET_SEEK_RSSI 0x0Fu
#define RC_RET_SEEK_RSSI 0x10u
#define RC_SET_SEEK_RSSI 0x11u
#define RC_TUNER_SEEK_START 0x12u
#define RC_TUNER_SEEK_DONE 0x13u
#define RC_GET_TUNER_STATUS 0x14u
#define RC_RET_TUNER_STATUS 0x15u
#define RC_GET_STATUS_NOTIFY_MASK 0x16u
#define RC_RET_STATUS_NOTIFY_MASK 0x17u
#define RC_SET_STATUS_NOTIFY_MASK 0x18u
#define RC_STATUS_CHANGE_NOTIFY 0x19u
#define RC_GET_RDS_READY_STATUS 0x1Au
#define RC_RET_RDS_READY_STATUS 0x1Bu
#define RC_GET_RDS_DATA 0x1Cu
#define RC_RET_RDS_DATA 0x1Du
#define RC_GET_RDS_NOTIFY_MASK 0x1Eu
#define RC_RET_RDS_NOTIFY_MASK 0x1Fu
#define RC_SET_RDS_NOTIFY_MASK 0x20u
#define RC_RDS_READY_NOTIFY 0x21u

/* The tuner mode's bits (Table 3-116). Bits 7/6 are only set by a
 * SetTunerMode; this accessory follows the guest's flags. */
#define MODE_RES_100K 0x01u
#define MODE_MONO 0x10u

/* The control bits (Table 3-104/3-106): bit 0 powers the tuner, bit 1
 * enables the tuner's status change notifications and bit 3 switches the
 * RDS data to the raw mode this accessory does not support. */
#define CTRL_POWER 0x01u
#define CTRL_NOTIFY 0x02u
#define CTRL_RDS_RAW 0x08u

/* Accessory info types (Table 2-52/2-56) and this accessory's answers. The
 * capability mask is the bits of the types it answers: info capabilities
 * (0), name (1), minimum lingo version (3), firmware (4), hardware (5),
 * manufacturer (6), model number (7) and incoming maximum payload (9). */
#define ACI_CAPS 0x00u
#define ACI_NAME 0x01u
#define ACI_LINGO_VERSION 0x03u
#define ACI_FIRMWARE 0x04u
#define ACI_HARDWARE 0x05u
#define ACI_MANUFACTURER 0x06u
#define ACI_MODEL 0x07u
#define ACI_MAX_PAYLOAD 0x09u
#define DOCK_INFO_CAPS ((1u << ACI_CAPS) | (1u << ACI_NAME) | (1u << ACI_LINGO_VERSION) | \
                        (1u << ACI_FIRMWARE) | (1u << ACI_HARDWARE) | (1u << ACI_MANUFACTURER) | \
                        (1u << ACI_MODEL) | (1u << ACI_MAX_PAYLOAD))
/* The largest packet payload this accessory's frame buffer takes: the iAP
 * length byte is at most 253 for lingo + command + payload. */
#define DOCK_MAX_PAYLOAD 0x00FBu

/* The seek threshold used when the guest has not set one. */
#define SEEK_RSSI_DEFAULT 0

/* The band edges, in kHz (100 kHz resolution, Table 3-101). */
#define FM_LO_KHZ 87500u
#define FM_HI_KHZ 108000u
#define FM_STEP_KHZ 100u

#define RDS_STATIONS_MAX 64

struct station {
    unsigned khz;
    unsigned rssi;
};

struct dock_state {
    unsigned long long read_ms;      /* the last time the state was re-read */
    int read_once;
    int presented;                    /* the accessory is attached */
    int phase;                        /* 0 idle, 1 StartIDPS sent,
                                       * 2 lingoes sent, 3 EndIDPS sent */
    unsigned long long step_ms;      /* when the identification's step went */
    unsigned trans;                    /* the identification's transaction ID */
    int identified;                    /* the guest accepted the lingoes */
    int legacy;                        /* IDPS refused: send Identify alone */
    int power;                         /* the tuner's power bit */
    int ctrl_notify;                   /* the status change notification bit */
    int fm_power;                      /* the menu's FM switch, as last read */
    unsigned band;                     /* Table 3-109 */
    unsigned khz;                      /* the tuned frequency */
    unsigned mode;                     /* Table 3-116 bits */
    unsigned seek_rssi;                /* the seek threshold */
    unsigned mask_status;              /* SetStatusNotifyMask */
    unsigned mask_rds;                 /* SetRdsNotifyMask */
    unsigned status;                   /* status bits waiting for the guest */
    unsigned rds_pending;              /* RDS_RT/RDS_PSN data the guest has not seen */
    int rssi;                           /* the tuned channel's level (0-255) */
    int stereo;                         /* the tuned source is stereo */
    char rt[65];                        /* RadioText of the tuned station */
    char psn[9];                          /* its Program Service Name */
    struct station stations[RDS_STATIONS_MAX];
    int n_stations;
    uint8_t tx[DOCK_TX_MAX];            /* packets waiting for the guest */
    unsigned tx_n;
    unsigned tx_next;                    /* the next byte the guest reads */
};

static struct dock_state dock;

static uint8_t pkt[300];               /* the guest's packet being assembled */
static unsigned pkt_n;
static unsigned pkt_len;                /* its total length, once known */

/* Packet tracing, off unless /data/podium/dock-trace exists or
 * PODIUM_DOCK_TRACE is set. The accessory answers a handful of packets at
 * attach and on each tuner change, so the trace is small; it is the only way
 * to tell a firmware that refuses the identification from one that never
 * reached the UART at all. */
static int dock_trace(void) {
    static int on = -1;
    if (on < 0)
        on = (getenv("PODIUM_DOCK_TRACE") && *getenv("PODIUM_DOCK_TRACE")) ||
             access("/data/podium/dock-trace", F_OK) == 0;
    return on;
}

static void dock_ack_ok_then_seek_done(void);

static unsigned long long dock_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000ull + (unsigned long long)ts.tv_nsec / 1000000ull;
}

static const char *dock_dir(void) {
    const char *env = getenv("PODIUM_ACCESSORY_DIR");
    return env && *env ? env : DOCK_DIR_DEFAULT;
}

static int dock_file(const char *name, char *path, size_t len) {
    int n = snprintf(path, len, "%s/%s", dock_dir(), name);
    return n > 0 && (size_t)n < len ? 0 : -1;
}

/* Replace a small file in one step: a reader never sees a half-written
 * state, and a failure leaves whatever was there. */
static void write_file_atomic(const char *path, const char *text) {
    char tmp[256];
    FILE *f;

    if (snprintf(tmp, sizeof tmp, "%s.new", path) >= (int)sizeof tmp) return;
    f = fopen(tmp, "w");
    if (!f) return;
    if (fputs(text, f) == EOF || fclose(f) != 0) {
        unlink(tmp);
        return;
    }
    rename(tmp, path);
}

/* ---------- the platform's FM state and 3.5mm jack ---------- */

static int dock_read_fm(int *power, unsigned *khz) {
    char path[128] = "", line[80];
    FILE *f;
    int found = 0;

    *power = 0;
    *khz = 0;
    if (dock_file("fm", path, sizeof path)) return 0;
    f = fopen(path, "r");
    if (!f) return 0;
    if (fgets(line, sizeof line, f)) {
        found = 1;
        if (!strncasecmp(line, "on", 2)) *power = 1;
    }
    if (fgets(line, sizeof line, f))
        *khz = (unsigned)strtoul(line, NULL, 10);
    fclose(f);
    return found && *power;
}

/* The Y2 kernel's MT6627 tuner. The guest's SetTunerCtrl/SetTunerFreq is
 * the same remote command a real radio remote sends, so apply it to the
 * hardware here; the state file remains the platform's record. A path that
 * is absent is an older kernel or a host test, not an error. */
static int hw_written_power = -1;      /* what the host tuner last got */
static unsigned hw_written_khz;

/* Read the tuner's real power and frequency from the kernel. Returns 1 when
 * the power file answered, 0 when it is absent (older kernel or a test). */
static int dock_read_hw_fm(int *power, unsigned *khz) {
    const char *env = getenv("PODIUM_FM_SYSFS");
    char path[256], line[80];
    FILE *f;
    unsigned long k;

    *power = 0;
    *khz = 0;
    if (!env || !*env) env = "/sys/devices/platform/18070000.connectivity/fm";
    if (snprintf(path, sizeof path, "%s/power", env) >= (int)sizeof path) return 0;
    f = fopen(path, "r");
    if (!f) return 0;
    if (!fgets(line, sizeof line, f)) {
        fclose(f);
        return 0;
    }
    fclose(f);
    *power = strtol(line, NULL, 10) != 0;
    if (!*power) return 1;
    if (snprintf(path, sizeof path, "%s/frequency", env) >= (int)sizeof path) return 1;
    f = fopen(path, "r");
    if (!f) return 1;
    if (fgets(line, sizeof line, f)) {
        k = strtoul(line, NULL, 10);
        if (k >= 87500ul && k <= 108000ul) *khz = (unsigned)k;
    }
    fclose(f);
    return 1;
}

#if defined(IR_DEVICE_Y1_NUGGET) && IR_DEVICE_Y1_NUGGET
/* Helpers for the InniLib radio daemon on Y1. They are only called when the
 * guest changes power or frequency, so the fork cost is paid on user actions. */
static int dock_y1_read_int(const char *rel, int *value) {
    const char *root = getenv("PODIUM_DATA_DIR");
    char path[512], line[64];
    FILE *f;

    if (!root || !*root) root = "/mnt/sdcard/.vpod";
    if (snprintf(path, sizeof path, "%s/%s", root, rel) >= (int)sizeof path) return 0;
    f = fopen(path, "r");
    if (!f) return 0;
    if (!fgets(line, sizeof line, f)) {
        fclose(f);
        return 0;
    }
    fclose(f);
    *value = (int)strtol(line, NULL, 10);
    return 1;
}

static int dock_ctl_run(const char *verb, const char *arg, char *out, size_t out_size) {
    const char *tool = getenv("VPOD_RADIO_CTL");
    int pfd[2] = { -1, -1 };
    pid_t pid;
    int status = 0, done = 0;

    if (!tool || !*tool) tool = "/usr/bin/podium-radio-ctl";
    if (out && out_size) {
        out[0] = 0;
        if (pipe(pfd) != 0) return -1;
    }
    pid = fork();
    if (pid < 0) {
        if (pfd[0] >= 0) { close(pfd[0]); close(pfd[1]); }
        return -1;
    }
    if (pid == 0) {
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            if (!(out && out_size)) dup2(dn, STDOUT_FILENO);
            dup2(dn, STDERR_FILENO);
            if (dn > 2) close(dn);
        }
        if (pfd[0] >= 0) {
            close(pfd[0]);
            dup2(pfd[1], STDOUT_FILENO);
            close(pfd[1]);
        }
        if (arg && *arg)
            execl(tool, "podium-radio-ctl", verb, arg, (char *)NULL);
        else
            execl(tool, "podium-radio-ctl", verb, (char *)NULL);
        _exit(127);
    }
    if (pfd[1] >= 0) close(pfd[1]);
    for (int i = 0; i < 60; i++) {
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) { done = 1; break; }
        if (w < 0) break;
        usleep(50000);
    }
    if (!done) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
    }
    if (pfd[0] >= 0) {
        if (out && out_size) {
            size_t len = 0;
            while (len + 1 < out_size) {
                ssize_t r = read(pfd[0], out + len, out_size - 1 - len);
                if (r <= 0) break;
                len += (size_t)r;
            }
            out[len] = 0;
        }
        close(pfd[0]);
    }
    return (done && WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}
#endif

/* Keep the dock's view of the tuner in step with the kernel. Another owner
 * (the extension's host power/tune, podium-radio-ctl, the Iridium player or
 * an unplug) can change the tuner without going through this accessory, and
 * the guest's SetTunerMode/SetTunerBand must see the real state. */
static void dock_sync_hw_fm(void) {
    int power;
    unsigned khz;

#if defined(IR_DEVICE_Y1_NUGGET) && IR_DEVICE_Y1_NUGGET
    /* On Y1 the InniLib radio daemon owns the tuner; its state files are
     * the platform's tuner record, so the guest sees real power/frequency. */
    if (!dock_y1_read_int("state/fm-powered", &power)) return;
    dock.power = power ? 1 : 0;
    hw_written_power = dock.power;
    if (dock_y1_read_int("state/fm-freq-khz", &power) && power >= (int)FM_LO_KHZ &&
        power <= (int)FM_HI_KHZ) {
        dock.khz = (unsigned)power;
        hw_written_khz = dock.khz;
    }
    (void)khz;
    return;
#endif
    if (!dock_read_hw_fm(&power, &khz)) return;
    dock.power = power;
    hw_written_power = power;
    if (power && khz) {
        dock.khz = khz;
        hw_written_khz = khz;
    }
}

static void dock_hw_fm(void) {
    const char *env = getenv("PODIUM_FM_SYSFS");
    char path[256], value[24];
    FILE *f;

    /* Only a real change goes to the kernel: a SetTunerCtrl that only moves
     * the notification bit, or a repeat of the same power/frequency, must
     * not re-drive the tuner (each write re-opens its sysfs attributes). */
    if (dock.power == hw_written_power && (!dock.power || dock.khz == hw_written_khz))
        return;
#if defined(IR_DEVICE_Y1_NUGGET) && IR_DEVICE_Y1_NUGGET
    /* The guest's SetTunerCtrl/SetTunerFreq drives the InniLib daemon. */
    if (dock.power) {
        if (dock.power != hw_written_power &&
            dock_ctl_run("fm-power", "on", NULL, 0) != 0)
            return;
        snprintf(value, sizeof value, "%u", dock.khz);
        if (dock_ctl_run("fm-tune", value, NULL, 0) != 0)
            return;
    } else if (dock_ctl_run("fm-power", "off", NULL, 0) != 0) {
        return;
    }
    hw_written_power = dock.power ? 1 : 0;
    if (dock.power) hw_written_khz = dock.khz;
    return;
#endif
    if (!env || !*env) env = "/sys/devices/platform/18070000.connectivity/fm";
    if (snprintf(path, sizeof path, "%s/power", env) >= (int)sizeof path) return;
    if (access(path, W_OK) != 0) return;
    f = fopen(path, "w");
    if (!f) return;
    fputs(dock.power ? "1\n" : "0\n", f);
    fclose(f);
    hw_written_power = dock.power ? 1 : 0;
    if (!dock.power) return;
    if (snprintf(path, sizeof path, "%s/frequency", env) >= (int)sizeof path) return;
    f = fopen(path, "w");
    if (!f) return;
    snprintf(value, sizeof value, "%u\n", dock.khz);
    fputs(value, f);
    fclose(f);
    hw_written_khz = dock.khz;
}

/* Write the frequency the guest tuned, keeping the menu's switch (line 1):
 * this accessory does not turn the menu's FM radio on or off, so a real
 * remote stays attached when a firmware powers its tuner down, and the
 * frequency the menu recorded survives the tuner's power-on. */
static void dock_write_fm(void) {
    char path[128] = "", text[64];

    dock_hw_fm();
    if (dock_file("fm", path, sizeof path)) return;
    /* The format acc.c and the Wireless menu read: on/off, then the kHz. */
    snprintf(text, sizeof text, "%s\n%u\n", dock.fm_power ? "on" : "off", dock.khz);
    write_file_atomic(path, text);
}

/* 1 while another accessory is published on the guest's UART link
 * (/run/podium/uart-path, published by podium-iap, or PODIUM_UART): that
 * accessory owns the port, so this built-in one stays out of the way. */
static int dock_link_published(void) {
    const char *env = getenv("PODIUM_UART");

    if (env && *env) return 1;
    return access("/run/podium/uart-path", F_OK) == 0;
}

int dock_jack(void) {
    const char *env = getenv("PODIUM_DOCK_JACK");
    const char *file = getenv("PODIUM_JACK_FILE");
    char buf[32];
    FILE *f;
    unsigned long state;

    if (env && *env) return atoi(env) != 0;
    /* The live Y2 kernel has no h2w switch: podium-emulator reads the jack
     * input device and publishes /run/podium/headphones (as the radio-ctl
     * fm_jack does). Fall back to the standard h2w switch elsewhere. */
    if (!file || !*file) file = "/run/podium/headphones";
    f = fopen(file, "r");
    if (f) {
        if (fgets(buf, sizeof buf, f)) {
            fclose(f);
            buf[strcspn(buf, " \t\r\n")] = 0;
            if (buf[0] == '0' || buf[0] == '1')
                return buf[0] == '1';
        } else {
            fclose(f);
        }
    }
    f = fopen(DOCK_JACK_SWITCH, "r");
    if (!f) return 0;
    if (!fgets(buf, sizeof buf, f)) {
        fclose(f);
        return 0;
    }
    fclose(f);
    state = strtoul(buf, NULL, 0);
    return (state & DOCK_HEADSET_BIT) != 0;
}

/* The 3.5 mm plug is the Radio Remote's antenna and plug detect. On its
 * removal force the tuner off once for the edge, whatever owner powered it
 * (native Radio screen, ctl fm-power, Iridium player) and even when no
 * accessory link was presented (a USB host owns the port). */
void dock_jack_guard(void) {
    static int jack_last = -1;
    int jack = dock_jack();

    if (jack == jack_last)
        return;
    jack_last = jack;
    if (jack)
        return;
    dock.power = 0;
    hw_written_power = -1;
    dock_hw_fm();
}

/* 1 when the owner chose a USB role that never uses the guest's USB stack
 * (charge-only or a USB sound card). The computer's port can still classify
 * as a data host (SDP/CDP), for example a Mac USB port while the Y2 only
 * charges. The FM remote is the Y2's own tuner and 3.5 mm jack, separate from
 * the USB port, so it stays presented in those roles and a computer cable
 * does not withdraw the Radio row. */
static int dock_present_charge_only(void) {
    const char *env = getenv("PODIUM_PRESENT_FILE");
    const char *fallback = getenv("PODIUM_PRESENT_FALLBACK");
    const char *paths[2];
    char buf[24];
    int i;

    paths[0] = env && *env ? env : "/data/podium/usb-present";
    paths[1] = fallback && *fallback ? fallback : "/run/podium/usb-present";
    for (i = 0; i < 2; i++) {
        FILE *f = fopen(paths[i], "r");
        if (!f) continue;
        if (fgets(buf, sizeof buf, f)) {
            fclose(f);
            buf[strcspn(buf, " \t\r\n")] = 0;
            return strcmp(buf, "charge") == 0 || strcmp(buf, "audio") == 0;
        }
        fclose(f);
    }
    return 0;
}

/* 1 when the guest's USB stack owns the 30-pin role instead of the accessory.
 * A data-capable source is a host only when the guest may use USB data; while
 * the owner chose charge-only, a computer's SDP/CDP port is only charging. */
static int dock_usb_host_owns(void) {
    if (usb_bridge_vbus()) return 1;
    return usb_bridge_host_attached() && !dock_present_charge_only();
}

int dock_presented(void) {
    int power;
    unsigned khz;

    if (dock_link_published()) return 0;    /* an external accessory owns the port */
    /* A data host on the USB port means no simulated accessory at all. This
     * is the answer the connector's detect contact is built from, so it has
     * to say "gone" and not merely stop answering commands: a firmware that
     * keeps a remote's contact closed will keep offering its remote screens
     * and never reach its USB one. usb_bridge_vbus() keeps this true while
     * an already-open bridge session is still stopping after the source
     * changed to charge-only. Charge-only DCP/APPLE_BRICK_ID and a computer
     * port in the charge-only USB role are not data hosts, so the remote
     * stays presented and the body can show charging and Radio together. */
    if (dock_usb_host_owns()) return 0;
    /* The remote is attached only in FM mode On with a plug in the 3.5 mm
     * jack: the menu switch attaches it and the plug is its antenna. Off and
     * Alt withdraw it, and pulling the plug detaches it even while On. */
    return dock_read_fm(&power, &khz) && dock_jack();
}

/* Drop the accessory's link state completely: no half-assembled guest frame,
 * no queued answer, and the tuner powered down.  A later attach starts a
 * fresh identification, so no byte from the old session can be mistaken for
 * part of the new one. */
static void dock_clear_link(void) {
    dock.presented = 0;
    dock.phase = 0;
    pkt_n = 0;
    pkt_len = 0;
    dock.tx_n = 0;
    dock.tx_next = 0;
    dock.identified = 0;
    dock.legacy = 0;
    dock.power = 0;
    dock.ctrl_notify = 0;
    dock.status = 0;
    dock.rds_pending = 0;
    dock.mask_status = 0;
    dock.mask_rds = 0;
    dock_hw_fm();
}

static void dock_withdraw(int host_owned) {
    int was = dock.presented || dock.phase || dock.tx_n || pkt_n;

    if (!was) return;
    dock_clear_link();
    if (dock_link_published()) {
        /* An external accessory owns the UART; stay silent. */
    } else if (host_owned) {
        fprintf(stderr, "dock: a host is on the USB port; the FM remote is withdrawn\n");
    } else {
        fprintf(stderr, "dock: the FM remote was detached\n");
    }
}

/* Drive the shared 30-pin role machine every poll, even between the 250 ms
 * state-file reads.  The host input includes an open bridge session so the
 * accessory stays away until the bridge has actually stopped, and the role
 * machine lets the USB bridge start only after the accessory has withdrawn
 * and its link has been quiet for two polls. */
static void dock_role_poll(void) {
    int wanted = dock.fm_power && dock_jack() && !dock_link_published();
    int powered = usb_bridge_cable();
    int host = dock_usb_host_owns();

    cable_inputs(wanted, powered, host);
    cable_link_idle(dock.tx_n == 0 && pkt_n == 0);
    cable_poll();
}

/* ---------- the platform's RDS file ---------- */

/* A station the platform's radio daemon found: station <khz> <rssi>. The
 * seek walks these; the rssi line is the tuned station's level. */
static void dock_read_rds(void) {
    char path[128] = "", line[160], text[96];
    FILE *f;
    int seen_rt = 0, seen_psn = 0;
    char rt[sizeof dock.rt] = "", psn[sizeof dock.psn] = "";
    int stereo = dock.stereo, rssi = dock.rssi;

    if (dock_file("rds", path, sizeof path)) return;
    f = fopen(path, "r");
    if (!f) return;
    dock.n_stations = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned khz, level;
        if (sscanf(line, "station %u %u", &khz, &level) == 2) {
            if (dock.n_stations < RDS_STATIONS_MAX) {
                dock.stations[dock.n_stations].khz = khz;
                dock.stations[dock.n_stations].rssi = level > 255 ? 255 : level;
                dock.n_stations++;
            }
        } else if (sscanf(line, "rt %95[^\n]", text) == 1) {
            snprintf(rt, sizeof rt, "%.64s", text);
            seen_rt = 1;
        } else if (sscanf(line, "psn %95[^\n]", text) == 1) {
            snprintf(psn, sizeof psn, "%.8s", text);
            seen_psn = 1;
        } else if (sscanf(line, "stereo %d", &stereo) != 1 &&
                   sscanf(line, "rssi %d", &rssi) != 1) {
            /* an unknown line: the daemon may grow the file */
        }
    }
    fclose(f);
    if (stereo < 0) stereo = 0;
    if (stereo > 1) stereo = 1;
    if (rssi < 0) rssi = 0;
    if (rssi > 255) rssi = 255;
    /* A field the daemon did not write keeps its previous value. A change
     * the guest has not heard about yet becomes a status bit. */
    if (seen_rt && strcmp(rt, dock.rt)) {
        snprintf(dock.rt, sizeof dock.rt, "%s", rt);
        dock.status |= STATUS_RDS_READY;
        dock.rds_pending |= RDS_RT;
    }
    if (seen_psn && strcmp(psn, dock.psn)) {
        snprintf(dock.psn, sizeof dock.psn, "%s", psn);
        dock.status |= STATUS_RDS_READY;
        dock.rds_pending |= RDS_PSN;
    }
    if (stereo != dock.stereo) {
        dock.stereo = stereo;
        dock.status |= STATUS_STEREO;
    }
    if (rssi != dock.rssi) {
        dock.rssi = rssi;
        dock.status |= STATUS_RSSI;
    }
}

/* ---------- the accessory protocol's framing ---------- */

static void dock_send(uint8_t lingo, uint8_t cmd, const uint8_t *data, unsigned n) {
    uint8_t out[6 + 253];
    unsigned len = 2 + n, sum;

    if (n > 253) return;
    out[0] = 0xFF;
    out[1] = 0x55;
    out[2] = (uint8_t)len;
    out[3] = lingo;
    out[4] = cmd;
    if (n) memcpy(out + 5, data, n);
    sum = len + lingo + cmd;
    for (unsigned i = 0; i < n; i++) sum += data[i];
    out[5 + n] = (uint8_t)((256u - (sum & 0xFFu)) & 0xFFu);
    /* The guest is not reading: drop whole packets, never half of one. */
    if (dock.tx_n + 6 + n > DOCK_TX_MAX) return;
    memcpy(dock.tx + dock.tx_n, out, 6 + n);
    dock.tx_n += 6 + n;
}

static void dock_ack(uint8_t status, uint8_t orig_cmd) {
    uint8_t d[2] = { status, orig_cmd };
    dock_send(LINGO_GENERAL, GC_ACK, d, 2);
    if (dock_trace())
        fprintf(stderr, "dock: ACK cmd=%02x status=%02x\n", orig_cmd, status);
}

static void dock_dispatch(uint8_t lingo, uint8_t cmd, const uint8_t *d, unsigned n);
static int car;                        /* a car's head unit (dock_profile) */
static void dock_car_queries(void);

/* One byte from the guest: assemble a packet, then answer it. A packet
 * whose checksum does not add up is dropped silently, as a real accessory
 * drops a corrupted command; the search for the next sync pair starts at
 * the byte after the bad sync, so a stray 0xFF cannot swallow a frame. */
void dock_guest_byte(uint8_t c) {
    if (dock_link_published() || dock_usb_host_owns()) {
        dock_withdraw(dock_usb_host_owns());
        return;                             /* a data host owns the port */
    }
    /* If the jack or FM state became presented between 250 ms poll intervals,
     * sync immediately so the guest's first iAP byte is never dropped. */
    if (!dock.presented && dock_presented()) {
        dock.read_once = 0;
        dock_poll();
        if (!dock.presented && dock_presented()) {
            dock_role_poll();
            dock_poll();
        }
    }
    if (!dock.presented) return;             /* a detached accessory is not listening */
    if (pkt_n == 0) {
        if (c == 0xFF) pkt[pkt_n++] = c;
        return;
    }
    if (pkt_n == 1) {
        if (c == 0x55) pkt[pkt_n++] = c;
        else if (c != 0xFF) pkt_n = 0;
        return;
    }
    if (pkt_n == 2) {
        /* An impossible length byte is a broken sync, not a frame: drop the
         * pair so the frame behind it is not swallowed. */
        if (c < 2 || c > 253) {
            pkt_n = 0;
            return;
        }
        pkt[pkt_n++] = c;                 /* the length byte */
        pkt_len = (unsigned)c + 4;         /* length + lingo + command + checksum */
        return;
    }
    pkt[pkt_n++] = c;
    if (pkt_n < pkt_len) return;
    pkt_n = 0;
    if (pkt_len >= 4) {
        unsigned sum = 0;
        for (unsigned i = 2; i < pkt_len; i++) sum += pkt[i];
        if ((sum & 0xFFu) != 0) {
            fprintf(stderr, "dock: a packet's checksum does not add up, dropped\n");
            return;
        }
        if (dock_trace())
            fprintf(stderr, "dock: guest lingo=%02x cmd=%02x n=%u\n",
                    pkt[3], pkt[4], pkt_len - 6);
        dock_dispatch(pkt[3], pkt[4], pkt + 5, pkt_len - 6);   /* params: len - 2 */
    }
}

/* ---------- identification ---------- */

static void dock_send_start_idps(void) {
    uint8_t d[2];
    d[0] = (uint8_t)(dock.trans >> 8);
    d[1] = (uint8_t)dock.trans;
    dock_send(LINGO_GENERAL, GC_START_IDPS, d, 2);
    dock.phase = 1;
    dock.step_ms = dock_ms();
}

static void dock_send_lingoes(void) {
    uint8_t d[12];

    /* A retry must not be queued behind bytes of the failed sequence. */
    dock.tx_n = 0;
    dock.tx_next = 0;
    /* A car declares the advanced remote lingo; the radio remote declares
     * the tuner one. A car that does not see its lingo in the mask never
     * asks the device anything. */
    uint32_t mask = car
        ? ((1u << LINGO_GENERAL) | (1u << LINGO_ADVANCED_REMOTE))
        : 0x0000008Du;      /* General, Simple Remote, Display Remote, RF Tuner */

    /* The identification's payload has no transaction ID: the four mask bytes
     * come first, then the options and the device ID (Table 2-14). The device
     * tests the mask's last byte for the mode bits (Simple 0x04, extended
     * 0x10), so a prefix here shifts the mask and the device reads no lingos
     * at all — it then answers nothing and a car stays on "not connected". */
    d[0] = (uint8_t)(mask >> 24);
    d[1] = (uint8_t)(mask >> 16);
    d[2] = (uint8_t)(mask >> 8);
    d[3] = (uint8_t)mask;
    /* The radio remote identifies exactly as the Apple Radio Remote does:
     * General + Simple Remote + Display Remote + RF Tuner (0x8D), options
     * 0x0E (authenticate immediately, high power) and device ID 3. The
     * identity matters: an iPod that knows this remote has a path for it,
     * while an unknown unauthenticated RF Tuner is refused before it is
     * asked to tune. A car is a third-party accessory and stays the generic
     * unauthenticated identity (device ID 0, no auth option). */
    d[4] = 0x00;
    d[5] = 0x00;
    d[6] = 0x00;
    d[7] = car ? 0x00 : 0x0E;
    d[8] = 0x00;
    d[9] = 0x00;
    d[10] = 0x00;
    d[11] = car ? 0x00 : 0x03;
    dock_send(LINGO_GENERAL, GC_IDENTIFY_DEVICE_LINGOES, d, 12);
    if (dock_trace())
        fprintf(stderr, "dock: identify mask=%08x options=%08x id=%u\n",
                mask, car ? 0u : 0x0Eu, car ? 0u : 3u);
    dock.phase = 2;
    dock.step_ms = dock_ms();
}

/* Send IdentifyDeviceLingoes on its own, without the IDPS wrapper, and keep
 * sending it until the guest answers a command. Firmware that refuses IDPS
 * (or an older remote-compatible stack) accepts this legacy form. */
static void dock_send_legacy_lingoes(void) {
    dock.legacy = 1;
    if (dock_trace())
        fprintf(stderr, "dock: identification without IDPS (legacy Identify)\n");
    pkt_n = 0;
    pkt_len = 0;
    dock_send_lingoes();
}

static void dock_send_end_idps(void) {
    if (dock.legacy) {
        dock.phase = 3;
        dock.step_ms = dock_ms();
        return;
    }
    uint8_t d[3];
    d[0] = (uint8_t)(dock.trans >> 8);
    d[1] = (uint8_t)dock.trans;
    d[2] = 0;                              /* success */
    dock_send(LINGO_GENERAL, GC_END_IDPS, d, 3);
    dock.phase = 3;
    if (car) dock_car_queries();           /* a head unit asks who the device is */
}

/* ---------- the car's profile ---------- */

/* 1 when this accessory is a car's head unit (or a dock) rather than the
 * radio remote: PODIUM_ACCESSORY=car, or "car" on the first line of the
 * accessory directory's profile file. The remote stays the default, so a
 * package without a profile keeps its current behaviour. */
static char car_device[48];            /* the device's name, for the log */
static char car_model[16];             /* its model number */

static int dock_profile(void) {
    const char *env = getenv("PODIUM_ACCESSORY");
    char path[128] = "", line[32];
    FILE *f;

    if (env) {
        if (!strcasecmp(env, "car")) return 1;
        if (!strcasecmp(env, "remote")) return 0;
        fprintf(stderr, "dock: PODIUM_ACCESSORY=%s is neither car nor remote; the "
                        "radio remote is used\n", env);
    }
    if (dock_file("profile", path, sizeof path)) return 0;
    f = fopen(path, "r");
    if (!f) return 0;
    if (!fgets(line, sizeof line, f)) { fclose(f); return 0; }
    fclose(f);
    line[strcspn(line, "\r\n")] = 0;
    return strcasecmp(line, "car") == 0;
}

/* What a car does after the identification. First the mode request: the
 * device switches to the advanced remote (AiR) mode only on this command, and
 * a car that skips it gets no playing-track data (its head unit shows
 * "iPod not connected" even though the device answered everything else).
 * Then it asks who the device is: current mode, name, software version,
 * model, the General protocol version and the options. The mode request's
 * argument and the version request's lingo are the first payload byte, where
 * the device reads them. The answers are logged as they arrive
 * (dock_general); without a head unit to try, this is the honest limit of
 * the profile. */
static void dock_car_queries(void) {
    dock_send(LINGO_GENERAL, CAR_REQUEST_MODE, (uint8_t[]){ CAR_MODE_AIR }, 1);
    dock_send(LINGO_GENERAL, CAR_GET_CURRENT_MODE, NULL, 0);
    dock_send(LINGO_GENERAL, CAR_GET_DEVICE_NAME, NULL, 0);
    dock_send(LINGO_GENERAL, CAR_GET_SOFTWARE_VERSION, NULL, 0);
    dock_send(LINGO_GENERAL, CAR_GET_MODEL_NUMBER, NULL, 0);
    dock_send(LINGO_GENERAL, GC_REQUEST_LINGO_VERSION, (uint8_t[]){ LINGO_GENERAL }, 1);
    dock_send(LINGO_GENERAL, CAR_GET_IPOD_OPTIONS, NULL, 0);
}

/* Copy the printable string out of an answer, skipping the format's leading
 * bytes (the model reply's 00 17 00 0A) and stopping at a NUL or any other
 * non-printable. A bare string (the name reply) is copied as it is. */
static void copy_printable(char *dst, size_t cap, const uint8_t *d, unsigned n) {
    unsigned i = 0, j = 0;

    /* Only a payload that starts with a NUL is taken as having a binary header
     * (the model reply's 00 17 00 0A). A name is copied as it is, so one that
     * begins with a space keeps it. */
    if (n && d[0] == 0)
        while (i < n && (d[i] < 0x20 || d[i] == 0x7f)) i++;
    while (i < n && d[i] >= 0x20 && d[i] != 0x7f && j + 1 < cap) dst[j++] = (char)d[i++];
    dst[j] = 0;
}

/* The device's name and model a head unit showed, for the log and a test. */
const char *dock_device_name(void) { return car_device; }
const char *dock_device_model(void) { return car_model; }
int dock_is_car(void) { return car; }

static void dock_identify(void) {
    car = dock_profile();
    if (car) {
        dock.trans = (dock.trans + 1) & 0xFFFF;
        dock_send_start_idps();
        return;
    }
    /* The real Apple Radio Remote sends IdentifyDeviceLingoes with no IDPS
     * wrapper (its captured identification is FF 55 0E 00 13 0000008D
     * 0000000E 00000003). Sending StartIDPS and then Identify leaves an
     * IDPS-capable firmware inside an IDPS session it never receives FID
     * tokens for, so the radio remote follows the real remote instead. */
    dock_send_legacy_lingoes();
}

/* The identification's timed steps: the accessory does not wait forever for
 * an iPod that ignores a step (older firmware knows no IDPS at all). */
static void dock_idps_steps(unsigned long long now) {
    if (now < dock.step_ms) return;
    if (dock.phase == 1 && now - dock.step_ms >= DOCK_STEP_MS) {
        dock_send_lingoes();
    } else if (dock.phase == 2 && now - dock.step_ms >= DOCK_STEP_MS) {
        if (dock.legacy) {
            if (!dock.identified && now - dock.step_ms >= DOCK_RETRY_MS) {
                if (dock_trace())
                    fprintf(stderr, "dock: no guest answer to legacy Identify; retrying\n");
                pkt_n = 0;
                pkt_len = 0;
                dock_send_lingoes();
            }
        } else {
            dock_send_end_idps();
        }
    } else if (dock.phase == 3 && !dock.identified &&
               now - dock.step_ms >= DOCK_RETRY_MS) {
        /* The guest never accepted the IDPS sequence (it was still booting,
         * or its parser only takes the legacy Identify). Drop stale bytes,
         * then send IdentifyDeviceLingoes alone and retry that until the
         * guest answers. Audio and tuner state stay untouched. */
        if (dock_trace())
            fprintf(stderr, "dock: IDPS not accepted; trying legacy Identify\n");
        dock_send_legacy_lingoes();
    }
}

/* ---------- RF tuner lingo ---------- */

static void dock_send_freq(void) {
    uint8_t d[5];
    d[0] = (uint8_t)(dock.khz >> 24);
    d[1] = (uint8_t)(dock.khz >> 16);
    d[2] = (uint8_t)(dock.khz >> 8);
    d[3] = (uint8_t)dock.khz;
    d[4] = (uint8_t)dock.rssi;
    dock_send(LINGO_RF_TUNER, RC_RET_TUNER_FREQ, d, 5);
}

static void dock_send_mode(void) {
    uint8_t d[1] = { (uint8_t)dock.mode };
    dock_send(LINGO_RF_TUNER, RC_RET_TUNER_MODE, d, 1);
}

/* The seek walks the stations the platform's radio daemon found, by 100 kHz
 * steps from the given frequency, and lands on the first one whose level
 * reaches the threshold; with none in that direction it wraps once to the
 * band's other edge, and with none at all it stays where it was. */
static int dock_seek_step(int direction, unsigned from, unsigned threshold,
                          unsigned *found) {
    unsigned khz = from;

    for (int pass = 0; pass < 2; pass++) {
        if (pass) khz = direction > 0 ? FM_LO_KHZ : FM_HI_KHZ;
        for (;;) {
            if (khz < FM_LO_KHZ || khz > FM_HI_KHZ) break;
            for (int s = 0; s < dock.n_stations; s++) {
                if (dock.stations[s].khz == khz &&
                    dock.stations[s].rssi >= threshold) {
                    *found = khz;
                    dock.rssi = (int)dock.stations[s].rssi;
                    return 1;
                }
            }
            if (direction > 0) {
                if (khz >= FM_HI_KHZ) break;
                khz += FM_STEP_KHZ;
            } else {
                if (khz <= FM_LO_KHZ) break;
                khz -= FM_STEP_KHZ;
            }
        }
    }
    return 0;
}

static void dock_seek(uint8_t op) {
    int direction, threshold;
    unsigned from, found;

    if (!dock.power) {                     /* the tuner must be on to seek */
        dock_ack(ACK_FAILED, RC_TUNER_SEEK_START);
        return;
    }
    if (op == SEEK_CANCEL) {
        dock_ack(ACK_OK, RC_TUNER_SEEK_START);
        return;
    }
    /* Table 3-123: the analog seeks are 0x01-0x08, the pairs 0x05-0x08
     * use the seek's RSSI threshold, and the HD seeks 0x09-0x10 do not
     * exist on a tuner without HD radio. */
    switch (op) {
    case 0x01: direction = +1; from = FM_LO_KHZ; threshold = 0; break;   /* up from the beginning */
    case 0x02: direction = -1; from = FM_HI_KHZ; threshold = 0; break;   /* down from the end */
    case 0x03: direction = +1; from = dock.khz + FM_STEP_KHZ; threshold = 0; break;
    case 0x04: direction = -1; from = dock.khz > FM_STEP_KHZ ? dock.khz - FM_STEP_KHZ : FM_LO_KHZ; threshold = 0; break;
    case 0x05: direction = +1; from = FM_LO_KHZ; threshold = 1; break;
    case 0x06: direction = -1; from = FM_HI_KHZ; threshold = 1; break;
    case 0x07: direction = +1; from = dock.khz + FM_STEP_KHZ; threshold = 1; break;
    case 0x08: direction = -1; from = dock.khz > FM_STEP_KHZ ? dock.khz - FM_STEP_KHZ : FM_LO_KHZ; threshold = 1; break;
    default: dock_ack(ACK_BAD_PARAM, RC_TUNER_SEEK_START); return;      /* 0x09-0x10: HD */
    }
    if (from < FM_LO_KHZ) from = FM_LO_KHZ;
    if (from > FM_HI_KHZ) from = FM_HI_KHZ;
    /* A seek with the threshold stops on a station at or above it; without
     * the threshold (0x01-0x04) any station is a valid signal. */
#if defined(IR_DEVICE_Y1_NUGGET) && IR_DEVICE_Y1_NUGGET
    {
        char out[256];
        (void)from;
        (void)threshold;
        if (dock_ctl_run("fm-seek", direction > 0 ? "up" : "down", out, sizeof out) == 0) {
            char *p = strstr(out, "khz\t");
            if (p) {
                unsigned k = (unsigned)strtoul(p + 4, NULL, 10);
                if (k >= FM_LO_KHZ && k <= FM_HI_KHZ) {
                    dock.khz = k;
                    dock.rssi = 0x80;
                    hw_written_khz = k;
                    dock_write_fm();
                }
            }
        }
    }
    dock_ack_ok_then_seek_done();
    return;
#endif
    if (dock_seek_step(direction, from, threshold ? dock.seek_rssi : 1, &found)) {
        dock.khz = found;
        dock_write_fm();                    /* the platform's tuner follows */
    }
    dock_ack_ok_then_seek_done();
}


/* An immediate seek still reports its own operation: the ACK for
 * TunerSeekStart, then TunerSeekDone with the new frequency and level. */
static void dock_ack_ok_then_seek_done(void) {
    uint8_t d[5];
    dock_ack(ACK_OK, RC_TUNER_SEEK_START);
    d[0] = (uint8_t)(dock.khz >> 24);
    d[1] = (uint8_t)(dock.khz >> 16);
    d[2] = (uint8_t)(dock.khz >> 8);
    d[3] = (uint8_t)dock.khz;
    d[4] = (uint8_t)dock.rssi;
    dock_send(LINGO_RF_TUNER, RC_TUNER_SEEK_DONE, d, 5);
}

/* The RF tuner lingo's commands. Every one needs authentication in the
 * protocol; this accessory uses the unauthenticated option, so the device's
 * policy decides whether they arrive at all. */
static void dock_tuner(uint8_t cmd, const uint8_t *d, unsigned n) {
    dock_sync_hw_fm();
    if (!dock.identified) {
        dock.identified = 1;
        if (dock.phase == 2) dock.phase = 3;
    }
    switch (cmd) {
    case RC_GET_TUNER_CAPS: {
        unsigned caps = CAP_FM_BAND | CAP_POWER | CAP_NOTIFY | CAP_RES_100K |
                        CAP_SEEK | CAP_SEEK_RSSI | CAP_RDS | CAP_RSSI | CAP_STEREO;
        /* Table 3-99's payload is six bytes: the capability word, then the
         * two reserved bytes a real tuner sends as 0x01 and 0x00. */
        uint8_t out[6] = { (uint8_t)(caps >> 24), (uint8_t)(caps >> 16),
                           (uint8_t)(caps >> 8), (uint8_t)caps, 0x01, 0x00 };
        dock_send(LINGO_RF_TUNER, RC_RET_TUNER_CAPS, out, 6);
        break;
    }
    case RC_GET_TUNER_CTRL:
        dock_send(LINGO_RF_TUNER, RC_RET_TUNER_CTRL,
                  (uint8_t[]){ (uint8_t)((dock.power ? CTRL_POWER : 0) |
                                         (dock.ctrl_notify ? CTRL_NOTIFY : 0)) }, 1);
        break;
    case RC_SET_TUNER_CTRL: {
        if (n < 1) { dock_ack(ACK_BAD_PARAM, cmd); break; }
        /* Raw RDS mode is not declared in RetTunerCaps, so it cannot be
         * switched on; the protocol requires a bad-parameter ACK for a
         * control bit the tuner does not support. */
        if (d[0] & CTRL_RDS_RAW) {
            dock_ack(ACK_BAD_PARAM, cmd);
            break;
        }
        dock.power = (d[0] & CTRL_POWER) != 0;
        dock.ctrl_notify = (d[0] & CTRL_NOTIFY) != 0;
        dock_write_fm();
        dock_ack(ACK_OK, cmd);
        break;
    }
    case RC_GET_TUNER_BAND:
        dock_send(LINGO_RF_TUNER, RC_RET_TUNER_BAND, (uint8_t[]){ (uint8_t)dock.band }, 1);
        break;
    case RC_SET_TUNER_BAND:
        if (!dock.power) { dock_ack(ACK_FAILED, cmd); break; }
        if (n < 1 || (d[0] != BAND_FM_EU_US && d[0] != BAND_FM_JAPAN &&
                      d[0] != BAND_FM_WIDE)) {
            dock_ack(ACK_BAD_PARAM, cmd);
            break;
        }
        dock.band = d[0];
        dock_ack(ACK_OK, cmd);
        break;
    case RC_GET_TUNER_FREQ:
        dock_send_freq();
        break;
    case RC_SET_TUNER_FREQ:
        if (!dock.power) { dock_ack(ACK_FAILED, cmd); break; }
        if (n < 4) { dock_ack(ACK_BAD_PARAM, cmd); break; }
        {
            unsigned khz = ((unsigned)d[0] << 24) | ((unsigned)d[1] << 16) |
                            ((unsigned)d[2] << 8) | d[3];
            if (khz < FM_LO_KHZ || khz > FM_HI_KHZ) { dock_ack(ACK_BAD_PARAM, cmd); break; }
            dock.khz = khz;
            dock.rssi = 0x80;                /* not measured yet */
            /* The platform's radio daemon writes the text of the channel it
             * tunes; the old text stays until it does. */
            dock_write_fm();
            dock_ack(ACK_OK, cmd);
        }
        break;
    case RC_GET_TUNER_MODE:
        dock_send_mode();
        break;
    case RC_SET_TUNER_MODE:
        if (!dock.power) { dock_ack(ACK_FAILED, cmd); break; }
        if (n < 1) { dock_ack(ACK_BAD_PARAM, cmd); break; }
        /* The mode is the firmware's word: every bit it set is kept, so
         * GetTunerMode answers with exactly what was last set (a fresh
         * accessory starts in 100 kHz stereo). */
        dock.mode = d[0];
        dock_ack(ACK_OK, cmd);
        break;
    case RC_GET_SEEK_RSSI:
        dock_send(LINGO_RF_TUNER, RC_RET_SEEK_RSSI,
                  (uint8_t[]){ (uint8_t)dock.seek_rssi }, 1);
        break;
    case RC_SET_SEEK_RSSI:
        if (n < 1) { dock_ack(ACK_BAD_PARAM, cmd); break; }
        dock.seek_rssi = d[0];
        dock_ack(ACK_OK, cmd);
        break;
    case RC_TUNER_SEEK_START:
        if (n < 1) { dock_ack(ACK_BAD_PARAM, cmd); break; }
        dock_seek(d[0]);
        break;
    case RC_GET_TUNER_STATUS: {
        uint8_t out = (uint8_t)dock.status;
        dock.status = 0;                   /* the protocol clears it once reported */
        dock_send(LINGO_RF_TUNER, RC_RET_TUNER_STATUS, &out, 1);
        break;
    }
    case RC_GET_STATUS_NOTIFY_MASK:
        dock_send(LINGO_RF_TUNER, RC_RET_STATUS_NOTIFY_MASK,
                  (uint8_t[]){ (uint8_t)dock.mask_status }, 1);
        break;
    case RC_SET_STATUS_NOTIFY_MASK:
        if (n >= 1) dock.mask_status = d[0];
        dock_ack(ACK_OK, cmd);
        break;
    case RC_GET_RDS_READY_STATUS: {
        uint32_t bits = 0;
        if (dock.rt[0]) bits |= RDS_RT;
        if (dock.psn[0]) bits |= RDS_PSN;
        dock_send(LINGO_RF_TUNER, RC_RET_RDS_READY_STATUS,
                  (uint8_t[]){ (uint8_t)(bits >> 24), (uint8_t)(bits >> 16),
                               (uint8_t)(bits >> 8), (uint8_t)bits }, 4);
        break;
    }
    case RC_GET_RDS_DATA: {
        /* Table 3-142/3-143: the data type, then a character set ID and
         * the text (RadioText up to 64 bytes, or a Program Service Name). */
        uint8_t out[2 + 64];
        uint8_t type = n >= 1 ? d[0] : 0;
        unsigned text_n;

        if (type == RDS_TYPE_RT && dock.rt[0]) {
            text_n = (unsigned)strlen(dock.rt);
            if (text_n > 64) text_n = 64;
            out[0] = type;
            out[1] = RDS_CHARSET_LATIN;
            memcpy(out + 2, dock.rt, text_n);
            dock_send(LINGO_RF_TUNER, RC_RET_RDS_DATA, out, 2 + text_n);
        } else if (type == RDS_TYPE_PSN && dock.psn[0]) {
            text_n = (unsigned)strlen(dock.psn);
            if (text_n > 8) text_n = 8;
            out[0] = type;
            out[1] = RDS_CHARSET_LATIN;
            memcpy(out + 2, dock.psn, text_n);
            dock_send(LINGO_RF_TUNER, RC_RET_RDS_DATA, out, 2 + text_n);
        } else {
            /* The protocol: a type that is not ready, or that this accessory
             * does not carry, is a command failure, not a bad parameter. */
            dock_ack(ACK_FAILED, cmd);
        }
        break;
    }
    case RC_GET_RDS_NOTIFY_MASK:
        dock_send(LINGO_RF_TUNER, RC_RET_RDS_NOTIFY_MASK,
                  (uint8_t[]){ (uint8_t)(dock.mask_rds >> 24), (uint8_t)(dock.mask_rds >> 16),
                               (uint8_t)(dock.mask_rds >> 8), (uint8_t)dock.mask_rds }, 4);
        break;
    case RC_SET_RDS_NOTIFY_MASK: {
        uint32_t mask = dock.mask_rds;
        if (n >= 4)
            mask = ((uint32_t)d[0] << 24) | ((uint32_t)d[1] << 16) |
                   ((uint32_t)d[2] << 8) | d[3];
        dock.mask_rds = mask;
        dock_ack(ACK_OK, cmd);
        break;
    }
    default:
        dock_ack(ACK_BAD_PARAM, cmd);
        break;
    }
}

/* ---------- the general lingo ---------- */

/* 1 when the lingo is one this accessory declared in its identification
 * mask: General always, plus the remote lingoes for the radio remote or the
 * advanced remote lingo for a car. The iPod asks for the minimum protocol
 * version of every lingo in the mask (GetAccessoryInfo type 0x03), so every
 * declared lingo must answer. */
static int dock_lingo_ok(uint8_t lingo) {
    if (lingo == LINGO_GENERAL) return 1;
    if (car) return lingo == LINGO_ADVANCED_REMOTE;
    return lingo == LINGO_SIMPLE_REMOTE || lingo == LINGO_DISPLAY_REMOTE ||
           lingo == LINGO_RF_TUNER;
}

/* RetAccessoryInfo (0x28): the identity an iPod asks for after a non-IDPS
 * identification, by the info type in GetAccessoryInfo (0x27). The payload
 * starts with the echoed info type. The capabilities answer is the bit mask
 * of the types this accessory supports, so the iPod asks no others. */
static void dock_send_accessory_info(const uint8_t *d, unsigned n) {
    uint8_t out[80];
    unsigned type = n >= 1 ? d[0] : 0;
    const char *text = NULL;
    unsigned len = 0;

    out[0] = (uint8_t)type;
    switch (type) {
    case ACI_CAPS:
        out[1] = (uint8_t)(DOCK_INFO_CAPS >> 24);
        out[2] = (uint8_t)(DOCK_INFO_CAPS >> 16);
        out[3] = (uint8_t)(DOCK_INFO_CAPS >> 8);
        out[4] = (uint8_t)DOCK_INFO_CAPS;
        len = 5;
        break;
    case ACI_NAME:
        text = "iPod Radio Remote";
        break;
    case ACI_MANUFACTURER:
        text = "Apple Inc.";
        break;
    case ACI_MODEL:
        text = "A1187";
        break;
    case ACI_LINGO_VERSION: {
        unsigned lingo = n >= 2 ? d[1] : LINGO_GENERAL;
        if (!dock_lingo_ok((uint8_t)lingo)) {
            dock_ack(ACK_BAD_PARAM, GC_GET_ACCESSORY_INFO);
            return;
        }
        out[1] = (uint8_t)lingo;
        out[2] = 1;                     /* version 1.0 of each lingo */
        out[3] = 0;
        len = 4;
        break;
    }
    case ACI_FIRMWARE:
    case ACI_HARDWARE:
        out[1] = 1;
        out[2] = 0;
        out[3] = 0;
        len = 4;
        break;
    case ACI_MAX_PAYLOAD:
        out[1] = (uint8_t)(DOCK_MAX_PAYLOAD >> 8);
        out[2] = (uint8_t)DOCK_MAX_PAYLOAD;
        len = 3;
        break;
    default:
        dock_ack(ACK_BAD_PARAM, GC_GET_ACCESSORY_INFO);
        return;
    }
    if (text) {
        len = (unsigned)strlen(text);
        if (len > sizeof out - 2) len = (unsigned)sizeof out - 2;
        memcpy(out + 1, text, len);
        out[1 + len] = 0;               /* the info strings end with a NUL */
        len += 2;
    }
    dock_send(LINGO_GENERAL, GC_RET_ACCESSORY_INFO, out, len);
}

static void dock_general(uint8_t cmd, const uint8_t *d, unsigned n) {
    if (!car && cmd != GC_ACK && dock.phase == 2)
        dock.identified = 1;              /* a real command proves it parsed */
    switch (cmd) {
    case GC_ACK:
        if (n < 2) break;
        if (!car && d[0] != ACK_OK &&
            (d[1] == GC_START_IDPS || d[1] == GC_IDENTIFY_DEVICE_LINGOES ||
             d[1] == GC_END_IDPS)) {
            /* The guest refused the step: stay on the plain Identify and
             * retry it after the retry interval, never at once, so a guest
             * that keeps refusing cannot be ping-ponged a packet per ACK. */
            dock.legacy = 1;
            dock.phase = 2;
            dock.step_ms = dock_ms();
            pkt_n = 0;
            pkt_len = 0;
            break;
        }
        if (dock.phase == 1 && d[1] == GC_START_IDPS) {
            dock_send_lingoes();            /* an ACK advances either step */
        } else if (d[1] == GC_IDENTIFY_DEVICE_LINGOES) {
            if (d[0] != ACK_OK) break;
            dock.identified = 1;
            if (dock.legacy || car) {
                if (car) dock_send_end_idps();
                else { dock.phase = 3; dock.step_ms = dock_ms(); }
            } else if (dock.phase == 2) {
                dock_send_end_idps();
            }
        }
        break;
    case CAR_RET_DEVICE_NAME:
    case CAR_RET_SOFTWARE_VERSION:
    case CAR_RET_MODEL_NUMBER:
    case CAR_RET_IPOD_OPTIONS:
    case CAR_RET_CURRENT_MODE:
    case CAR_RET_PROTOCOL_VERSION:
        /* The device's answers to a car's questions: the head unit shows the
         * name, the version and the model, so they are logged (and kept for
         * a test), not answered. An answer needs no ACK; answering one here
         * would look to the device like a command it never sent. */
        if (cmd == CAR_RET_DEVICE_NAME) {
            copy_printable(car_device, sizeof car_device, d, n);
            fprintf(stderr, "dock: the device is \"%s\"\n", car_device);
        } else if (cmd == CAR_RET_MODEL_NUMBER) {
            /* The model reply carries a four-byte format header before the
             * model string (a real device answers 00 17 00 0A "MB754" 00). */
            copy_printable(car_model, sizeof car_model, d, n);
            fprintf(stderr, "dock: the device's model is \"%s\"\n", car_model);
        } else {
            fprintf(stderr, "dock: the device's answer 0x%02x (%u bytes)\n", cmd, n);
        }
        break;
    case GC_REQUEST_LINGO_VERSION: {
        uint8_t out[3];
        if (n < 1) { dock_ack(ACK_BAD_PARAM, cmd); break; }
        if (!dock_lingo_ok(d[0])) {
            dock_ack(ACK_BAD_PARAM, cmd);
            break;
        }
        out[0] = d[0];
        out[1] = 1;                         /* version 1.0 of each lingo */
        out[2] = 0;
        dock_send(LINGO_GENERAL, GC_RETURN_LINGO_VERSION, out, 3);
        break;
    }
    case GC_GET_DEV_AUTH_INFO:
        dock_send(LINGO_GENERAL, GC_RET_DEV_AUTH_INFO,
                  (uint8_t[]){ 0x01, 0x00 }, 2);
        break;
    case GC_ACK_DEV_AUTH_INFO:
        if (dock_trace())
            fprintf(stderr, "dock: auth info ack status=%02x\n",
                    n >= 1 ? d[0] : 0xffu);
        break;
    case GC_GET_DEV_AUTH_SIG: {
        /* The request is the challenge followed by the retry counter. The
         * signature the iPod expects is as long as the challenge it chose
         * (16 bytes for Authentication 1.0, 20 for 2.0): a longer signature
         * fails OSOS 2.0.5's length check before its verifier runs, leaving
         * the accessory unauthenticated and the RF Tuner lingo refused. */
        uint8_t sig[20];
        unsigned len = n > 1 ? n - 1 : 16;
        if (len > sizeof sig) len = (unsigned)sizeof sig;
        memset(sig, 0, sizeof sig);
        dock_send(LINGO_GENERAL, GC_RET_DEV_AUTH_SIG, sig, len);
        break;
    }
    case GC_ACK_DEV_AUTH_STAT:
        if (dock_trace())
            fprintf(stderr, "dock: auth status=%02x\n",
                    n >= 1 ? d[0] : 0xffu);
        break;
    case GC_GET_ACCESSORY_INFO:
        dock_send_accessory_info(d, n);
        break;
    default:
        dock_ack(ACK_BAD_PARAM, cmd);
        break;
    }
}

static void dock_dispatch(uint8_t lingo, uint8_t cmd, const uint8_t *d, unsigned n) {
    if (lingo == LINGO_GENERAL && cmd >= 0x14 && cmd <= 0x1F && dock_trace())
        fprintf(stderr, "dock: authentication command %02x (%u bytes)\n", cmd, n);
    if (lingo == LINGO_GENERAL) dock_general(cmd, d, n);
    else if (lingo == LINGO_RF_TUNER) dock_tuner(cmd, d, n);
    else if (lingo == LINGO_ADVANCED_REMOTE && car)
        /* A car's device sends its playing track and its play state here:
         * the head unit's display data. It is logged, not answered (a
         * notification needs no ACK), so a test can see it arrive. */
        fprintf(stderr, "dock: the device's advanced remote packet 0x%04x (%u bytes)\n",
                (unsigned)cmd, n);
    /* another lingo is another accessory's business, not this one's */
}

/* ---------- the guest's side ---------- */

int dock_guest_read(uint8_t *c) {
    if (!dock.presented || dock_link_published()) return 0;
    if (!dock.tx_n) return 0;
    *c = dock.tx[dock.tx_next++];
    if (dock.tx_next == dock.tx_n) {
        dock.tx_next = 0;
        dock.tx_n = 0;
    }
    return 1;
}

int dock_guest_available(void) {
    return dock.presented && !dock_link_published() && dock.tx_n > 0;
}

unsigned dock_guest_pending(void) {
    if (!dock.presented || dock_link_published() || dock.tx_next >= dock.tx_n)
        return 0;
    return dock.tx_n - dock.tx_next;
}

void dock_guest_configured(void) {
    /* A firmware that configures its port after the accessory declared its
     * lingos is a fresh identification: the driver's line-control write
     * happens once, at boot or after a resume.  The port's FIFO is reset by
     * the same initialization, which discards any bytes queued before it, so
     * restart whenever the link is not idle and not only after the last IDPS
     * step. */
    if (dock.presented && (dock.phase != 0 || dock.tx_n > dock.tx_next || pkt_n)) {
        if (dock_trace())
            fprintf(stderr, "dock: guest configured; restarting phase %u with %u queued bytes\n",
                    dock.phase, dock.tx_n - dock.tx_next);
        dock.phase = 0;
        dock.tx_n = 0;
        dock.tx_next = 0;
        pkt_n = 0;
        pkt_len = 0;
        dock.identified = 0;
        dock.legacy = 0;
    }
}

/* ---------- the poll ---------- */

static void dock_notify(void) {
    /* Nothing is sent before the guest has identified the accessory: an
     * unsolicited RF Tuner packet on an unidentified link is noise the
     * firmware did not ask for; the bits wait for GetTunerStatus. */
    if (!dock.identified) return;
    /* StatusChangeNotify (0x19) carries the status bits the mask allows, and
     * only while SetTunerCtrl enabled status change notification; with it
     * disabled the status stays pending for the guest's next GetTunerStatus.
     * RdsReadyNotify (0x21) replaces it for the RDS data the guest named in
     * its RDS mask (the protocol's rule for a nonzero RDS mask). */
    uint8_t status = dock.ctrl_notify ? (uint8_t)(dock.status & dock.mask_status) : 0;

    /* Only the data that changed since the guest last heard it is sent:
     * a notification on every poll would be a stream of the same text. */
    if ((dock.mask_rds & RDS_PSN) && (dock.rds_pending & RDS_PSN) && dock.psn[0]) {
        unsigned len = (unsigned)strlen(dock.psn);
        uint8_t out[2 + 8];
        if (len > 8) len = 8;
        out[0] = RDS_TYPE_PSN;
        out[1] = RDS_CHARSET_LATIN;
        memcpy(out + 2, dock.psn, len);
        dock_send(LINGO_RF_TUNER, RC_RDS_READY_NOTIFY, out, 2 + len);
        dock.rds_pending &= ~RDS_PSN;
        status &= ~STATUS_RDS_READY;
    }
    if ((dock.mask_rds & RDS_RT) && (dock.rds_pending & RDS_RT) && dock.rt[0]) {
        unsigned len = (unsigned)strlen(dock.rt);
        uint8_t out[2 + 64];
        if (len > 64) len = 64;
        out[0] = RDS_TYPE_RT;
        out[1] = RDS_CHARSET_LATIN;
        memcpy(out + 2, dock.rt, len);
        dock_send(LINGO_RF_TUNER, RC_RDS_READY_NOTIFY, out, 2 + len);
        dock.rds_pending &= ~RDS_RT;
        status &= ~STATUS_RDS_READY;
    }
    /* The status bit goes only when no type is still waiting for the guest. */
    if (!(dock.rds_pending & (RDS_RT | RDS_PSN))) dock.status &= ~STATUS_RDS_READY;
    dock.status &= ~(unsigned)status;
    if (status) dock_send(LINGO_RF_TUNER, RC_STATUS_CHANGE_NOTIFY, &status, 1);
}

/* Apply the role machine's decision to the guest-visible accessory.  The
 * role machine owns the ordering; this function starts a fresh identification
 * on attach and drops the whole link on withdraw. */
static void dock_sync_role(unsigned khz, int host_owned, int fresh_read) {
    int attached = cable_accessory_present();

    if (attached == dock.presented) return;
    if (attached) {
        dock.presented = 1;
        dock.phase = 0;
        pkt_n = 0;
        pkt_len = 0;
        dock.tx_n = 0;
        dock.tx_next = 0;
        dock.identified = 0;
        dock.legacy = 0;
        /* The tuner starts where the menu put it, not at 0 kHz. */
        if (fresh_read && khz) dock.khz = khz;
        dock_identify();
    } else {
        dock_withdraw(host_owned);
    }
}

void dock_poll(void) {
    static unsigned long long role_ms;
    unsigned long long now = dock_ms();
    int power, host_owned;
    unsigned khz;

    host_owned = dock_usb_host_owns();
    if (dock.read_once && now - dock.read_ms < DOCK_POLL_MS) {
        if (now - role_ms >= DOCK_ROLE_POLL_MS) {
            role_ms = now;
            dock_role_poll();
            dock_sync_role(0, host_owned, 0);
        }
        if (dock.presented && dock.phase == 0) dock_identify();
        dock_idps_steps(now);
        return;
    }
    role_ms = now;
    dock.read_ms = now;
    dock.read_once = 1;
    dock.fm_power = dock_read_fm(&power, &khz);
    dock_role_poll();
    dock_sync_role(khz, host_owned, 1);
    dock_sync_hw_fm();
    if (dock.presented && dock.phase == 0) dock_identify();
    dock_idps_steps(now);
    dock_read_rds();
    if (dock.presented) dock_notify();
}

void dock_reset(void) {
    memset(&dock, 0, sizeof dock);
    pkt_n = 0;
    pkt_len = 0;
    hw_written_power = -1;
    hw_written_khz = 0;
    dock.rssi = 0x80;                         /* the level is not measured yet */
    dock.band = BAND_FM_EU_US;
    dock.seek_rssi = SEEK_RSSI_DEFAULT;
    dock.mode = MODE_RES_100K;
    cable_reset();
}

static int dock_snap(FILE *f, void *p, size_t n, int save) {
    size_t done = save ? fwrite(p, 1, n, f) : fread(p, 1, n, f);
    return done == n ? 0 : -1;
}

int dock_snapshot(FILE *f, int save) {
    /* The accessory's phase and tuner state travel with the machine; the
     * platform's tuner and radio daemon live outside it, so a resumed guest
     * simply re-reads their files. */
    return dock_snap(f, &dock, sizeof dock, save);
}

void dock_status(char *buf, int len) {
    snprintf(buf, (size_t)len, "dock=%s phase=%d power=%d band=%u khz=%u rds=%d",
             dock.presented ? "fm-remote" : "none", dock.phase, dock.power,
             dock.band, dock.khz, dock.n_stations);
}
