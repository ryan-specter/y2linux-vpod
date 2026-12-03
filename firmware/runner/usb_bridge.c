/* The guest's USB device controller on the Y2's real USB port.
 *
 * Linux's raw gadget (/dev/raw-gadget, the module raw_gadget.ko) hands a
 * user program the USB device controller: every request the computer sends
 * to the device, and the endpoints the device declares. The bridge passes
 * them to the guest's controller model (dev_arc.c) and the guest's answers
 * back, without understanding them: the guest's own USB stack is the
 * device the computer sees, with its descriptors, its screens and its disk
 * mode.
 *
 * Threads, so that the emulated CPU never waits for USB:
 *   control   fetches the raw gadget's events (connect, reset, control
 *             requests, disconnect), hands each request to the guest and
 *             answers the computer with the guest's reply (data, an
 *             acknowledgement, or a stall);
 *   endpoints one per direction of each endpoint the guest's configuration
 *             declares: IN writes what the guest primed, OUT reads up to
 *             what the guest primed.
 * Everything for the guest goes through a queue that usb_bridge_poll()
 * empties on the runner's thread.
 *
 * Start and stop: podium-usbd takes the USB controller from Linux's own
 * gadget and writes BRIDGE_REQUEST when a computer is connected while a
 * guest runs; the bridge starts then. When the computer goes away the
 * bridge stops and removes the file, and podium-usbd gives the controller
 * back. Nothing happens while the file is absent.
 */
#define _GNU_SOURCE
#include "usb_bridge.h"
#include "dev.h"
#include "raw_gadget.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <stdarg.h>

#define BRIDGE_REQUEST "/run/podium-usb-bridge"
#define RAW_DEVICE "/dev/raw-gadget"
#define UDC_DRIVER "musb-hdrc"
#define UDC_DEVICE "musb-hdrc.4.auto"
#define GUEST_ANSWER_MS 5000        /* a control request the guest does not answer is stalled */
#define MAX_EP0 4096
#define MAX_EPS 8

#define BRIDGE_LOG "/data/podium/logs/usb-bridge.log"

/* A line to the runtime's log and to BRIDGE_LOG, which outlives the
 * runtime (its own log starts empty at each start). */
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

/* ---- the queue to the runner's thread ---- */
enum { EV_CONNECT, EV_RESET, EV_SETUP, EV_EP_DONE, EV_DISCONNECT };
struct event {
    int type, ep, in, local;
    uint8_t setup[8];
    uint8_t *data;
    uint32_t len;
    struct event *next;
};
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct event *g_head, *g_tail;

static void post(struct event e) {
    struct event *n = malloc(sizeof *n);
    if (!n) return;
    *n = e;
    n->next = NULL;
    pthread_mutex_lock(&g_lock);
    if (g_tail) g_tail->next = n; else g_head = n;
    g_tail = n;
    pthread_mutex_unlock(&g_lock);
}

/* Start a thread with every signal blocked: the runner's timer tick and its
 * trap handlers work on the emulated CPU's thread and must never run on a
 * bridge thread. */
static void spawn(pthread_t *t, void *(*fn)(void *), void *arg) {
    sigset_t all, old;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &old);
    pthread_create(t, NULL, fn, arg);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
}

/* ---- the bridge ---- */
static int g_fd = -1, g_running;
static int g_bus;                  /* RUN issued: the Y2 is on the bus */
static int g_guest_run;            /* the guest's USBCMD.RUN */
static void bridge_connect(void);

/* The cable as the guests see it. The retail firmware's USBPowerSense task
 * (entry 0x284a54) watches GPIO pin 101 (pin n is port n/8 - 1, bit n%8:
 * L5) and takes a low level as USB power (0x1c7e38); L4 is the detect line
 * its controller model reads (high = attached). Rockbox's USB driver reads
 * port A's input value (0x6000d030) and takes A4 low as an attached host.
 * All three follow the bridge: they are only true while it holds the port,
 * so a guest never sees a host that is not there. */
static void cable(int in) {
    gpio_set_input(11, 4, in);
    gpio_set_input(11, 5, !in);
    gpio_set_input(0, 4, !in);
}
static pthread_t g_ctrl;

/* The guest's answer to the control request in progress. */
enum { ANS_NONE, ANS_IN, ANS_ACK, ANS_STALL };
static pthread_mutex_t g_ans_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_ans_cond = PTHREAD_COND_INITIALIZER;
static int g_ans;
static uint8_t g_ans_data[MAX_EP0];
static uint32_t g_ans_len;

/* The guest's configuration descriptor (from its GET_DESCRIPTOR answer). */
static uint8_t g_config[MAX_EP0];
static uint32_t g_config_len;

/* An endpoint thread: one direction of one endpoint. */
struct ep_thread {
    int used, ep, in, handle;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    int job;                        /* a write or a read waits */
    uint8_t *data;
    uint32_t len;
};
static struct ep_thread g_eps[MAX_EPS];

/* Reads the guest asked for before the bridge enabled the endpoint (it may
 * prime its OUT endpoint before SET_CONFIGURATION reaches the bridge): the
 * largest length per endpoint number, 0 for none. configure() starts them. */
static uint32_t g_early_read[16];

static void answer(int kind, const uint8_t *data, uint32_t len) {
    pthread_mutex_lock(&g_ans_lock);
    g_ans = kind;
    g_ans_len = len > MAX_EP0 ? MAX_EP0 : len;
    if (data && g_ans_len) memcpy(g_ans_data, data, g_ans_len);
    pthread_cond_signal(&g_ans_cond);
    pthread_mutex_unlock(&g_ans_lock);
}

/* Wait for the guest's answer; ANS_STALL after GUEST_ANSWER_MS. */
static int wait_answer(void) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += GUEST_ANSWER_MS / 1000;
    pthread_mutex_lock(&g_ans_lock);
    while (g_ans == ANS_NONE)
        if (pthread_cond_timedwait(&g_ans_cond, &g_ans_lock, &t) == ETIMEDOUT) { g_ans = ANS_STALL; break; }
    int a = g_ans;
    g_ans = ANS_NONE;
    pthread_mutex_unlock(&g_ans_lock);
    return a;
}

/* Raw gadget endpoint I/O with an inline buffer. */
static int ep_io(unsigned long req, int ep, uint8_t *data, uint32_t len) {
    struct usb_raw_ep_io *io = malloc(sizeof *io + len);
    if (!io) return -1;
    io->ep = (uint16_t)ep;
    io->flags = 0;
    io->length = len;
    if (data && len && req != USB_RAW_IOCTL_EP_READ && req != USB_RAW_IOCTL_EP0_READ) memcpy(io->data, data, len);
    int rc = ioctl(g_fd, req, io);
    if (rc > 0 && data && (req == USB_RAW_IOCTL_EP_READ || req == USB_RAW_IOCTL_EP0_READ)) memcpy(data, io->data, (size_t)rc);
    free(io);
    return rc;
}

/* An endpoint thread's loop: wait for a job, do it, report it. */
static void *ep_main(void *arg) {
    struct ep_thread *t = arg;
    for (;;) {
        pthread_mutex_lock(&t->lock);
        /* A disabled endpoint (after a bus reset, until the next
         * SET_CONFIGURATION) keeps its job: the transfer runs once the
         * endpoint is enabled again, as the guest's queued transfer does. */
        while ((!t->job || t->handle < 0) && g_running) pthread_cond_wait(&t->cond, &t->lock);
        if (!g_running) { pthread_mutex_unlock(&t->lock); break; }
        uint8_t *data = t->data;
        uint32_t len = t->len;
        int handle = t->handle;
        t->job = 0;
        t->data = NULL;
        pthread_mutex_unlock(&t->lock);
        uint8_t *buf = t->in ? data : malloc(len ? len : 1);
        int rc = buf ? ep_io(t->in ? USB_RAW_IOCTL_EP_WRITE : USB_RAW_IOCTL_EP_READ, handle, buf, len) : -1;
        if (rc < 0) {
            /* The endpoint went away under the transfer (a reset or the
             * computer leaving). Put the job back unless a newer one came;
             * it runs when the endpoint is enabled again. */
            usb_bridge_log("endpoint %02x: %s; transfer kept", t->ep | (t->in ? 0x80 : 0), strerror(errno));
            pthread_mutex_lock(&t->lock);
            if (!t->job) {
                t->job = 1;
                t->len = len;
                if (t->in) t->data = data;
                else free(buf);
                if (t->handle == handle) t->handle = -1;    /* wait for configure() */
            } else {
                free(buf);
            }
            pthread_mutex_unlock(&t->lock);
            continue;
        }
        if (t->in) {
            free(data);
            post((struct event){ .type = EV_EP_DONE, .ep = t->ep, .in = 1, .len = (uint32_t)rc });
        } else {
            post((struct event){ .type = EV_EP_DONE, .ep = t->ep, .in = 0, .data = buf, .len = (uint32_t)rc });
        }
    }
    return NULL;
}

static struct ep_thread *ep_find(int ep, int in) {
    for (int i = 0; i < MAX_EPS; i++)
        if (g_eps[i].used && g_eps[i].ep == ep && g_eps[i].in == in) return &g_eps[i];
    return NULL;
}

/* SET_CONFIGURATION: enable the endpoints of the guest's configuration. */
static void configure(void) {
    uint32_t i = 0;
    int max_power = 250;
    if (g_config_len >= 9) max_power = g_config[8];
    while (i + 2 <= g_config_len && g_config[i] >= 2) {
        const uint8_t *d = g_config + i;
        if (d[1] == USB_DT_ENDPOINT && d[0] >= 7) {
            struct usb_endpoint_descriptor desc;
            memset(&desc, 0, sizeof desc);
            memcpy(&desc, d, 7);
            unsigned maxp = (unsigned)d[4] | ((unsigned)d[5] << 8);
            int h = ioctl(g_fd, USB_RAW_IOCTL_EP_ENABLE, &desc);
            if (h < 0) {
                usb_bridge_log("endpoint %02x attr %02x max %u interval %u: %s",
                               d[2], d[3], maxp, d[6], strerror(errno));
                if (maxp > 64) {
                    desc.wMaxPacketSize = 64;
                    h = ioctl(g_fd, USB_RAW_IOCTL_EP_ENABLE, &desc);
                    usb_bridge_log("  retry with %u-byte packets: %d",
                                   (unsigned)desc.wMaxPacketSize, h);
                }
            }
            int ep = d[2] & 0x0f, in = (d[2] & 0x80) != 0;
            struct ep_thread *old = ep_find(ep, in);
            if (h >= 0 && old) {                    /* enabled again after a reset */
                pthread_mutex_lock(&old->lock);
                old->handle = h;
                pthread_cond_signal(&old->cond);
                pthread_mutex_unlock(&old->lock);
            }
            if (h >= 0 && !old) {
                for (int k = 0; k < MAX_EPS; k++) {
                    struct ep_thread *t = &g_eps[k];
                    if (t->used) continue;
                    memset(t, 0, sizeof *t);
                    t->used = 1; t->ep = ep; t->in = in; t->handle = h;
                    pthread_mutex_init(&t->lock, NULL);
                    pthread_cond_init(&t->cond, NULL);
                    if (!in && g_early_read[ep]) {    /* the guest primed it already */
                        t->len = g_early_read[ep];
                        t->job = 1;
                        g_early_read[ep] = 0;
                    }
                    spawn(&t->thread, ep_main, t);
                    break;
                }
            }
            usb_bridge_log("endpoint %02x enabled (%d)", d[2], h);
        }
        i += d[0];
    }
    ioctl(g_fd, USB_RAW_IOCTL_VBUS_DRAW, (uint32_t)max_power);
    ioctl(g_fd, USB_RAW_IOCTL_CONFIGURE, 0);
}

/* The control thread: the raw gadget's events. */
static void *ctrl_main(void *arg) {
    (void)arg;
    struct { struct usb_raw_event e; uint8_t data[MAX_EP0]; } ev;
    while (g_running) {
        ev.e.type = 0;
        ev.e.length = sizeof ev.data;
        if (ioctl(g_fd, USB_RAW_IOCTL_EVENT_FETCH, &ev) < 0) {
            /* A reset or a restart of the Y2's controller can fail a fetch.
             * Ending the thread here left every later request unanswered
             * (the controller then stalls them): keep taking events. */
            if (errno == EINTR) continue;
            if (!g_running) break;
            static time_t said;
            if (time(NULL) != said) { said = time(NULL); usb_bridge_log("event fetch: %s", strerror(errno)); }
            usleep(20000);
            continue;
        }
        switch (ev.e.type) {
        case USB_RAW_EVENT_CONNECT:
            usb_bridge_log("computer connected");
            post((struct event){ .type = EV_CONNECT });
            break;
        case USB_RAW_EVENT_RESET: {
            /* the Y2's controller answers SET_ADDRESS itself: the guest gets its own */
            static const uint8_t set_address[8] = { 0x00, USB_REQ_SET_ADDRESS, 1, 0, 0, 0, 0, 0 };
            usb_bridge_log("bus reset");
            /* The reset unconfigures the device: its endpoints go, and the
             * next SET_CONFIGURATION enables them again (configure()). */
            for (int k = 0; k < MAX_EPS; k++) {
                struct ep_thread *t = &g_eps[k];
                if (!t->used || t->handle < 0) continue;
                ioctl(g_fd, USB_RAW_IOCTL_EP_DISABLE, (uint32_t)t->handle);
                pthread_mutex_lock(&t->lock);
                t->handle = -1;
                pthread_mutex_unlock(&t->lock);
            }
            post((struct event){ .type = EV_RESET });
            struct event s = { .type = EV_SETUP, .local = 1 };
            memcpy(s.setup, set_address, 8);
            post(s);
            break;
        }
        case USB_RAW_EVENT_DISCONNECT:
            /* The Y2's controller reports a disconnect when it restarts its
             * session (also right after the bridge binds): the guest is told,
             * the bridge stays. podium-usbd ends it when USB power is gone. */
            usb_bridge_log("computer disconnected");
            post((struct event){ .type = EV_DISCONNECT });
            break;
        case USB_RAW_EVENT_CONTROL: {
            struct usb_ctrlrequest *r = (struct usb_ctrlrequest *)ev.data;
            usb_bridge_log("request %02x %02x %04x %04x %u", r->bRequestType, r->bRequest, r->wValue, r->wIndex, r->wLength);
            int in = (r->bRequestType & USB_DIR_IN) != 0;
            uint16_t wlen = r->wLength;
            struct event s = { .type = EV_SETUP };
            memcpy(s.setup, r, 8);
            int set_config = (r->bRequestType & USB_TYPE_MASK) == USB_TYPE_STANDARD &&
                             r->bRequest == USB_REQ_SET_CONFIGURATION && r->wValue;
            if (set_config) configure();
            /* Apple's vendor power request (OUT, vendor, device, request
             * 0x40, wValue = the charge current in mA): computers send it to
             * every Apple device (Linux's fast-charge driver, iTunes). A real
             * iPod accepts it. The Y2 charges from USB by itself, so the
             * bridge accepts it here instead of making the guest's USB stack
             * answer a request it may not know (an unanswered control
             * request makes the computer reset the device). */
            if (r->bRequestType == (USB_DIR_OUT | USB_TYPE_VENDOR | USB_RECIP_DEVICE) &&
                r->bRequest == 0x40 && wlen == 0) {
                usb_bridge_log("  bridge: power request %u mA accepted", r->wValue);
                ep_io(USB_RAW_IOCTL_EP0_READ, 0, NULL, 0);   /* the status stage */
                break;
            }
            if (!in && wlen) {                      /* OUT with data: read it first */
                s.data = malloc(wlen);
                int rc = s.data ? ep_io(USB_RAW_IOCTL_EP0_READ, 0, s.data, wlen) : -1;
                s.len = rc > 0 ? (uint32_t)rc : 0;
                post(s);
                wait_answer();                      /* the status stage is done already */
                break;
            }
            post(s);
            int a = wait_answer();
            usb_bridge_log("  guest: %s %u", a == ANS_IN ? "data" : a == ANS_ACK ? "ack" : "stall/timeout", g_ans_len);
            if (a == ANS_STALL) {
                ioctl(g_fd, USB_RAW_IOCTL_EP0_STALL, 0);
            } else if (in) {
                uint32_t n = g_ans_len < wlen ? g_ans_len : wlen;
                if (r->bRequest == USB_REQ_GET_DESCRIPTOR && (r->wValue >> 8) == USB_DT_CONFIG &&
                    n > g_config_len) {
                    memcpy(g_config, g_ans_data, n);
                    g_config_len = n;
                }
                ep_io(USB_RAW_IOCTL_EP0_WRITE, 0, g_ans_data, n);
            } else {
                ep_io(USB_RAW_IOCTL_EP0_READ, 0, NULL, 0);   /* the status stage */
            }
            break;
        }
        default:
            break;
        }
    }
    return NULL;
}

/* Take the port for the guest. As on a real iPod, the cable comes first:
 * the guest gets VBUS (USB detect high) now, and the Y2 stays off the bus
 * until the guest's own driver sets USBCMD.RUN (bridge_connect). A computer
 * therefore never asks a guest that is not ready yet. The retailOS takes
 * 12 s or more from VBUS to RUN. */
static void bridge_start(void) {
    struct usb_raw_init init;
    g_fd = open(RAW_DEVICE, O_RDWR);
    if (g_fd < 0) { usb_bridge_log("%s: %s", RAW_DEVICE, strerror(errno)); return; }
    memset(&init, 0, sizeof init);
    snprintf((char *)init.driver_name, sizeof init.driver_name, "%s", UDC_DRIVER);
    snprintf((char *)init.device_name, sizeof init.device_name, "%s", UDC_DEVICE);
    init.speed = USB_SPEED_HIGH;
    if (ioctl(g_fd, USB_RAW_IOCTL_INIT, &init) < 0) {
        static time_t said;
        if (time(NULL) - said >= 60) { said = time(NULL); usb_bridge_log("cannot take %s: %s", UDC_DEVICE, strerror(errno)); }
        close(g_fd);
        g_fd = -1;
        return;
    }
    g_config_len = 0;
    memset(g_early_read, 0, sizeof g_early_read);
    g_bus = 0;
    cable(1);                                   /* the cable is in */
    /* A cable in a live host shows up in the controller's port status at
     * once: VBUS is present and the host's pull-downs are on the lines. The
     * guest learns of the connection from PORTSC, not from its own pull-up.
     * Raising it only after the guest's USBCMD.RUN deadlocked both sides:
     * RUN is what the driver issues once it sees a host, and the host cannot
     * enumerate before RUN. */
    arc_connect(1);
    usb_bridge_log("the guest's USB controller is on %s; cable in, waiting for the guest's driver", UDC_DEVICE);
    if (g_guest_run) bridge_connect();          /* the driver already runs (a second session) */
}

/* The guest's driver is running: put the Y2 on the bus (its pull-up) and
 * start taking the computer's requests. */
static void bridge_connect(void) {
    if (g_fd < 0 || g_bus) return;
    if (ioctl(g_fd, USB_RAW_IOCTL_RUN, 0) < 0) {
        usb_bridge_log("cannot connect %s: %s", UDC_DEVICE, strerror(errno));
        return;
    }
    g_bus = 1;
    g_running = 1;
    spawn(&g_ctrl, ctrl_main, NULL);
    usb_bridge_log("the guest's driver runs: on the bus");
}

static void bridge_stop(void) {
    g_running = 0;
    for (int i = 0; i < MAX_EPS; i++) {
        struct ep_thread *t = &g_eps[i];
        if (!t->used) continue;
        pthread_mutex_lock(&t->lock);
        pthread_cond_signal(&t->cond);
        pthread_mutex_unlock(&t->lock);
    }
    if (g_fd >= 0) close(g_fd);     /* closing gives the controller back and ends blocked calls */
    g_fd = -1;
    for (int i = 0; i < MAX_EPS; i++) g_eps[i].used = 0;
    g_bus = 0;
    cable(0);                                   /* the cable is out */
    unlink(BRIDGE_REQUEST);
    usb_bridge_log("stopped");
}

void usb_bridge_poll(void) {
    static time_t last, opened;
    time_t now = time(NULL);
    if (now != last) {
        last = now;
        int want = access(BRIDGE_REQUEST, F_OK) == 0;
        if (want && g_fd < 0) { bridge_start(); opened = now; }
        if (!want && g_fd >= 0) { arc_connect(0); bridge_stop(); }
        /* A guest that never sets USBCMD.RUN leaves the computer seeing
         * nothing. Say so once, with the controller's port status, so the
         * next run says whether the guest reached its USB driver at all. */
        if (g_fd >= 0 && !g_guest_run && opened && now - opened == 20)
            usb_bridge_log("no USBCMD.RUN from the guest 20 s after the cable; "
                           "the computer cannot enumerate");
    }
    for (;;) {
        pthread_mutex_lock(&g_lock);
        struct event *e = g_head;
        if (e) { g_head = e->next; if (!g_head) g_tail = NULL; }
        pthread_mutex_unlock(&g_lock);
        if (!e) break;
        switch (e->type) {
        case EV_CONNECT: usb_bridge_log("to guest: connect"); arc_connect(1); break;
        case EV_RESET: usb_bridge_log("to guest: bus reset"); if (!arc_connected()) arc_connect(1); arc_reset(); break;
        case EV_SETUP:
            usb_bridge_log("to guest: setup %02x %02x%s", e->setup[0], e->setup[1], e->local ? " (own SET_ADDRESS)" : "");
            arc_setup(e->setup, e->data, e->len, e->local);
            break;
        case EV_EP_DONE: arc_ep_done(e->ep, e->in, e->data, e->len); break;
        case EV_DISCONNECT: arc_connect(0); break;
        }
        free(e->data);
        free(e);
    }
}

/* ---- from the controller model ---- */
void usb_bridge_guest_run(int run) {
    if (run != g_guest_run) usb_bridge_log("guest: USBCMD.RUN %d", run);
    g_guest_run = run;
    if (run) bridge_connect();
}

int usb_bridge_vbus(void) { return g_fd >= 0; }
void usb_bridge_ctrl_in(const uint8_t *data, uint32_t len) { answer(ANS_IN, data, len); }
void usb_bridge_ctrl_ack(void) { answer(ANS_ACK, NULL, 0); }
void usb_bridge_ctrl_stall(void) { answer(ANS_STALL, NULL, 0); }

void usb_bridge_ep_write(int ep, uint8_t *data, uint32_t len) {
    struct ep_thread *t = ep_find(ep, 1);
    if (!t) { free(data); arc_ep_done(ep, 1, NULL, len); return; }   /* not configured: drop */
    pthread_mutex_lock(&t->lock);
    free(t->data);
    t->data = data; t->len = len; t->job = 1;
    pthread_cond_signal(&t->cond);
    pthread_mutex_unlock(&t->lock);
}

void usb_bridge_ep_read(int ep, uint32_t max) {
    struct ep_thread *t = ep_find(ep, 0);
    if (!t) {                       /* not configured yet: started by configure() */
        if (ep >= 0 && ep < 16 && max > g_early_read[ep]) g_early_read[ep] = max;
        return;
    }
    pthread_mutex_lock(&t->lock);
    t->len = max; t->job = 1;
    pthread_cond_signal(&t->cond);
    pthread_mutex_unlock(&t->lock);
}

void usb_bridge_flush(uint32_t pipes) { (void)pipes; }
