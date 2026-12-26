/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* The PP502x I2C controller and the PCF50605 power management unit on its
 * bus, and the battery state the PMU's ADC reports to the guest.
 *
 * The controller takes a slave address, up to four data bytes and a length,
 * and does the transfer when the guest sets SEND in CTRL. STATUS bits 2:0
 * are a result code: 0 is success. Two devices are on the bus: the PMU at
 * 7-bit address 0x08 and the WM8758 codec at 0x1a. An address without a
 * device gets a NAK code (the retailOS also talks to 0x2a).
 *
 * The data bytes are byte registers 4 bytes apart (DATA(n)), and the PMU
 * driver writes them so. The codec driver of the retailOS writes one 32-bit
 * word to DATA(0) instead: its bytes are the data bytes 0-3, low byte first.
 * Before, the model took only the low byte, and the codec's volume level
 * (the second byte) was lost.
 *
 * The firmware cannot boot without the PMU: it starts an A/D conversion and
 * waits for the ready flag with no timeout.
 */
#include "acc.h"
#include "dev.h"
#include "host_clock.h"
#include "usb_bridge.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ---------- PCF50605 ---------- */

#define PMU_I2C_ADDR    0x08
#define PMU_NUM_REGS    0x40
/* Register 0x08 is OOCC1 (write-only operating control: bit 0 enters
 * standby / power-off). The retail firmware polls it for the charger/VBUS
 * status, and the datasheet's OOCS register (0x01) reads the same value,
 * so both see the live state.
 * Bit 2 is USB power present (active high); bit 3 would be the 30-pin
 * adapter/FireWire input, which this board does not have and the model
 * never sets. */
#define PMU_OOCS          0x08  /* read: on-off / charger status (bit 2 USB power present) */
#define PMU_OOCS_DATASHEET 0x01  /* the datasheet's OOCS address (read-only) */
#define PMU_OOCC1         0x08  /* write: output/operating control 1 */
#define PMU_OOCC1_GOSTDBY 0x01  /* bit 0: enter standby / cut system power */
#define PMU_RTCSC       0x0a    /* seconds, minutes, hours, weekday, day, month, year: BCD */
#define PMU_RTCMN       0x0b
#define PMU_RTCHR       0x0c
#define PMU_RTCWD       0x0d
#define PMU_RTCDT       0x0e
#define PMU_RTCMT       0x0f
#define PMU_RTCYR       0x10
#define PMU_ADCC2       0x2f
#define PMU_ADCS1       0x30
#define PMU_ADCS2       0x31
#define PMU_ADCS3       0x32
#define PMU_ADCC2_START 0x01
#define PMU_ADCC2_MUX   0x1e
#define PMU_ADCS2_ADCRDY 0x80
#define PMU_MUX_ADCIN1_RES   0x2
#define PMU_MUX_ADCIN1_SUBTR 0x3
#define PMU_ADC_FULL_SCALE   0x3ff
#define PMU_RTC_EPOCH_YEAR 100      /* the year register counts from 2000 */

static struct {
    uint8_t regs[PMU_NUM_REGS];
    uint8_t ptr;
    uint8_t expect_ptr;
    int64_t rtc_offset;             /* seconds added to the host clock */
    uint8_t percent;                /* the battery's state of charge (power_set) */
} pmu;

/* ---------- the guest's battery ----------
 * One battery model serves every guest system. The guest's cell has the
 * same state of charge as the Y2's own cell, as the platform's calibrated
 * fuel gauge reports it (/run/y2/power.json), and the PMU's ADC channels
 * report what the real iPod Video hardware reads for an iPod cell at that
 * state of charge. Each guest then derives its level with its own code, so
 * all of them show the level Y2Linux shows.
 *
 * Two channels carry the battery:
 *   - channel 2, ADCIN1 through the resistive divider: 1024 counts are
 *     6000 mV. Rockbox reads its battery voltage here.
 *   - channel 3, ADCIN1 subtractive: the Apple firmware reads its battery
 *     gauge here. Its transfer function is taken from that firmware's own
 *     gauge (the filled columns of its battery icon, measured on battery
 *     power), because the subtractive offset is not documented.
 * Channel 4 (PMU_MUX_ACCESSORY) is the accessory-detect input. With nothing
 * plugged in it is an open circuit and reads the full scale, which is how a
 * guest concludes there is no accessory; while acc.c presents one, the
 * accessory's contact pulls it towards ground (acc_detect_counts()).
 * Every other channel reads full scale: an open input. */

#define PMU_MUX_ACCESSORY    0x4
#define PMU_DIVIDER_FULL_MV  6000u    /* channel 2: millivolts at 1024 counts */

/* Open-circuit voltage of an iPod Video Li-ion cell at 0, 10, ... 100 %
 * state of charge (millivolts). This is the cell's measured discharge
 * curve; charging uses the same curve on this hardware. The 0 % point is
 * below the guest's low-battery threshold, with a steep knee below 10 %, so
 * 0-1 % reads as empty without a separate forced ADC value. */
static const uint16_t cell_mv_by_decile[11] = {
    3200, 3720, 3750, 3780, 3810, 3840, 3880, 3950, 4020, 4100, 4180,
};

/* Channel 3 reading at a state of charge, calibrated to match a linear Li-ion
 * gauge curve across retailOS and Rockbox. */
static const struct { uint8_t percent; uint16_t raw; } subtractive_table[] = {
    { 0, 260 }, { 10, 315 }, { 25, 355 }, { 50, 410 }, { 75, 460 }, { 90, 490 }, { 100, 510 },
};

/* The cell voltage at a state of charge (0-100), interpolated linearly
 * between the deciles of cell_mv_by_decile. */
static unsigned cell_mv(unsigned percent) {
    if (percent >= 100) return cell_mv_by_decile[10];
    unsigned i = percent / 10, f = percent % 10;
    return cell_mv_by_decile[i] + (cell_mv_by_decile[i + 1] - cell_mv_by_decile[i]) * f / 10;
}

/* The state of charge (0-100) of a cell voltage: the inverse of cell_mv(),
 * used only when the platform's gauge is unavailable. */
static unsigned cell_percent(unsigned mv) {
    if (mv <= cell_mv_by_decile[0]) return 0;
    for (unsigned i = 1; i <= 10; i++)
        if (mv <= cell_mv_by_decile[i])
            return (i - 1) * 10 + (mv - cell_mv_by_decile[i - 1]) * 10 /
                   (cell_mv_by_decile[i] - cell_mv_by_decile[i - 1]);
    return 100;
}

/* Channel 3 (subtractive) reading at a state of charge, interpolated
 * between the points of subtractive_table. */
static uint16_t subtractive_raw(unsigned percent) {
    unsigned n = sizeof subtractive_table / sizeof subtractive_table[0];
    if (percent >= subtractive_table[n - 1].percent) return subtractive_table[n - 1].raw;
    unsigned i = 1;
    while (subtractive_table[i].percent < percent) i++;
    unsigned p0 = subtractive_table[i - 1].percent, p1 = subtractive_table[i].percent;
    unsigned r0 = subtractive_table[i - 1].raw, r1 = subtractive_table[i].raw;
    return (uint16_t)(r0 + (percent - p0) * (r1 - r0) / (p1 - p0));
}

/* What the ADC converts on a mux channel for the current battery state. */
static uint16_t pmu_adc_sample(unsigned mux) {
    switch (mux) {
    case PMU_MUX_ADCIN1_RES:
        return (uint16_t)(cell_mv(pmu.percent) * 1024u / PMU_DIVIDER_FULL_MV);
    case PMU_MUX_ADCIN1_SUBTR:
        return subtractive_raw(pmu.percent);
    case PMU_MUX_ACCESSORY:
        /* The accessory's detect contact, or an open input with none. */
        return acc_detect_counts();
    default:
        return PMU_ADC_FULL_SCALE;   /* open circuit: no accessory */
    }
}

/* External power and the cable, as the 30-pin connector reports them.
 *
 * The connector carries two separate power inputs, USB (VBUS, pins 1 and 2)
 * and FireWire (pins 19 and 20). They are not interchangeable to a guest:
 * USB carries data as well, FireWire on these iPods only ever charged. The
 * Y2 has no FireWire path at all, so this layer must never report FireWire
 * power. When it did (the charger pin was driven low on every external
 * power change, to make the plug-in show sooner), the retail firmware read
 * a computer on the cable as a FireWire connection and answered with its
 * "FireWire syncing is no longer supported" notice instead of mounting as
 * an iPod. That is the screen seen with a Mac attached.
 *
 * Pins on the iPod Video:
 *   L5 low   USB power present. The retail firmware's USBPowerSense task
 *            (0x284a54) reads pin 101 (port L, bit 5) and takes low as a
 *            cable. Low for any external power: a USB cable is the only
 *            thing that can be plugged into this board.
 *   L4 high  a USB host is attached. Rockbox reads this as its detect line;
 *            the bridge holds it while it owns the port, and only then.
 *   L3 low   FireWire power. Never asserted: there is no FireWire input.
 *   B0 low   charging. Without power the firmware ignores it.
 *
 * A charger alone therefore looks like USB power with no host: the guest
 * shows charging and does not enter disk mode, which is what a real iPod
 * does with a wall charger. */
#define POWER_PORT      11u             /* L */
#define FIREWIRE_BIT    3u
#define USB_BIT         4u
#define USB_POWER_BIT   5u
#define CHARGING_PORT   1u              /* B */
#define CHARGING_BIT    0u

/* Set the battery state: percent is the state of charge (0-100), state the
 * external-power state: 'u' unplugged, 'c' charging, 'f' plugged in and
 * full. Side effects: the ADC channels' values and three GPIO input levels. */
/* ---------- USB host presence ----------
 * A guest decides that a USB host is attached from a pin level, and the trace
 * shows which pins each guest reads: the retail firmware watches port L, while
 * Rockbox reads the input value of port A (0x6000d030). Which pin carries
 * presence is therefore selected, not assumed: PODIUM_USB_GPIO=letter+bit
 * (default A4) picks it, and PODIUM_USB_PRESENT=1 pulls it low, which is how
 * these boards report an attached host.
 *
 * Off by default. With the retail firmware, USB power can make it wait for a
 * computer, so the presence pin stays high unless it is asked for. */
static int usb_pin_port, usb_pin_bit, usb_pin_low;

/* Read the pin selection once. Side effects: fills the three statics above. */
static void usb_pin_init(void) {
    static int done;
    const char *g;

    if (done)
        return;
    done = 1;
    usb_pin_port = 0;                       /* port A */
    usb_pin_bit = 4;                        /* A4 */
    usb_pin_low = getenv("PODIUM_USB_PRESENT") != NULL;
    g = getenv("PODIUM_USB_GPIO");
    if (g && g[0] >= 'A' && g[0] <= 'L') {
        usb_pin_port = g[0] - 'A';
        usb_pin_bit = atoi(g + 1);
        if (usb_pin_bit < 0 || usb_pin_bit > 7)
            usb_pin_bit = 4;
    }
}

void power_set(unsigned percent, char state) {
    int cable;

    usb_pin_init();
    pmu.percent = (uint8_t)(percent > 100 ? 100 : percent);
    /* The saved platform state can be stale while a guest session has paused
     * the platform's power daemon: a cable that is out must never keep the
     * guest charging. Read the live switch once, so the state and the pins
     * cannot disagree if the cable changes between two reads. */
    cable = usb_bridge_cable();
    /* A wall adapter still powers the port (cable=1) even with no USB host
     * session; only a cable that is really out clears the charge state. A
     * cable in with an unknown/resting state is external power resting ('r'),
     * so OOCS stays present and only the charging pin stays high. */
    if (!cable)
        state = 'u';
    else if (state == 'u')
        state = 'r';
    /* Keep PCF50605 OOCS (0x08) synchronized with the cable alongside GPIO
     * L4/L5 so PMU-polling firmwares reflect live power state. Bit 2 is USB
     * power present: set while the cable is in and clear when it is out, so
     * a battery-powered board reports no charger. Bit 3 is the
     * 30-pin adapter/FireWire input, which this board does not have: while
     * the model set it, the retail firmware read a USB cable as a FireWire
     * charger and answered it with "FireWire connections are not supported"
     * instead of its USB connection screen. */
    pmu.regs[PMU_OOCS] = state != 'u' ? 0x04 : 0;
    /* L4 high only while the USB bridge holds the port: a host is attached
     * exactly then. */
    gpio_set_input(POWER_PORT, USB_BIT, usb_bridge_vbus());
    /* L5 low while USB power (VBUS) is present, which is exactly while
     * the cable is in: a computer or a charger. The live switch, not the
     * saved state or this bridge, so an unplug or an eject leaves the
     * guest reading USB power only while the cable really powers it. */
    gpio_set_input(POWER_PORT, USB_POWER_BIT, !cable);
    /* L3 is the FireWire power input. This board has none, and asserting it
     * makes the retail firmware treat the cable as FireWire. */
    gpio_set_input(POWER_PORT, FIREWIRE_BIT, 1);
    gpio_set_input(CHARGING_PORT, CHARGING_BIT, state != 'c');
    if (usb_pin_low)
        gpio_set_input((unsigned)usb_pin_port, (unsigned)usb_pin_bit, 1);
}

/* ---------- host battery ----------
 * The runtime reads the platform's battery state itself, so the guest
 * follows it within HOST_BATTERY_POLL_US of guest time with no help from the
 * front end. The platform's calibrated gauge (power.json) is the source; the
 * kernel's raw BAT0 voltage is only a fallback, converted through the iPod
 * cell's curve. The front end's '%' messages carry the same gauge value. */
#include "../devices/device.h"
#define HOST_POWER_JSON      IR_DEV_POWER_JSON
#define HOST_BATTERY_DIR     IR_DEV_BATTERY_DIR
#define HOST_BATTERY_ALT_DIR IR_DEV_BATTERY_FALLBACK_DIR

/* The platform gauge path; a test can point PODIUM_POWER_JSON at a scratch
 * file to exercise full_latched and 100 % charging without the real gauge. */
static const char *host_power_json_path(void) {
    const char *p = getenv("PODIUM_POWER_JSON");
    if (p && *p) return p;
    return HOST_POWER_JSON[0] ? HOST_POWER_JSON : NULL;
}
#define HOST_BATTERY_POLL_US 1500000u

static uint64_t power_poll_us;          /* next poll, guest microseconds */
static int power_last_percent = -1;     /* applied last, to skip rewrites */
static char power_last_state;

/* The next host-battery poll in guest microseconds (0 before the first one).
 * The device tick includes it in the earliest deadline so a cached hint never
 * skips the battery update. */
uint64_t power_next_deadline_us(void) { return power_poll_us; }

/* After a snapshot load, a guest reset or any guest-clock jump: the host
 * battery may have changed while the guest was not running, and the guest's
 * PMU registers were reloaded or reset. Poll on the next tick and rewrite
 * the current level even when the host value itself did not change. */
void power_resume(void) {
    power_poll_us = 0;
    power_last_percent = -1;
    power_last_state = 0;
}

/* Read a small file into buf (NUL terminated). Returns the length, or -1
 * when the file is missing or empty. */
static int read_small(const char *path, char *buf, size_t len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n;

    if (fd < 0)
        return -1;
    n = read(fd, buf, len - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = 0;
    return (int)n;
}

/* Find "key": in the "battery" object of power.json and return the text
 * after the colon, or NULL. The file is flat enough that a text search is
 * exact: these keys appear once inside "battery". */
static const char *json_battery_field(const char *json, const char *key) {
    const char *b = strstr(json, "\"battery\"");
    char pattern[48];

    if (!b)
        return NULL;
    snprintf(pattern, sizeof pattern, "\"%s\":", key);
    b = strstr(b, pattern);
    return b ? b + strlen(pattern) : NULL;
}

/* The platform's battery state: percent and 'u'/'c'/'f'/'r'. Returns 0 on
 * success, -1 when neither source can be read. */
static int host_battery(int *percent, char *state) {
    static char json[4096];
    char buf[64];
    const char *v;

    /* The live switch decides first: a cable that is out is no charger,
     * whatever the saved state still says, and the guest keeps the level
     * it already shows. This is the unplug the guest notices without any
     * readable platform state (power.json can be stale or gone). */
    if (!usb_bridge_cable()) {
        *percent = pmu.percent;
        *state = 'u';
        /* The level must follow the battery while the cable is out, not the
         * last level the guest happened to see: read the kernel's gauge
         * before falling back to the level already applied. */
        if (read_small(HOST_BATTERY_DIR "/capacity", buf, sizeof buf) > 0 ||
            read_small(HOST_BATTERY_ALT_DIR "/capacity", buf, sizeof buf) > 0) {
            int c = atoi(buf);
            if (c >= 0 && c <= 100) *percent = c;
        }
        return 0;
    }
    const char *pj = host_power_json_path();
    if (pj && read_small(pj, json, sizeof json) > 0 &&
        (v = json_battery_field(json, "percent")) && *v >= '0' && *v <= '9') {
        *percent = atoi(v);
        *state = 'u';
        /* full_latched is the platform's own "Charged" truth; it can arrive
         * before the status text flips from Charging to Full. */
        if ((v = json_battery_field(json, "full_latched")) && !strncmp(v, "true", 4))
            *state = 'f';
        else if ((v = json_battery_field(json, "status"))) {
            if (!strncmp(v, "\"Charging\"", 10)) *state = 'c';
            else if (!strncmp(v, "\"Full\"", 6)) *state = 'f';
            /* Plugged in with the charger resting is still external power,
             * not the on-battery gauge. */
            else if (!strncmp(v, "\"Not charging\"", 14)) *state = 'r';
        }
        if (*state == 'u' && (v = json_battery_field(json, "charging")) && !strncmp(v, "true", 4))
            *state = 'c';
        /* Cable present with Discharging (kernel charge start not finished or
         * charger inhibited) is external resting, never on-battery. */
        if (*state == 'u')
            *state = 'r';
        /* full_latched and status are the platform's truth; the guest derives
         * Charging, Charged or on battery from the PMU and pins. */
        return 0;
    }
    if (read_small(HOST_BATTERY_DIR "/capacity", buf, sizeof buf) > 0 ||
        read_small(HOST_BATTERY_ALT_DIR "/capacity", buf, sizeof buf) > 0) {
        int cap = atoi(buf);
        if (cap >= 0 && cap <= 100) {
            *percent = cap;
            *state = usb_bridge_cable() ? 'r' : 'u';
            if (read_small(HOST_BATTERY_DIR "/status", buf, sizeof buf) > 0 ||
                read_small(HOST_BATTERY_ALT_DIR "/status", buf, sizeof buf) > 0) {
                if (!strncmp(buf, "Charging", 8)) *state = 'c';
                else if (!strncmp(buf, "Full", 4)) *state = 'f';
                else if (!strncmp(buf, "Not charging", 12)) *state = 'r';
            }
            return 0;
        }
    }
    if ((read_small(HOST_BATTERY_DIR "/voltage_now", buf, sizeof buf) <= 0 &&
         read_small(HOST_BATTERY_ALT_DIR "/voltage_now", buf, sizeof buf) <= 0) ||
        atoi(buf) <= 0)
        return -1;
    *percent = (int)cell_percent((unsigned)(atoi(buf) / 1000));
    *state = usb_bridge_cable() ? 'r' : 'u';
    if (read_small(HOST_BATTERY_DIR "/status", buf, sizeof buf) > 0 ||
        read_small(HOST_BATTERY_ALT_DIR "/status", buf, sizeof buf) > 0) {
        if (!strncmp(buf, "Charging", 8)) *state = 'c';
        else if (!strncmp(buf, "Full", 4)) *state = 'f';
        else if (!strncmp(buf, "Not charging", 12)) *state = 'r';
    }
    return 0;
}

/* Refresh the guest's battery from the host battery when the poll is due.
 * now_us is guest time in microseconds. Side effects: power_set(), once per
 * change of level or charger state. */
void power_tick(uint64_t now_us) {
    int percent;
    char state;

    if (now_us < power_poll_us)
        return;
    power_poll_us = now_us + HOST_BATTERY_POLL_US;
    if (host_battery(&percent, &state) != 0)
        return;
    if (percent == power_last_percent && state == power_last_state)
        return;
    power_last_percent = percent;
    power_last_state = state;
    power_set((unsigned)percent, state);
    fprintf(stderr, "power: host battery %d %%, %s -> cell %u mV\n", percent,
            state == 'c' ? "charging" : state == 'f' ? "full" :
            state == 'r' ? "external, not charging" : "on battery", cell_mv((unsigned)percent));
}

/* the conversion is complete when the write returns */
static void pmu_adc_start(void) {
    unsigned mux = (pmu.regs[PMU_ADCC2] & PMU_ADCC2_MUX) >> 1;
    uint16_t raw = pmu_adc_sample(mux);
    /* PMU_TRACE=1: log each ADC conversion the guest starts (mux channel,
     * the full ADCC2 byte and the value returned), at most 64 lines. This
     * shows which channels a guest reads to derive its battery level. Off
     * by default. */
    {
        static int trace = -1, lines;
        if (trace < 0) trace = getenv("PMU_TRACE") != NULL;
        if (trace && lines < 64) {
            lines++;
            fprintf(stderr, "pmu: adc mux %u adcc2 %02x -> %u (gt %llu ms)\n", mux,
                    pmu.regs[PMU_ADCC2], raw, (unsigned long long)(cpu_guest_time_us() / 1000));
        }
    }
    pmu.regs[PMU_ADCS1] = (uint8_t)(raw >> 2);
    pmu.regs[PMU_ADCS2] = (uint8_t)(PMU_ADCS2_ADCRDY | (raw & 3));
    pmu.regs[PMU_ADCS3] = 0;
    pmu.regs[PMU_ADCC2] &= (uint8_t)~PMU_ADCC2_START;
}

static uint8_t to_bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
static int from_bcd(uint8_t v) { return ((v >> 4) & 0xf) * 10 + (v & 0xf); }

/* seconds since 1970 of a UTC date (the C library of the target has no timegm) */
static int64_t utc_seconds(const struct tm *tm) {
    int64_t y = tm->tm_year + 1900, m = tm->tm_mon + 1;
    if (m <= 2) { y--; m += 12; }
    int64_t days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + tm->tm_mday - 719469;
    return ((days * 24 + tm->tm_hour) * 60 + tm->tm_min) * 60 + tm->tm_sec;
}

static long long rtc_last_host, rtc_last_mono = -1;

static void pmu_now(struct tm *tm) {
    struct timespec m;
    clock_gettime(CLOCK_MONOTONIC, &m);
    time_t host = time(NULL);
    /* The host clock is the authority (iTunes sync, NTP step). When it jumps,
     * drop a guest-set RTC offset so this RTC also follows the new time. */
    if (host_clock_stepped((long long)host, (long long)m.tv_sec,
                           &rtc_last_host, &rtc_last_mono, 2))
        pmu.rtc_offset = 0;
    time_t t = host + (time_t)pmu.rtc_offset;
    gmtime_r(&t, tm);
}

static uint8_t pmu_rtc_read(uint8_t reg) {
    struct tm tm;
    pmu_now(&tm);
    switch (reg) {
    case PMU_RTCSC: return to_bcd(tm.tm_sec);
    case PMU_RTCMN: return to_bcd(tm.tm_min);
    case PMU_RTCHR: return to_bcd(tm.tm_hour);
    case PMU_RTCWD: return to_bcd(tm.tm_wday);
    case PMU_RTCDT: return to_bcd(tm.tm_mday);
    case PMU_RTCMT: return to_bcd(tm.tm_mon + 1);
    default:        return to_bcd(tm.tm_year - PMU_RTC_EPOCH_YEAR);
    }
}

/* The guest writes all seven clock registers in one transfer: the year,
 * the last one, sets the new time. */
static void pmu_rtc_write(uint8_t reg, uint8_t value) {
    struct tm tm;
    pmu.regs[reg] = value;
    if (reg != PMU_RTCYR) return;
    pmu_now(&tm);
    tm.tm_sec  = from_bcd(pmu.regs[PMU_RTCSC]);
    tm.tm_min  = from_bcd(pmu.regs[PMU_RTCMN]);
    tm.tm_hour = from_bcd(pmu.regs[PMU_RTCHR]);
    tm.tm_mday = from_bcd(pmu.regs[PMU_RTCDT]);
    tm.tm_mon  = from_bcd(pmu.regs[PMU_RTCMT]) - 1;
    tm.tm_year = from_bcd(value) + PMU_RTC_EPOCH_YEAR;
    pmu.rtc_offset = utc_seconds(&tm) - (int64_t)time(NULL);
}

static uint8_t pmu_read_reg(uint8_t reg) {
    if (reg >= PMU_NUM_REGS) return 0;          /* no such register */
    if (reg == PMU_OOCS_DATASHEET) return pmu.regs[PMU_OOCS];   /* the datasheet's OOCS */
    if (reg >= PMU_RTCSC && reg <= PMU_RTCYR) return pmu_rtc_read(reg);
    return pmu.regs[reg];           /* the ID register (0x00) reads 0, not 0x24 */
}

static void pmu_write_reg(uint8_t reg, uint8_t value) {
    if (reg >= PMU_NUM_REGS) return;
    if (reg >= PMU_RTCSC && reg <= PMU_RTCYR) { pmu_rtc_write(reg, value); return; }
    if (reg == PMU_OOCC1) {
        /* Writes go to write-only OOCC1 without overwriting read-only OOCS
         * status bits (VBUS/charger presence maintained by power_set). */
        if ((value & PMU_OOCC1_GOSTDBY) && !g_dev_replay)
            mach_request_poweroff();
        return;
    }
    pmu.regs[reg] = value;
    if (reg == PMU_ADCC2 && (value & PMU_ADCC2_START)) pmu_adc_start();
}

/* ---------- WM8758 codec ----------
 * A write is two bytes: (register << 1) | bit 8 of the value, then bits 7-0.
 * The codec cannot be read. The model keeps the 9-bit registers and gives
 * the headphone volume (OUT1) to mach_volume(): level in bits 5-0 (0x39 =
 * 0 dB, 1 dB per step down to -57 dB at level 0), bit 6 mutes, and bit 8 (VU)
 * of a write to either channel makes both values take effect. The samples do
 * not change: the app applies the volume to its audio track.
 *
 * The event carries centibels, so one codec step is 100 cB. Levels above
 * 0x39 are the codec's +1..+6 dB gain; they report 0 cB because a Linux mixer
 * at full scale cannot apply positive gain without clipping. */
#define CODEC_I2C_ADDR  0x1a
#define CODEC_REGS      64
#define CODEC_LOUT1VOL  0x34
#define CODEC_ROUT1VOL  0x35
#define CODEC_VU        0x100u
#define CODEC_MUTE      0x40u
#define CODEC_LEVEL     0x3fu
#define CODEC_0DB       0x39u

static struct {
    uint16_t regs[CODEC_REGS];
    uint8_t first, n;               /* the first byte of a write, bytes so far */
    uint32_t left_cb, right_cb;     /* the volume of the last event */
    int sent;                       /* an event went out */
} codec;

static uint32_t codec_cb(uint16_t v) {
    if (v & CODEC_MUTE) return VOLUME_MUTE;
    unsigned level = v & CODEC_LEVEL;
    return level >= CODEC_0DB ? 0 : (CODEC_0DB - level) * 100u;
}

static void codec_write_reg(unsigned reg, uint16_t value) {
    if (reg >= CODEC_REGS) return;
    codec.regs[reg] = value;
    if ((reg != CODEC_LOUT1VOL && reg != CODEC_ROUT1VOL) || !(value & CODEC_VU)) return;
    uint32_t l = codec_cb(codec.regs[CODEC_LOUT1VOL]), r = codec_cb(codec.regs[CODEC_ROUT1VOL]);
    if (codec.sent && l == codec.left_cb && r == codec.right_cb) return;
    codec.left_cb = l;
    codec.right_cb = r;
    codec.sent = 1;
    mach_volume(l, r);
}

static void codec_send(uint8_t data) {
    if (codec.n++ == 0) { codec.first = data; return; }
    if (codec.n == 2) codec_write_reg(codec.first >> 1, (uint16_t)((codec.first & 1) << 8 | data));
}

/* The bus: the device of the transfer. These three return 0, or 1 for no
 * device. */
static uint8_t bus_dev;

static int bus_start_send(uint8_t addr7) {
    bus_dev = addr7;
    if (addr7 == CODEC_I2C_ADDR) { codec.n = 0; return 0; }
    if (addr7 != PMU_I2C_ADDR) return 1;
    pmu.expect_ptr = 1;             /* the first byte of a write is the register number */
    return 0;
}
static int bus_start_recv(uint8_t addr7) {
    bus_dev = addr7;
    return addr7 != PMU_I2C_ADDR;   /* a read continues at the register pointer */
}
static void bus_send(uint8_t data) {
    if (bus_dev == CODEC_I2C_ADDR) { codec_send(data); return; }
    if (pmu.expect_ptr) { pmu.ptr = data; pmu.expect_ptr = 0; }
    else pmu_write_reg(pmu.ptr++, data);
}
static uint8_t bus_recv(void) {
    return pmu_read_reg(pmu.ptr++);
}

/* ---------- controller ---------- */

#define I2C_NUM_REGS    0x40
#define I2C_CTRL        0x00
#define I2C_ADDR        0x04
#define I2C_ADDR2       0x08
#define I2C_DATA(n)     (0x0c + 4 * (n))
#define I2C_STATUS      0x1c
#define I2C_CTRL_SEND       0x80
#define I2C_CTRL_READ       0x20
#define I2C_CTRL_LEN_MASK   0x06
#define I2C_CTRL_COMBINED   0x48    /* write one byte, repeated start, read one byte */
#define I2C_STATUS_CODE     0x07
#define I2C_CODE_NAK        0x01

static uint8_t i2c_regs[I2C_NUM_REGS];

static uint8_t i2c_run(void) {
    uint8_t ctrl = i2c_regs[I2C_CTRL], addr = i2c_regs[I2C_ADDR];
    unsigned len = ((ctrl & I2C_CTRL_LEN_MASK) >> 1) + 1;

    if ((ctrl & ~I2C_CTRL_SEND) == I2C_CTRL_COMBINED) {
        if (bus_start_send(addr >> 1)) return I2C_CODE_NAK;
        bus_send(i2c_regs[I2C_DATA(0)]);
        if (bus_start_recv(i2c_regs[I2C_ADDR2] >> 1)) return I2C_CODE_NAK;
        i2c_regs[I2C_DATA(1)] = bus_recv();     /* the received byte follows the sent byte */
        return 0;
    }
    if (ctrl & I2C_CTRL_READ) {
        if (bus_start_recv(addr >> 1)) return I2C_CODE_NAK;
        for (unsigned i = 0; i < len; i++) i2c_regs[I2C_DATA(i)] = bus_recv();
        return 0;
    }
    if (bus_start_send(addr >> 1)) return I2C_CODE_NAK;
    for (unsigned i = 0; i < len; i++) bus_send(i2c_regs[I2C_DATA(i)]);
    return 0;
}

static void i2c_write_byte(uint32_t off, uint8_t value) {
    if (off >= I2C_NUM_REGS || off == I2C_STATUS) return;   /* the controller owns STATUS */
    i2c_regs[off] = value;
    if (off == I2C_CTRL && (value & I2C_CTRL_SEND)) {
        i2c_regs[I2C_STATUS] = i2c_run() & I2C_STATUS_CODE;
        i2c_regs[I2C_CTRL] &= (uint8_t)~I2C_CTRL_SEND;      /* SEND clears itself; BUSY is never set */
    }
}

void i2c_reset(void) {
    memset(i2c_regs, 0, sizeof i2c_regs);
    memset(&pmu, 0, sizeof pmu);
    power_set(71, 'f');                /* until the app sends its state; a cable that is out wins: 'u' */
    memset(&codec, 0, sizeof codec);
}

/* byte registers: a wider access is one access for each byte, low byte first */
void i2c_access(uint32_t off, int is_write, uint32_t *value, int size) {
    uint32_t v = 0;
    if (is_write && off == I2C_DATA(0) && size == 4) {  /* the codec driver: data bytes 0-3 in one word */
        for (int i = 0; i < 4; i++) i2c_regs[I2C_DATA(i)] = (uint8_t)(*value >> (8 * i));
        return;
    }
    for (int i = 0; i < size; i++) {
        if (is_write) i2c_write_byte(off + (uint32_t)i, (uint8_t)(*value >> (8 * i)));
        else if (off + (uint32_t)i < I2C_NUM_REGS) v |= (uint32_t)i2c_regs[off + (uint32_t)i] << (8 * i);
    }
    if (!is_write) *value = v;
}

int i2c_snapshot(FILE *f, int save) {
    if (snap_rw(f, i2c_regs, sizeof i2c_regs, save) || snap_rw(f, &pmu, sizeof pmu, save) ||
        snap_rw(f, &codec, sizeof codec, save))
        return -1;
    if (!save) {
        power_resume();
        if (codec.sent) mach_volume(codec.left_cb, codec.right_cb);   /* the app gets it again */
    }
    return 0;
}
