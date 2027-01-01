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
#include "cable.h"
#include "dock.h"
#include "usb_bridge.h"
#include "usb_role.h"

/* The role test feeds the real BC1.1 classification from a power-supply
 * fixture.  usb_bridge.c is not linked here, so a small stand-in models its
 * open session (g_fd >= 0) using the same shared start gate the real bridge
 * calls.  That keeps the ordering check honest: the port is claimed only when
 * usb_bridge_role_start_allowed() passes after the accessory withdrew. */
static char ps_dir[320];
static int bridge_claimed;

static char dir[256];
static int fails;
static unsigned packets;

static void fail(const char *what) {
    fprintf(stderr, "test-dock: FAIL: %s\n", what);
    fails++;
}

static void write_ps(const char *name, const char *text) {
    char path[380];
    FILE *f;

    snprintf(path, sizeof path, "%s/y2-usb-presence/%s", ps_dir, name);
    f = fopen(path, "w");
    if (!f) {
        fail(path);
        return;
    }
    fputs(text, f);
    fclose(f);
}

static void unlink_ps(const char *name) {
    char path[380];

    snprintf(path, sizeof path, "%s/y2-usb-presence/%s", ps_dir, name);
    unlink(path);
}

static void set_usb_source(const char *online, const char *type) {
    write_ps("online", online);
    if (type) write_ps("usb_type", type);
    else unlink_ps("usb_type");
}

static int fixture_online(void) {
    char path[380], buf[16];
    FILE *f;

    snprintf(path, sizeof path, "%s/y2-usb-presence/online", ps_dir);
    f = fopen(path, "r");
    if (!f) return 0;
    if (!fgets(buf, sizeof buf, f)) buf[0] = 0;
    fclose(f);
    return buf[0] == '1';
}

int usb_bridge_cable(void) { return fixture_online(); }
static unsigned vbus_asks;              /* how often dock.c asked who owns USB */
int usb_bridge_vbus(void) { vbus_asks++; return bridge_claimed; }

/* One housekeeping pass of the stand-in bridge, in the same order as the
 * runtime: dock_poll() drives the role machine, then the bridge sees whether
 * the shared gate allows it to take or must release the port. */
static void bridge_step(void) {
    int power = usb_bridge_cable();
    int host = usb_bridge_host_attached();

    if (bridge_claimed && (!power || !host))
        bridge_claimed = 0;
    else if (!bridge_claimed &&
             usb_bridge_role_start_allowed(power, cable_usb_insert_allowed()))
        bridge_claimed = 1;
    if (bridge_claimed && (cable_accessory_present() || dock_presented()))
        fail("the USB port was claimed while the accessory was presented");
    if (bridge_claimed && dock_guest_available())
        fail("accessory bytes were offered while the USB port was claimed");
    if (bridge_claimed && !cable_ordering_kept())
        fail("the connector ordering law was broken");
}

/* One housekeeping tick, spaced as the runtime spaces them: dock_poll()
 * re-reads the USB supply and drives the role machine at most every 50 ms
 * (DOCK_ROLE_POLL_MS in dock.c), so calls made back to back would never see
 * the supply change. Used by the role tests, which change the supply. */
static void role_tick(void) {
    usleep(55000);
    dock_poll();
}

/* Put the owner's USB presentation choice (podium-usbd's PRESENT_FILE) into a
 * fixture file: "charge", "computer" or "" (empty: the default role). */
static void set_usb_present(const char *mode) {
    static char path[420];
    FILE *f;

    if (!path[0])
        snprintf(path, sizeof path, "%s/usb-present", dir);
    setenv("PODIUM_PRESENT_FILE", path, 1);
    f = fopen(path, "w");
    if (!f) fail("cannot write the usb-present fixture");
    else {
        if (mode && *mode) fprintf(f, "%s\n", mode);
        fclose(f);
    }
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
    bridge_step();
}

/* A frequency as RetTunerFreq and TunerSeekDone carry it: 4 big-endian kHz. */
static unsigned freq_of(const uint8_t *d) {
    return ((unsigned)d[0] << 24) | ((unsigned)d[1] << 16) |
           ((unsigned)d[2] << 8) | d[3];
}

static void expect_tuner_caps(const char *what) {
    uint8_t data[256];
    unsigned n;
    unsigned caps;

    guest_send(0x07, 0x01, NULL, 0);
    if (!expect(0x07, 0x02, what, data, &n)) return;
    if (n != 6) {
        fprintf(stderr, "test-dock: %s returned %u bytes\n", what, n);
        fail(what);
        return;
    }
    caps = ((unsigned)data[0] << 24) | ((unsigned)data[1] << 16) |
           ((unsigned)data[2] << 8) | data[3];
    if (caps != 0x070d0302u) {
        fprintf(stderr, "test-dock: %s caps %08x\n", what, caps);
        fail("the radio-capability surface changed");
    }
    if (data[4] != 0x01 || data[5] != 0x00)
        fail("RetTunerCaps reserved bytes are not 0x01/0x00");
}

/* The complete identity a retail or RepriseOS guest consumes: the Apple
 * Radio Remote's own IdentifyDeviceLingoes (mask 0x8D, options 0x0E, device
 * ID 3), with no IDPS wrapper, and the RF Tuner capability word. */
static void expect_remote_identity(const char *what) {
    uint8_t data[256];
    unsigned n;

    if (!expect(0x00, 0x13, what, data, &n)) return;
    if (n != 12) fail("IdentifyDeviceLingoes length");
    else if (!(data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 0x8D))
        fail("IdentifyDeviceLingoes mask is not 0x8D");
    else if (data[4] || data[5] || data[6] || data[7] != 0x0E ||
             data[8] || data[9] || data[10] || data[11] != 0x03)
        fail("IdentifyDeviceLingoes options/device ID are not 0x0E/3");
    guest_ack(0x00, 0x13);
    expect_tuner_caps("radio capability surface");
    digest(what, packets);
}

static void expect_withdrawn(const char *why) {
    uint8_t c;

    if (dock_presented())
        fail(why);
    if (cable_accessory_present())
        fail(why);
    if (dock_guest_available())
        fail(why);
    if (dock_guest_read(&c))
        fail("a withdrawn remote offered a byte to the guest");
}

/* BC1.1 source classification from the kernel's y2-usb-presence/usb_type.
 * The kernel brackets the active type and lists the supported types after
 * it: "[SDP] SDP DCP CDP BrickID".  SDP and CDP are data hosts; DCP and
 * APPLE_BRICK_ID (BrickID) are charge-only; UNKNOWN (detecting, or no source)
 * and an offline cable are not hosts.  Bare tokens remain accepted. */
static void test_usb_role_classifier(void) {
    set_usb_source("1", "[SDP] SDP DCP CDP BrickID");
    if (!usb_bridge_host_attached()) fail("[SDP] was not classified as a data host");
    set_usb_source("1", "[CDP] SDP DCP CDP BrickID");
    if (!usb_bridge_host_attached()) fail("[CDP] was not classified as a data host");
    set_usb_source("1", "[DCP] SDP DCP CDP BrickID");
    if (usb_bridge_host_attached()) fail("[DCP] was classified as a data host");
    set_usb_source("1", "[BrickID] SDP DCP CDP BrickID");
    if (usb_bridge_host_attached()) fail("[BrickID] was classified as a data host");
    set_usb_source("1", "[Unknown] SDP DCP CDP BrickID");
    if (usb_bridge_host_attached()) fail("[Unknown] was classified as a data host");
    set_usb_source("0", "[SDP] SDP DCP CDP BrickID");
    if (usb_bridge_host_attached()) fail("an offline stale [SDP] was classified as a data host");
    set_usb_source("0", NULL);
    if (usb_bridge_host_attached()) fail("a missing usb_type was classified as a data host");
    set_usb_source("1", "[SDP] SDP DCP CDP BrickID");
    if (!usb_bridge_host_attached()) fail("bare SDP was not classified as a data host");
    set_usb_source("1", "[CDP] SDP DCP CDP BrickID");
    if (!usb_bridge_host_attached()) fail("bare CDP was not classified as a data host");
    /* A simulated unplug withdraws the computer too, even with a real data
     * host still on the supply; otherwise the remote never returns. */
    setenv("PODIUM_USB_CABLE", "0", 1);
    if (usb_bridge_host_attached()) fail("a simulated unplug left a data host attached");
    unsetenv("PODIUM_USB_CABLE");
    if (!usb_bridge_host_attached()) fail("clearing the simulated unplug did not bring the host back");
    set_usb_source("0", "[Unknown] SDP DCP CDP BrickID");
    bridge_claimed = 0;
    digest("USB role classification", 1);
}

/* Presence, identity, port freedom and runtime transitions through the real
 * role machine and shared bridge-start gate:
 *   no host -> DCP -> APPLE_BRICK_ID -> UNKNOWN -> SDP -> CDP -> DCP -> SDP
 *   -> DCP (mid-identification) -> SDP -> DCP -> no host.
 * Each transition must leave either a fully identified accessory with the port
 * free, or no accessory with the port available to the bridge. */
static void test_usb_roles_and_transitions(void) {
    uint8_t data[256];
    unsigned n;
    int i;

    write_state("fm", "on\n87600\n");
    setenv("PODIUM_DOCK_JACK", "1", 1);
    set_usb_source("0", "[Unknown] SDP DCP CDP BrickID");
    bridge_claimed = 0;
    dock_reset();
    role_tick();
    bridge_step();
    if (!dock_presented() || !cable_accessory_present())
        fail("no host: the radio remote is not presented");
    if (cable_role() != CABLE_ROLE_ACCESSORY)
        fail("no host: the role machine did not choose the accessory");
    if (bridge_claimed || usb_bridge_role_start_allowed(1, cable_usb_insert_allowed()))
        fail("no host: the bridge claimed the USB port while the remote was presented");
    expect_remote_identity("no-host radio remote identity");

    /* A computer's data-capable port (CDP) in the charge-only USB role: the
     * Y2 only charges, so the remote stays presented and the guest can show
     * charging and the Radio row together. */
    set_usb_source("1", "[CDP] SDP DCP CDP BrickID");
    set_usb_present("charge");
    role_tick();
    bridge_step();
    if (!dock_presented() || !cable_accessory_present())
        fail("charge-only USB role withdrew the radio remote on a CDP port");
    if (cable_role() != CABLE_ROLE_CHARGER)
        fail("charge-only USB role on CDP is not the charger role");
    if (bridge_claimed || usb_bridge_role_start_allowed(1, cable_usb_insert_allowed()))
        fail("charge-only USB role on CDP claimed the USB port");
    expect_tuner_caps("charge-only role live radio caps on CDP");
    /* The default USB role (computer) on the same CDP port withdraws the
     * remote so the guest's USB stack can own the port. */
    set_usb_present("computer");
    role_tick();
    bridge_step();
    expect_withdrawn("the default USB role let CDP keep the radio remote");
    for (i = 0; i < 6 && !bridge_claimed; i++) {
        role_tick();
        bridge_step();
    }
    if (!bridge_claimed)
        fail("the default USB role never gave CDP the USB port");
    /* Back to charge-only with the bridge open: the bridge is still stopping,
     * so the remote waits; once podium-usbd has withdrawn the bridge the
     * remote returns while the cable stays in. */
    set_usb_present("charge");
    set_usb_source("1", "[CDP] SDP DCP CDP BrickID");
    role_tick();
    if (dock_presented() || cable_accessory_present())
        fail("the remote returned before the open bridge stopped");
    bridge_claimed = 0;                  /* podium-usbd withdrew the bridge */
    for (i = 0; i < 6 && !cable_accessory_present(); i++) {
        role_tick();
        bridge_step();
    }
    if (!dock_presented() || !cable_accessory_present())
        fail("charge-only did not restore the radio remote on CDP after the bridge");
    expect_remote_identity("charge-only radio remote identity on CDP after bridge");
    set_usb_present("");

    /* Charge-only DCP: the live accessory stays; the port stays free. */
    set_usb_source("1", "[DCP] SDP DCP CDP BrickID");
    role_tick();
    bridge_step();
    if (!dock_presented() || !cable_accessory_present())
        fail("DCP charge-only withdrew the radio remote");
    if (cable_role() != CABLE_ROLE_CHARGER)
        fail("DCP is not the charger role");
    if (bridge_claimed)
        fail("DCP charge-only claimed the USB port");
    expect_tuner_caps("DCP live radio caps");

    set_usb_source("1", "[BrickID] SDP DCP CDP BrickID");
    role_tick();
    bridge_step();
    if (!dock_presented() || !cable_accessory_present())
        fail("APPLE_BRICK_ID withdrew the radio remote");
    if (bridge_claimed)
        fail("APPLE_BRICK_ID claimed the USB port");
    expect_tuner_caps("APPLE_BRICK_ID live radio caps");

    set_usb_source("1", "[Unknown] SDP DCP CDP BrickID");
    role_tick();
    bridge_step();
    if (!dock_presented() || !cable_accessory_present() || bridge_claimed)
        fail("UNKNOWN source did not keep the accessory and free port");

    /* Data host SDP: withdrawn first, no stale byte, then port after quiet polls. */
    set_usb_source("1", "[SDP] SDP DCP CDP BrickID");
    role_tick();
    bridge_step();
    expect_withdrawn("SDP data host did not withdraw the radio remote");
    if (bridge_claimed || usb_bridge_role_start_allowed(1, cable_usb_insert_allowed()))
        fail("SDP claimed the port before the remote withdrew");
    /* Bytes the guest sends while withdrawn are ignored, and none come back. */
    guest_send(0x07, 0x01, NULL, 0);
    if (dock_guest_available() || dock_guest_read(&data[0]))
        fail("the withdrawn remote answered a command");
    for (i = 0; i < 4 && !bridge_claimed; i++) {
        role_tick();
        bridge_step();
    }
    if (!bridge_claimed)
        fail("SDP never got the USB port after the remote withdrew");
    if (!cable_ordering_kept() || !cable_usb_insert_allowed())
        fail("SDP: the connector ordering law was not kept");
    if (dock_presented() || cable_accessory_present())
        fail("SDP: accessory still advertised while the port was claimed");

    /* CDP is also a data host: the port stays claimed and the remote stays out. */
    set_usb_source("1", "[CDP] SDP DCP CDP BrickID");
    role_tick();
    bridge_step();
    if (!bridge_claimed || usb_bridge_host_attached() != 1)
        fail("CDP did not keep the data-host role");
    expect_withdrawn("CDP advertised the remote while the host owned the port");

    /* Data host -> charge-only: the bridge stops first, then the remote returns. */
    set_usb_source("1", "[DCP] SDP DCP CDP BrickID");
    role_tick();  /* bridge still open: the remote must not return yet */
    if (dock_presented() || cable_accessory_present())
        fail("the remote returned before the bridge stopped");
    bridge_step();
    if (bridge_claimed)
        fail("the bridge stayed claimed on DCP");
    for (i = 0; i < 6 && !cable_accessory_present(); i++) {
        role_tick();
        bridge_step();
    }
    if (!dock_presented() || !cable_accessory_present())
        fail("DCP did not restore the radio remote after the host left");
    if (cable_role() != CABLE_ROLE_CHARGER)
        fail("restored charge-only role is not charger");
    if (bridge_claimed || usb_bridge_role_start_allowed(1, cable_usb_insert_allowed()))
        fail("restored charge-only claimed the USB port");
    expect_remote_identity("charge-only radio remote identity after host");

    /* Start identification, then attach a data host before the first ACK:
     * no half-identified link, no stale bytes, fresh StartIDPS on return. */
    set_usb_source("1", "[SDP] SDP DCP CDP BrickID");
    for (i = 0; i < 6 && !bridge_claimed; i++) {
        role_tick();
        bridge_step();
    }
    if (!bridge_claimed)
        fail("second SDP attach did not claim the port");
    expect_withdrawn("second SDP attach left the remote advertised");
    set_usb_source("1", "[DCP] SDP DCP CDP BrickID");
    role_tick();
    bridge_step();
    for (i = 0; i < 6 && !cable_accessory_present(); i++) {
        role_tick();
        bridge_step();
    }
    if (!dock_presented() || !cable_accessory_present())
        fail("the remote did not return after the second host");
    if (!expect(0x00, 0x13, "Identify before mid-identification withdraw", data, &n)) return;
    if (n != 12 || data[3] != 0x8D)
        fail("Identify fields before mid-identification withdraw");
    /* Send a partial guest frame, then the host arrives before identification ends. */
    dock_guest_byte(0xFF);
    dock_guest_byte(0x55);
    dock_guest_byte(0x04);
    set_usb_source("1", "[SDP] SDP DCP CDP BrickID");
    role_tick();
    bridge_step();
    expect_withdrawn("mid-identification host left the accessory or a partial frame");
    for (i = 0; i < 6 && !bridge_claimed; i++) {
        role_tick();
        bridge_step();
    }
    if (!bridge_claimed)
        fail("mid-identification SDP attach did not claim the port");
    set_usb_source("1", "[DCP] SDP DCP CDP BrickID");
    role_tick();
    bridge_step();
    for (i = 0; i < 6 && !cable_accessory_present(); i++) {
        role_tick();
        bridge_step();
    }
    if (!dock_presented() || !cable_accessory_present())
        fail("accessory missing after mid-identification host cycle");
    expect_remote_identity("fresh radio remote identity after mid-identify withdraw");

    /* Charge-only -> no host: the live accessory continues; the port stays free. */
    set_usb_source("0", "[Unknown] SDP DCP CDP BrickID");
    role_tick();
    bridge_step();
    if (!dock_presented() || !cable_accessory_present())
        fail("charge-only to no-host removed the radio remote");
    if (cable_role() != CABLE_ROLE_ACCESSORY)
        fail("no-host role after charge-only is not accessory");
    if (bridge_claimed)
        fail("no host claimed the USB port");
    expect_tuner_caps("no-host live radio caps after transitions");
    digest("USB roles and transitions", packets);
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

    /* The Apple Radio Remote identifies with IdentifyDeviceLingoes alone:
     * mask 0x8D (General + Simple Remote + Display Remote + RF Tuner),
     * options 0x0E (authenticate immediately, intermittent high power) and
     * device ID 3. No StartIDPS/EndIDPS: the real remote predates IDPS. The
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
    /* The ACK completes the identification: no IDPS wrapper follows. */
    if (recv_packet(&data[0], &data[1], data + 2, &n))
        fail("the radio remote's Identify was wrapped in IDPS");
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

/* A booting guest drops the first identification. The accessory repeats
 * IdentifyDeviceLingoes once a second until the guest answers, then stops. */
static void test_legacy_identification(void) {
    uint8_t data[256];
    unsigned n;

    write_state("fm", "on\n98500\n");
    dock_reset();
    guest_configure();
    dock_poll();
    if (!expect(0x00, 0x13, "Identify before retry", data, &n)) return;
    if (n != 12 || data[3] != 0x8D || data[7] != 0x0E || data[11] != 0x03)
        fail("the Identify is not the radio remote's identity");
    /* No ACK: the timed retry goes out after a second, never an IDPS step. */
    usleep(380000);
    dock_poll();
    if (recv_packet(&data[0], &data[1], data + 2, &n))
        fail("the Identify was retried before a second passed");
    usleep(720000);
    dock_poll();
    if (!expect(0x00, 0x13, "Identify retry after a silent guest", data, &n)) return;
    if (n != 12 || data[3] != 0x8D || data[7] != 0x0E || data[11] != 0x03)
        fail("the Identify retry is not the radio remote's identity");
    guest_ack(0x00, 0x13);
    if (recv_packet(&data[0], &data[1], data + 2, &n))
        fail("the Identify was answered with an IDPS packet");
    /* The guest's first command is answered; no more Identify retries. */
    guest_send(0x00, 0x14, NULL, 0);
    if (!expect(0x00, 0x15, "RetDevAuthenticationInfo", data, &n)) return;
    usleep(1200000);
    dock_poll();
    if (recv_packet(&data[0], &data[1], data + 2, &n))
        fail("the accessory kept identifying after the guest answered");

    /* A guest that NACKs Identify gets another Identify after a second, and
     * never an EndIDPS. */
    dock_reset();
    guest_configure();
    dock_poll();
    if (!expect(0x00, 0x13, "Identify before NACK", data, &n)) return;
    guest_ack(0x04, 0x13);
    if (recv_packet(&data[0], &data[1], data + 2, &n))
        fail("a refused Identify was answered at once");
    usleep(1050000);
    dock_poll();
    if (!expect(0x00, 0x13, "Identify after refused Identify", data, &n)) return;
    guest_ack(0x00, 0x13);
    if (recv_packet(&data[0], &data[1], data + 2, &n))
        fail("a refused Identify was followed by an IDPS packet");
    /* Return the accessory to the identified radio-remote state the
     * following tests expect, without a tuner query. */
    dock_reset();
    write_state("fm", "on\n87600\n");
    guest_configure();
    dock_poll();
    if (!expect(0x00, 0x13, "Identify after retry test", data, &n)) return;
    guest_ack(0x00, 0x13);
    digest("legacy identification retry", packets);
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
        if (data[4] != 0x01 || data[5] != 0x00)
            fail("RetTunerCaps reserved bytes are not 0x01/0x00");
        if (!(caps & 0x02u)) fail("no FM band capability");
        if (!(caps & 0x100u)) fail("no power control capability");
        if (!(caps & 0x200u)) fail("no status notification capability");
        if (((caps >> 16) & 0x3u) != 0x1u) fail("no 100 kHz resolution");
        if (!(caps & (1u << 18))) fail("no seek capability");
        if (!(caps & (1u << 19))) fail("no RSSI-threshold seek capability");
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
    /* The status-change-notification control bit (bit 1) is kept and
     * reported; the raw RDS bit (bit 3) is refused whole, and leaves the
     * power and notification state alone. */
    guest_send(0x07, 0x05, (uint8_t[]){ 0x03 }, 1);
    if (expect(0x00, 0x02, "ACK SetTunerCtrl power+notify", data, &n)) {
        if (n != 2 || data[0] != 0x00) fail("SetTunerCtrl power+notify was refused");
    }
    guest_send(0x07, 0x03, NULL, 0);
    if (expect(0x07, 0x04, "RetTunerCtrl power+notify", data, &n)) {
        if (n != 1 || data[0] != 0x03) fail("RetTunerCtrl does not report the notify bit");
    }
    guest_send(0x07, 0x05, (uint8_t[]){ 0x0b }, 1);       /* power+notify+raw RDS */
    if (expect(0x00, 0x02, "ACK SetTunerCtrl raw RDS", data, &n)) {
        if (n != 2 || data[0] != 0x04) fail("raw RDS mode is not refused");
    }
    guest_send(0x07, 0x03, NULL, 0);
    if (expect(0x07, 0x04, "RetTunerCtrl after raw RDS", data, &n)) {
        if (n != 1 || data[0] != 0x03) fail("a refused raw RDS changed the control state");
    }
    guest_send(0x07, 0x05, (uint8_t[]){ 0x01 }, 1);        /* power only again */
    if (expect(0x00, 0x02, "ACK SetTunerCtrl power", data, &n)) {
        if (n != 2 || data[0] != 0x00) fail("SetTunerCtrl power was refused");
    }
    guest_send(0x07, 0x03, NULL, 0);
    if (expect(0x07, 0x04, "RetTunerCtrl power", data, &n)) {
        if (n != 1 || data[0] != 0x01) fail("RetTunerCtrl still reports the notify bit");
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
    /* Status change notification was disabled by the power-only SetTunerCtrl
     * the tuner test left: the state file is read and the changes stay
     * pending for GetTunerStatus, with no StatusChangeNotify sent. */
    poll_wait();
    {
        uint8_t l, c;
        if (recv_packet(&l, &c, data, &n))
            fail("a notification was sent while status change notification is disabled");
    }
    guest_send(0x07, 0x20, (uint8_t[]){ 0x40, 0x00, 0x00, 0x10 }, 4);
    if (!expect(0x00, 0x02, "ACK SetRdsNotifyMask", data, &n)) return;
    guest_send(0x07, 0x05, (uint8_t[]){ 0x03 }, 1);        /* enable notifications */
    if (!expect(0x00, 0x02, "ACK SetTunerCtrl notify on", data, &n)) return;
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
        else if (!(bits & 0x10u)) fail("RadioText is not ready");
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

    /* FM mode Off with a plug in the 3.5mm jack does not present the remote:
     * the menu switch is what attaches it, and the plug is its antenna. */
    write_state("fm", "off\n0\n");
    setenv("PODIUM_DOCK_JACK", "1", 1);
    dock_reset();
    dock_poll();
    if (dock_presented()) fail("FM mode Off still presented the remote");
    if (dock_guest_available()) fail("FM mode Off started the identification");
    if (acc_present_wait()) fail("the capture path runs in FM mode Off");
    /* Pulling the plug detaches an attached remote. */
    write_state("fm", "on\n87600\n");
    dock_reset();
    dock_poll();
    if (!dock_presented()) fail("FM mode On with the jack in: not presented");
    unsetenv("PODIUM_DOCK_JACK");
    poll_wait();
    if (dock_presented()) fail("the jack was pulled: still presented");

    /* The menu's FM row with the plug in presents it. The firmware's power
     * off does not take it away (a real remote stays attached), the frequency
     * the menu recorded survives, and the capture path follows the menu, not
     * the tuner's power; the runner's 200 ms guard closes the source when the
     * tuner stays off. A tune while the power is off fails. */
    write_state("fm", "on\n87600\n");
    write_state("fm-hw/power", "0\n");
    setenv("PODIUM_DOCK_JACK", "1", 1);
    dock_reset();
    dock_poll();
    if (!dock_presented()) fail("the menu's FM row is on: no remote");
    if (!acc_present_wait()) fail("the menu's FM row is on: no capture path");
    if (!expect(0x00, 0x13, "IdentifyDeviceLingoes", data, &n)) return;
    guest_ack(0x00, 0x13);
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
    if (!expect(0x00, 0x13, "IdentifyDeviceLingoes", data, &n)) return;
    guest_ack(0x00, 0x13);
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
    if (!expect(0x00, 0x13, "IdentifyDeviceLingoes", data, &n)) return;
    guest_ack(0x00, 0x13);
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
        if (n != 20) fail("Auth v1.0 20-byte challenge signature length");
    }
    /* Authentication 1.0's challenge is 16 bytes. OSOS 2.0.5 refuses a
     * signature longer than the challenge, so the answer must match it. */
    memset(req_sig, 0x5A, 16);
    req_sig[16] = 0x01;
    guest_send(0x00, 0x17, req_sig, 17);
    if (expect(0x00, 0x18, "RetDevAuthenticationSignature 16", data, &n)) {
        if (n != 16) fail("Auth v1.0 16-byte challenge signature length");
    }
    guest_send(0x00, 0x19, (uint8_t[]){ 0x00 }, 1);
    if (dock_guest_available()) fail("AckDevAuthenticationStatus received unexpected reply");
    digest("auth v1.0", packets);
}

/* The accessory info exchange an iPod runs after a non-IDPS identification
 * and authentication: GetAccessoryInfo (0x27) per info type, answered by
 * RetAccessoryInfo (0x28) starting with the echoed type. The capability
 * answer names the types the accessory supports, and the minimum lingo
 * version is answered for every lingo the identify mask declared (General,
 * Simple Remote, Display Remote and RF Tuner for the radio remote). */
static void test_accessory_info(void) {
    uint8_t data[256];
    unsigned n;
    static const struct { uint8_t type; const char *text; } str[] = {
        { 0x01, "iPod Radio Remote" }, { 0x06, "Apple Inc." }, { 0x07, "A1187" },
    };
    static const uint8_t lingos[] = { 0x00, 0x02, 0x03, 0x07 };

    guest_send(0x00, 0x27, (uint8_t[]){ 0x00 }, 1);
    if (expect(0x00, 0x28, "RetAccessoryInfo capabilities", data, &n)) {
        unsigned mask = n == 5 ? ((unsigned)data[1] << 24) | ((unsigned)data[2] << 16) |
                                 ((unsigned)data[3] << 8) | data[4] : 0;
        if (n != 5 || data[0] != 0x00) fail("accessory info capabilities payload");
        else if ((mask & 0x2fbu) != 0x2fbu) fail("accessory info capabilities mask");
        else if (mask & ~0x2fbu) fail("accessory advertises info types it does not answer");
    }
    for (unsigned i = 0; i < sizeof str / sizeof str[0]; i++) {
        guest_send(0x00, 0x27, (uint8_t[]){ str[i].type }, 1);
        if (expect(0x00, 0x28, str[i].text, data, &n)) {
            size_t len = strlen(str[i].text);
            if (n != len + 2 || data[0] != str[i].type || memcmp(data + 1, str[i].text, len) ||
                data[1 + len] != 0)
                fail("an accessory info string is not NUL-terminated text");
        }
    }
    for (unsigned i = 0; i < sizeof lingos; i++) {
        guest_send(0x00, 0x27, (uint8_t[]){ 0x03, lingos[i] }, 2);
        if (expect(0x00, 0x28, "RetAccessoryInfo lingo version", data, &n)) {
            if (n != 4 || data[0] != 0x03 || data[1] != lingos[i] || data[2] != 1 || data[3] != 0)
                fail("a declared lingo has no minimum version answer");
        }
    }
    guest_send(0x00, 0x27, (uint8_t[]){ 0x04 }, 1);
    if (expect(0x00, 0x28, "RetAccessoryInfo firmware", data, &n)) {
        if (n != 4 || data[0] != 0x04) fail("accessory firmware version payload");
    }
    guest_send(0x00, 0x27, (uint8_t[]){ 0x05 }, 1);
    if (expect(0x00, 0x28, "RetAccessoryInfo hardware", data, &n)) {
        if (n != 4 || data[0] != 0x05) fail("accessory hardware version payload");
    }
    guest_send(0x00, 0x27, (uint8_t[]){ 0x09 }, 1);
    if (expect(0x00, 0x28, "RetAccessoryInfo max payload", data, &n)) {
        unsigned mp = n == 3 ? ((unsigned)data[1] << 8) | data[2] : 0;
        if (n != 3 || data[0] != 0x09 || mp < 128 || mp > 506)
            fail("accessory incoming max payload size");
    }
    /* A type it does not advertise is refused, not left unanswered. */
    guest_send(0x00, 0x27, (uint8_t[]){ 0x02 }, 1);
    if (expect(0x00, 0x02, "ACK GetAccessoryInfo unsupported type", data, &n)) {
        if (n != 2 || data[0] != 0x04 || data[1] != 0x27)
            fail("an unsupported accessory info type is not refused");
    }
    /* The accessory may ask the iPod for the protocol version of any lingo
     * it declared. */
    for (unsigned i = 0; i < sizeof lingos; i++) {
        guest_send(0x00, 0x0f, (uint8_t[]){ lingos[i] }, 1);
        if (expect(0x00, 0x10, "ReturnLingoProtocolVersion", data, &n)) {
            if (n != 3 || data[0] != lingos[i] || data[1] != 1 || data[2] != 0)
                fail("a declared lingo has no protocol version answer");
        }
    }
    digest("accessory info", packets);
}

static void test_jack_priority_and_immediate_sync(void) {
    uint8_t data[256];
    unsigned n;

    /* Start detached within the 250 ms poll cache window, then turn FM on and
     * plug the 3.5mm jack while no USB host owns the bus: dock_guest_byte()
     * must sync immediately rather than dropping early guest iAP packets. */
    write_state("fm", "off\n0\n");
    unsetenv("PODIUM_DOCK_JACK");
    set_usb_source("0", "[Unknown] SDP DCP CDP BrickID");
    bridge_claimed = 0;
    dock_reset();
    dock_poll();
    if (dock_presented()) fail("detached baseline still presented");

    write_state("fm", "on\n87600\n");
    setenv("PODIUM_DOCK_JACK", "1", 1);
    if (!dock_presented()) fail("FM On with the jack in did not present the remote");
    guest_send(0x07, 0x01, NULL, 0);
    if (!dock_guest_available()) fail("jack did not sync before 250 ms poll");
    /* First packets in queue are IdentifyDeviceLingoes followed by RetTunerCaps. */
    if (!expect(0x00, 0x13, "Identify on immediate jack sync", data, &n)) return;
    if (!expect(0x07, 0x02, "RetTunerCaps on immediate jack sync", data, &n)) return;

    /* A data host withdraws presentation even when FM is On and the jack is in. */
    set_usb_source("1", "[SDP] SDP DCP CDP BrickID");
    if (dock_presented()) fail("USB host did not override jack presentation");
    set_usb_source("0", "[Unknown] SDP DCP CDP BrickID");
    unsetenv("PODIUM_DOCK_JACK");
    write_state("fm", "off\n0\n");
    dock_reset();
    digest("jack priority and immediate sync", packets);
}

/* Host work that runs per captured frame or per UART byte must stay off the
 * file system, and a paused tuner must not restart its capture source. */
static void test_poll_cost(void) {
    char path[300];
    int16_t frame[2];

    /* Inside the 50 ms role interval dock_poll() has no use for the USB owner. */
    write_state("fm", "off\n0\n");
    for (int i = 0; i < 3; i++) {       /* a busy host may stall one try past 50 ms */
        dock_reset();
        dock_poll();
        vbus_asks = 0;
        dock_poll();
        if (!vbus_asks) break;
    }
    if (vbus_asks) fail("dock_poll asked for the USB owner between role polls");

    /* The jack is read with the state files, not once per frame. */
    snprintf(path, sizeof path, "%s/jack", dir);
    setenv("PODIUM_JACK_FILE", path, 1);
    write_state("jack", "1\n");
    write_state("fm", "on\n98500\n");
    write_state("fm.pcm", "abcdabcd");
    write_state("fm-hw/power", "0\n");
    acc_reset();
    acc_refresh_now();
    if (strcmp(acc_source_name(), "fm")) fail("no tuner source with the jack in");
    write_state("jack", "0\n");
    if (!acc_capture_frame(frame)) fail("a captured frame re-read the jack file");
    write_state("jack", "1\n");

    /* After the guard closes a powered-off tuner, it stays closed until power returns. */
    usleep(1050000);
    acc_jack_guard();
    if (*acc_source_name()) fail("the guard left the source of a tuner that is off");
    acc_refresh_now();
    for (int i = 0; i < 600; i++) acc_capture_frame(frame);
    if (*acc_source_name()) fail("the source reopened while the tuner was still off");
    write_state("fm-hw/power", "1\n");
    acc_refresh_now();
    if (strcmp(acc_source_name(), "fm")) fail("the source did not reopen with tuner power");
    write_state("jack", "0\n");
    acc_jack_guard();
    if (*acc_source_name() || acc_capture_active()) fail("the guard missed the pulled plug");

    acc_reset();
    unsetenv("PODIUM_JACK_FILE");
    write_state("fm", "off\n0\n");
    write_state("fm-hw/power", "0\n");
    snprintf(path, sizeof path, "%s/fm.pcm", dir);
    unlink(path);
    digest("poll cost", packets);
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
    setenv("PODIUM_DOCK_JACK", "1", 1);   /* plug in the 3.5mm jack by default */
    {
        char ps[380];
        snprintf(ps_dir, sizeof ps_dir, "%s/ps", dir);
        mkdir(ps_dir, 0700);
        snprintf(ps, sizeof ps, "%s/y2-usb-presence", ps_dir);
        mkdir(ps, 0700);
        setenv("PODIUM_POWER_SUPPLY_DIR", ps_dir, 1);
        set_usb_source("0", "[Unknown] SDP DCP CDP BrickID");
    }
    set_usb_present("");

    test_detached();
    test_usb_role_classifier();
    test_usb_roles_and_transitions();
    test_identification();
    test_legacy_identification();
    test_auth_v1();
    test_accessory_info();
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
    test_poll_cost();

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
    printf("test-dock: ok (frame, identification, auth, accessory info, tuner, RDS, seek, jack, snapshot, USB roles)\n");
    return 0;
}
