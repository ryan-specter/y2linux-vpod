/* The guest's USB device controller on the Y2's real USB port.
 *
 * Linux's raw gadget (/dev/raw-gadget, raw_gadget.ko) hands user space the
 * musb-hdrc USB device controller: every control request and endpoint transfer
 * from the host computer goes to the guest's ARC controller model (dev_arc.c)
 * and back without interpreting SCSI, iTunes or HID payloads.
 *
 * Hardware endpoint remapping:
 *   Some guest firmwares (such as iPod retailOS Config 2) declare endpoints
 *   like 0x82 (EP2 IN) that musb-hdrc does not expose in that direction/index.
 *   After USB_RAW_IOCTL_RUN, bridge_connect() queries USB_RAW_IOCTL_EPS_INFO.
 *   When the guest returns a full configuration descriptor, we remap each
 *   endpoint's bEndpointAddress onto a compatible UDC slot, return the remapped
 *   descriptor to the host, and translate endpoint addresses bidirectionally
 *   for EP_ENABLE, CLEAR_FEATURE(ENDPOINT_HALT), and ep_write/ep_read.
 *
 * Non-goals: isochronous audio scheduling or parsing guest USB payloads.
 */
#define _GNU_SOURCE
#include "usb_bridge.h"
#include "cable.h"
#include "usb_role.h"
#include "dev.h"
#include "s5l8702.h"
#include "raw_gadget.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <pthread.h>
#include <signal.h>
#include <sys/eventfd.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "../devices/device.h"
#define BRIDGE_REQUEST IR_DEV_RUN_DIR "-usb-bridge"
#define RAW_DEVICE "/dev/raw-gadget"
/* The gadget controller the bridge binds: the Y2's musb port by default.
 * PODIUM_UDC_DRIVER / PODIUM_UDC_DEVICE name another one, so the same bridge
 * runs against a Linux machine's virtual controller (dummy_hcd's "dummy_udc",
 * "dummy_udc.0"), whose host side is a real USB stack: that is how a guest's
 * USB is tested without the player. */
static const char *udc_name(const char *env, const char *dflt) {
    const char *v = getenv(env);
    return v && *v ? v : dflt;
}
#define UDC_DRIVER udc_name("PODIUM_UDC_DRIVER", "musb-hdrc")
#if defined(IR_DEVICE_Y1_NUGGET) && IR_DEVICE_Y1_NUGGET
#define UDC_DEVICE udc_name("PODIUM_UDC_DEVICE", IR_DEV_UDC_NAME)
#else
#define UDC_DEVICE udc_name("PODIUM_UDC_DEVICE", "musb-hdrc.4.auto")
#endif
#define GUEST_ANSWER_MS 5000        /* stall EP0 if guest does not respond within 5 s */
/* Class/vendor housekeeping (HID SET_IDLE, SET_PROTOCOL) is something a
 * guest's stack may simply not implement. Waiting the full 5 s for it is as
 * long as a computer's control-transfer timeout, so "this guest ignores the
 * request" became "the device stopped answering": the host gave up and reset
 * the port before it ever read a report. Ask briefly, then answer the request
 * the way a device with a default implementation would. */
#define CLASS_ANSWER_MS 300
#define MAX_EP0 4096
#define MAX_EPS 16
#define MAX_CFGS 4

/* 1 while the raw gadget was initialised at high speed. The guest's
 * descriptors are written for a full-speed iPod (bulk max packet 64), so the
 * bridge raises the host-visible bulk size to 512 and makes the device
 * descriptor say USB 2.0. The guest still sees its own 64-byte endpoints;
 * only the computer's view and the controller's packet size change. */
static int g_high_speed;
/* Retry governors. A Mac that attaches while the controller is still held by
 * the platform can make INIT or RUN fail; retrying four times a second turns
 * that transient into a configfs/probe storm that starves the guest's audio
 * thread. Back off instead, and try again immediately when the guest asks. */
static time_t g_start_retry_at, g_start_delay;
static time_t g_run_retry_at, g_run_delay;

#define BRIDGE_LOG IR_DEV_DATA_DIR "/logs/usb-bridge.log"
/* Present while the guest's own USB stack has its disk medium ready (the
 * Connected / Do not disconnect screen). The front end's wedge guard reads
 * it: that screen ignores keys on purpose, so a key with no redraw there
 * must not restart the guest and drop the host's mount. Removed on eject,
 * medium-not-present, and whenever the bridge stops. */
#define BRIDGE_DISK_STATE "/run/podium/guest-usb-disk"
/* Written when a computer sends Apple's vendor SCSI firmware stream (0xC6).
 * Repartition (0x94) means restore; a firmware upload followed by START STOP
 * UNIT means update. The conduit stops the guest and runs the matching
 * on-device flow. */
#define APPLE_RESTORE_REQUEST "/run/podium/usb-restore-request"
#define APPLE_UPDATE_REQUEST "/run/podium/usb-update-request"

/* The selected iPod profile's USB product id. The retail guest's device
 * descriptor is a template: it carries idProduct 0x1200 and 255 configurations
 * until the firmware patches it, and a host that reads those placeholder
 * values may not bind its mass-storage driver to the right model. The disk and
 * the SysInfo already come from /data/podium, so the port uses the same
 * selection here. Reads only; returns the generic iPod Video id when the file
 * is absent or names a non-Apple guest (Rockbox). */
static void read_trim(const char *path, char *out, size_t n) {
    FILE *f = fopen(path, "r");
    if (!f) { out[0] = 0; return; }
    if (!fgets(out, (int)n, f)) out[0] = 0;
    fclose(f);
    char *p = out;
    while (*p == ' ' || *p == '\t') p++;
    memmove(out, p, strlen(p) + 1);
    size_t l = strlen(out);
    while (l && (out[l - 1] == '\n' || out[l - 1] == '\r' || out[l - 1] == ' '))
        out[--l] = 0;
}

static unsigned selected_product_id(void) {
    char id[32] = "";
    read_trim("/data/podium/usb-identity", id, sizeof id);
    if (!id[0] || !strcmp(id, "auto"))
        read_trim("/data/podium/guest/identity", id, sizeof id);
    if (strstr(id, "real")) return 0x1261;   /* the captured Classic identity */
    if (strstr(id, "classic")) return 0x1261;
    if (strstr(id, "photo")) return 0x1204;
    if (strstr(id, "nano3")) return 0x1262;
    if (strstr(id, "nano4")) return 0x1263;
    if (strstr(id, "nano5")) return 0x1265;
    if (strstr(id, "video")) return 0x1209;
    return 0x1209;
}

/* Correct the guest's device descriptor only where it is still the firmware's
 * unpatched template (idProduct 0x1200 or 255 configurations). A retail
 * firmware that has run its own USB setup already names its real model
 * (05ac:1209 for the Video) and its two configurations, and a sync host must
 * see exactly that: rewriting it to another model made the descriptor disagree
 * with the guest's own SCSI and SysInfoExtended answers, so Finder and iTunes
 * could not decide what the iPod was. The high-speed fix-up below always runs,
 * because the controller's speed is the bridge's, not the guest's. */
static void patch_device_descriptor(uint8_t *d, uint32_t n) {
    if (n < 18 || d[1] != USB_DT_DEVICE) return;
    unsigned old_vid = d[8] | (d[9] << 8);
    unsigned old_pid = d[10] | (d[11] << 8);
    unsigned old_bcd = d[12] | (d[13] << 8);
    int placeholder = old_vid != 0x05ac || old_pid == 0x1200 || d[17] == 0 || d[17] == 255;
    if (placeholder) {
        unsigned pid = selected_product_id();
        usb_bridge_log("guest device descriptor %04x:%04x bcd %04x configs %u is the template; presenting 05ac:%04x configs 2",
                       old_vid, old_pid, old_bcd, d[17], pid);
        d[8] = 0xac;
        d[9] = 0x05;
        d[10] = (uint8_t)(pid & 0xFF);
        d[11] = (uint8_t)(pid >> 8);
        d[12] = 0x01;                   /* bcdDevice 1.00, as a real iPod */
        d[13] = 0x00;
        d[17] = 2;                      /* the retail OS declares two */
    } else {
        /* The guest named its own model, so the port presents exactly that.
         * The identity files still decide what the disk's SysInfo and the
         * fallback presentation say, and a computer reads both; when they
         * name another product id the device is two iPods at once, which is
         * the state that leaves Finder with a mountable disk it will not
         * offer to sync. Say it in the log instead of silently picking one. */
        unsigned want = selected_product_id();
        if (old_vid == 0x05ac && old_pid != want)
            usb_bridge_log("guest device descriptor %04x:%04x bcd %04x configs %u; presented as the guest gave it, "
                           "but the identity files name %04x: descriptor, Checkpoint and SysInfo disagree",
                           old_vid, old_pid, old_bcd, d[17], want);
        else
            usb_bridge_log("guest device descriptor %04x:%04x bcd %04x configs %u; presented as the guest gave it",
                           old_vid, old_pid, old_bcd, d[17]);
    }
    if (g_high_speed) {
        /* A high-speed device must advertise USB 2.0 and a 64-byte EP0. The
         * guest's device descriptor is a full-speed template; leaving 1.10
         * and a smaller EP0 in place makes the host's enumeration disagree
         * with the speed the controller is actually running at. */
        d[2] = 0x00;
        d[3] = 0x02;
        if (d[7] < 64) d[7] = 64;
    }
}

/* Log one line to stderr and append to BRIDGE_LOG with timestamp. */
void usb_bridge_log(const char *fmt, ...) {
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fprintf(stderr, "usb bridge: %s\n", line);
    FILE *f = fopen(BRIDGE_LOG, "a");
    if (f) {
        fprintf(f, "%ld %s\n", (long)time(NULL), line);
        fclose(f);
    }
}

/* This session's disk state as bridge_disk_state() last set it: 1 while the
 * guest has its medium ready, 0 when not, -1 before the first change. The
 * bus-reset decision reads this, not BRIDGE_DISK_STATE: a runner that was
 * killed (the wedge guard, a forced stop, a crash) leaves the file behind,
 * and the next runner then ignored the computer's first bus reset, so the
 * guest's controller never armed its control endpoint and the computer's
 * GET_DESCRIPTOR timed out until the cable was pulled (USB rig, 2026-12-21,
 * Rockbox 6G after a killed run). */
static int g_disk_on = -1;

/* Record whether the guest's disk is ready, in g_disk_on and in
 * BRIDGE_DISK_STATE for the front end. Repeated values write nothing. */
static void bridge_disk_state(int on)
{
    if (g_disk_on == on) return;
    g_disk_on = on;
    if (on) {
        FILE *f = fopen(BRIDGE_DISK_STATE, "w");
        if (f) fclose(f);
    } else {
        unlink(BRIDGE_DISK_STATE);
    }
}

/* ---- event queue to the runner's thread ---- */
enum { EV_CONNECT, EV_RESET, EV_SETUP, EV_EP_DONE, EV_DISCONNECT };
struct event {
    int type, ep, in, local;
    unsigned token;            /* host control request this setup belongs to */
    uint8_t setup[8];
    uint8_t *data;
    uint32_t len;
    struct event *next;
};
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct event *g_head, *g_tail;

/* Halts set on the Y2's controller for a guest stall, per endpoint and
 * direction, that only the computer may lift.  Touched only from the guest
 * thread (EPCTRL writes) and cleared on a bus reset, which lifts every halt. */
static int g_host_lifts_halt[16][2];
/* The Apple identity page the computer asked for in the last command block
 * (INQUIRY with EVPD=1), or -1.  Set and read on the guest thread only; it
 * lets the bridge log what the guest answered for that page, which is the
 * one fact that separates "the guest refused the page" from "the answer was
 * lost on the way". */
static int g_evpd_page = -1;
/* The SCSI opcode and tag of the last command block the computer sent, or -1
 * before the first one.  Set and read on the guest thread only.  A failed CSW
 * is logged with them, and the guest's answers to REQUEST SENSE and READ
 * CAPACITY are decoded by them: "status 1" alone does not say which command
 * the guest refused, nor why. */
static int g_cbw_op = -1;
static uint32_t g_cbw_tag;
/* The data-in length the last command block asked for (dCBWDataTransferLength
 * when the computer reads data, 0 otherwise) and a count of command blocks so
 * the guest side can tell a new data stage from the one before it. Set and
 * read on the guest thread only. The Classic's USB stack splits a 4096-byte
 * read into transfers of its own size (960 bytes on a 64-byte full-speed
 * endpoint); the bridge needs the length the computer will actually read so
 * a guest transfer boundary never ends the computer's data stage early. */
static uint32_t g_cbw_in_len;
static uint32_t g_cbw_seq;
/* Apple firmware upload (C6) handled locally: it must never reach the guest's
 * ATA path, where its LBA 0x3f writes would hit the visible FAT32 volume. */
static int g_apple_upload;
static int g_apple_restore;
/* A computer's eject (START STOP UNIT, LoEj=1, Start=0) is answered by the
 * guest before the bridge lets go: 1 while that command waits for the
 * guest's CSW, then the monotonic time the CSW went out. The bridge request
 * is withdrawn EJECT_GRACE_MS after that, so the computer receives "good"
 * status for its eject. Withdrawing on the command block itself took the
 * bus down under the guest's answer: Linux logged the eject as DID_ERROR
 * (2026-12-20 rig), which a Mac reports as a disk not ejected properly.
 * Set and read on the guest thread only. */
#define EJECT_GRACE_MS 300
#define EJECT_ANSWER_MS 300          /* a guest silent this long gets a good status for us */
static int g_eject_wait_csw;
static uint32_t g_eject_tag;
static long long g_eject_cbw_at, g_eject_csw_at;
static uint32_t g_apple_data_left;
static uint32_t g_apple_csw_tag;
static int g_apple_csw_pending;
/* WRITE BUFFER (0x3b) OUT data capture: iTunes sets the iPod clock with a
 * 12-byte civil-calendar payload. The guest still receives the transfer; the
 * bridge also decodes it so the Y2 host clock (and RTC) follow the sync. */
static int g_wb_pending;
static uint32_t g_wb_have;
static uint8_t g_wb_buf[12];


static int g_fd = -1, g_running;
static int g_wake_fd = -1;              /* eventfd: an event is queued for the guest */

/* The eventfd a sleeping guest core waits on; created on first use. */
int usb_bridge_wake_fd(void) {
    if (g_wake_fd < 0) g_wake_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    return g_wake_fd;
}

/* One unlocked load: the pointer is written under g_lock by the bridge's
 * threads and only ever drained by the guest thread, so a stale zero means
 * the event is seen on the next check, never lost. */
static int ctl_pending(void);
static volatile int g_abandon_pending;
int usb_bridge_pending(void) {
    return __atomic_load_n(&g_head, __ATOMIC_ACQUIRE) != NULL || ctl_pending();
}

/* Queue an event for the guest thread and wake it if its core is asleep.
 * Before the wake, each event waited for the runner's 5 ms housekeeping, and
 * a disk command crosses three of them (command, data, status): that was
 * most of the ~14 ms a command took and why a host mounted the guest's
 * volume slowly. */
static void post(struct event e) {
    struct event *n = malloc(sizeof *n);
    if (!n) { free(e.data); return; }
    *n = e;
    n->next = NULL;
    pthread_mutex_lock(&g_lock);
    if (!__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        pthread_mutex_unlock(&g_lock);
        free(e.data);
        free(n);
        return;
    }
    if (g_tail) g_tail->next = n; else __atomic_store_n(&g_head, n, __ATOMIC_RELEASE);
    g_tail = n;
    pthread_mutex_unlock(&g_lock);
    int fd = usb_bridge_wake_fd();
    if (fd >= 0) { uint64_t one = 1; ssize_t w = write(fd, &one, sizeof one); (void)w; }
}

/* Spawn a bridge thread with signals blocked so runner timer/SIGILL stay on CPU thread. */
static void spawn(pthread_t *t, void *(*fn)(void *), void *arg) {
    sigset_t all, old;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &old);
    pthread_create(t, NULL, fn, arg);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
}

/* ---- bridge state ---- */
/* The guest's device controller (see usb_bridge.h): the iPod Video's ARC core
 * unless the machine installed another before its guest ran. */
static const struct usb_bridge_controller g_arc = {
    arc_connect, arc_disconnect, arc_reset, arc_setup, arc_ep_done, arc_connected,
    NULL, NULL, NULL,
};
static const struct usb_bridge_controller *g_ctl = &g_arc;
void usb_bridge_set_controller(const struct usb_bridge_controller *c) { g_ctl = c ? c : &g_arc; }
static int ctl_pending(void) {
    return __atomic_load_n(&g_abandon_pending, __ATOMIC_ACQUIRE) ||
           (g_ctl->pending ? g_ctl->pending() : 0);
}

static int g_bus;                   /* RUN issued: pull-up is on the bus */
static int g_guest_run;             /* guest USBCMD.RUN */
static long long g_run_off_at;      /* monotonic ms USBCMD.RUN cleared while on bus */
static long long g_opened_ms;       /* monotonic ms the bridge opened */
static int g_run_warned;            /* the 20 s no-RUN message was logged */
static void bridge_connect(void);

/* The kernel's power supplies. Overridable so the cable decision can be
 * tested without a player. */
static const char *power_supply_dir(void) {
    const char *dir = getenv("PODIUM_POWER_SUPPLY_DIR");
    return dir && dir[0] ? dir : "/sys/class/power_supply";
}

/* One power supply's online state: 1 powered, 0 not, -1 when the supply has
 * no online attribute (a battery, for example). */
static int supply_online(const char *name) {
    char path[320], b[8];
    int fd;
    ssize_t n;

    snprintf(path, sizeof path, "%s/%s/online", power_supply_dir(), name);
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0)
        return -1;
    b[n] = 0;
    return b[0] == '1' ? 1 : 0;
}

/* 1 while the kernel's battery reports it is being charged, 0 while it
 * reports discharging, -1 when the status is missing or unknown. This is the
 * second opinion for the platform supply below: that supply is written by the
 * USB daemon a guest session pauses, so it can stay at "powered" after an
 * unplug, while the kernel's charger keeps the battery status current. It is
 * never preferred over a live charger supply, because a battery under a heavy
 * load can discharge with the cable still in. */
static int battery_discharging(void) {
    char b[32];
    int fd;
    ssize_t n;

    char path[320];

    snprintf(path, sizeof path, "%s/BAT0/status", power_supply_dir());
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0)
        return -1;
    b[n] = 0;
    if (!strncmp(b, "Discharging", 11))
        return 1;
    if (!strncmp(b, "Charging", 8) || !strncmp(b, "Full", 4) ||
        !strncmp(b, "Not charging", 12))
        return 0;
    return -1;
}

/* 1 while USB power is on the port (a computer or a charger), 0 when the
 * cable is out. The kernel's own charger and USB supplies are read first:
 * they keep updating while a guest session has paused the platform's USB
 * daemon. The platform's y2-usb-presence supply is written by that paused
 * daemon, so it can stay frozen at 1 after an unplug, which kept the guest
 * on its charging screen and its "Do not disconnect" screen after the cable
 * was gone. It remains the fallback for a kernel without the other supplies.
 * A missing supply reads as present, so a board with no supply never ends a
 * session. PODIUM_USB_CABLE=0/1 simulates the cable itself for a test or a
 * front end without the supply; PODIUM_USB_PRESENT is the separate
 * host-detect pin (A4), not this. */
/* The run-time cable switch read by usb_bridge_cable(); see there. */
#define USB_CABLE_SIM_FILE "/run/podium/usb-cable-sim"

/* The platform's charger can re-detect its own gadget pull-up as BC1.1 and
 * leave the USB supplies online right after an unplug, so a single cable-out
 * sample can flip back to "in" before the guest's 1.5 s power tick reads it.
 * Keep the unplug visible long enough for that tick to drive L5 high; the
 * guest then leaves its "OK to Disconnect" screen even if the supplies lie. */
static long long bridge_now_ms(void);
static long long g_cable_out_until;
/* Cable sense is debounced: during a port role handoff the charger detects
 * its own pull-up for a moment and can report Discharging before it settles.
 * One such sample must not end the guest's USB session; 1.5 s is longer than
 * the transient and shorter than a person noticing an unplug. */
static long long g_cable_out_at;
#define CABLE_OUT_DEBOUNCE_MS 1500
/* BC1.1 can report [Unknown] for a moment while a Mac reconfigures the port;
 * tearing the bridge down on the first non-SDP/CDP sample disconnects Rockbox
 * mid-enumeration and the emulator restarts the guest in a loop. */
static long long g_host_lost_at;
#define HOST_LOST_DEBOUNCE_MS 2500

int usb_bridge_cable(void) {
    const char *sim = getenv("PODIUM_USB_CABLE");
    DIR *d;
    struct dirent *e;
    int seen = 0;
    int v;

    if (sim && (sim[0] == '0' || sim[0] == '1') && !sim[1])
        return sim[0] == '1';
    /* The same switch at run time, for a test that unplugs and replugs a
     * running guest without a hand on the cable: "0" or "1" in this tmpfs
     * file overrides the supplies until the file is removed. A missing or
     * unreadable file changes nothing. */
    {
        int fd = open(USB_CABLE_SIM_FILE, O_RDONLY);
        if (fd >= 0) {
            char c = 0;
            ssize_t got = read(fd, &c, 1);
            close(fd);
            if (got == 1 && (c == '0' || c == '1'))
                return c == '1';
        }
    }
    if (g_cable_out_until && bridge_now_ms() < g_cable_out_until)
        return 0;
    d = opendir(power_supply_dir());
    if (d) {
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "y2-usb-presence"))
                continue;
            v = supply_online(e->d_name);
            if (v < 0)
                continue;
            seen = 1;
            if (v) {
                closedir(d);
                return 1;
            }
        }
        closedir(d);
    }
    if (seen) {
        /* A zero on another supply does not prove the cable is out. On the
         * Y2, y2-usb-input/online reads 0 while y2-usb-presence/online reads
         * 1, and the old early return here kept the bridge from starting.
         * The presence value is the USB witness; a discharging battery still
         * overrides a presence bit that a paused daemon left at 1. */
        v = supply_online("y2-usb-presence");
        if (v == 1 && battery_discharging() != 1)
            return 1;
        return 0;
    }
    v = supply_online("y2-usb-presence");
    /* Without another live supply the platform's value is the only witness,
     * and it is the one a paused daemon can freeze at 1. The battery's own
     * status breaks that tie: it is still updating when the platform is not. */
    if (v == 1 && battery_discharging() == 1)
        return 0;
    return v < 0 ? 1 : v;
}

/* Cable sense lines for all supported guests:
 *   L4 high  USB host attached (retailOS ARC driver detect)
 *   A4 low   USB host attached (Rockbox PP502x port A bit 4)
 * L5, the power model's USB-power pin, is not set here: dev_i2c.c owns
 * the power pins, and one pin with two owners is how the two sides drift
 * apart. */
static volatile int g_touch;          /* a wheel touch to wake the guest, see bridge_start() */
static void cable(int in) {
    gpio_set_input(11, 4, in);
    gpio_set_input(0, 4, !in);
}
static pthread_t g_ctrl;
static volatile int g_ctrl_alive;   /* g_ctrl was started and not yet joined */
static volatile int g_ctrl_active;  /* a control thread is still running (maybe detached) */

/* EP0 guest response synchronization. */
enum { ANS_NONE, ANS_IN, ANS_ACK, ANS_STALL };
static pthread_mutex_t g_ans_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_ans_cond = PTHREAD_COND_INITIALIZER;
static int g_ans;
static uint8_t g_ans_data[MAX_EP0];
static uint32_t g_ans_len;
/* One control request at a time.  A guest answer that arrives after the
 * bridge has already answered the host itself must not be taken as the
 * answer to the next request: that made a late GET_MAX_LUN response look
 * like the reply to the following descriptor read. */
static unsigned g_req_serial, g_ans_serial, g_wait_token;
static int g_ans_was_guest, g_last_answer_guest;

/* Cached guest configuration descriptors (keyed by bConfigurationValue). */
struct cached_cfg {
    int valid;
    uint8_t value;
    uint8_t raw[MAX_EP0];
    uint32_t len;
    struct usb_bridge_ep_map map[MAX_EPS];
    int n_map;
};
static struct cached_cfg g_cfgs[MAX_CFGS];
static struct usb_bridge_ep_cap g_udc_caps[USB_RAW_EPS_NUM_MAX];
static int g_udc_n;

/* Per-endpoint worker thread (keyed by guest endpoint number and direction). */
struct ep_thread {
    int used, ep, in, handle;
    /* The raw-gadget handle this endpoint last enabled.  `handle` is cleared
     * when a transfer fails so the worker waits for a new enable, but the
     * controller may still have the endpoint enabled: the handle is what
     * EP_DISABLE needs.  Keeping it separately is what lets configure() clear
     * an endpoint that answered EBUSY after a bus reset. */
    int last_handle;
    uint8_t host_addr;
    uint8_t attr;               /* endpoint transfer type, including bulk/int */
    uint16_t maxpacket;         /* UDC endpoint packet size, for pacing IN data */
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    int job;
    uint8_t *data;
    uint32_t len;
    uint32_t *chunks;           /* guest TD lengths, in order */
    int nchunks;
    volatile int in_io;         /* the worker is inside an EP_READ/EP_WRITE */
    volatile int flush;         /* a bus reset ended the transfer in flight: drop it */
    /* An IN job is between being taken from `job` and its last EP_WRITE
     * returning (set under `lock` with the take, so there is no moment when
     * neither `job` nor this is set).  `in_io` alone drops to 0 before the
     * first write and between packets, which is where a guest stall could
     * otherwise overtake its own data. */
    volatile int sending;
};
static struct ep_thread g_eps[MAX_EPS];

/* The signal that pulls an endpoint worker out of a transfer the controller
 * will never finish. Workers start with every signal blocked (spawn) and
 * unblock only this one. */
#define EP_WAKE_SIG (SIGRTMIN + 4)
static __thread struct ep_thread *tl_ep;   /* the endpoint this worker serves */

/* Empty on purpose: delivering the signal is the whole effect. Installed
 * without SA_RESTART, so a blocked raw-gadget EP_READ/EP_WRITE returns EINTR,
 * and raw_gadget dequeues its request on the way out. */
static void ep_wake(int sig) { (void)sig; }

/* Interrupt every endpoint transfer still waiting on the controller after a
 * bus reset. A host that re-enumerates mid-session (a disconnect and
 * reconnect, or a reset after a timeout) leaves the request the worker queued
 * before the reset orphaned: musb neither completes nor aborts it, the worker
 * stays blocked, and the reused endpoint never reads the computer's next
 * command block. The computer then timed out and reset again every 20 s, with
 * no disk, until the guest was restarted. Dequeuing it lets the worker re-arm
 * on the endpoint configure() hands back. A bulk-IN transfer the guest had
 * queued (a reply or CSW to a command the computer has abandoned) is dropped,
 * as a real controller's reset drops it. Runs on the control thread. */
/* Install the no-op handler for EP_WAKE_SIG once, process-wide. Without a
 * handler the signal's default action would end the whole runner; with one
 * (and no SA_RESTART) a blocked raw-gadget ioctl returns EINTR instead. */
static void wake_handler_install(void) {
    static int installed;
    if (installed) return;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = ep_wake;
    sigemptyset(&sa.sa_mask);
    sigaction(EP_WAKE_SIG, &sa, NULL);
    installed = 1;
}

static void ep_unblock(int in_only) {
    wake_handler_install();
    for (int k = 0; k < MAX_EPS; k++) {
        struct ep_thread *t = &g_eps[k];
        if (!__atomic_load_n(&g_running, __ATOMIC_ACQUIRE))
            return;
        if (!t->used || (in_only && !t->in)) continue;
        int active;
        pthread_mutex_lock(&t->lock);
        if (t->in && t->job) {           /* queued for the old enumeration */
            free(t->data); free(t->chunks);
            t->data = NULL; t->chunks = NULL; t->nchunks = 0; t->job = 0;
        }
        /* Check sending alongside in_io: a worker that dequeued its IN job
         * but has not yet entered ep_io() still owns a pre-reset transfer. */
        active = t->in_io || (t->in && t->sending);
        if (active)
            __atomic_store_n(&t->flush, 1, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&t->lock);
        if (!active) continue;
        /* Signal until the worker is out: one sent just before it entered
         * the ioctl would otherwise be lost. 100 ms at most. */
        for (int i = 0; i < 20 && t->in_io &&
                        __atomic_load_n(&g_running, __ATOMIC_ACQUIRE); i++) {
            pthread_kill(t->thread, EP_WAKE_SIG);
            usleep(5000);
        }
        usb_bridge_log("endpoint %02x: the transfer from before the reset %s",
                       t->host_addr, t->in_io ? "is still pending" : "was dequeued");
    }
}
static uint32_t g_early_read[16];   /* reads primed before SET_CONFIGURATION */

static int ep_supports_xfer(const struct usb_bridge_ep_cap *c, uint8_t attr) {
    switch (attr & USB_ENDPOINT_XFERTYPE_MASK) {
    case USB_ENDPOINT_XFER_BULK: return c->type_bulk;
    case USB_ENDPOINT_XFER_INT:  return c->type_int;
    case USB_ENDPOINT_XFER_ISOC: return c->type_iso;
    default: return 0;
    }
}

/* Endpoints one interface may have that this function will map (the USB
 * specification allows 15 besides EP0; a composite function uses far fewer). */
#define RM_MAX_EP 16

/* One endpoint assigned inside an interface block: where it sits in the
 * block, the host address it gets, and the map entry to publish. */
struct rm_fix {
    uint32_t off;
    uint8_t addr;
    uint16_t maxp;
    struct usb_bridge_ep_map map;
};

/* Match active-altsetting endpoint descriptors against available UDC slots.
 *
 * Rewrites bEndpointAddress (and wMaxPacketSize if above UDC maxpacket) so the
 * host sees valid UDC addresses, and records the mapping for configure().
 *
 * A UDC has fewer endpoints than a composite function may ask for, and the
 * board's has fixed directions (ep1in, ep2out, ...). When one interface cannot
 * be served completely it is removed from the configuration instead of being
 * left half-enabled: a host that got, say, a Mass Storage interface whose bulk
 * OUT endpoint never enabled kept the interface, sent SCSI commands into a
 * dead pipe and never produced a disk, which is exactly the failure a computer
 * saw on 2026-12-03. Dropping the interface (and saying so in the log) leaves a
 * device the host can use for what is left, and tells the reader what the
 * guest wanted that the controller could not do.
 *
 * cfg[2..3] (wTotalLength) and cfg[4] (bNumInterfaces) are updated to the
 * surviving descriptors, so the caller must use the length in the header after
 * the call. Returns the number of endpoints mapped. */
int usb_bridge_remap_config(uint8_t *cfg, uint32_t cfg_len,
                            const struct usb_bridge_ep_cap *udc, int udc_n,
                            struct usb_bridge_ep_map *map_out, int max_map,
                            int high_speed) {
    uint8_t used[USB_RAW_EPS_NUM_MAX];
    uint16_t used_addr[2] = { 1u, 1u }; /* bit 0 reserved for EP0 */
    uint8_t drop[256];                  /* interfaces that cannot be served */
    int n_map = 0, kept_ifaces = 0;
    uint32_t w;

    if (!cfg || cfg_len < 9) return 0;
    if (udc_n > USB_RAW_EPS_NUM_MAX) udc_n = USB_RAW_EPS_NUM_MAX;
    memset(used, 0, sizeof used);
    memset(drop, 0, sizeof drop);

    /* Keep the addresses that alternate settings use out of the pool.
     *
     * Endpoints in an alt != 0 block are not remapped: the host only selects
     * those after SET_INTERFACE, and the audio class owns them, so the guest's
     * own number is the one the host will ask for. Without this reservation an
     * alt 0 endpoint can be handed a number an alternate setting already
     * declares. The iPod's second configuration has exactly that shape - the
     * audio streaming endpoint 0x81 lives in alt 1 and the HID interrupt pipe
     * asks for 0x82 - so a two-endpoint UDC could map the HID pipe onto 0x81
     * and produce a configuration with two endpoints at one address. A host
     * that parses the whole configuration before choosing one rejects that,
     * and macOS validates both of the iPod's configurations before it lists
     * the device as syncable, so the failure looks like "a disk, not an iPod"
     * rather than like a broken pipe. */
    {
        uint8_t alt = 0;
        for (uint32_t i = 9; i + 2 <= cfg_len && cfg[i] >= 2 && i + cfg[i] <= cfg_len;
             i += cfg[i]) {
            if (cfg[i + 1] == USB_DT_INTERFACE && cfg[i] >= 4) {
                alt = cfg[i + 3];
            } else if (alt != 0 && cfg[i + 1] == USB_DT_ENDPOINT && cfg[i] >= 7) {
                uint8_t a = cfg[i + 2];
                uint8_t n = a & USB_ENDPOINT_NUMBER_MASK;
                int in = (a & USB_ENDPOINT_DIR_MASK) != 0;
                if (n) used_addr[in] |= (uint16_t)(1u << n);
            }
        }
    }

    /* Compact in place: the config header stays, then every interface that
     * can be served is copied down over its predecessor. Reading and writing
     * the same buffer is safe because the write cursor never passes the read
     * cursor (a block only shrinks or stays the same size). */
    w = 9;
    for (uint32_t i = 9; i + 2 <= cfg_len && cfg[i] >= 2 && i + cfg[i] <= cfg_len; ) {
        uint32_t start = i, end;
        uint8_t iface, alt;
        struct rm_fix fix[RM_MAX_EP];
        uint8_t s_used[USB_RAW_EPS_NUM_MAX];
        uint16_t s_addr[2];
        int nf = 0, ok = 1;

        if (cfg[i + 1] != USB_DT_INTERFACE || cfg[i] < 9) {
            i += cfg[i];                /* a stray descriptor: not ours to move */
            continue;
        }
        iface = cfg[i + 2];
        alt = cfg[i + 3];
        for (end = start + cfg[start]; end + 2 <= cfg_len && cfg[end] >= 2;
             end += cfg[end]) {
            if (end + cfg[end] > cfg_len) { end = cfg_len; break; }
            if (cfg[end + 1] == USB_DT_INTERFACE) break;
        }
        if (drop[iface]) {              /* another altsetting already failed */
            i = end;
            continue;
        }
        /* bInterfaceClass of this interface (the descriptor header is
         * start: bLength, bDescriptorType, bInterfaceNumber, bAlternateSetting,
         * bNumEndpoints, bInterfaceClass). A malformed header shorter than
         * that is not read past its end. Mass storage is 0x08. */
        const uint8_t iface_class = start + 5 < end ? cfg[start + 5] : 0;

        /* Try this interface's endpoints on a scratch copy of the slot state,
         * so a failure leaves the slots free for the interfaces after it. */
        memcpy(s_used, used, sizeof used);
        s_addr[0] = used_addr[0];
        s_addr[1] = used_addr[1];
        for (uint32_t o = start + cfg[start]; o + 2 <= end; o += cfg[o]) {
            uint8_t *d = cfg + o;
            uint8_t g_addr, g_ep, attr, h_addr;
            uint16_t maxp;
            int in, pick = -1;

            if (d[1] != USB_DT_ENDPOINT || d[0] < 7 || alt != 0) continue;
            g_addr = d[2];
            g_ep = g_addr & USB_ENDPOINT_NUMBER_MASK;
            in = (g_addr & USB_ENDPOINT_DIR_MASK) != 0;
            attr = d[3];
            maxp = (uint16_t)d[4] | ((uint16_t)d[5] << 8);
            h_addr = g_addr;

            if (udc && udc_n > 0) {
                /* Pass 1: the guest's own endpoint number, if it is free. */
                for (int k = 0; k < udc_n; k++) {
                    if (s_used[k]) continue;
                    if (!(in ? udc[k].dir_in : udc[k].dir_out)) continue;
                    if (!ep_supports_xfer(&udc[k], attr)) continue;
                    /* A fixed-address slot whose number an alternate setting
                     * already declares cannot be used: the descriptor the
                     * host reads would name that address twice. A UDC slot
                     * with ANY address can still be numbered around it. */
                    if (udc[k].addr != USB_RAW_EP_ADDR_ANY && udc[k].addr < 16 &&
                        (s_addr[in] & (1u << udc[k].addr)))
                        continue;
                    if (udc[k].addr == g_ep ||
                        (udc[k].addr == USB_RAW_EP_ADDR_ANY && !(s_addr[in] & (1u << g_ep)))) {
                        pick = k;
                        break;
                    }
                }
                /* Pass 2: any free endpoint that can do this direction and
                 * transfer type; the host sees the address it ends up on. */
                if (pick < 0) {
                    for (int k = 0; k < udc_n; k++) {
                        if (s_used[k]) continue;
                        if (!(in ? udc[k].dir_in : udc[k].dir_out)) continue;
                        if (!ep_supports_xfer(&udc[k], attr)) continue;
                        if (udc[k].addr != USB_RAW_EP_ADDR_ANY && udc[k].addr < 16 &&
                            (s_addr[in] & (1u << udc[k].addr)))
                            continue;
                        pick = k;
                        break;
                    }
                }
                if (pick < 0) {
                    ok = 0;
                    usb_bridge_log("cfg drop: interface %u endpoint %02x (%s %s) has no "
                                   "UDC endpoint left", iface, g_addr,
                                   in ? "in" : "out",
                                   (attr & USB_ENDPOINT_XFERTYPE_MASK) == USB_ENDPOINT_XFER_INT
                                       ? "int" : (attr & USB_ENDPOINT_XFERTYPE_MASK) == USB_ENDPOINT_XFER_ISOC
                                             ? "iso" : "bulk");
                    break;
                }
                uint8_t num = udc[pick].addr;
                s_used[pick] = 1;
                if (num == USB_RAW_EP_ADDR_ANY || num == 0 || num > 15) {
                    num = g_ep;
                    if (num == 0 || (s_addr[in] & (1u << num))) {
                        for (uint8_t a = 1; a < 16; a++) {
                            if (!(s_addr[in] & (1u << a))) { num = a; break; }
                        }
                    }
                }
                if (num == 0 || num > 15) {  /* every number taken */
                    ok = 0;
                    break;
                }
                s_addr[in] |= (uint16_t)(1u << num);
                h_addr = (uint8_t)((in ? USB_DIR_IN : USB_DIR_OUT) | num);
                /* High-speed bulk endpoints are 512 bytes; the guest's
                 * full-speed 64-byte value is not valid on this controller
                 * and macOS would bind the interface but refuse its pipes. */
                if (high_speed && (attr & USB_ENDPOINT_XFERTYPE_MASK) == USB_ENDPOINT_XFER_BULK &&
                    maxp < 512 && (pick < 0 || udc[pick].maxpacket == 0 || udc[pick].maxpacket >= 512))
                    maxp = 512;
                if (udc[pick].maxpacket > 0 && maxp > udc[pick].maxpacket)
                    maxp = udc[pick].maxpacket;
            }
            if (nf >= RM_MAX_EP) { ok = 0; break; }
            fix[nf].off = o - start;
            fix[nf].addr = h_addr;
            fix[nf].maxp = maxp;
            fix[nf].map.guest_addr = g_addr;
            fix[nf].map.host_addr = h_addr;
            fix[nf].map.attr = attr;
            fix[nf].map.maxpacket = maxp;
            fix[nf].map.interval = d[6];
            fix[nf].map.iface = iface;
            fix[nf].map.altsetting = alt;
            nf++;
        }
        if (!ok) {
            drop[iface] = 1;
            /* A dropped mass-storage interface leaves the computer a device
             * with no disk: nothing can sync, and a firmware that retries its
             * USB init can end up resetting itself in a loop. Say it in one
             * recognisable line so the daemon can present Linux's disk
             * instead of a guest the host cannot use. */
            if (iface_class == 0x08)
                usb_bridge_log("cfg drop: the guest's mass-storage interface cannot be served; "
                               "the computer will see no disk");
            i = end;
            continue;
        }

        /* The interface can be served: keep its slot assignments, move it
         * down and patch the endpoint descriptors in the moved copy. */
        memcpy(used, s_used, sizeof used);
        used_addr[0] = s_addr[0];
        used_addr[1] = s_addr[1];
        memmove(cfg + w, cfg + start, end - start);
        for (int k = 0; k < nf; k++) {
            uint8_t *d = cfg + w + fix[k].off;
            d[2] = fix[k].addr;
            d[4] = (uint8_t)(fix[k].maxp & 0xffu);
            d[5] = (uint8_t)((fix[k].maxp >> 8) & 0xffu);
            if (map_out && n_map < max_map) map_out[n_map++] = fix[k].map;
        }
        if (alt == 0) kept_ifaces++;
        w += end - start;
        i = end;
    }
    cfg[2] = (uint8_t)(w & 0xffu);
    cfg[3] = (uint8_t)((w >> 8) & 0xffu);
    cfg[4] = (uint8_t)kept_ifaces;
    return n_map;
}

/* Log a configuration's interface and endpoint layout as the host receives
 * it. This is the one place that says what a computer was actually given: a
 * sync host's decision depends on the interface classes, their endpoint types
 * and the endpoint addresses, and a remapped or dropped interface is invisible
 * in every other log line. `podium-usb view` shows Linux's own gadget, not the
 * guest's. */
static void log_config_layout(uint8_t val, const uint8_t *cfg, uint32_t len) {
    for (uint32_t i = 9; i + 2 <= len && cfg[i] >= 2 && i + cfg[i] <= len;
         i += cfg[i]) {
        if (cfg[i + 1] == USB_DT_INTERFACE && cfg[i] >= 9) {
            usb_bridge_log("cfg %u: iface %u alt %u class %02x/%02x/%02x, %u endpoints",
                           val, cfg[i + 2], cfg[i + 3], cfg[i + 5], cfg[i + 6],
                           cfg[i + 7], cfg[i + 4]);
        } else if (cfg[i + 1] == USB_DT_ENDPOINT && cfg[i] >= 7) {
            uint8_t a = cfg[i + 2];
            unsigned type = cfg[i + 3] & USB_ENDPOINT_XFERTYPE_MASK;
            const char *kind = type == USB_ENDPOINT_XFER_BULK ? "bulk"
                             : type == USB_ENDPOINT_XFER_INT  ? "int"
                             : type == USB_ENDPOINT_XFER_ISOC ? "iso" : "other";
            usb_bridge_log("cfg %u:   ep %02x %s %s maxp %u interval %u",
                           val, a, (a & USB_ENDPOINT_DIR_MASK) ? "in" : "out", kind,
                           (unsigned)(cfg[i + 4] | ((unsigned)cfg[i + 5] << 8)), cfg[i + 6]);
        }
    }
}

static void cache_config(uint8_t *buf, uint32_t len) {
    if (len < 9 || buf[1] != USB_DT_CONFIG) return;
    uint32_t total = (uint32_t)buf[2] | ((uint32_t)buf[3] << 8);
    if (len < total) return;            /* ignore truncated 9-byte length probes */
    uint8_t val = buf[5];
    int slot = -1;
    for (int i = 0; i < MAX_CFGS; i++) {
        if (g_cfgs[i].valid && g_cfgs[i].value == val) { slot = i; break; }
        if (!g_cfgs[i].valid && slot < 0) slot = i;
    }
    if (slot < 0) slot = 0;
    struct cached_cfg *c = &g_cfgs[slot];
    c->valid = 1;
    c->value = val;
    uint8_t asked_ifaces = buf[4];
    c->len = total > MAX_EP0 ? MAX_EP0 : total;
    c->n_map = usb_bridge_remap_config(buf, c->len, g_udc_caps, g_udc_n, c->map,
                                        MAX_EPS, g_high_speed);
    /* The remap drops interfaces the controller cannot serve and rewrites the
     * header, so the length and interface count returned to the host are the
     * ones the patched descriptor now carries. */
    c->len = (uint32_t)buf[2] | ((uint32_t)buf[3] << 8);
    if (c->len > MAX_EP0) c->len = MAX_EP0;
    if (buf[4] != asked_ifaces)
        usb_bridge_log("cfg %u: %u of %u interfaces served (%u endpoints)",
                       val, buf[4], asked_ifaces, c->n_map);
    /* Store the exact patched configuration bytes that are returned to the host. */
    memcpy(c->raw, buf, c->len);
    log_config_layout(val, c->raw, c->len);
    for (int i = 0; i < c->n_map; i++) {
        if (c->map[i].guest_addr != c->map[i].host_addr)
            usb_bridge_log("cfg %u remap ep %02x -> %02x",
                           val, c->map[i].guest_addr, c->map[i].host_addr);
    }
}

static const struct cached_cfg *find_cached_cfg(uint8_t val) {
    for (int i = 0; i < MAX_CFGS; i++)
        if (g_cfgs[i].valid && g_cfgs[i].value == val) return &g_cfgs[i];
    for (int i = 0; i < MAX_CFGS; i++)
        if (g_cfgs[i].valid) return &g_cfgs[i];
    return NULL;
}

static void answer_tok(unsigned token, int kind, const uint8_t *data, uint32_t len) {
    pthread_mutex_lock(&g_ans_lock);
    /* A late answer from an older request must not satisfy the new one. */
    if (token && token != g_wait_token) {
        pthread_mutex_unlock(&g_ans_lock);
        return;
    }
    g_ans = kind;
    g_ans_serial = g_wait_token;
    g_ans_was_guest = 1;
    g_ans_len = len > MAX_EP0 ? MAX_EP0 : len;
    if (data && g_ans_len) memcpy(g_ans_data, data, g_ans_len);
    pthread_cond_signal(&g_ans_cond);
    pthread_mutex_unlock(&g_ans_lock);
}

static void answer(int kind, const uint8_t *data, uint32_t len) {
    answer_tok(0, kind, data, len);
}

/* Start a control request: discard any answer the guest still owes the
 * previous one.  Every request that reaches the guest calls this first. */
static unsigned begin_request(void) {
    pthread_mutex_lock(&g_ans_lock);
    g_req_serial++;
    g_wait_token = g_req_serial;
    g_ans = ANS_NONE;
    g_ans_was_guest = 0;
    pthread_mutex_unlock(&g_ans_lock);
    return g_wait_token;
}

static int wait_answer_ms(int ms) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += ms / 1000;
    t.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (t.tv_nsec >= 1000000000L) { t.tv_sec++; t.tv_nsec -= 1000000000L; }
    pthread_mutex_lock(&g_ans_lock);
    unsigned serial = g_wait_token;
    g_last_answer_guest = 0;
    while (__atomic_load_n(&g_running, __ATOMIC_ACQUIRE) &&
           (g_ans == ANS_NONE || g_ans_serial != serial))
        if (pthread_cond_timedwait(&g_ans_cond, &g_ans_lock, &t) == ETIMEDOUT) {
            g_ans = ANS_STALL;
            g_ans_serial = serial;
            g_ans_was_guest = 0;
            break;
        }
    if (!__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
        g_ans = ANS_STALL;
        g_ans_was_guest = 0;
    }
    int a = g_ans;
    g_last_answer_guest = g_ans_was_guest;
    g_ans = ANS_NONE;
    pthread_mutex_unlock(&g_ans_lock);
    return a;
}

/* True when the last wait_answer_ms() got a real answer from the guest rather
 * than its own timeout. */
static int last_answer_guest(void) { return g_last_answer_guest; }


/* Raw gadget endpoint I/O with explicit transfer flags (e.g. ZLP on short EP0 IN). */
static int ep_io_flags(unsigned long req, int ep, uint8_t *data, uint32_t len, uint16_t flags) {
    struct usb_raw_ep_io *io = malloc(sizeof *io + len);
    if (!io) return -1;
    io->ep = (uint16_t)ep;
    io->flags = flags;
    io->length = len;
    if (data && len && req != USB_RAW_IOCTL_EP_READ && req != USB_RAW_IOCTL_EP0_READ) memcpy(io->data, data, len);
    if (tl_ep) tl_ep->in_io = 1;
    int rc = ioctl(g_fd, req, io);
    if (tl_ep) tl_ep->in_io = 0;
    if (rc > 0 && data && (req == USB_RAW_IOCTL_EP_READ || req == USB_RAW_IOCTL_EP0_READ)) memcpy(data, io->data, (size_t)rc);
    free(io);
    return rc;
}

static int ep_io(unsigned long req, int ep, uint8_t *data, uint32_t len) {
    return ep_io_flags(req, ep, data, len, 0);
}

static void *ep_main(void *arg) {
    struct ep_thread *t = arg;
    sigset_t wake;
    sigemptyset(&wake);
    sigaddset(&wake, EP_WAKE_SIG);
    pthread_sigmask(SIG_UNBLOCK, &wake, NULL);
    tl_ep = t;
    for (;;) {
        pthread_mutex_lock(&t->lock);
        while ((!t->job || t->handle < 0) && g_running) pthread_cond_wait(&t->cond, &t->lock);
        if (!g_running) { pthread_mutex_unlock(&t->lock); break; }
        uint8_t *data = t->data;
        uint32_t len = t->len;
        uint32_t *chunks = t->chunks;
        int nchunks = t->nchunks;
        int handle = t->handle;
        t->job = 0;
        t->sending = t->in;
        t->data = NULL;
        t->chunks = NULL;
        t->nchunks = 0;
        pthread_mutex_unlock(&t->lock);
        uint8_t *buf = t->in ? data : malloc(len ? len : 1);
        if (t->in) {
            /* A guest primes several transfer descriptors for one SCSI
             * command: a data TD followed by the command-status TD.  One
             * EP_WRITE for the concatenated chain overshoots the host's
             * current bulk-IN transfer (MODE_SENSE sees 205 bytes for a
             * 192-byte request; READ sees 525 for 512), which xHCI reports
             * as a babble.  Send each TD as its own UDC transfer, splitting
             * a TD larger than the endpoint packet size.  The EP_WRITE for
             * the CSW then waits until the host asks for the status phase. */
            uint32_t sent = 0, pos = 0;
            int rc = 0;
            if (__atomic_load_n(&t->flush, __ATOMIC_ACQUIRE) ||
                !__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
                __atomic_store_n(&t->flush, 0, __ATOMIC_RELEASE);
                t->sending = 0;
                free(data);
                free(chunks);
                continue;
            }
            if (len == 0)
                rc = ep_io(USB_RAW_IOCTL_EP_WRITE, handle, data, 0);
            for (int c = 0; len && c < (nchunks ? nchunks : 1); c++) {
                uint32_t seg = nchunks ? chunks[c] : len;
                if (seg > len - pos) seg = len - pos;
                uint32_t off = 0;
                while (off < seg) {
                    /* One UDC request per data segment (capped at 16 KiB as
                     * order-2 memory, like the OUT reads). Sending a 12 KiB
                     * READ(10) as 24 separate 512-byte requests cost 5.7 ms
                     * per command on the host: with USB 2.0 the packets
                     * already split at wMaxPacketSize, and data and CSW are
                     * separate segments from in_flush(), so the host never
                     * receives a status block inside its data stage. */
                    uint32_t chunk = seg - off > 16384u ? 16384u : seg - off;
                    rc = ep_io(USB_RAW_IOCTL_EP_WRITE, handle, data + pos + off, chunk);
                    if (rc <= 0) break;
                    off += (uint32_t)rc;
                    sent += (uint32_t)rc;
                    if ((uint32_t)rc < chunk) break;
                }
                pos += seg;
                if (rc <= 0 || off < seg) break;
            }
            t->sending = 0;
            int flushed = __atomic_exchange_n(&t->flush, 0, __ATOMIC_ACQ_REL);
            if (flushed && sent < len) {
                /* A bus reset ended it: the computer no longer wants it. */
                usb_bridge_log("endpoint 0x%02x (0x%02x): transfer from before the reset dropped",
                               t->ep | 0x80, t->host_addr);
                free(data);
                free(chunks);
                continue;
            }
            if (len && sent == 0) {
                pthread_mutex_lock(&t->lock);
                int stale = !__atomic_load_n(&g_running, __ATOMIC_ACQUIRE) ||
                            t->handle != handle;
                if (!stale && !t->job) {
                    usb_bridge_log("endpoint 0x%02x (0x%02x): %s; transfer kept",
                                   t->ep | 0x80, t->host_addr, strerror(errno));
                    t->job = 1;
                    t->len = len;
                    t->data = data;
                    t->chunks = chunks;
                    t->nchunks = nchunks;
                    t->handle = -1;
                } else {
                    if (stale)
                        usb_bridge_log("endpoint 0x%02x (0x%02x): stale transfer dropped after reset",
                                       t->ep | 0x80, t->host_addr);
                    free(data);
                    free(chunks);
                }
                pthread_mutex_unlock(&t->lock);
                continue;
            }
            free(data);
            free(chunks);
            post((struct event){ .type = EV_EP_DONE, .ep = t->ep, .in = 1, .len = sent });
        } else {
            /* One host OUT transfer can be longer than one USB packet: a
             * WRITE(10) with 8 blocks is 4096 bytes, which the controller
             * hands over as eight 512-byte packets.  A single EP_READ returns
             * only the first packet; completing the guest's TD with that 512
             * left the remaining 3584 bytes in the controller and the guest
             * answered with CSW status 1, residue 512 (the Mac's write then
             * hung and the volume fell back to the Linux disk).  Read the
             * whole requested length, stopping at a short packet, which is a
             * legitimate end of a host transfer. */
            uint32_t got = 0;
            int rc = 0;
            uint32_t maxp = t->maxpacket ? t->maxpacket : 512;
            while (buf && got < len) {
                /* raw-gadget kmallocs each EP_READ in one piece (raw_gadget.c:676).
                 * A 128 KiB WRITE is an order-5 block, which the allocator may
                 * refuse once lowmem fragments (above PAGE_ALLOC_COSTLY_ORDER 3):
                 * ENOMEM mid-sync, a 30 s host timeout and a reset storm
                 * (2026-12-05 18:35Z). 16 KiB is order 2 and the guest's TD size. */
                uint32_t want = len - got > 16384 ? 16384 : len - got;
                rc = ep_io(USB_RAW_IOCTL_EP_READ, handle, buf + got, want);
                if (rc <= 0) break;
                got += (uint32_t)rc;
                if ((uint32_t)rc < maxp) break;
            }
            int out_flushed = __atomic_exchange_n(&t->flush, 0, __ATOMIC_ACQ_REL);
            if (out_flushed || !__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) {
                free(buf);
                free(chunks);
                continue;
            }
            if (buf && got == 0) {
                usb_bridge_log("endpoint 0x%02x (0x%02x): %s; transfer kept",
                               t->ep, t->host_addr, strerror(errno));
                pthread_mutex_lock(&t->lock);
                if (!t->job) {
                    t->job = 1;
                    t->len = len;
                    free(buf);
                    if (t->handle == handle) t->handle = -1;
                } else {
                    free(buf);
                }
                pthread_mutex_unlock(&t->lock);
                continue;
            }
            /* What the computer sends next, from the command block just read:
             * an OUT data phase of exactly dCBWDataTransferLength bytes, or
             * else the next 31-byte command block. Must be read before buf
             * goes to the guest. */
            uint32_t next = 31;
            if (got == 31 && !memcmp(buf, "USBC", 4) && !(buf[12] & 0x80)) {
                uint32_t dlen = (uint32_t)buf[8] | (uint32_t)buf[9] << 8 |
                                (uint32_t)buf[10] << 16 | (uint32_t)buf[11] << 24;
                if (dlen) next = dlen;
            }
            post((struct event){ .type = EV_EP_DONE, .ep = t->ep, .in = 0, .data = buf, .len = got });
            /* Keep one host read armed after every OUT completion.  A write's
             * data phase starts right after its 31-byte command block, often
             * before the guest has primed its data TD; arming only on prime
             * left the controller with no reader while the host sent 4-12 KiB,
             * and the guest then saw a command block with no data (status 1)
             * or a write that never finished.  A pending read does not consume
             * anything until the host sends, so this costs one blocked thread
             * and gives the guest a byte stream instead of a one-packet gap. */
            if (!t->in) {
                pthread_mutex_lock(&t->lock);
                /* A command block that names an OUT data phase decides the
                 * next read even over one the guest already primed: a pending
                 * 31-byte read took the first packet of an 8 KiB write and
                 * the guest got 31 bytes of it (CSW residue 8161). */
                if (g_running && t->handle >= 0 && (!t->job || next > 31)) {
                    t->job = 1;
                    /* Exactly the length the host will send. A fixed 64 KiB
                     * read never finished for a write whose data is a whole
                     * number of 512-byte packets shorter than that (the
                     * Mac's 32 KiB journal write): no short packet ends it,
                     * so the bridge waited for bytes the Mac never sent, the
                     * Mac waited for the status, and after 30 s it reset the
                     * iPod and the session fell back to Linux's disk. */
                    t->len = next;
                }
                pthread_mutex_unlock(&t->lock);
            }
            free(chunks);
        }
    }
    return NULL;
}

static struct ep_thread *ep_find(int ep, int in) {
    for (int i = 0; i < MAX_EPS; i++)
        if (g_eps[i].used && g_eps[i].ep == ep && g_eps[i].in == in) return &g_eps[i];
    return NULL;
}

static struct ep_thread *ep_find_host(uint8_t host_addr) {
    for (int i = 0; i < MAX_EPS; i++)
        if (g_eps[i].used && g_eps[i].host_addr == host_addr) return &g_eps[i];
    return NULL;
}

/* Enable the UDC endpoints for SET_CONFIGURATION value cfg_val. */
static void configure(uint8_t cfg_val) {
    const struct cached_cfg *c = find_cached_cfg(cfg_val);
    int max_power = 250;
    if (!c) {
        usb_bridge_log("configure: no cached descriptor for cfg %u", cfg_val);
        return;
    }
    if (c->len >= 9) max_power = c->raw[8];
    usb_bridge_log("configure: cfg %u (%u bytes, %d endpoints)",
                   cfg_val, c->len, c->n_map);
    for (int i = 0; i < c->n_map; i++) {
        const struct usb_bridge_ep_map *m = &c->map[i];
        struct usb_endpoint_descriptor desc;
        memset(&desc, 0, sizeof desc);
        desc.bLength = USB_DT_ENDPOINT_SIZE;
        desc.bDescriptorType = USB_DT_ENDPOINT;
        desc.bEndpointAddress = m->host_addr;
        desc.bmAttributes = m->attr;
        desc.wMaxPacketSize = m->maxpacket;
        desc.bInterval = m->interval;
        int ep = m->guest_addr & 0x0f;
        int in = (m->guest_addr & 0x80) != 0;
        struct ep_thread *old = ep_find(ep, in);
        int h = -1;
        /* A bus reset is not a configuration change.  The controller keeps
         * its endpoint enabled across the reset (the host resets the bus, not
         * the gadget's endpoint table), so asking EP_ENABLE for the same
         * endpoint answers EBUSY.  Reuse the handle the endpoint already has
         * when the descriptor is the same: disabling and re-enabling it is
         * what failed for the Mass-Storage bulk-IN endpoint on 2026-12-03 and
         * left the computer with no disk. */
        /* Since ep_unblock(0) dequeues the transfer that was in flight at
         * the reset, the endpoint can be disabled and enabled again, which
         * reprograms the controller's endpoint registers that a bus reset
         * clears. Reusing the old handle without that left a host that
         * re-enumerated mid-session with an endpoint that never received
         * its command blocks. Reuse is the fallback if the disable fails. */
        if (old && old->last_handle >= 0) {
            int dis = ioctl(g_fd, USB_RAW_IOCTL_EP_DISABLE, (uint32_t)old->last_handle);
            h = ioctl(g_fd, USB_RAW_IOCTL_EP_ENABLE, &desc);
            if (h < 0 && dis < 0 && old->host_addr == m->host_addr && old->attr == m->attr) {
                h = old->last_handle;
                usb_bridge_log("endpoint %02x (guest %02x) could not be re-enabled (%s); kept (%d)",
                               m->host_addr, m->guest_addr, strerror(errno), h);
            } else {
                usb_bridge_log("endpoint %02x (guest %02x) re-enabled after the reset (%d)",
                               m->host_addr, m->guest_addr, h);
            }
        } else {
            h = ioctl(g_fd, USB_RAW_IOCTL_EP_ENABLE, &desc);
        }
        if (h < 0 && errno == EBUSY && old && old->last_handle >= 0) {
            /* The controller kept the endpoint enabled across a bus reset
             * (the disable on reset did not reach it), so enabling it
             * again answers EBUSY and the endpoint never gets a thread.
             * The I/O handle may already have been cleared by the reset or a
             * failed transfer; last_handle is the one EP_DISABLE needs. */
            ioctl(g_fd, USB_RAW_IOCTL_EP_DISABLE, (uint32_t)old->last_handle);
            h = ioctl(g_fd, USB_RAW_IOCTL_EP_ENABLE, &desc);
            usb_bridge_log("endpoint %02x (guest %02x) was still enabled; re-enabled (%d)",
                           m->host_addr, m->guest_addr, h);
        }
        if (h < 0 && desc.wMaxPacketSize > 64) {
            desc.wMaxPacketSize = 64;
            h = ioctl(g_fd, USB_RAW_IOCTL_EP_ENABLE, &desc);
            usb_bridge_log("  retry %02x with 64-byte packets: %d", m->host_addr, h);
        }
        /* EBUSY means every controller endpoint that could serve this one is
         * already enabled. Right after a bus reset that is transient: the
         * controller is still winding down the transfer it was running, so the
         * endpoint looks taken for a few milliseconds. Waiting it out is what
         * lets a second endpoint of the same configuration come up — the case
         * that left a Mass Storage interface with a dead bulk OUT and no disk.
         * The address cannot be changed here because the computer was already
         * given this one in the configuration descriptor. */
        for (int try = 0; h < 0 && errno == EBUSY && try < 10; try++) {
            usleep(20000);
            h = ioctl(g_fd, USB_RAW_IOCTL_EP_ENABLE, &desc);
            if (h >= 0)
                usb_bridge_log("  %02x enabled after %d ms", m->host_addr, (try + 1) * 20);
        }
        if (h < 0)
            usb_bridge_log("endpoint %02x (guest %02x) attr %02x max %u int %u failed: %s",
                           m->host_addr, m->guest_addr, m->attr, m->maxpacket, m->interval, strerror(errno));
        if (h >= 0 && old) {
            pthread_mutex_lock(&old->lock);
            /* A bulk-OUT endpoint needs a read posted for the computer's
             * first command block of the new enumeration, as a new one
             * gets below. */
            if (!old->in && !old->job) { old->job = 1; old->len = 65536; }
            old->handle = h;
            old->last_handle = h;
            old->host_addr = m->host_addr;
            old->attr = m->attr;
            old->maxpacket = m->maxpacket ? m->maxpacket : 512;
            pthread_cond_signal(&old->cond);
            pthread_mutex_unlock(&old->lock);
        }
        if (h >= 0 && !old) {
            for (int k = 0; k < MAX_EPS; k++) {
                struct ep_thread *t = &g_eps[k];
                if (t->used) continue;
                memset(t, 0, sizeof *t);
                t->used = 1; t->ep = ep; t->in = in; t->handle = h; t->last_handle = h;
                t->host_addr = m->host_addr;
                t->attr = m->attr;
                t->maxpacket = m->maxpacket ? m->maxpacket : 512;
                pthread_mutex_init(&t->lock, NULL);
                pthread_cond_init(&t->cond, NULL);
                /* Arm a bulk-OUT read as soon as the endpoint exists, not
                 * only when the guest primes it. A host sends the CBW as
                 * soon as the configuration is set; if no read is posted the
                 * controller NAKs it and the guest has nothing to answer.
                 * The controller model holds the bytes for the guest's first
                 * TD (queue_out), so reading early cannot lose a command. */
                if (!in) {
                    t->len = g_early_read[ep] ? g_early_read[ep]
                                              : (t->maxpacket ? t->maxpacket : 512);
                    t->job = 1;
                    g_early_read[ep] = 0;
                }
                spawn(&t->thread, ep_main, t);
                break;
            }
        }
        usb_bridge_log("cfg %u endpoint 0x%02x (guest 0x%02x) %s (%d) maxp=%u",
                       cfg_val, m->host_addr, m->guest_addr,
                       h >= 0 ? "enabled" : "FAILED", h, (unsigned)desc.wMaxPacketSize);
    }
    ioctl(g_fd, USB_RAW_IOCTL_VBUS_DRAW, (uint32_t)max_power);
    ioctl(g_fd, USB_RAW_IOCTL_CONFIGURE, 0);
}

static void *ctrl_main(void *arg) {
    (void)arg;
    struct { struct usb_raw_event e; uint8_t data[MAX_EP0]; } ev;
    /* Like the endpoint workers, this thread must be reachable by
     * EP_WAKE_SIG: bridge_stop() uses it to pull the thread out of a blocked
     * EVENT_FETCH so it can be joined before the device is closed. */
    /* A stop that times out detaches this thread; it can return from a
     * blocked fetch after a new session opened the device. Keep this
     * session's descriptor and leave on the session's end, so a stale thread
     * never fetches events for the new device or forwards them to a guest
     * whose controller is off. */
    int fd = g_fd;
    sigset_t wake;
    sigemptyset(&wake);
    sigaddset(&wake, EP_WAKE_SIG);
    pthread_sigmask(SIG_UNBLOCK, &wake, NULL);
    while (g_running) {
        ev.e.type = 0;
        ev.e.length = sizeof ev.data;
        if (ioctl(fd, USB_RAW_IOCTL_EVENT_FETCH, &ev) < 0) {
            if (errno == EINTR) continue;
            if (!g_running) break;
            static time_t said;
            if (time(NULL) != said) { said = time(NULL); usb_bridge_log("event fetch: %s", strerror(errno)); }
            usleep(20000);
            continue;
        }
        /* A thread bridge_stop() could not join in time returns from this
         * fetch later, still holding the old device: an event it fetched then
         * belongs to a session that has ended, and forwarding it handed a
         * replugged computer's GET_DESCRIPTOR to a guest whose controller was
         * off (USBCMD.RUN 0; 2026-12-12 19:24, 'guest: stall/timeout'). Leave,
         * so the device closes and the next session can take the controller. */
        if (!g_running) break;
        switch (ev.e.type) {
        case USB_RAW_EVENT_CONNECT:
            usb_bridge_log("computer connected");
            post((struct event){ .type = EV_CONNECT });
            break;
        case USB_RAW_EVENT_RESET: {
            static const uint8_t set_address[8] = { 0x00, USB_REQ_SET_ADDRESS, 1, 0, 0, 0, 0, 0 };
            if (!__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) break;
            usb_bridge_log("bridge: bus reset");
            /* Keep the endpoints enabled across the reset.  The controller's
             * endpoint table survives a host bus reset, and configure() reuses
             * the same handle for the same descriptor; disabling here lost the
             * handle and made the next EP_ENABLE answer EBUSY on the endpoint
             * that mattered (the guest's bulk-IN disk pipe).  I/O workers are
             * told to wait for a new handle, so an in-flight transfer does not
             * use a stale one. */
            for (int k = 0; k < MAX_EPS; k++) {
                struct ep_thread *t = &g_eps[k];
                if (!t->used) continue;
                pthread_mutex_lock(&t->lock);
                t->handle = -1;
                pthread_mutex_unlock(&t->lock);
            }
            ep_unblock(0);
            if (!__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) break;
            post((struct event){ .type = EV_RESET });
            struct event s = { .type = EV_SETUP, .local = 1 };
            memcpy(s.setup, set_address, 8);
            post(s);
            break;
        }
        case USB_RAW_EVENT_DISCONNECT:
            usb_bridge_log("computer disconnected");
            post((struct event){ .type = EV_DISCONNECT });
            break;
        case USB_RAW_EVENT_CONTROL: {
            struct usb_ctrlrequest *r = (struct usb_ctrlrequest *)ev.data;
            unsigned tok = begin_request();
            usb_bridge_log("request %02x %02x %04x %04x %u", r->bRequestType, r->bRequest, r->wValue, r->wIndex, r->wLength);
            int in = (r->bRequestType & USB_DIR_IN) != 0;
            uint16_t wlen = r->wLength;
            struct event s = { .type = EV_SETUP, .token = tok };
            memcpy(s.setup, r, 8);
            int set_config = (r->bRequestType & USB_TYPE_MASK) == USB_TYPE_STANDARD &&
                             r->bRequest == USB_REQ_SET_CONFIGURATION && r->wValue;
            if (set_config) configure((uint8_t)(r->wValue & 0xffu));

            /* Translate CLEAR_FEATURE(ENDPOINT_HALT) from UDC host address to guest address. */
            if (r->bRequestType == (USB_DIR_OUT | USB_TYPE_STANDARD | USB_RECIP_ENDPOINT) &&
                r->bRequest == USB_REQ_CLEAR_FEATURE && r->wValue == USB_ENDPOINT_HALT) {
                struct ep_thread *t = ep_find_host((uint8_t)(r->wIndex & 0xffu));
                if (t) {
                    uint8_t g_idx = (uint8_t)(t->ep | (t->in ? 0x80 : 0));
                    s.setup[4] = g_idx;
                    s.setup[5] = 0;
                    if (t->handle >= 0) ioctl(g_fd, USB_RAW_IOCTL_EP_CLEAR_HALT, (uint32_t)t->handle);
                    usb_bridge_log("  clear halt host %02x -> guest %02x", r->wIndex & 0xffu, g_idx);
                }
            }

            /* HID class housekeeping the bridge can answer itself. A host
             * sends SET_IDLE, SET_PROTOCOL and an LED SET_REPORT before it
             * reads any report; a guest's stack often does not implement all
             * of them (Rockbox's HID driver has no SET_PROTOCOL, and its USB
             * thread can be busy with the disk). Forwarding one cost the whole
             * control window, and the late refusal arrived while the next
             * request was being answered. The idle rate only asks for repeats
             * of an unchanged report and the LEDs are host housekeeping, so
             * answering here changes nothing the host can observe. */
            if (r->bRequestType == (USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE) &&
                (r->bRequest == 0x0a /* SET_IDLE */ ||
                 r->bRequest == 0x0b /* SET_PROTOCOL */) && wlen == 0) {
                ep_io(USB_RAW_IOCTL_EP0_READ, 0, NULL, 0);
                break;
            }
            if (r->bRequestType == (USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE) &&
                r->bRequest == 0x09 /* SET_REPORT */ && wlen > 0 && wlen <= 64) {
                uint8_t report[64];
                (void)ep_io(USB_RAW_IOCTL_EP0_READ, 0, report, wlen);
                ep_io(USB_RAW_IOCTL_EP0_WRITE, 0, NULL, 0);
                break;
            }
            /* Bulk-Only Mass Storage GET_MAX_LUN (class 0xfe, one byte).
             * macOS asks it immediately after SET_CONFIGURATION and will not
             * send a CBW until it has an answer; the retail firmware's USB
             * task does not implement it, so the request used to sit until
             * the five-second control timeout and the host reset the port.
             * The drive has one LUN, which is the only answer an iPod disk
             * has ever given. Answering it here does not take anything away
             * from the guest's SCSI engine: it still receives every CBW. */
            if (r->bRequestType == (USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_INTERFACE) &&
                r->bRequest == 0xfe /* GET_MAX_LUN */ && wlen >= 1) {
                /* The guest still gets the request: its mass-storage task
                 * uses it as the point where it starts reading CBWs, so
                 * hiding it left that task idle and the computer with no
                 * disk.  The host gets an answer after a short window even
                 * if the guest does not, so macOS proceeds to SCSI. */
                post(s);
                int a = wait_answer_ms(CLASS_ANSWER_MS);
                if (!__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) break;
                if (!last_answer_guest())
                    usb_bridge_ctrl_abandon();
                uint8_t lun = (a == ANS_IN && g_ans_len) ? g_ans_data[0] : 0;
                usb_bridge_log("  bridge: GET_MAX_LUN -> %u%s", lun,
                               a == ANS_IN ? "" : " (guest did not answer)");
                ep_io(USB_RAW_IOCTL_EP0_WRITE, 0, &lun, 1);
                break;
            }
            /* Bulk-Only Mass Storage Reset (class 0xff, no data). The guest
             * sees it so its bulk state is reset; the host is acknowledged
             * even if the guest ignores the request. What the guest had
             * queued for the computer answers a command that is over, so it
             * goes first: a device has nothing left to send after this reset.
             * Left in place, it answered the next command, every later answer
             * was one command late and the computer never got a disk (RepriseOS
             * still starting with a Mac connected, Y2, 2026-12-22). */
            if (r->bRequestType == (USB_DIR_OUT | USB_TYPE_CLASS | USB_RECIP_INTERFACE) &&
                r->bRequest == 0xff /* BOT reset */ && wlen == 0) {
                post(s);
                (void)wait_answer_ms(CLASS_ANSWER_MS);
                if (!__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) break;
                if (!last_answer_guest())
                    usb_bridge_ctrl_abandon();
                ep_unblock(1);
                usb_bridge_log("  bridge: bulk-only reset acknowledged");
                if (!__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) break;
                ep_io(USB_RAW_IOCTL_EP0_READ, 0, NULL, 0);
                break;
            }

            /* Accept Apple's vendor charging request (0x40) on EP0 directly. */
            if (r->bRequestType == (USB_DIR_OUT | USB_TYPE_VENDOR | USB_RECIP_DEVICE) &&
                r->bRequest == 0x40 && wlen == 0) {
                usb_bridge_log("  bridge: power request %u mA accepted", r->wValue);
                ep_io(USB_RAW_IOCTL_EP0_READ, 0, NULL, 0);
                break;
            }
            /* Apple's vendor read channel, the same request number in the IN
             * direction. A Mac and libgpod read the device's SysInfoExtended
             * property list with bRequest 0x40, wValue 0x02 (the extended
             * record), wIndex the 4 KiB chunk index and a 4 KiB read; a short
             * answer is the end of the list. A device that does not answer it
             * is only a mass-storage disk to the host: Finder mounts the
             * volume and Music never offers to sync. The answer is the
             * guest's own record, forwarded unchanged, so the log names the
             * chunk the host asked for and the generic line below reports how
             * many bytes the guest returned. */
            if (r->bRequestType == (USB_DIR_IN | USB_TYPE_VENDOR | USB_RECIP_DEVICE) &&
                r->bRequest == 0x40) {
                usb_bridge_log("  apple: vendor read wValue %u, chunk %u, %u bytes",
                               r->wValue, r->wIndex, wlen);
            }
            /* A standard request is the guest's own business — its
             * descriptors and its state — so it gets the full window. A class
             * or vendor request may not be implemented at all: ask briefly. */
            int class_req = (r->bRequestType & USB_TYPE_MASK) == USB_TYPE_CLASS;
            int answer_ms = class_req ? CLASS_ANSWER_MS : GUEST_ANSWER_MS;
            if (!in && wlen) {
                s.data = malloc(wlen);
                int rc = s.data ? ep_io(USB_RAW_IOCTL_EP0_READ, 0, s.data, wlen) : -1;
                s.len = rc > 0 ? (uint32_t)rc : 0;
                post(s);
                int d = wait_answer_ms(answer_ms);
                if (!__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) break;
                if (!last_answer_guest())
                    usb_bridge_ctrl_abandon();
                /* Reading the OUT data stage does not finish the transfer: the
                 * status stage is a separate zero-length IN packet. Leaving it
                 * out left the computer's control transfer open until its
                 * timeout, which is what a HID host hit on SET_REPORT (the
                 * keyboard LED write, 2 bytes) — its probe never finished, so
                 * the device never became an input device and no key was ever
                 * read. A class request the guest does not answer is accepted
                 * here for the same reason SET_IDLE is: the payload is host
                 * housekeeping, and a stalled probe costs the whole device. */
                if (d == ANS_STALL && class_req)
                    d = ANS_ACK;
                if (d == ANS_STALL) ioctl(g_fd, USB_RAW_IOCTL_EP0_STALL, 0);
                else ep_io(USB_RAW_IOCTL_EP0_WRITE, 0, NULL, 0);
                break;
            }
            post(s);
            int t0 = (int)bridge_now_ms();
            int a = wait_answer_ms(answer_ms);
            if (!__atomic_load_n(&g_running, __ATOMIC_ACQUIRE)) break;
            /* A guest stall on a standard descriptor read is a timing race, not
             * a refusal: a host reads a 2-byte header then the full descriptor,
             * and the guest stack can refuse the immediate second SETUP. Try once
             * more after it has processed the stall, so the host does not lose a
             * string descriptor (and with it the USB serial). */
            if (a == ANS_STALL && in &&
                (r->bRequestType & USB_TYPE_MASK) == USB_TYPE_STANDARD &&
                r->bRequest == USB_REQ_GET_DESCRIPTOR &&
                bridge_now_ms() - t0 < 1000) {
                usb_bridge_log("  retry stalled descriptor %04x %u", r->wValue, wlen);
                usleep(25000);
                if (!last_answer_guest())
                    usb_bridge_ctrl_abandon();
                s.token = begin_request();
                post(s);
                a = wait_answer_ms(answer_ms);
            }
            /* A no-data class request the guest did not answer is acknowledged:
             * there is nothing to return, and a stall is what made the host
             * treat a keypad that ignores SET_PROTOCOL as a dead device. */
            if (a == ANS_STALL && class_req && !in && wlen == 0) {
                usb_bridge_log("  class request %02x not answered; acknowledged", r->bRequest);
                a = ANS_ACK;
            }
            if (!last_answer_guest())
                usb_bridge_ctrl_abandon();
            usb_bridge_log("  guest: %s %u", a == ANS_IN ? "data" : a == ANS_ACK ? "ack" : "stall/timeout", g_ans_len);
            if (a == ANS_STALL) {
                ioctl(g_fd, USB_RAW_IOCTL_EP0_STALL, 0);
            } else if (in) {
                uint32_t n = g_ans_len < wlen ? g_ans_len : wlen;
                if (r->bRequest == USB_REQ_GET_DESCRIPTOR && (r->wValue >> 8) == USB_DT_DEVICE)
                    patch_device_descriptor(g_ans_data, n);
                if (r->bRequest == USB_REQ_GET_DESCRIPTOR && (r->wValue >> 8) == USB_DT_CONFIG)
                    cache_config(g_ans_data, n);
                ep_io_flags(USB_RAW_IOCTL_EP0_WRITE, 0, g_ans_data, n,
                            n < wlen ? USB_RAW_IO_FLAGS_ZERO : 0);
            } else {
                ep_io(USB_RAW_IOCTL_EP0_READ, 0, NULL, 0);
            }
            break;
        }
        default:
            break;
        }
    }
    g_ctrl_active = 0;
    g_ctrl_alive = 0;
    return NULL;
}

static void query_udc_eps(void) {
    struct usb_raw_eps_info info;
    memset(&info, 0, sizeof info);
    int n = ioctl(g_fd, USB_RAW_IOCTL_EPS_INFO, &info);
    g_udc_n = 0;
    if (n < 0) {
        usb_bridge_log("EPS_INFO failed: %s", strerror(errno));
        return;
    }
    if (n > USB_RAW_EPS_NUM_MAX) n = USB_RAW_EPS_NUM_MAX;
    for (int i = 0; i < n; i++) {
        const struct usb_raw_ep_info *e = &info.eps[i];
        struct usb_bridge_ep_cap *c = &g_udc_caps[g_udc_n++];
        c->addr = (uint8_t)e->addr;
        c->type_bulk = e->caps.type_bulk;
        c->type_int = e->caps.type_int;
        c->type_iso = e->caps.type_iso;
        c->dir_in = e->caps.dir_in;
        c->dir_out = e->caps.dir_out;
        c->maxpacket = e->limits.maxpacket_limit;
        usb_bridge_log("udc ep[%d] %s addr=%02x bulk=%u int=%u in=%u out=%u max=%u",
                       i, (const char *)e->name, c->addr, c->type_bulk, c->type_int,
                       c->dir_in, c->dir_out, c->maxpacket);
    }
}

/* 1 when this controller advertises high speed (or faster). A high-speed-only
 * port cannot run the full-speed fallback: INIT accepts it but RUN answers
 * EINVAL, so falling back only adds a second failed probe per attempt. */
static int udc_is_high_speed(void) {
    char b[32] = "", path[128];
    snprintf(path, sizeof path, "/sys/class/udc/%s/maximum_speed", UDC_DEVICE);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    if (!fgets(b, sizeof b, f)) b[0] = 0;
    fclose(f);
    return strstr(b, "high") || strstr(b, "super");
}

/* Record a failed start and return the seconds until the next attempt. */
static void start_backoff(void) {
    g_start_delay = g_start_delay ? g_start_delay * 2 : 2;
    if (g_start_delay > 10) g_start_delay = 10;
    g_start_retry_at = time(NULL) + g_start_delay;
}

/* Record a failed RUN and return the seconds until the next attempt. */
static void run_backoff(void) {
    g_run_delay = g_run_delay ? g_run_delay * 2 : 1;
    if (g_run_delay > 8) g_run_delay = 8;
    g_run_retry_at = time(NULL) + g_run_delay;
}

static void bridge_start(void) {
    struct usb_raw_init init;
    /* A session needs power on the port, not only a request from the
     * daemon. During a cable-out the daemon can re-create its bridge
     * request (the platform's presence supply lags the cable), and a start
     * here then raises a connect and a B-session-valid interrupt on a guest
     * that has already left its USB mode; the poll stops it again, the
     * daemon re-creates the request, and the cycle repeats until the
     * guest's USB task is wedged on a level-triggered IRQ 20 (2026-12-04:
     * the guest spun at 58k interrupts/s and the panel froze on its USB
     * screen). The request stays until the cable returns; the poll starts
     * the session on the tick after usb_bridge_cable() reads power again. */
    if (!usb_bridge_role_start_allowed(usb_bridge_cable(),
                                       cable_usb_insert_allowed())) {
        static time_t said;
        if (time(NULL) != said) {
            said = time(NULL);
            usb_bridge_log("the USB role is not ready (power, data host, or accessory withdrawal); not starting the guest's USB");
        }
        return;
    }
    /* A request from an older session must not survive into a new guest. */
    unlink(APPLE_RESTORE_REQUEST);
    unlink(APPLE_UPDATE_REQUEST);
    /* A previous stop that timed out left its control thread detached. Do
     * not open the controller again while that thread may still be in its
     * last ioctl: it could share the new descriptor and forward a stale
     * event (the GET_DESCRIPTOR that reached a guest with USBCMD.RUN 0).
     * Retry on the 250 ms poll once the thread has left. */
    if (g_ctrl_active) {
        static time_t said;
        if (time(NULL) - said >= 5) {
            said = time(NULL);
            usb_bridge_log("the previous control thread is still leaving; waiting before a new session");
        }
        return;
    }
    /* Close-on-exec: the runner execs long-lived helpers (arecord for the
     * accessory input, podium-video). The kernel releases a raw gadget only
     * when its last descriptor closes, so a helper holding a copy keeps a
     * bound gadget on the controller after the bridge closes its own, and
     * the next RUN cannot bind. Seen on the Y2 on 2026-12-21: the runner's
     * arecord held /dev/raw-gadget as its fd 11. */
    g_fd = open(RAW_DEVICE, O_RDWR | O_CLOEXEC);
    if (g_fd < 0) {
        usb_bridge_log("%s: %s", RAW_DEVICE, strerror(errno));
        start_backoff();
        return;
    }
    memset(&init, 0, sizeof init);
    snprintf((char *)init.driver_name, sizeof init.driver_name, "%s", UDC_DRIVER);
    snprintf((char *)init.device_name, sizeof init.device_name, "%s", UDC_DEVICE);
    /* The Y2's musb controller runs the gadget port at high speed; INIT at
     * full speed succeeds but the later RUN fails with EINVAL on this UDC.
     * The guest's descriptors are a full-speed template, so cache_config()
     * raises the host-visible bulk sizes and patch_device_descriptor() makes
     * the device descriptor agree with the port. Full speed remains the
     * fallback for a controller that cannot do high speed. */
    init.speed = USB_SPEED_HIGH;
    if (ioctl(g_fd, USB_RAW_IOCTL_INIT, &init) < 0) {
        int high_err = errno;
        close(g_fd);
        g_fd = -1;
        if (udc_is_high_speed()) {
            /* The fallback cannot work here and its RUN would repeat the same
             * invalid-speed error; leave the retry to the growing backoff. */
            usb_bridge_log("high-speed USB init failed: %s; not falling back on a high-speed port",
                           strerror(high_err));
            start_backoff();
            return;
        }
        usb_bridge_log("high-speed USB init failed: %s; retrying full speed", strerror(high_err));
        g_fd = open(RAW_DEVICE, O_RDWR | O_CLOEXEC);      /* see above */
        if (g_fd < 0) { usb_bridge_log("%s: %s", RAW_DEVICE, strerror(errno)); start_backoff(); return; }
        init.speed = USB_SPEED_FULL;
        if (ioctl(g_fd, USB_RAW_IOCTL_INIT, &init) < 0) {
            static time_t said;
            if (time(NULL) - said >= 60) { said = time(NULL); usb_bridge_log("cannot take %s: %s", UDC_DEVICE, strerror(errno)); }
            close(g_fd);
            g_fd = -1;
            start_backoff();
            return;
        }
    }
    g_high_speed = init.speed == USB_SPEED_HIGH;
    g_start_retry_at = 0;
    g_start_delay = 0;
    memset(g_cfgs, 0, sizeof g_cfgs);
    memset(g_early_read, 0, sizeof g_early_read);
    g_udc_n = 0;
    g_bus = 0;
    cable(1);
    /* A sleeping iPod wakes when a computer is plugged in. The guest's
     * deep sleep only leaves on an interrupt it armed, and the cable's GPIO
     * edges alone wake it into its charging state, not into USB. Ask the
     * guest thread for one wheel touch (a finger that rests on the wheel and
     * lifts without moving it): no menu changes, and the
     * firmware wakes fully and starts its USB driver. */
    g_touch = 1;
    g_ctl->connect(1);
    usb_bridge_log("the guest's USB controller is on %s (%s speed); cable in, waiting for the guest's driver",
                   UDC_DEVICE, init.speed == USB_SPEED_FULL ? "full" : "high");
    if (g_guest_run) bridge_connect();
}

/* Take the raw device from scratch after the controller was unbound from us.
 *
 * RUN answers EINVAL when the gadget driver has no UDC, which is what a
 * controller taken by another gadget looks like: the platform's daemon can
 * re-bind its own function between our INIT and our RUN, and a device left
 * open by an earlier session can be unbound the same way. Retrying RUN alone
 * can never fix that state - the driver must be probed onto the UDC again -
 * so close the device and go through the normal start path. One attempt a
 * second at most: the start path already fails and backs off on its own, and
 * a tight retry would only repeat the same error in the log. Seen on
 * 2026-12-04: a mid-session plug-in failed every retry with
 * "cannot connect musb-hdrc.4.auto: Invalid argument" until the session gave
 * the port back. */
static void bridge_retake(void) {
    static time_t last;
    time_t now = time(NULL);
    if (now == last)
        return;
    last = now;
    if (g_fd >= 0)
        close(g_fd);
    g_fd = -1;
    bridge_start();
}

/* Put the guest on the bus. RUN registers the raw driver with the USB
 * controller; the bind then connects the gadget at once when the cable is
 * in (udc_bind_to_driver -> usb_udc_connect_control), so the host sees
 * the guest without a separate pull-up step. RUN fails with EBUSY while
 * the platform's gadget still holds the controller: on 2026-12-03 a
 * second podium-usbd's guest_port re-bound "y2" between usbd's unbind
 * and this call, so RUN failed, the control thread never started, and
 * the host got a gadget with an empty disk (the guest showed charging).
 * It is retried from usb_bridge_poll() on its 250 ms tick while the guest
 * still holds USBCMD.RUN. More than a few failed calls per second would
 * only repeat the same error. */
static void bridge_connect(void) {
    if (g_fd < 0 || g_bus) return;
    /* The guest can raise RUN while the cable is out or while a charge-only
     * source is on the port. Connecting then would present a session no data
     * host can answer; the attach poll calls this again once a data host is
     * back and the accessory has withdrawn. */
    if (!usb_bridge_cable() || !usb_bridge_host_attached()) return;
    if (ioctl(g_fd, USB_RAW_IOCTL_RUN, 0) < 0) {
        int err = errno;
        static time_t said;
        if (time(NULL) != said) {
            said = time(NULL);
            usb_bridge_log("cannot connect %s: %s (retrying in %ds)",
                           UDC_DEVICE, strerror(err), (int)(g_run_delay ? g_run_delay : 1));
        }
        if (err == EINVAL) {
            bridge_retake();        /* the controller is no longer ours */
            return;
        }
        run_backoff();
        return;
    }
    g_run_retry_at = 0;
    g_run_delay = 0;
    /* A previous runner could have been stopped (or its device released)
     * with an endpoint still enabled in the controller: the raw device
     * keeps that state, and enabling the endpoint again answers EBUSY.
     * Disable every endpoint index first (a disabled one answers EINVAL,
     * which is harmless). */
    for (int i = 0; i < 32; i++)
        ioctl(g_fd, USB_RAW_IOCTL_EP_DISABLE, (uint32_t)i);
    query_udc_eps();
    g_bus = 1;
    g_running = 1;
    g_ctrl_active = 1;
    g_ctrl_alive = 1;
    spawn(&g_ctrl, ctrl_main, NULL);
    usb_bridge_log("the guest's driver runs: on the bus");
}

/* Interrupt one bridge thread and wait for it to end: EP_WAKE_SIG until it
 * has left its blocking raw-gadget call (EINTR) and seen g_running == 0.
 * 1 when the thread was joined. The wait ends at `deadline` (CLOCK_REALTIME,
 * shared by every thread of one stop): this runs on the emulation thread, so
 * the guest is paused while it waits, and one budget for all threads bounds
 * that pause on a cable-out to 250 ms instead of 500 ms per thread. A thread
 * still alive at the deadline is detached and logged: the device close then
 * cannot release the controller until that thread leaves the kernel, and the
 * log names why the next RUN answers EBUSY. Inputs: the thread, a name for
 * the log, the shared deadline. */
static int bridge_join(pthread_t th, const char *name, const struct timespec *deadline) {
    for (;;) {
        struct timespec now, until;
        pthread_kill(th, EP_WAKE_SIG);
        clock_gettime(CLOCK_REALTIME, &now);
        until = now;
        until.tv_nsec += 5 * 1000000L;           /* re-signal every 5 ms */
        if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
        if (until.tv_sec > deadline->tv_sec ||
            (until.tv_sec == deadline->tv_sec && until.tv_nsec > deadline->tv_nsec))
            until = *deadline;
        if (pthread_timedjoin_np(th, NULL, &until) == 0) return 1;
        if (until.tv_sec == deadline->tv_sec && until.tv_nsec == deadline->tv_nsec) break;
    }
    usb_bridge_log("%s did not stop in time; the controller stays busy until it does", name);
    pthread_detach(th);
    return 0;
}

static int g_soft_off;                  /* the bridge detached on the guest's RUN 0 */

static void bridge_stop(void) {
    /* Stop under g_ans_lock and g_lock so neither wait_answer_ms() nor post()
     * can miss the shutdown edge. */
    pthread_mutex_lock(&g_ans_lock);
    __atomic_store_n(&g_running, 0, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&g_ans_cond);
    pthread_mutex_unlock(&g_ans_lock);
    pthread_mutex_lock(&g_lock);
    pthread_mutex_unlock(&g_lock);
    g_run_off_at = 0;
    g_opened_ms = 0;
    g_run_warned = 0;
    g_host_lost_at = 0;
    answer(ANS_STALL, NULL, 0);    /* wake ctrl_main if blocked in wait_answer() */
    /* Every thread that may be inside an ioctl on g_fd must be out of it and
     * joined before the device is closed. close() from this thread does not
     * release a file another thread is still blocked in (EVENT_FETCH,
     * EP_READ): the old raw driver then stays registered on the controller,
     * and the next session's RUN fails with EBUSY ("couldn't find an
     * available UDC or it's busy") for as long as that call stays blocked.
     * That is what made a quick unplug and replug leave the computer with
     * no device (2026-12-04 17:26). A thread left running would also wake
     * into the next session and use the new g_fd with a stale handle. */
    wake_handler_install();
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_nsec += 250 * 1000000L;          /* one budget for every thread */
    if (deadline.tv_nsec >= 1000000000L) { deadline.tv_sec++; deadline.tv_nsec -= 1000000000L; }
    /* Wake every thread first, so they all leave the kernel in parallel and
     * the joins below mostly find them already gone. */
    for (int i = 0; i < MAX_EPS; i++) {
        struct ep_thread *t = &g_eps[i];
        if (!t->used) continue;
        pthread_mutex_lock(&t->lock);
        pthread_cond_signal(&t->cond);
        pthread_mutex_unlock(&t->lock);
        pthread_kill(t->thread, EP_WAKE_SIG);
    }
    /* Join the control thread first: it holds the raw device and is the one
     * that can outlive the stop and deliver the next session's first request
     * to a guest with USBCMD.RUN 0. Give it the first share of the budget,
     * then let the endpoint workers use what remains. */
    if (g_ctrl_alive) {
        pthread_kill(g_ctrl, EP_WAKE_SIG);
        if (bridge_join(g_ctrl, "the control thread", &deadline))
            g_ctrl_alive = 0;
        /* A failed join leaves the thread detached; ctrl_main clears
         * g_ctrl_active and g_ctrl_alive when it leaves, and bridge_start()
         * waits for that before opening the controller again. */
    }
    for (int i = 0; i < MAX_EPS; i++)
        if (g_eps[i].used) bridge_join(g_eps[i].thread, "an endpoint worker", &deadline);
    for (int i = 0; i < MAX_EPS; i++) {
        struct ep_thread *t = &g_eps[i];
        if (!t->used) continue;
        /* Release the controller's endpoints before the device is closed.
         * A session that leaves them enabled makes the next one answer EBUSY
         * for every endpoint it asks for, which is how a configuration ended
         * up with one endpoint live and the other dead. */
        if (t->last_handle >= 0 && g_fd >= 0) {
            ioctl(g_fd, USB_RAW_IOCTL_EP_DISABLE, (uint32_t)t->last_handle);
            t->handle = -1;
            t->last_handle = -1;
        }
    }
    if (g_fd >= 0) close(g_fd);
    g_fd = -1;
    pthread_mutex_lock(&g_lock);
    struct event *e = g_head;
    g_head = g_tail = NULL;
    pthread_mutex_unlock(&g_lock);
    while (e) {
        struct event *next = e->next;
        free(e->data);
        free(e);
        e = next;
    }
    for (int i = 0; i < MAX_EPS; i++) g_eps[i].used = 0;
    g_bus = 0;
    g_apple_upload = 0;
    g_apple_restore = 0;
    g_eject_wait_csw = 0;
    g_eject_tag = 0;
    g_eject_cbw_at = g_eject_csw_at = 0;
    g_apple_data_left = 0;
    g_apple_csw_pending = 0;
    g_cbw_op = -1;
    g_cbw_tag = 0;
    g_cbw_in_len = 0;
    g_evpd_page = -1;
    g_wb_pending = 0;
    g_wb_have = 0;
    memset(g_host_lifts_halt, 0, sizeof g_host_lifts_halt);
    g_soft_off = 0;                     /* the next RUN binds the gadget and attaches anew */
    g_start_retry_at = 0;
    g_start_delay = 0;
    g_run_retry_at = 0;
    g_run_delay = 0;
    cable(0);
    unlink(BRIDGE_REQUEST);
    bridge_disk_state(0);
    usb_bridge_log("stopped");
}

static void apple_marker(const char *path, const char *what) {
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%s\n", what); fclose(f); }
    usb_bridge_log("apple request: %s (%s)", what, path);
}

static void apple_send_csw(uint32_t tag) {
    struct ep_thread *t = NULL;
    for (int i = 0; i < MAX_EPS; i++)
        if (g_eps[i].used && g_eps[i].in) {
            if (!t || g_eps[i].ep == 2) t = &g_eps[i];
        }
    if (!t) return;
    uint8_t *csw = malloc(13);
    if (!csw) return;
    memcpy(csw, "USBS", 4);
    memcpy(csw + 4, &tag, 4);
    memset(csw + 8, 0, 4);
    csw[12] = 0;
    usb_bridge_ep_write(t->ep, csw, 13, NULL, 0);
}

/* One clock for everything in this file: the guest's USBCMD.RUN timing, the
 * eject grace and the attach poll are all compared in milliseconds of the
 * monotonic clock, so a wall-clock jump (an NTP step, a manual date change)
 * cannot make a grace expire early. */
static void lat_event(int kind);
static long long bridge_now_ms(void) {
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void usb_bridge_poll(void) {
    static long long last;
    long long now = bridge_now_ms();

    /* A host timeout releases the guest's old control request on this (the
     * guest's own) thread, never from the host's control thread. */
    if (__atomic_exchange_n(&g_abandon_pending, 0, __ATOMIC_ACQ_REL) &&
        g_ctl->abandon)
        g_ctl->abandon();

    /* This runner's first poll, cable or not: a disk state file here was
     * left by a runner that did not stop cleanly, and no session of this
     * one has started, so the guest's disk is not ready. */
    if (g_disk_on < 0) bridge_disk_state(0);

    /* Ten times a second: a cable plugged in during a session is noticed
     * and presented to the guest in at most 100 ms, not up to a second later
     * (the retail firmware's USB task is only started by the OTG session
     * interrupt this bridge raises on the attach). The poll itself only
     * checks a couple of files, so the extra calls cost nothing measurable. */
            if (now - last >= 100) {
        last = now;
        int want = access(BRIDGE_REQUEST, F_OK) == 0;
        /* The cable is the one event the guest must see at once: its USB
         * controller has to lose the port so the retail software leaves its
         * "Do not disconnect" screen and its charging screen. Waiting for
         * the computer to reset or for the session to end on a stale supply
         * left both on screen for as long as the guest kept RUN. */
        if (g_fd >= 0 && !usb_bridge_cable()) {
            if (!g_cable_out_at)
                g_cable_out_at = now;
            if (now - g_cable_out_at >= CABLE_OUT_DEBOUNCE_MS) {
                usb_bridge_log("the cable is out; disconnecting the guest's USB");
                g_cable_out_until = now + 5000;
                g_cable_out_at = 0;
                g_ctl->disconnect();
                bridge_stop();
                return;
            }
        } else {
            g_cable_out_at = 0;
        }
        if (g_fd >= 0 && !usb_bridge_host_attached()) {
            if (!g_host_lost_at)
                g_host_lost_at = now;
            if (now - g_host_lost_at >= HOST_LOST_DEBOUNCE_MS) {
                usb_bridge_log("the USB source is charge-only or unknown; disconnecting the guest's USB");
                g_host_lost_at = 0;
                g_ctl->disconnect();
                bridge_stop();
                return;
            }
        } else {
            g_host_lost_at = 0;
        }
        /* Only start on power at the port with a classified data host and
         * after the connector role machine has withdrawn the accessory and
         * left its link idle; a request alone never takes the controller. */
        if (want && g_fd < 0 &&
            usb_bridge_role_start_allowed(usb_bridge_cable(),
                                          cable_usb_insert_allowed()) &&
            time(NULL) >= g_start_retry_at) {
            bridge_start();
            g_opened_ms = now;
        }
        /* The eject's status has had its grace on the wire: withdraw the
         * request, as the CBW handler used to do at once. A guest that has
         * not answered the eject in 2 s is let go all the same. */
        /* A Mac's eject often never gets a CSW from an Apple guest: the guest
         * stops answering SCSI (or is already in Folder Sync) while keeping
         * USBCMD.RUN.  Waiting 2 s and then dropping the bus under the host
         * made the computer time out, reset the bus, and loop against a
         * bridge that ignores resets while the disk is mounted.  Return the
         * good status the guest never sent, then withdraw after the same
         * grace as a guest-answered eject. */
        if (g_eject_wait_csw && now - g_eject_cbw_at >= EJECT_ANSWER_MS) {
            usb_bridge_log("the guest did not answer the eject; returning good status for the computer");
            apple_send_csw(g_eject_tag);
            g_eject_wait_csw = 0;
            g_eject_csw_at = now;
        }
        if ((g_eject_csw_at && now - g_eject_csw_at >= EJECT_GRACE_MS) ||
            (g_eject_wait_csw && now - g_eject_cbw_at >= 2000)) {
            g_eject_csw_at = 0;
            g_eject_wait_csw = 0;
            unlink(BRIDGE_REQUEST);
            want = 0;
        }
        if (want && g_fd >= 0 && g_bus && !g_guest_run &&
            usb_bridge_eject_is_due(g_run_off_at, now)) {
            usb_bridge_log("guest cleared USBCMD.RUN (eject); stopping bridge");
            unlink(BRIDGE_REQUEST);
            want = 0;
        }
        if (!want && g_fd >= 0) { g_ctl->disconnect(); bridge_stop(); }
        /* The guest wants the port but RUN was refused (the platform's
         * gadget still held the controller): retry on this same 250 ms
         * tick, so a stale platform rebind cannot leave the guest off the
         * bus. */
        if (g_fd >= 0 && !g_bus && g_guest_run && time(NULL) >= g_run_retry_at)
            bridge_connect();
        if (g_fd >= 0 && !g_guest_run && g_opened_ms && !g_run_warned &&
            now - g_opened_ms >= 20000) {
            g_run_warned = 1;
            usb_bridge_log("no USBCMD.RUN from the guest 20 s after the cable; "
                           "the computer cannot enumerate");
        }
        if (g_guest_run) g_run_warned = 0;
    }
    for (;;) {
        pthread_mutex_lock(&g_lock);
        struct event *e = g_head;
        if (e) { g_head = e->next; if (!g_head) g_tail = NULL; }
        pthread_mutex_unlock(&g_lock);
        if (!e) break;
        switch (e->type) {
        case EV_CONNECT: usb_bridge_log("to guest: connect"); g_ctl->connect(1); break;
        case EV_RESET:
            /* A sync host resets the bus when it starts or retries a transfer.
             * The retail guest treats that reset as the cable leaving: it
             * ejects the medium, enters Folder Sync and stops answering SCSI,
             * so the sync dies at the first reset.  While the guest's disk is
             * mounted the reset is the host's own retry, not a cable event;
             * keep the guest's session and let the next CBW continue. */
            if (g_disk_on == 1) {
                usb_bridge_log("bus reset ignored: the guest's disk is mounted");
                break;
            }
            usb_bridge_log("to guest: bus reset");
            memset(g_host_lifts_halt, 0, sizeof g_host_lifts_halt);
            if (!g_ctl->connected()) g_ctl->connect(1);
            g_ctl->reset();
            break;
        /* The computer stopped driving the port (its probe gave up, a
         * charger's brief probe ended): that is not the cable coming out.
         * The cable still powers the port, so the B-session stays valid and
         * the retail driver keeps its Connected state instead of re-running
         * its cable-out workaround, which never clears the read-only
         * B-session-end status and so spun in its interrupt handler without
         * reading the next setup. Only the cable coming out ends the
         * session (bridge_stop, below). */
        case EV_SETUP:
            usb_bridge_log("to guest: setup %02x %02x%s", e->setup[0], e->setup[1], !e->local ? "" : e->setup[1] == USB_REQ_SET_ADDRESS ? " (own SET_ADDRESS)" : " (own, for the computer's halt clear)");
            g_ctl->setup(e->setup, e->data, e->len, e->local, e->token);
            break;
        case EV_EP_DONE:
            /* A Bulk-Only command block is exactly 31 bytes and starts
             * "USBC".  Log the small part of it that says what the computer
             * asked for: the opcode, LBA and block count of READ(10) are the
             * difference between a working mount and a CSW status that only
             * names a residue.  The CDB starts at byte 15.  Any bulk OUT
             * endpoint can carry it: the Video's guest uses endpoint 1 and
             * the Classic's endpoint 2, so the test is the block itself. */
            int apple_local = 0;
            if (!e->in && e->data && e->len && g_apple_data_left) {
                /* Data phase of a C6 firmware chunk: drain it, then finish
                 * the command with a success status the guest never saw. */
                uint32_t n = e->len < g_apple_data_left ? e->len : g_apple_data_left;
                g_apple_data_left -= n;
                apple_local = 1;
                if (!g_apple_data_left && g_apple_csw_pending) {
                    g_apple_csw_pending = 0;
                    apple_send_csw(g_apple_csw_tag);
                }
            } else if (!e->in && e->len == 31 && e->data &&
                !memcmp(e->data, "USBC", 4)) {
                lat_event(0);
                uint32_t xfer = (uint32_t)e->data[8] | ((uint32_t)e->data[9] << 8) |
                                ((uint32_t)e->data[10] << 16) | ((uint32_t)e->data[11] << 24);
                unsigned op = e->data[15];
                g_evpd_page = -1;   /* a new command ends the last one's page */
                g_cbw_op = (int)op;
                memcpy(&g_cbw_tag, e->data + 4, 4);
                g_cbw_in_len = (e->data[12] & 0x80) ? xfer : 0;
                g_cbw_seq++;
                if (op == 0x28 || op == 0x2a || op == 0xa8) {
                    uint32_t lba = ((uint32_t)e->data[17] << 24) |
                                   ((uint32_t)e->data[18] << 16) |
                                   ((uint32_t)e->data[19] << 8) | e->data[20];
                    uint32_t blocks = ((uint32_t)e->data[22] << 8) | e->data[23];
                    usb_bridge_log("CBW op 0x%02x lba %u blocks %u (%u bytes); tag %02x%02x%02x%02x",
                                   op, lba, blocks, xfer,
                                   e->data[4], e->data[5], e->data[6], e->data[7]);
                } else if (op == 0x1b) {
                    usb_bridge_log("CBW op 0x1b START STOP cdbs %02x %02x %02x %02x %02x %02x (%u bytes); tag %02x%02x%02x%02x",
                                   e->data[15], e->data[16], e->data[17], e->data[18], e->data[19], e->data[20], xfer,
                                   e->data[4], e->data[5], e->data[6], e->data[7]);
                } else if (op == 0x12) {
                    /* INQUIRY, including the page a sync host reads the
                     * Checkpoint from (EVPD=1, page 0xC0). Without the page
                     * number every INQUIRY looks alike, so a host that never
                     * asks, and a guest that answers the wrong page, cannot be
                     * told apart in this log. */
                    unsigned evpd = e->data[16] & 0xffu;
                    unsigned page = e->data[17] & 0xffu;
                    unsigned alloc = ((unsigned)e->data[18] << 8) | e->data[19];
                    g_evpd_page = (e->data[16] & 1) ? (int)page : -1;
                    usb_bridge_log("CBW INQUIRY evpd %u page 0x%02x alloc %u (%u bytes); tag %02x%02x%02x%02x",
                                   evpd, page, alloc, xfer,
                                   e->data[4], e->data[5], e->data[6], e->data[7]);
                } else {
                    usb_bridge_log("CBW op 0x%02x (%u bytes); tag %02x%02x%02x%02x",
                                   op, xfer, e->data[4], e->data[5], e->data[6], e->data[7]);
                }
                if (op == 0xc6) {
                    /* Apple vendor firmware stream: 90 start, 91 chunk,
                     * 92 end, 94 repartition. Acknowledge locally so the
                     * host reaches its reboot request, and keep the data
                     * away from the guest's visible disk. */
                    unsigned sub = e->data[16];
                    apple_local = 1;
                    if (sub == 0x90) {
                        uint32_t fwlen = ((uint32_t)e->data[18] << 24) |
                                         ((uint32_t)e->data[19] << 16) |
                                         ((uint32_t)e->data[20] << 8) | e->data[21];
                        g_apple_upload = 1;
                        usb_bridge_log("Apple firmware upload start (kind %u, %u bytes); kept off the vPod disk",
                                       e->data[17] & 0xffu, fwlen);
                        if (xfer && !(e->data[12] & 0x80)) {
                            g_apple_data_left = xfer; g_apple_csw_tag = g_cbw_tag;
                            g_apple_csw_pending = 1;
                        } else {
                            apple_send_csw(g_cbw_tag);
                        }
                    } else if (sub == 0x91) {
                        usb_bridge_log("Apple firmware chunk (%u bytes); kept off the vPod disk", xfer);
                        if (xfer && !(e->data[12] & 0x80)) {
                            g_apple_data_left = xfer; g_apple_csw_tag = g_cbw_tag;
                            g_apple_csw_pending = 1;
                        } else {
                            apple_send_csw(g_cbw_tag);
                        }
                    } else if (sub == 0x92) {
                        usb_bridge_log("Apple firmware upload end");
                        apple_send_csw(g_cbw_tag);
                    } else if (sub == 0x94) {
                        g_apple_restore = 1;
                        apple_marker(APPLE_RESTORE_REQUEST, "restore");
                        apple_send_csw(g_cbw_tag);
                        unlink(BRIDGE_REQUEST);
                    } else {
                        apple_local = 0;    /* 0x95 size query is read-only */
                    }
                }
                /* FORMAT UNIT is a restore request: acknowledge it locally so
                 * the host closes the command and the guest's volume is not
                 * low-level formatted. A WRITE to LBA 0 is not: the guest's
                 * LUN is the data volume alone, so block 0 is its boot sector,
                 * written by every mount, Mac Erase (HFS+) and PC format
                 * (rig 2026-12-20: taking it for a restore cut the session
                 * and lost the write); the guest answers it. */
                if (op == 0x04 && !g_apple_restore) {
                    g_apple_restore = 1;
                    apple_local = 1;
                    apple_marker(APPLE_RESTORE_REQUEST, "restore");
                    usb_bridge_log("host FORMAT UNIT: kept off the vPod disk");
                    if (xfer && !(e->data[12] & 0x80)) {
                        g_apple_data_left = xfer; g_apple_csw_tag = g_cbw_tag;
                        g_apple_csw_pending = 1;
                    } else {
                        apple_send_csw(g_cbw_tag);
                    }
                    unlink(BRIDGE_REQUEST);
                }
                /* START STOP UNIT with Start=0 stops/ejects the medium.  macOS
                 * sends LoEj=0 (CDB[4]=0x00) for an eject, Linux sends
                 * LoEj=1 (0x02); both mean the host is done with the disk.
                 * Start=1 (0x01/0x03) is a load/start and is left alone.
                 * RepriseOS leaves its USB stack running after this command,
                 * so the guest panel stayed on "Connected" forever. Record
                 * the eject and withdraw the bridge request: poll stops the
                 * bridge, and podium-usbd keeps the port for the guest but
                 * waits for a cable replug before offering the disk again.
                 * After an Apple firmware upload this is the reboot request. */
                if (op == 0x1b && !(e->data[19] & 1u)) {
                    if (g_apple_upload && !g_apple_restore &&
                        access(APPLE_RESTORE_REQUEST, F_OK) != 0)
                        apple_marker(APPLE_UPDATE_REQUEST, "update");
                    bridge_disk_state(0);
                    usb_bridge_log("computer ejected the disk (START STOP UNIT LoEj %u Start %u)",
                                   (e->data[19] >> 1) & 1u, e->data[19] & 1u);
                    g_eject_wait_csw = 1;   /* withdrawn once the guest answers */
                    g_eject_tag = g_cbw_tag;
                    g_eject_cbw_at = bridge_now_ms();
                }
                /* WRITE BUFFER (CDB at byte 15): low 5 bits of CDB byte 1
                 * are mode 1, CDB byte 2 (buffer ID) is zero, and the high
                 * offset byte (CDB byte 3) is at least 0x0c (the clock
                 * buffer sits at 0x0c0000). iTunes sets the iPod clock with
                 * this 12-byte command; keep the payload for the host clock. */
                if (op == 0x3b && !(e->data[12] & 0x80) &&
                    (e->data[16] & 0x1f) == 1 && e->data[17] == 0 &&
                    e->data[18] >= 0x0c && xfer >= 12u) {
                    g_wb_pending = 1;
                    g_wb_have = 0;
                } else {
                    g_wb_pending = 0;
                    g_wb_have = 0;
                }
            } else if (!e->in && e->data && e->len && g_wb_pending) {
                uint32_t take = e->len;
                if (take > sizeof g_wb_buf - g_wb_have)
                    take = (uint32_t)sizeof g_wb_buf - g_wb_have;
                memcpy(g_wb_buf + g_wb_have, e->data, take);
                g_wb_have += take;
                if (g_wb_have >= sizeof g_wb_buf) {
                    g_wb_pending = 0;
                    s5l8702_clock_from_write_buffer(g_wb_buf);
                }
            }
            if (!apple_local)
                g_ctl->ep_done(e->ep, e->in, e->data, e->len);
            break;
        case EV_DISCONNECT:
            /* The computer stopped driving the port, not the cable leaving:
             * the bridge is still open (g_fd >= 0) and keeps the B-session
             * valid, so the retail driver does not re-run its cable-out
             * workaround, which never clears the read-only B-session-end bit
             * and so spins without answering the next setup. */
            if (g_fd < 0) g_ctl->disconnect();
            break;
        }
        free(e->data);
        free(e);
    }
    if (g_ctl->service)
        g_ctl->service();
}

/* Drive the controller's D+ pull-up the way the guest's RUN bit does on real
 * hardware: RUN cleared while on the bus is a detach the computer sees, RUN
 * set again is an attach it enumerates afresh. Rockbox clears and sets RUN
 * when it moves from its first enumeration into full mass storage, and resets
 * its controller in between; without the detach the computer kept the old
 * enumeration, sent commands into the reset controller and only recovered
 * after two 10 s command timeouts and a bus reset (the slow mount). Uses the
 * UDC's soft_connect control, which leaves the raw gadget bound, so the
 * guest's own session (and its cable state) is untouched. */

static void soft_connect(int on) {
    char path[128];
    snprintf(path, sizeof path, "/sys/class/udc/%s/soft_connect", UDC_DEVICE);
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) { usb_bridge_log("soft_connect: %s", strerror(errno)); return; }
    const char *v = on ? "connect" : "disconnect";
    if (write(fd, v, strlen(v)) < 0) usb_bridge_log("soft_connect %s: %s", v, strerror(errno));
    else usb_bridge_log("guest RUN %d: the computer sees the device %s", on, on ? "attach" : "detach");
    close(fd);
}

void usb_bridge_guest_run(int run) {
    if (run != g_guest_run && g_fd >= 0) {
        if (!run && g_bus && !g_soft_off) { soft_connect(0); g_soft_off = 1; }
        else if (run && g_soft_off) { soft_connect(1); g_soft_off = 0; }
    }
    if (run != g_guest_run) {
        /* The wait from the cable to the guest's driver is the number a
         * slow mid-session attach is diagnosed with. */
        if (run && g_opened_ms)
            usb_bridge_log("guest: USBCMD.RUN %d (%lld ms after the cable)",
                           run, bridge_now_ms() - g_opened_ms);
        else
            usb_bridge_log("guest: USBCMD.RUN %d", run);
    }
    g_guest_run = run;
    if (run) {
        g_run_off_at = 0;
        g_run_retry_at = 0;
        bridge_connect();
    } else if (g_bus && !g_run_off_at) {
        g_run_off_at = bridge_now_ms();
    }
}

int usb_bridge_vbus(void) { return g_fd >= 0; }
int usb_bridge_take_touch(void) { int t = g_touch; g_touch = 0; return t; }
void usb_bridge_cbw_in_phase(uint32_t *len, uint32_t *seq) {
    if (len) *len = g_cbw_in_len;
    if (seq) *seq = g_cbw_seq;
}
void usb_bridge_ctrl_in(const uint8_t *data, uint32_t len) { answer(ANS_IN, data, len); }
void usb_bridge_ctrl_ack(void) { answer(ANS_ACK, NULL, 0); }
void usb_bridge_ctrl_stall(void) { answer(ANS_STALL, NULL, 0); }
void usb_bridge_ctrl_in_tok(unsigned token, const uint8_t *data, uint32_t len) {
    answer_tok(token, ANS_IN, data, len);
}
void usb_bridge_ctrl_ack_tok(unsigned token) { answer_tok(token, ANS_ACK, NULL, 0); }
void usb_bridge_ctrl_stall_tok(unsigned token) { answer_tok(token, ANS_STALL, NULL, 0); }
void usb_bridge_ctrl_abandon(void) {
    __atomic_store_n(&g_abandon_pending, 1, __ATOMIC_RELEASE);
}

/* Per-command latency of the guest's disk, in milliseconds, for finding
 * where a slow mount spends its time. Three stretches are timed for each
 * Bulk-Only command: the command block handed to the guest until its first
 * data (guest + disk), that data until the status block (data phase), and the
 * status until the next command block reaches the guest (the computer's
 * turnaround plus the bridge's OUT path). Averages are logged every 5 s
 * while commands flow; nothing is logged when the port is idle. Called from
 * the guest thread (command delivery) and the guest's IN writes only. */
static struct {
    uint64_t cbw, data, csw;            /* timestamps of the current command, 0 = not seen */
    uint64_t sum_guest, sum_data, sum_turn, window;
    unsigned n, n_turn;
} g_lat;

static void lat_event(int kind) {       /* 0 = command delivered, 1 = data out, 2 = status out */
    uint64_t now = bridge_now_ms();
    if (kind == 0) {
        if (g_lat.csw) { g_lat.sum_turn += now - g_lat.csw; g_lat.n_turn++; }
        g_lat.cbw = now; g_lat.data = g_lat.csw = 0;
    } else if (kind == 1) {
        if (g_lat.cbw && !g_lat.data) g_lat.data = now;
    } else if (g_lat.cbw) {
        uint64_t first = g_lat.data ? g_lat.data : now;
        g_lat.sum_guest += first - g_lat.cbw;
        g_lat.sum_data += now - first;
        g_lat.n++;
        g_lat.csw = now;
        g_lat.cbw = 0;
    }
    if (!g_lat.window) g_lat.window = now;
    if (now - g_lat.window >= 5000 && g_lat.n) {
        usb_bridge_log("scsi timing: %u commands in %llu ms; avg ms: to first data %.1f, data %.1f, between commands %.1f",
                       g_lat.n, (unsigned long long)(now - g_lat.window),
                       (double)g_lat.sum_guest / g_lat.n, (double)g_lat.sum_data / g_lat.n,
                       g_lat.n_turn ? (double)g_lat.sum_turn / g_lat.n_turn : 0.0);
        g_lat.sum_guest = g_lat.sum_data = g_lat.sum_turn = 0;
        g_lat.n = g_lat.n_turn = 0;
        g_lat.window = now;
    }
}

/* Keeps the identity record the guest gives a sync host, so its serial,
 * FireWire GUID and family can be compared with the USB serial and the
 * volume's SysInfo without a USB analyser.
 *
 * page/data/len: one INQUIRY EVPD answer from the guest (4-byte header:
 * qualifier, page, reserved, payload length).  The record is the payloads
 * of pages 0xC2 onward in page order (page 0xC0 is only the list), so page
 * 0xC2 starts the file again and each later page appends to it.
 * Side effect: writes /run/podium/checkpoint-guest.xml (RAM-backed, lost at
 * reboot).  It never changes what the computer receives, and ignores an
 * answer whose header does not name the page asked for. */
static void evpd_keep(int page, const uint8_t *data, uint32_t len) {
    if (page < 0xc2 || len < 4 || data[1] != (uint8_t)page)
        return;
    uint32_t n = data[3];
    if (n > len - 4)
        n = len - 4;
    FILE *f = fopen("/run/podium/checkpoint-guest.xml", page == 0xc2 ? "w" : "a");
    if (!f)
        return;
    fwrite(data + 4, 1, n, f);
    fclose(f);
}

static int in_trace_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("USB_IN_TRACE") != NULL;
    return on;
}

void usb_bridge_ep_write(int ep, uint8_t *data, uint32_t len,
                         const uint32_t *chunks, int nchunks) {
    /* A Bulk-Only CSW starts with "USBS"; its last byte is the status and
     * the four bytes before it the residue.  A failed status is the one
     * fact the daemon can act on: the guest's USB stack has an answer for
     * the computer, but it is not a working disk.  Log only failures, so a
     * working sync does not fill the log with one line per sector. */
    int is_csw = len == 13 && data && !memcmp(data, "USBS", 4);
    if (in_trace_on()) {
        if (is_csw) {
            uint32_t residue = (uint32_t)data[8] | ((uint32_t)data[9] << 8) |
                               ((uint32_t)data[10] << 16) | ((uint32_t)data[11] << 24);
            uint32_t tag;
            memcpy(&tag, data + 4, 4);
            usb_bridge_log("CSW op=0x%02x tag=%08x status=%u residue=%u",
                           g_cbw_op < 0 ? 0u : (unsigned)g_cbw_op, tag, data[12], residue);
        } else {
            uint32_t sum = 0;
            unsigned b510a = 0, b510b = 0;
            if (data) {
                for (uint32_t i = 0; i < len; i++) sum = sum * 33u + data[i];
                if (len >= 512) { b510a = data[510]; b510b = data[511]; }
            }
            usb_bridge_log("ep_write ep=%d len=%u nchunks=%d first=%02x %02x %02x %02x b510=%02x %02x sum=%08x",
                           ep, len, nchunks, len > 0 && data ? data[0] : 0, len > 1 && data ? data[1] : 0,
                           len > 2 && data ? data[2] : 0, len > 3 && data ? data[3] : 0,
                           b510a, b510b, sum);
        }
    }
    lat_event(is_csw ? 2 : 1);
    if (is_csw && g_eject_wait_csw) {
        g_eject_wait_csw = 0;
        g_eject_csw_at = bridge_now_ms();
    }
    /* Only an answer that needs the medium says that it is ready. INQUIRY
     * (0x12) is answered without one: counting it kept the computer's bus
     * resets from a guest that was still opening its disk, and those are the
     * computer's last way to get such a guest back in step. */
    if (is_csw && !data[12] &&
        (g_cbw_op == 0x00 || g_cbw_op == 0x25 || g_cbw_op == 0x28 || g_cbw_op == 0x2a))
        bridge_disk_state(1);
    if (is_csw && data[12]) {
        uint32_t residue = (uint32_t)data[8] | ((uint32_t)data[9] << 8) |
                           ((uint32_t)data[10] << 16) | ((uint32_t)data[11] << 24);
        uint32_t tag;

        /* The tag says whether this status answers the command the bridge
         * last delivered (Bulk-Only pairs them one to one) or is left over
         * from an earlier one, which is a transport fault, not a refusal. */
        memcpy(&tag, data + 4, 4);
        usb_bridge_log("SCSI CSW status %u, residue %u: the guest refused command 0x%02x%s",
                       data[12], residue, g_cbw_op < 0 ? 0u : (unsigned)g_cbw_op,
                       g_cbw_op < 0 ? " (no command block seen)" :
                       tag == g_cbw_tag ? "" : " (tag does not match it)");
    }
    /* The two answers that explain a refusal and a disk's size, decoded from
     * the guest's own data stage: REQUEST SENSE (0x03) gives the sense key,
     * ASC and ASCQ in fixed format (bytes 2, 12, 13); READ CAPACITY(10)
     * (0x25) gives the last block and the block length, both big-endian.
     * A sense of "no sense" is not logged, so a working disk stays quiet. */
    if (!is_csw && data && g_cbw_op == 0x03 && len >= 14 &&
        ((data[2] & 0x0f) || data[12] || data[13])) {
        usb_bridge_log("REQUEST SENSE: key 0x%x, ASC 0x%02x, ASCQ 0x%02x",
                       data[2] & 0x0fu, data[12], data[13]);
        if ((data[2] & 0x0f) == 2 && data[12] == 0x3a)
            bridge_disk_state(0);   /* medium not present: not in disk mode */
    }
    if (!is_csw && data && g_cbw_op == 0x25 && len >= 8) {
        uint32_t last = (uint32_t)data[0] << 24 | (uint32_t)data[1] << 16 |
                        (uint32_t)data[2] << 8 | data[3];
        uint32_t blen = (uint32_t)data[4] << 24 | (uint32_t)data[5] << 16 |
                        (uint32_t)data[6] << 8 | data[7];
        usb_bridge_log("READ CAPACITY: last block %u, %u-byte blocks (%llu MB)",
                       last, blen,
                       (unsigned long long)(((uint64_t)last + 1) * blen / 1000000u));
    }
    /* REQUEST SENSE data (fixed format, 0x70/0x71): the reason behind the
     * refusal just logged, as key/ASC/ASCQ (02/04/xx is "not ready"). */
    if (!is_csw && data && len >= 14 && len <= 252 && (data[0] & 0x7e) == 0x70 && (data[2] & 0x0f))
        usb_bridge_log("SCSI sense key %x asc %02x ascq %02x", data[2] & 0x0f, data[12], data[13]);
    if (g_evpd_page >= 0 && !is_csw) {
        usb_bridge_log("INQUIRY page 0x%02x: the guest answered %u bytes (%02x %02x %02x %02x)",
                       (unsigned)g_evpd_page, (unsigned)len,
                       len > 0 ? data[0] : 0, len > 1 ? data[1] : 0,
                       len > 2 ? data[2] : 0, len > 3 ? data[3] : 0);
        evpd_keep(g_evpd_page, data, len);
    }
    if (is_csw && g_evpd_page >= 0) {
        uint32_t residue = (uint32_t)data[8] | ((uint32_t)data[9] << 8) |
                           ((uint32_t)data[10] << 16) | ((uint32_t)data[11] << 24);
        usb_bridge_log("INQUIRY page 0x%02x: CSW status %u residue %u",
                       (unsigned)g_evpd_page, data[12], residue);
    }
    struct ep_thread *t = ep_find(ep, 1);
    uint32_t *copy = NULL;
    if (chunks && nchunks > 0) {
        copy = malloc(sizeof *copy * (size_t)nchunks);
        if (copy) memcpy(copy, chunks, sizeof *copy * (size_t)nchunks);
        else nchunks = 0;
    }
    if (!t) {
        /* The guest queued a report but this endpoint has no host endpoint
         * (the controller refused it, or its interface was dropped), so there
         * is nowhere to send it. Completing the guest's transfer keeps its
         * endpoint from wedging; the log names the reason the host saw
         * nothing. One line per endpoint, not per keystroke. */
        static uint8_t said[16];
        if (ep > 0 && ep < 16 && !said[ep]) {
            said[ep] = 1;
            usb_bridge_log("endpoint 0x%02x IN: no host endpoint for the guest's %u bytes; "
                           "dropped (see this endpoint's enable line above)",
                           (unsigned)(ep | 0x80), (unsigned)len);
        }
        free(data);
        free(copy);
        g_ctl->ep_done(ep, 1, NULL, len);
        return;
    }
    pthread_mutex_lock(&t->lock);
    free(t->data);
    free(t->chunks);
    t->data = data; t->len = len; t->chunks = copy; t->nchunks = nchunks; t->job = 1;
    pthread_cond_signal(&t->cond);
    pthread_mutex_unlock(&t->lock);
}

void usb_bridge_ep_read(int ep, uint32_t max) {
    struct ep_thread *t = ep_find(ep, 0);
    if (!t) {
        if (ep >= 0 && ep < 16 && max > g_early_read[ep]) g_early_read[ep] = max;
        return;
    }
    pthread_mutex_lock(&t->lock);
    /* A read already pending was sized from the computer's command block,
     * which is the exact length the computer will send; a guest buffer can
     * be larger, and a larger read of whole packets never completes. */
    if (!t->job) { t->len = max; t->job = 1; }
    pthread_cond_signal(&t->cond);
    pthread_mutex_unlock(&t->lock);
}

/* Mirror a guest bulk/interrupt endpoint stall (EPCTRL bit) onto the UDC.
 *
 * A Bulk-Only device that refuses a data phase stalls the pipe, the computer
 * answers with CLEAR_FEATURE(ENDPOINT_HALT), and only then reads the CSW.
 * The Y2's controller driver (musb) answers that CLEAR_FEATURE inside the
 * kernel and never passes it to the gadget, so the guest never saw it: the
 * retail driver kept its endpoint stalled and held the CSW until a bus reset
 * 30 s later (MODE SENSE page 8 on every Linux mount).  So once the halt is
 * on the controller, the bridge gives the guest the CLEAR_FEATURE itself; the
 * guest then queues its CSW, which the controller keeps back while halted
 * and sends as soon as the computer clears the halt.  The guest's own
 * un-stall that follows is not forwarded: lifting the halt early would let
 * the CSW out as if it were data, before the computer had seen the stall.
 * An endpoint with no live worker is returned from below: there is no host
 * pipe to clear, so the guest is not waiting on this path either. */
void usb_bridge_ep_stall(int ep, int in, int stalled) {
    if (g_fd < 0 || ep <= 0 || ep >= 16) return;
    in = in ? 1 : 0;
    struct ep_thread *t = ep_find(ep, in);
    if (!t || t->handle < 0) return;
    if (!stalled) {
        if (g_host_lifts_halt[ep][in]) { g_host_lifts_halt[ep][in] = 0; return; }
        ioctl(g_fd, USB_RAW_IOCTL_EP_CLEAR_HALT, (uint32_t)t->handle);
        return;
    }
    /* A device that sends less than the computer asked for sends its data
     * and then stalls (the Bulk-Only "device sends less" case): an INQUIRY
     * page of 252 bytes against an allocation of 255.  The guest sets the
     * stall right after priming that data, but the bridge's endpoint worker
     * only hands the data to the controller when the computer reads it.  A
     * halt set first made the computer see the stall where the data
     * belonged and then read the data where it expected the CSW; a halt set
     * while the data was still queued is refused by the controller (EAGAIN)
     * and never reached the computer at all.  So wait for the queued IN data
     * to go out first: at most 250 ms (a computer reads a short answer in
     * well under a millisecond), then halt regardless. */
    /* Only the guest thread (this one) queues IN jobs, so nothing new can
     * become busy while we wait.  The last pass halts even if the data is
     * still out: a late stall beats none, which would leave the guest
     * waiting for a CLEAR_FEATURE that never comes. */
    int rc = -1;
    for (int i = 0; i < 250; i++) {
        int busy = in && (t->job || t->sending);
        if (!busy || i == 249) {
            rc = ioctl(g_fd, USB_RAW_IOCTL_EP_SET_HALT, (uint32_t)t->handle);
            if (rc == 0 || errno != EAGAIN) break;
        }
        usleep(1000);
    }
    usb_bridge_log("guest stalled %s %02x: halt %s", in ? "IN" : "OUT", ep | (in ? 0x80 : 0),
                   rc < 0 ? strerror(errno) : "set");
    /* The controller answers EINVAL when the endpoint is already halted or
     * its state forbids a new halt.  The computer then never saw a stall,
     * but the guest is still waiting for a CLEAR_FEATURE before it will
     * queue the command status.  Returning here left that clear pending
     * forever: every READ(10) ended at "guest stalled IN 83: halt Invalid
     * argument", and macOS could read no sector.  Deliver the clear the
     * guest is waiting for; the host pipe is already unhalted, so nothing
     * is hidden from the computer. */
    g_host_lifts_halt[ep][in] = 1;
    struct event s = { .type = EV_SETUP, .local = 1 };
    const uint8_t clear[8] = { USB_DIR_OUT | USB_TYPE_STANDARD | USB_RECIP_ENDPOINT,
                               USB_REQ_CLEAR_FEATURE, USB_ENDPOINT_HALT, 0,
                               (uint8_t)(ep | (in ? 0x80 : 0)), 0, 0, 0 };
    memcpy(s.setup, clear, 8);
    post(s);
}

void usb_bridge_flush(uint32_t pipes) { (void)pipes; }
