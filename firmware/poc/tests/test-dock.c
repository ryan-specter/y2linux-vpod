/* test-dock: the FM radio remote accessory, on the host.
 *
 * The test plays the guest's side of the guest's SER0 by hand: it frames the
 * commands a firmware would send, feeds them to dock_guest_byte(), and reads
 * the accessory's answers back through dock_guest_read(). It also checks the
 * platform contract: the FM state file the tuner and the capture share, the
 * RDS file the radio daemon writes, and the 3.5mm jack's simulation.
 *
 * The accessory protocol's frames are 0xFF 0x55 length lingo command data
 * checksum. The test does not link the runtime's machine: dev_soc.c needs
 * the whole machine to link, so the UART's registers and its interrupt line
 * (IRQ 36) are not exercised anywhere by this test; only its syntax is
 * checked on the host.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include "acc.h"
#include "dock.h"
#include "usb_bridge.h"

/* The USB bridge is not part of this test. The accessory asks it only whether
 * a host is on the guest's USB port, so the test answers that directly. */
static int test_host_on_usb;
int usb_bridge_vbus(void) { return test_host_on_usb; }

static char dir[256];
static int fails;
static unsigned packets;

static void fail(const char *what) {
    fprintf(stderr, "test-dock: FAIL: %s\n", what);
    fails++;
}

static void digest(const char *text, unsigned v) {
    fprintf(stderr, "test-dock: %s (%u) ok\n", text, v);
}

static void write_state(const char *name, const char *text) {
    char path[300];
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", dir, name);
    f = fopen(path, "w");
    if (!f) {
        fail(path);
        return;
    }
    fputs(text, f);
    fclose(f);
}

/* The first line of a state file, which is what the tuner's power uses. */
static void read_state(const char *name, char *out, size_t len) {
    char path[300];
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", dir, name);
    out[0] = 0;
    f = fopen(path, "r");
    if (!f) return;
    if (fgets(out, (int)len, f)) out[strcspn(out, "\r\n")] = 0;
    fclose(f);
}

/* The state file's second line, the frequency in kHz. */
static unsigned read_khz(const char *name) {
    char path[300], line[80] = "";
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", dir, name);
    f = fopen(path, "r");
    if (!f) return 0;
    if (!fgets(line, sizeof line, f)) line[0] = 0;
    if (!fgets(line, sizeof line, f)) line[0] = 0;
    fclose(f);
    return (unsigned)strtoul(line, NULL, 10);
}

/* Program the guest's UART like its driver does. */
static void guest_configure(void) {
    dock_guest_configured();
}

/* acc.c re-reads its state files on its own clock: read them now. */
static int acc_present_wait(void) {
    acc_refresh_now();
    return acc_present();
}

/* One command from the firmware: frame it and feed the accessory. */
static void guest_send(uint8_t lingo, uint8_t cmd, const uint8_t *d, unsigned n) {
    uint8_t frame[300];
    unsigned len = 2 + n, sum;

    if (6 + n > sizeof frame) {
        fail("a command too long for the test's frame");
        return;
    }
    frame[0] = 0xFF;
    frame[1] = 0x55;
    frame[2] = (uint8_t)len;
    frame[3] = lingo;
    frame[4] = cmd;
    if (n) memcpy(frame + 5, d, n);
    sum = len + lingo + cmd;
    for (unsigned i = 0; i < n; i++) sum += d[i];
    frame[5 + n] = (uint8_t)((256u - (sum & 0xFFu)) & 0xFFu);
    for (unsigned i = 0; i < 6 + n; i++) dock_guest_byte(frame[i]);
}

/* The firmware's ACK of a command. */
static void guest_ack(uint8_t status, uint8_t orig_cmd) {
    uint8_t d[2] = { status, orig_cmd };
    guest_send(0x00, 0x02, d, 2);
}

/* One answer from the accessory, or 0 when none is queued. */
static int recv_packet(uint8_t *lingo, uint8_t *cmd, uint8_t *data, unsigned *n) {
    uint8_t frame[300];
    unsigned got = 0, total, sum = 0;
    uint8_t c;

    while (got < 3) {
        if (!dock_guest_read(&c)) return 0;
        frame[got++] = c;
        if (got == 3) {
            total = (unsigned)frame[2] + 4;
            if (total < 4 || total > sizeof frame) {
                fail("an answer with an impossible length");
                return 0;
            }
        }
    }
    total = (unsigned)frame[2] + 4;
    while (got < total) {
        if (!dock_guest_read(&c)) {
            fail("a short answer");
            return 0;
        }
        frame[got++] = c;
    }
    for (unsigned i = 2; i < total; i++) sum += frame[i];
    if ((sum & 0xFFu) != 0) {
        fail("an answer with a bad checksum");
        return 0;
    }
    packets++;
    *lingo = frame[3];
    *cmd = frame[4];
    *n = (unsigned)frame[2] - 2;
    if (*n) memcpy(data, frame + 5, *n);
    return 1;
}

static int expect(uint8_t lingo, uint8_t cmd, const char *what,
                  uint8_t *data, unsigned *n) {
    uint8_t l, c;

    if (!recv_packet(&l, &c, data, n)) {
        fprintf(stderr, "test-dock: FAIL: %s: no answer\n", what);
        fails++;
        return 0;
    }
    if (l != lingo || c != cmd) {
        fprintf(stderr, "test-dock: FAIL: %s: got lingo 0x%02x cmd 0x%02x data 0x%02x (%u bytes)\n",
                what, l, c, *n ? data[0] : 0, *n);
        fails++;
        return 0;
    }
    return 1;
}

/* The accessory re-reads the state files at most every 250 ms. */
static void poll_wait(void) {
    usleep(300000);
    dock_poll();
}

/* A frequency as RetTunerFreq and TunerSeekDone carry it: 4 big-endian kHz. */
static unsigned freq_of(const uint8_t *d) {
    return ((unsigned)d[0] << 24) | ((unsigned)d[1] << 16) |
           ((unsigned)d[2] << 8) | d[3];
}

/* A host on the guest's USB port must withdraw the simulated remote.
 *
 * The FM remote is the runtime's invention, not the owner's hardware. A
 * firmware that boots with it attached has a dock to identify and talk to,
 * and one that follows that path can sit on its loading screen instead of
 * entering USB mode, which is what a plugged-in player showed. Withdrawing it
 * also opens the connector's detect contact, so the firmware sees it leave. */
static void test_usb_host_withdraws(void) {
    uint8_t c;

    write_state("fm", "on\n87600\n");
    test_host_on_usb = 0;
    dock_reset();
    poll_wait();
    if (!dock_presented()) fail("the remote is not presented before a host arrives");
    if (!dock_guest_available()) fail("the identification did not start");
    test_host_on_usb = 1;
    poll_wait();
    if (dock_presented()) fail("a host on the USB port did not withdraw the remote");
    if (dock_guest_read(&c)) fail("the withdrawn remote kept talking");
    test_host_on_usb = 0;
    poll_wait();
    if (!dock_presented()) fail("the remote did not return when the host left");
    if (!dock_guest_available()) fail("the returning remote did not identify again");
    digest("USB host withdrawal", 1);
}

static void test_detached(void) {
    uint8_t c;

    write_state("fm", "off\n0\n");
    unsetenv("PODIUM_DOCK_JACK");
    dock_reset();
    dock_poll();
    if (dock_presented()) fail("the FM row is off and the jack empty: presented");
    if (dock_guest_read(&c)) fail("a detached accessory sent a byte");
    guest_send(0x00, 0x27, (uint8_t[]){ 0x03, 0x07 }, 2);
    if (dock_guest_available()) fail("a detached accessory answered a command");
    guest_send(0x07, 0x01, NULL, 0);
    poll_wait();
    if (dock_presented()) fail("still presented while detached");
    digest("detachment", 1);
}

static void test_identification(void) {
    uint8_t data[256];
    unsigned n;

    write_state("fm", "on\n87600\n");
    dock_reset();
    guest_configure();
    dock_poll();
    if (!dock_presented()) fail("the FM row is on: not presented");

    /* The accessory starts with StartIDPS; its transaction ID opens at 1. */
    if (expect(0x00, 0x38, "StartIDPS", data, &n)) {
        if (n != 2 || data[0] != 0 || data[1] != 1) fail("StartIDPS's transaction ID");
    }
    guest_ack(0x00, 0x38);
    /* The ACK advances the step: the lingos, with General and RF Tuner in
     * the mask and no authentication (there is no Apple chip here). The
     * payload is the mask first — a transaction prefix would shift it and a
     * device reads the mask's last byte for its mode bits. */
    if (expect(0x00, 0x13, "IdentifyDeviceLingoes", data, &n)) {
        if (n != 12) fail("the lingo mask's length");
        else if (!(data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 0x8D))
            fail("the lingo mask is not the radio remote's General/Simple/Display/RF Tuner mask");
        else if (data[4] || data[5] || data[6] || data[7] != 0x0E ||
                 data[8] || data[9] || data[10] || data[11] != 0x03)
            fail("the authentication option and device ID are not the radio remote's");
    }
    guest_ack(0x00, 0x13);
    /* The ACK completes the identification. */
    if (expect(0x00, 0x3B, "EndIDPS", data, &n)) {
        if (n != 3 || data[2] != 0) fail("EndIDPS's status");
    }
    /* The lingo versions the firmware may ask for. */
    guest_send(0x00, 0x0F, (uint8_t[]){ 0x07 }, 1);
    if (expect(0x00, 0x10, "ReturnLingoProtocolVersion", data, &n)) {
        if (n != 3 || data[0] != 0x07 || data[1] != 1 || data[2] != 0)
            fail("the RF Tuner lingo's version");
    }
    guest_send(0x00, 0x27, (uint8_t[]){ 0x03, 0x00 }, 2);
    if (expect(0x00, 0x28, "RetAccessoryInfo", data, &n)) {
        if (n != 4 || data[0] != 0x03 || data[1] != 0x00) fail("the accessory's info");
    }
    digest("identification", packets);
}

/* A car's head unit (or a docking station): the same attachment, but the
 * accessory declares the advanced remote lingo and runs the General lingo
 * handshake a head unit asks, so the device shows a car what it is. */
static void test_car(void) {
    uint8_t data[256];
    unsigned n;

    if (setenv("PODIUM_ACCESSORY", "car", 1)) fail("the car profile is not set");
    write_state("fm", "on\n87600\n");
    dock_reset();
    guest_configure();
    dock_poll();
    if (!dock_presented()) fail("the car profile is not presented");
    if (!dock_is_car()) fail("the car profile was not read");
    if (expect(0x00, 0x38, "StartIDPS car", data, &n)) {
        if (n != 2 || data[0] != 0 || data[1] != 1) fail("the car StartIDPS's transaction ID");
    }
    guest_ack(0x00, 0x38);
    /* The mask names General and the advanced remote (bits 0 and 4), not the
     * RF Tuner (bit 7) a car cannot use. */
    if (expect(0x00, 0x13, "IdentifyDeviceLingoes car", data, &n)) {
        if (n != 12) fail("the car lingo mask's length");
        else if (!(data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 0x11))
            fail("the car mask does not name General and the advanced remote");
        else if (data[4] || data[5] || data[6] || data[7] || data[8] ||
                 data[9] || data[10] || data[11])
            fail("the car's authentication and device ID are not zero");
    }
    guest_ack(0x00, 0x13);
    if (expect(0x00, 0x3B, "EndIDPS car", data, &n)) {
        if (n != 3 || data[2] != 0) fail("the car EndIDPS's status");
    }
    /* The head unit asks for the advanced remote mode, then who the device
     * is: the current mode, its name, its software version, its model, the
     * General version and its options. The mode request is what makes a
     * device actually switch to AiR; the mask alone does not. */
    {
        static const struct {
            uint8_t cmd, arg;
            unsigned n;
            const char *what;
        } q[] = {
            { 0x01, 0x04, 1, "request AiR mode" },
            { 0x03, 0x00, 0, "GetCurrentMode" },
            { 0x07, 0x00, 0, "GetDeviceName" },
            { 0x09, 0x00, 0, "GetSoftwareVersion" },
            { 0x0D, 0x00, 0, "GetModelNumber" },
            { 0x0F, 0x00, 1, "GetProtocolVersion general" },
            { 0x24, 0x00, 0, "GetIPodOptions" },
        };
        for (unsigned i = 0; i < sizeof q / sizeof q[0]; i++) {
            if (!expect(0x00, q[i].cmd, q[i].what, data, &n)) continue;
            if (n != q[i].n || (n && data[0] != q[i].arg)) fail(q[i].what);
        }
    }
    /* The device answers them; the accessory logs what a head unit shows. */
    guest_send(0x00, 0x04, (uint8_t[]){ 0x00 }, 1);           /* the current mode */
    guest_send(0x00, 0x08, (uint8_t *) "Car Dock", 8);         /* the name */
    guest_send(0x00, 0x0A, (uint8_t[]){ 0x01, 0x00, 0x04, 0x00 }, 4);   /* the version */
    /* The model reply carries a four-byte format header (a real device answers
     * 00 17 00 0A "MB754" 00). */
    guest_send(0x00, 0x0E, (uint8_t[]){ 0x00, 0x17, 0x00, 0x0A,
                                    'M', 'B', '7', '5', '4', 0x00 }, 10);
    guest_send(0x00, 0x10, (uint8_t[]){ 0x00, 0x01, 0x00 }, 3);  /* the General version */
    guest_send(0x00, 0x25, (uint8_t[8]){ 0 }, 8);                /* the options */
    poll_wait();
    if (strcmp(dock_device_name(), "Car Dock")) fail("the device's name did not arrive");
    if (strcmp(dock_device_model(), "MB754")) fail("the device's model did not arrive");
    /* The device's answers are logged, not answered: nothing may come back. */
    if (dock_guest_available()) fail("the car answered one of the device's answers");
    if (unsetenv("PODIUM_ACCESSORY")) fail("the car profile is not cleared");
    /* Without the environment, the accessory directory's profile file names
     * the profile: "car" on its first line is the head unit. */
    write_state("profile", "car\n");
    dock_reset();
    dock_poll();
    if (!dock_is_car()) fail("the profile file does not select the car");
    write_state("profile", "remote\n");
    dock_reset();                       /* leave the next test a clean accessory */
    digest("car", packets);
}

static void test_tuner(void) {
    uint8_t data[256];
    unsigned n;
    char text[80];

    /* The capabilities: FM band EU/US, tuner power, status notifications,
     * 100 kHz resolution, seek, RDS, RSSI and stereo. */
    guest_send(0x07, 0x01, NULL, 0);
    if (expect(0x07, 0x02, "RetTunerCaps", data, &n)) {
        unsigned caps = n >= 4 ? ((unsigned)data[0] << 24) | ((unsigned)data[1] << 16) |
                                 ((unsigned)data[2] << 8) | data[3] : 0;
        if (n != 6) fail("the capabilities' length");
        if (!(caps & 0x02u)) fail("no FM band capability");
        if (!(caps & 0x100u)) fail("no power control capability");
        if (!(caps & 0x200u)) fail("no status notification capability");
        if (((caps >> 16) & 0x3u) != 0x1u) fail("no 100 kHz resolution");
        if (!(caps & (1u << 18))) fail("no seek capability");
        if (!(caps & (1u << 24))) fail("no RDS capability");
        if (!(caps & (1u << 25))) fail("no RSSI capability");
        if (!(caps & (1u << 26))) fail("no stereo capability");
    }
    /* The tuner powers on, and the platform's state file says so. */
    guest_send(0x07, 0x05, (uint8_t[]){ 0x01 }, 1);
    if (expect(0x00, 0x02, "ACK SetTunerCtrl", data, &n)) {
        if (n != 2 || data[0] != 0x00 || data[1] != 0x05) fail("SetTunerCtrl's ACK");
    }
    read_state("fm", text, sizeof text);
    if (strcmp(text, "on")) fail("the FM state is not on after SetTunerCtrl");
    if (read_khz("fm") != 87600)
        fail("SetTunerCtrl clobbered the frequency the menu recorded");
    read_state("fm-hw/power", text, sizeof text);
    if (strcmp(text, "1")) fail("SetTunerCtrl did not power the host tuner");

    guest_send(0x07, 0x08, (uint8_t[]){ 0x01 }, 1);       /* FM band EU/US */
    if (expect(0x00, 0x02, "ACK SetTunerBand", data, &n)) {
        if (n != 2 || data[0] != 0x00 || data[1] != 0x08) fail("SetTunerBand's ACK");
    }
    guest_send(0x07, 0x08, (uint8_t[]){ 0x00 }, 1);        /* AM: not this tuner */
    if (expect(0x00, 0x02, "ACK SetTunerBand AM", data, &n)) {
        if (n != 2 || data[0] != 0x04) fail("SetTunerBand AM is not refused");
    }

    guest_send(0x07, 0x0B, (uint8_t[]){ 0x00, 0x01, 0x81, 0x8C }, 4);   /* 98700 kHz */
    if (expect(0x00, 0x02, "ACK SetTunerFreq", data, &n)) {
        if (n != 2 || data[0] != 0x00 || data[1] != 0x0B) fail("SetTunerFreq's ACK");
    }
    read_state("fm", text, sizeof text);
    if (strcmp(text, "on")) fail("the FM state lost its power");
    if (read_khz("fm") != 98700) fail("the FM state does not carry 98700 kHz");
    read_state("fm-hw/frequency", text, sizeof text);
    if (strcmp(text, "98700")) fail("SetTunerFreq did not tune the host tuner");

    guest_send(0x07, 0x09, NULL, 0);
    if (expect(0x07, 0x0A, "RetTunerFreq", data, &n)) {
        if (n != 5 || freq_of(data) != 98700) fail("RetTunerFreq's frequency");
    }
    guest_send(0x07, 0x03, NULL, 0);
    if (expect(0x07, 0x04, "RetTunerCtrl", data, &n)) {
        if (n != 1 || data[0] != 0x01) fail("the tuner is not on");
    }
    guest_send(0x07, 0x0C, NULL, 0);
    if (expect(0x07, 0x0D, "RetTunerMode", data, &n)) {
        if (n != 1 || (data[0] & 0x03) != 0x01) fail("the mode is not 100 kHz");
    }
    guest_send(0x07, 0x06, NULL, 0);
    if (expect(0x07, 0x07, "RetTunerBand", data, &n)) {
        if (n != 1 || data[0] != 0x01) fail("the band is not FM EU/US");
    }
    digest("tuner", packets);
}

static void test_rds(void) {
    uint8_t data[256];
    unsigned n;

    /* The platform's daemon writes the tuned station's text, the firmware
     * enables the notifications, and the accessory reports the changes. */
    write_state("rds", "station 99000 200\nstation 101000 10\n"
                       "rt On the air\npsn TEST\nstereo 1\nrssi 180\n");
    guest_send(0x07, 0x18, (uint8_t[]){ 0x06 }, 1);        /* status: RSSI, stereo */
    if (!expect(0x00, 0x02, "ACK SetStatusNotifyMask", data, &n)) return;
    guest_send(0x07, 0x20, (uint8_t[]){ 0x40, 0x00, 0x00, 0x04 }, 4);
    if (!expect(0x00, 0x02, "ACK SetRdsNotifyMask", data, &n)) return;
    poll_wait();
    /* The program name and the RadioText arrive as data notifications. */
    if (expect(0x07, 0x21, "RdsReadyNotify PSN", data, &n)) {
        if (n < 2 || data[0] != 0x1E) fail("the PSN notification's type");
        else if (n != 6 || memcmp(data + 2, "TEST", 4)) fail("the PSN notification's text");
    }
    if (expect(0x07, 0x21, "RdsReadyNotify RT", data, &n)) {
        if (n < 2 || data[0] != 0x04) fail("the RT notification's type");
        else if (n != 12 || memcmp(data + 2, "On the air", 10)) fail("the RT notification's text");
    }
    /* The stereo and RSSI changes use the status notification. */
    if (expect(0x07, 0x19, "StatusChangeNotify", data, &n)) {
        if (n != 1 || (data[0] & 0x06) != 0x06) fail("the status change's bits");
    }
    /* The firmware's queries, after the notifications. */
    guest_send(0x07, 0x1C, (uint8_t[]){ 0x04 }, 1);          /* RadioText */
    if (expect(0x07, 0x1D, "RetRdsData", data, &n)) {
        if (n != 12 || data[0] != 0x04 || data[1] != 0x00) fail("the RDS data type");
        else if (memcmp(data + 2, "On the air", 10)) fail("the RadioText is not the file's");
    }
    guest_send(0x07, 0x1C, (uint8_t[]){ 0x1E }, 1);            /* service name */
    if (expect(0x07, 0x1D, "RetRdsData PSN", data, &n)) {
        if (n != 6 || data[0] != 0x1E) fail("the PSN's data type");
        else if (memcmp(data + 2, "TEST", 4)) fail("the PSN is not the file's");
    }
    guest_send(0x07, 0x1C, (uint8_t[]){ 0x05 }, 1);            /* not ready */
    if (expect(0x00, 0x02, "ACK GetRdsData", data, &n)) {
        if (n != 2 || data[0] != 0x02 || data[1] != 0x1C)
            fail("a data type that is not ready is not refused");
    }
    guest_send(0x07, 0x1A, NULL, 0);
    if (expect(0x07, 0x1B, "RetRdsReadyStatus", data, &n)) {
        unsigned bits = n == 4 ? ((unsigned)data[0] << 24) | ((unsigned)data[1] << 16) |
                                 ((unsigned)data[2] << 8) | data[3] : 0;
        if (n != 4) fail("the ready status's length");
        else if (!(bits & 0x04u)) fail("RadioText is not ready");
        else if (!(bits & 0x40000000u)) fail("the service name is not ready");
    }
    guest_send(0x07, 0x14, NULL, 0);
    if (expect(0x07, 0x15, "RetTunerStatus", data, &n)) {
        if (n != 1 || (data[0] & 0x06)) fail("a reported status bit was not cleared");
    }
    digest("rds", packets);
}

static void test_seek(void) {
    uint8_t data[256];
    unsigned n;

    write_state("rds", "station 99000 200\nstation 101000 10\n"
                       "rt On the air\npsn TEST\n");
    guest_send(0x07, 0x11, (uint8_t[]){ 0x00 }, 1);            /* any signal */
    if (!expect(0x00, 0x02, "ACK SetTunerSeekRssi", data, &n)) return;
    /* Up from 98700 kHz: 99000 carries a strong station, 101000 a weak one. */
    guest_send(0x07, 0x12, (uint8_t[]){ 0x01 }, 1);
    if (!expect(0x00, 0x02, "ACK TunerSeekStart", data, &n)) return;
    if (n != 2 || data[0] != 0x00 || data[1] != 0x12) fail("the seek's ACK");
    if (expect(0x07, 0x13, "TunerSeekDone", data, &n)) {
        if (n != 5) fail("TunerSeekDone's length");
        else if (freq_of(data) != 99000) fail("the seek did not stop at 99000");
    }
    /* The threshold the firmware set arrives at the accessory. */
    guest_send(0x07, 0x0F, NULL, 0);
    if (expect(0x07, 0x10, "RetTunerSeekRssi", data, &n)) {
        if (n != 1 || data[0] != 0) fail("the seek threshold did not travel");
    }
    /* The station list is re-read from the platform's file: a new one moves
     * the seek to its station (0x01 is up from the band's start). */
    write_state("rds", "station 99700 250\n");
    poll_wait();
    guest_send(0x07, 0x12, (uint8_t[]){ 0x01 }, 1);
    if (!expect(0x00, 0x02, "ACK second seek", data, &n)) return;
    if (expect(0x07, 0x13, "TunerSeekDone second", data, &n)) {
        if (n != 5 || freq_of(data) != 99700)
            fail("the second station file was not used");
    }
    /* An HD seek: this tuner has no HD radio and says so. */
    guest_send(0x07, 0x12, (uint8_t[]){ 0x0D }, 1);
    if (expect(0x00, 0x02, "ACK HD seek", data, &n)) {
        if (n != 2 || data[0] != 0x04) fail("an HD seek is not refused");
    }
    digest("seek", packets);
}

static void test_jack_and_off(void) {
    uint8_t data[256];
    unsigned n;
    char text[80];

    /* The 3.5mm jack alone presents the accessory (its headphones are the
     * remote's antenna), and the firmware sees the same detect contact. */
    write_state("fm", "off\n0\n");
    setenv("PODIUM_DOCK_JACK", "1", 1);
    dock_reset();
    dock_poll();
    if (!dock_presented()) fail("the jack is plugged: not presented");
    if (!dock_guest_available()) fail("the jack did not start the identification");
    if (acc_present_wait()) fail("the capture path runs on the jack alone");
    /* It is detached when the jack is pulled and the menu's FM row is off. */
    unsetenv("PODIUM_DOCK_JACK");
    poll_wait();
    if (dock_presented()) fail("the jack was pulled: still presented");

    /* The menu's FM row presents it. The firmware's power off does not take
     * it away (a real remote stays attached), the frequency the menu
     * recorded survives, and the capture path follows the menu, not the
     * tuner's power. A tune while the power is off fails. */
    write_state("fm", "on\n87600\n");
    dock_reset();
    dock_poll();
    if (!acc_present_wait()) fail("the menu's FM row is on: no capture path");
    if (!expect(0x00, 0x38, "StartIDPS", data, &n)) return;
    guest_ack(0x00, 0x38);
    if (!expect(0x00, 0x13, "IdentifyDeviceLingoes", data, &n)) return;
    guest_ack(0x00, 0x13);
    if (!expect(0x00, 0x3B, "EndIDPS", data, &n)) return;
    guest_send(0x07, 0x05, (uint8_t[]){ 0x01 }, 1);
    if (!expect(0x00, 0x02, "ACK power on", data, &n)) return;
    guest_send(0x07, 0x0B, (uint8_t[]){ 0x00, 0x01, 0x81, 0x8C }, 4);
    if (!expect(0x00, 0x02, "ACK freq", data, &n)) return;
    guest_send(0x07, 0x05, (uint8_t[]){ 0x00 }, 1);
    if (!expect(0x00, 0x02, "ACK power off", data, &n)) return;
    read_state("fm", text, sizeof text);
    if (strcmp(text, "on")) fail("the power off turned the menu's FM row off");
    if (read_khz("fm") != 98700) fail("the power off lost the tuned frequency");
    read_state("fm-hw/power", text, sizeof text);
    if (strcmp(text, "0")) fail("the power off left the host tuner on");
    guest_send(0x07, 0x03, NULL, 0);
    if (expect(0x07, 0x04, "RetTunerCtrl off", data, &n)) {
        if (n != 1 || (data[0] & 0x01)) fail("the tuner is still on");
    }
    guest_send(0x07, 0x0B, (uint8_t[]){ 0x00, 0x01, 0x81, 0x8C }, 4);
    if (expect(0x00, 0x02, "ACK SetTunerFreq off", data, &n)) {
        if (n != 2 || data[0] != 0x02) fail("a tune with the power off is not refused");
    }
    poll_wait();
    if (!dock_presented()) fail("the power off detached the remote");
    if (!acc_present_wait()) fail("the power off stopped the capture path");
    /* The menu's FM row off, and only then, removes it and stops the
     * capture path. */
    write_state("fm", "off\n98700\n");
    poll_wait();
    if (dock_presented()) fail("the menu's FM row is off: still presented");
    if (acc_present_wait()) fail("the menu's FM row is off: the capture path runs");
    read_state("fm-hw/power", text, sizeof text);
    if (strcmp(text, "0")) fail("the detached remote left the host tuner on");
    digest("jack and power", packets);
}

static void test_framing(void) {
    uint8_t data[256];
    unsigned n;
    uint8_t frame[6] = { 0xFF, 0x55, 0x02, 0x07, 0x01, 0xF6 };
    uint8_t bad[6];

    write_state("fm", "on\n87600\n");
    setenv("PODIUM_DOCK_JACK", "1", 1);
    dock_reset();
    dock_poll();
    if (!expect(0x00, 0x38, "StartIDPS", data, &n)) return;
    guest_ack(0x00, 0x38);
    if (!expect(0x00, 0x13, "IdentifyDeviceLingoes", data, &n)) return;
    guest_ack(0x00, 0x13);
    if (!expect(0x00, 0x3B, "EndIDPS", data, &n)) return;
    /* A checksum that does not add up is dropped without an answer. */
    memcpy(bad, frame, sizeof bad);
    bad[3] ^= 0x40;
    for (unsigned i = 0; i < sizeof bad; i++) dock_guest_byte(bad[i]);
    if (dock_guest_available()) fail("a corrupted command was answered");
    /* A good command in the same queue is still answered. */
    guest_send(0x07, 0x01, NULL, 0);
    if (expect(0x07, 0x02, "RetTunerCaps after corruption", data, &n)) {
        if (n != 6) fail("the capabilities' length after corruption");
    }
    /* An unknown command in a known lingo gets the bad-parameter ACK. */
    guest_send(0x07, 0x7E, NULL, 0);
    if (expect(0x00, 0x02, "ACK unknown command", data, &n)) {
        if (n != 2 || data[0] != 0x04 || data[1] != 0x7E)
            fail("the unknown command's ACK");
    }
    /* An impossible length byte cannot swallow the frames behind it. */
    dock_guest_byte(0xFF);
    dock_guest_byte(0x55);
    dock_guest_byte(0xFF);
    guest_send(0x07, 0x01, NULL, 0);
    if (expect(0x07, 0x02, "RetTunerCaps after a bad length", data, &n)) {
        if (n != 6) fail("the capabilities' length after a bad length");
    }
    /* A general-lingo command that is not implemented, too. */
    guest_send(0x00, 0x60, NULL, 0);
    if (expect(0x00, 0x02, "ACK unknown general command", data, &n)) {
        if (n != 2 || data[0] != 0x04 || data[1] != 0x60)
            fail("the unknown general command's ACK");
    }
    digest("framing", packets);
}

static void test_snapshot(void) {
    uint8_t data[256];
    unsigned n;
    FILE *f = tmpfile();
    char text[200];

    if (!f) {
        fail("tmpfile");
        return;
    }
    /* The identification is complete and the tuner is on 98700 kHz. */
    write_state("fm", "on\n98700\n");
    dock_reset();
    dock_poll();
    if (!expect(0x00, 0x38, "StartIDPS", data, &n)) return;
    guest_ack(0x00, 0x38);
    if (!expect(0x00, 0x13, "IdentifyDeviceLingoes", data, &n)) return;
    guest_ack(0x00, 0x13);
    if (!expect(0x00, 0x3B, "EndIDPS", data, &n)) return;
    guest_send(0x07, 0x05, (uint8_t[]){ 0x01 }, 1);
    if (!expect(0x00, 0x02, "ACK power for snapshot", data, &n)) return;
    guest_send(0x07, 0x0B, (uint8_t[]){ 0x00, 0x01, 0x81, 0x8C }, 4);
    if (!expect(0x00, 0x02, "ACK freq for snapshot", data, &n)) return;
    if (dock_snapshot(f, 1) != 0) fail("the snapshot did not save");
    fseek(f, 0, SEEK_SET);
    dock_reset();
    if (dock_snapshot(f, 0) != 0) fail("the snapshot did not load");
    fclose(f);
    /* The resumed accessory is still attached with the same tuner state. */
    if (!dock_presented()) fail("the snapshot lost the presentation");
    guest_send(0x07, 0x09, NULL, 0);
    if (expect(0x07, 0x0A, "RetTunerFreq after resume", data, &n)) {
        if (n != 5 || freq_of(data) != 98700) {
            fprintf(stderr, "test-dock: the resumed frequency is %u (%u bytes)\n",
                    n >= 4 ? freq_of(data) : 0, n);
            fail("the snapshot lost the frequency");
        }
    }
    dock_status(text, sizeof text);
    if (!strstr(text, "98700") || !strstr(text, "power=1")) {
        fprintf(stderr, "test-dock: the resumed status is [%s]\n", text);
        fail("the status does not show the resumed state");
    }
    digest("snapshot", packets);
}

static void test_auth_v1(void) {
    uint8_t data[256];
    unsigned n;
    uint8_t req_sig[21];

    guest_send(0x00, 0x14, NULL, 0);
    if (expect(0x00, 0x15, "RetDevAuthenticationInfo", data, &n)) {
        if (n != 2 || data[0] != 0x01 || data[1] != 0x00)
            fail("Auth v1.0 info payload");
    }
    guest_send(0x00, 0x16, (uint8_t[]){ 0x00 }, 1);
    if (dock_guest_available()) fail("AckDevAuthenticationInfo received unexpected reply");

    memset(req_sig, 0xAB, 20);
    req_sig[20] = 0x00;
    guest_send(0x00, 0x17, req_sig, sizeof req_sig);
    if (expect(0x00, 0x18, "RetDevAuthenticationSignature", data, &n)) {
        if (n != 20) fail("Auth v1.0 signature length");
    }
    guest_send(0x00, 0x19, (uint8_t[]){ 0x00 }, 1);
    if (dock_guest_available()) fail("AckDevAuthenticationStatus received unexpected reply");
    digest("auth v1.0", packets);
}

static void test_jack_priority_and_immediate_sync(void) {
    uint8_t data[256];
    unsigned n;

    /* Start detached within the 250 ms poll cache window, then plug the 3.5mm
     * jack while no USB host owns the bus: dock_guest_byte() must sync
     * immediately rather than dropping early guest iAP packets. */
    write_state("fm", "off\n0\n");
    unsetenv("PODIUM_DOCK_JACK");
    test_host_on_usb = 0;
    dock_reset();
    dock_poll();
    if (dock_presented()) fail("detached baseline still presented");

    setenv("PODIUM_DOCK_JACK", "1", 1);
    if (!dock_presented()) fail("jack did not present FM remote when !usb_bridge_vbus");
    guest_send(0x07, 0x01, NULL, 0);
    if (!dock_guest_available()) fail("jack did not sync before 250 ms poll");
    /* First packets in queue are StartIDPS followed by RetTunerCaps. */
    if (!expect(0x00, 0x38, "StartIDPS on immediate jack sync", data, &n)) return;
    if (!expect(0x07, 0x02, "RetTunerCaps on immediate jack sync", data, &n)) return;

    /* An active USB host withdraws presentation even when the 3.5mm jack is in. */
    test_host_on_usb = 1;
    if (dock_presented()) fail("USB host did not override jack presentation");
    test_host_on_usb = 0;
    unsetenv("PODIUM_DOCK_JACK");
    dock_reset();
    digest("jack priority and immediate sync", packets);
}

int main(void) {
    snprintf(dir, sizeof dir, "/tmp/test-dock-%ld", (long)getpid());
    mkdir(dir, 0700);
    setenv("PODIUM_ACCESSORY_DIR", dir, 1);
    /* The host tuner's files: the guest's commands must reach them. */
    {
        char fm[300];
        snprintf(fm, sizeof fm, "%s/fm-hw", dir);
        mkdir(fm, 0700);
        write_state("fm-hw/power", "0\n");
        write_state("fm-hw/frequency", "0\n");
        setenv("PODIUM_FM_SYSFS", fm, 1);
    }
    unsetenv("PODIUM_DOCK_JACK");

    test_detached();
    test_usb_host_withdraws();
    test_identification();
    test_auth_v1();
    test_tuner();
    test_rds();
    test_seek();
    test_jack_and_off();
    test_framing();
    test_snapshot();
    /* The car profile re-identifies the accessory (a new transaction and a new
     * mask), so it runs last: the remote tests expect the identification's
     * presentation to continue. */
    test_car();
    test_jack_priority_and_immediate_sync();

    /* Anything left over is the accessory talking when it should be silent. */
    {
        uint8_t lingo, cmd, data[300];
        unsigned n;
        if (recv_packet(&lingo, &cmd, data, &n)) fail("an unexpected trailer");
    }
    if (fails) {
        fprintf(stderr, "test-dock: %d failures\n", fails);
        return 1;
    }
    printf("test-dock: ok (frame, identification, tuner, RDS, seek, jack, snapshot)\n");
    return 0;
}
