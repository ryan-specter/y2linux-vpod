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
#include "dev.h"
#include "raw_gadget.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define BRIDGE_REQUEST "/run/podium-usb-bridge"
#define RAW_DEVICE "/dev/raw-gadget"
#define UDC_DRIVER "musb-hdrc"
#define UDC_DEVICE "musb-hdrc.4.auto"
#define GUEST_ANSWER_MS 5000        /* stall EP0 if guest does not respond within 5 s */
#define MAX_EP0 4096
#define MAX_EPS 16
#define MAX_CFGS 4

#define BRIDGE_LOG "/data/podium/logs/usb-bridge.log"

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

/* ---- event queue to the runner's thread ---- */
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

/* Spawn a bridge thread with signals blocked so runner timer/SIGILL stay on CPU thread. */
static void spawn(pthread_t *t, void *(*fn)(void *), void *arg) {
    sigset_t all, old;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &old);
    pthread_create(t, NULL, fn, arg);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
}

/* ---- bridge state ---- */
static int g_fd = -1, g_running;
static int g_bus;                   /* RUN issued: pull-up is on the bus */
static int g_guest_run;             /* guest USBCMD.RUN */
static time_t g_run_off_at;         /* wall time USBCMD.RUN cleared while on bus */
static void bridge_connect(void);

/* Cable sense lines for all supported guests:
 *   L4 high  USB host attached (retailOS ARC driver detect)
 *   L5 low   USB VBUS power present (retailOS USBPowerSense pin 101)
 *   A4 low   USB host attached (Rockbox PP502x port A bit 4) */
static void cable(int in) {
    gpio_set_input(11, 4, in);
    gpio_set_input(11, 5, !in);
    gpio_set_input(0, 4, !in);
}
static pthread_t g_ctrl;

/* EP0 guest response synchronization. */
enum { ANS_NONE, ANS_IN, ANS_ACK, ANS_STALL };
static pthread_mutex_t g_ans_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_ans_cond = PTHREAD_COND_INITIALIZER;
static int g_ans;
static uint8_t g_ans_data[MAX_EP0];
static uint32_t g_ans_len;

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
    uint8_t host_addr;
    uint16_t maxpacket;         /* UDC endpoint packet size, for pacing IN data */
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    int job;
    uint8_t *data;
    uint32_t len;
    uint32_t *chunks;           /* guest TD lengths, in order */
    int nchunks;
};
static struct ep_thread g_eps[MAX_EPS];
static uint32_t g_early_read[16];   /* reads primed before SET_CONFIGURATION */

static int ep_supports_xfer(const struct usb_bridge_ep_cap *c, uint8_t attr) {
    switch (attr & USB_ENDPOINT_XFERTYPE_MASK) {
    case USB_ENDPOINT_XFER_BULK: return c->type_bulk;
    case USB_ENDPOINT_XFER_INT:  return c->type_int;
    case USB_ENDPOINT_XFER_ISOC: return c->type_iso;
    default: return 0;
    }
}

/* Match active-altsetting endpoint descriptors against available UDC slots.
 * Rewrites bEndpointAddress (and wMaxPacketSize if above UDC maxpacket) in
 * place inside cfg so the host sees valid UDC addresses and configure() can
 * enable every endpoint without hitting (-1). */
int usb_bridge_remap_config(uint8_t *cfg, uint32_t cfg_len,
                            const struct usb_bridge_ep_cap *udc, int udc_n,
                            struct usb_bridge_ep_map *map_out, int max_map) {
    uint8_t used[USB_RAW_EPS_NUM_MAX];
    uint16_t used_addr[2] = { 1u, 1u }; /* bit 0 reserved for EP0 */
    uint8_t cur_iface = 0, cur_alt = 0;
    int n_map = 0;

    if (!cfg || cfg_len < 9) return 0;
    if (udc_n > USB_RAW_EPS_NUM_MAX) udc_n = USB_RAW_EPS_NUM_MAX;
    memset(used, 0, sizeof used);

    for (uint32_t i = 0; i + 2 <= cfg_len && cfg[i] >= 2; i += cfg[i]) {
        uint8_t *d = cfg + i;
        if (i + d[0] > cfg_len) break;
        if (d[1] == USB_DT_INTERFACE && d[0] >= 9) {
            cur_iface = d[2];
            cur_alt = d[3];
            continue;
        }
        if (d[1] != USB_DT_ENDPOINT || d[0] < 7 || cur_alt != 0) continue;

        uint8_t g_addr = d[2];
        uint8_t g_ep = g_addr & USB_ENDPOINT_NUMBER_MASK;
        int in = (g_addr & USB_ENDPOINT_DIR_MASK) != 0;
        uint8_t attr = d[3];
        uint16_t maxp = (uint16_t)d[4] | ((uint16_t)d[5] << 8);
        uint8_t h_addr = g_addr;

        if (udc && udc_n > 0) {
            int pick = -1;
            /* Pass 1: exact hardware endpoint number match if free. */
            for (int k = 0; k < udc_n; k++) {
                if (used[k]) continue;
                if (!(in ? udc[k].dir_in : udc[k].dir_out)) continue;
                if (!ep_supports_xfer(&udc[k], attr)) continue;
                if (udc[k].addr == g_ep ||
                    (udc[k].addr == USB_RAW_EP_ADDR_ANY && !(used_addr[in] & (1u << g_ep)))) {
                    pick = k;
                    break;
                }
            }
            /* Pass 2: remap to first unused UDC endpoint supporting dir+xfer. */
            if (pick < 0) {
                for (int k = 0; k < udc_n; k++) {
                    if (used[k]) continue;
                    if (!(in ? udc[k].dir_in : udc[k].dir_out)) continue;
                    if (!ep_supports_xfer(&udc[k], attr)) continue;
                    pick = k;
                    break;
                }
            }
            if (pick >= 0) {
                uint8_t num = udc[pick].addr;
                used[pick] = 1;
                if (num == USB_RAW_EP_ADDR_ANY || num == 0 || num > 15) {
                    num = g_ep;
                    if (num == 0 || (used_addr[in] & (1u << num))) {
                        for (uint8_t a = 1; a < 16; a++) {
                            if (!(used_addr[in] & (1u << a))) { num = a; break; }
                        }
                    }
                }
                used_addr[in] |= (uint16_t)(1u << num);
                h_addr = (uint8_t)((in ? USB_DIR_IN : USB_DIR_OUT) | num);
                d[2] = h_addr;
                if (udc[pick].maxpacket > 0 && maxp > udc[pick].maxpacket) {
                    maxp = udc[pick].maxpacket;
                    d[4] = (uint8_t)(maxp & 0xffu);
                    d[5] = (uint8_t)((maxp >> 8) & 0xffu);
                }
            }
        }
        if (map_out && n_map < max_map) {
            map_out[n_map].guest_addr = g_addr;
            map_out[n_map].host_addr = h_addr;
            map_out[n_map].attr = attr;
            map_out[n_map].maxpacket = maxp;
            map_out[n_map].interval = d[6];
            map_out[n_map].iface = cur_iface;
            map_out[n_map].altsetting = cur_alt;
            n_map++;
        }
    }
    return n_map;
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
    c->len = total > MAX_EP0 ? MAX_EP0 : total;
    c->n_map = usb_bridge_remap_config(buf, c->len, g_udc_caps, g_udc_n, c->map, MAX_EPS);
    /* Store the exact patched configuration bytes that are returned to the host. */
    memcpy(c->raw, buf, c->len);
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

static void answer(int kind, const uint8_t *data, uint32_t len) {
    pthread_mutex_lock(&g_ans_lock);
    g_ans = kind;
    g_ans_len = len > MAX_EP0 ? MAX_EP0 : len;
    if (data && g_ans_len) memcpy(g_ans_data, data, g_ans_len);
    pthread_cond_signal(&g_ans_cond);
    pthread_mutex_unlock(&g_ans_lock);
}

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

/* Raw gadget endpoint I/O with explicit transfer flags (e.g. ZLP on short EP0 IN). */
static int ep_io_flags(unsigned long req, int ep, uint8_t *data, uint32_t len, uint16_t flags) {
    struct usb_raw_ep_io *io = malloc(sizeof *io + len);
    if (!io) return -1;
    io->ep = (uint16_t)ep;
    io->flags = flags;
    io->length = len;
    if (data && len && req != USB_RAW_IOCTL_EP_READ && req != USB_RAW_IOCTL_EP0_READ) memcpy(io->data, data, len);
    int rc = ioctl(g_fd, req, io);
    if (rc > 0 && data && (req == USB_RAW_IOCTL_EP_READ || req == USB_RAW_IOCTL_EP0_READ)) memcpy(data, io->data, (size_t)rc);
    free(io);
    return rc;
}

static int ep_io(unsigned long req, int ep, uint8_t *data, uint32_t len) {
    return ep_io_flags(req, ep, data, len, 0);
}

static void *ep_main(void *arg) {
    struct ep_thread *t = arg;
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
            uint16_t maxp = t->maxpacket ? t->maxpacket : 512;
            if (len == 0)
                rc = ep_io(USB_RAW_IOCTL_EP_WRITE, handle, data, 0);
            for (int c = 0; len && c < (nchunks ? nchunks : 1); c++) {
                uint32_t seg = nchunks ? chunks[c] : len;
                if (seg > len - pos) seg = len - pos;
                uint32_t off = 0;
                while (off < seg) {
                    uint32_t chunk = seg - off > maxp ? maxp : seg - off;
                    rc = ep_io(USB_RAW_IOCTL_EP_WRITE, handle, data + pos + off, chunk);
                    if (rc <= 0) break;
                    off += (uint32_t)rc;
                    sent += (uint32_t)rc;
                    if ((uint32_t)rc < chunk) break;
                }
                pos += seg;
                if (rc <= 0 || off < seg) break;
            }
            if (len && sent == 0) {
                usb_bridge_log("endpoint 0x%02x (0x%02x): %s; transfer kept",
                               t->ep | 0x80, t->host_addr, strerror(errno));
                pthread_mutex_lock(&t->lock);
                if (!t->job) {
                    t->job = 1;
                    t->len = len;
                    t->data = data;
                    t->chunks = chunks;
                    t->nchunks = nchunks;
                    if (t->handle == handle) t->handle = -1;
                } else {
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
            int rc = buf ? ep_io(USB_RAW_IOCTL_EP_READ, handle, buf, len) : -1;
            if (rc < 0) {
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
            post((struct event){ .type = EV_EP_DONE, .ep = t->ep, .in = 0, .data = buf, .len = (uint32_t)rc });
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
        int h = ioctl(g_fd, USB_RAW_IOCTL_EP_ENABLE, &desc);
        if (h < 0) {
            usb_bridge_log("endpoint %02x (guest %02x) attr %02x max %u int %u failed: %s",
                           m->host_addr, m->guest_addr, m->attr, m->maxpacket, m->interval, strerror(errno));
            if (desc.wMaxPacketSize > 64) {
                desc.wMaxPacketSize = 64;
                h = ioctl(g_fd, USB_RAW_IOCTL_EP_ENABLE, &desc);
                usb_bridge_log("  retry %02x with 64-byte packets: %d", m->host_addr, h);
            }
        }
        int ep = m->guest_addr & 0x0f;
        int in = (m->guest_addr & 0x80) != 0;
        struct ep_thread *old = ep_find(ep, in);
        if (h >= 0 && old) {
            pthread_mutex_lock(&old->lock);
            old->handle = h;
            old->host_addr = m->host_addr;
            old->maxpacket = m->maxpacket ? m->maxpacket : 512;
            pthread_cond_signal(&old->cond);
            pthread_mutex_unlock(&old->lock);
        }
        if (h >= 0 && !old) {
            for (int k = 0; k < MAX_EPS; k++) {
                struct ep_thread *t = &g_eps[k];
                if (t->used) continue;
                memset(t, 0, sizeof *t);
                t->used = 1; t->ep = ep; t->in = in; t->handle = h;
                t->host_addr = m->host_addr;
                t->maxpacket = m->maxpacket ? m->maxpacket : 512;
                pthread_mutex_init(&t->lock, NULL);
                pthread_cond_init(&t->cond, NULL);
                if (!in && g_early_read[ep]) {
                    t->len = g_early_read[ep];
                    t->job = 1;
                    g_early_read[ep] = 0;
                }
                spawn(&t->thread, ep_main, t);
                break;
            }
        }
        usb_bridge_log("cfg %u endpoint 0x%02x (guest 0x%02x) enabled (%d) maxp=%u",
                       cfg_val, m->host_addr, m->guest_addr, h, (unsigned)desc.wMaxPacketSize);
    }
    ioctl(g_fd, USB_RAW_IOCTL_VBUS_DRAW, (uint32_t)max_power);
    ioctl(g_fd, USB_RAW_IOCTL_CONFIGURE, 0);
}

static void *ctrl_main(void *arg) {
    (void)arg;
    struct { struct usb_raw_event e; uint8_t data[MAX_EP0]; } ev;
    while (g_running) {
        ev.e.type = 0;
        ev.e.length = sizeof ev.data;
        if (ioctl(g_fd, USB_RAW_IOCTL_EVENT_FETCH, &ev) < 0) {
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
            static const uint8_t set_address[8] = { 0x00, USB_REQ_SET_ADDRESS, 1, 0, 0, 0, 0, 0 };
            usb_bridge_log("bridge: bus reset");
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

            /* Accept Apple's vendor charging request (0x40) on EP0 directly. */
            if (r->bRequestType == (USB_DIR_OUT | USB_TYPE_VENDOR | USB_RECIP_DEVICE) &&
                r->bRequest == 0x40 && wlen == 0) {
                usb_bridge_log("  bridge: power request %u mA accepted", r->wValue);
                ep_io(USB_RAW_IOCTL_EP0_READ, 0, NULL, 0);
                break;
            }
            if (!in && wlen) {
                s.data = malloc(wlen);
                int rc = s.data ? ep_io(USB_RAW_IOCTL_EP0_READ, 0, s.data, wlen) : -1;
                s.len = rc > 0 ? (uint32_t)rc : 0;
                post(s);
                wait_answer();
                break;
            }
            post(s);
            int a = wait_answer();
            usb_bridge_log("  guest: %s %u", a == ANS_IN ? "data" : a == ANS_ACK ? "ack" : "stall/timeout", g_ans_len);
            if (a == ANS_STALL) {
                ioctl(g_fd, USB_RAW_IOCTL_EP0_STALL, 0);
            } else if (in) {
                uint32_t n = g_ans_len < wlen ? g_ans_len : wlen;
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
    memset(g_cfgs, 0, sizeof g_cfgs);
    memset(g_early_read, 0, sizeof g_early_read);
    g_udc_n = 0;
    g_bus = 0;
    cable(1);
    arc_connect(1);
    usb_bridge_log("the guest's USB controller is on %s; cable in, waiting for the guest's driver", UDC_DEVICE);
    if (g_guest_run) bridge_connect();
}

static void bridge_connect(void) {
    if (g_fd < 0 || g_bus) return;
    if (ioctl(g_fd, USB_RAW_IOCTL_RUN, 0) < 0) {
        usb_bridge_log("cannot connect %s: %s", UDC_DEVICE, strerror(errno));
        return;
    }
    query_udc_eps();
    g_bus = 1;
    g_running = 1;
    spawn(&g_ctrl, ctrl_main, NULL);
    usb_bridge_log("the guest's driver runs: on the bus");
}

static void bridge_stop(void) {
    g_running = 0;
    g_run_off_at = 0;
    answer(ANS_STALL, NULL, 0);    /* wake ctrl_main if blocked in wait_answer() */
    for (int i = 0; i < MAX_EPS; i++) {
        struct ep_thread *t = &g_eps[i];
        if (!t->used) continue;
        pthread_mutex_lock(&t->lock);
        pthread_cond_signal(&t->cond);
        pthread_mutex_unlock(&t->lock);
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
    cable(0);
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
        if (want && g_fd >= 0 && g_bus && !g_guest_run && g_run_off_at && (now - g_run_off_at) >= 2) {
            usb_bridge_log("guest cleared USBCMD.RUN (eject); stopping bridge");
            want = 0;
        }
        if (!want && g_fd >= 0) { arc_connect(0); bridge_stop(); }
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

void usb_bridge_guest_run(int run) {
    if (run != g_guest_run) usb_bridge_log("guest: USBCMD.RUN %d", run);
    g_guest_run = run;
    if (run) {
        g_run_off_at = 0;
        bridge_connect();
    } else if (g_bus && !g_run_off_at) {
        g_run_off_at = time(NULL);
    }
}

int usb_bridge_vbus(void) { return g_fd >= 0; }
void usb_bridge_ctrl_in(const uint8_t *data, uint32_t len) { answer(ANS_IN, data, len); }
void usb_bridge_ctrl_ack(void) { answer(ANS_ACK, NULL, 0); }
void usb_bridge_ctrl_stall(void) { answer(ANS_STALL, NULL, 0); }

void usb_bridge_ep_write(int ep, uint8_t *data, uint32_t len,
                         const uint32_t *chunks, int nchunks) {
    struct ep_thread *t = ep_find(ep, 1);
    uint32_t *copy = NULL;
    if (chunks && nchunks > 0) {
        copy = malloc(sizeof *copy * (size_t)nchunks);
        if (copy) memcpy(copy, chunks, sizeof *copy * (size_t)nchunks);
        else nchunks = 0;
    }
    if (!t) { free(data); free(copy); arc_ep_done(ep, 1, NULL, len); return; }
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
    t->len = max; t->job = 1;
    pthread_cond_signal(&t->cond);
    pthread_mutex_unlock(&t->lock);
}

void usb_bridge_ep_stall(int ep, int in, int stalled) {
    if (g_fd < 0) return;
    struct ep_thread *t = ep_find(ep, in);
    if (!t || t->handle < 0) return;
    ioctl(g_fd, stalled ? USB_RAW_IOCTL_EP_SET_HALT : USB_RAW_IOCTL_EP_CLEAR_HALT, (uint32_t)t->handle);
}

void usb_bridge_flush(uint32_t pipes) { (void)pipes; }
