/* The iPod Classic's USB port on the Y2's real USB connector.
 *
 * usb_bridge.c owns the Linux side: it takes the Y2's device controller with
 * raw-gadget, fetches the computer's control requests and runs one worker per
 * bulk/interrupt endpoint. It hands that traffic to a controller model through
 * struct usb_bridge_controller and takes the guest's answers back through
 * usb_bridge_ctrl_*() and usb_bridge_ep_*(). The iPod Video's ARC core plugs
 * into it directly (dev_arc.c). This file is the same plug for the Classic's
 * DWC2 OTG core (dev_dwc2.c), so a computer enumerates, mounts and syncs with
 * the guest's own USB stack - its descriptors, its SCSI answers, its Apple
 * vendor requests - exactly as it does with the Video.
 *
 * Two directions, both on the guest's thread:
 *   computer -> guest: usb_bridge_poll() calls the controller ops below (bus
 *     reset, SETUP, a bulk transfer done). They become what the core delivers
 *     into guest memory with its internal DMA, plus the core's interrupt.
 *   guest -> computer: the core calls guest_event() from inside the guest's own
 *     register writes (pull-up, endpoint armed, stall). They become the
 *     bridge's answers.
 *
 * What it deliberately does not do: serve a driver that runs the core without
 * internal DMA (every guest measured on this core uses DMA; such a driver is
 * logged once and left to the model's own host path), invent any descriptor or
 * answer (every byte the computer gets was read out of guest memory), or decide
 * anything by firmware name.
 */
#include "usb_bridge.h"
#include "dev_dwc2.h"

#include <stdlib.h>
#include <string.h>

#define SETUP_Q  4      /* SETUPs held for the guest: the bridge's own + one of the computer's */
#define OUT_Q    8      /* computer transfers queued per OUT endpoint (the bridge reads ahead) */
#define EP0_BUF  4096   /* the largest control read the bridge relays (usb_bridge.c MAX_EP0) */

/* One computer transfer on an OUT endpoint, not yet all in guest memory. */
struct out_unit { uint8_t *data; uint32_t len, off; };

static struct {
    int attached;          /* the bridge holds the port: connect(1) until disconnect() */
    int run;               /* the pull-up state last told to the bridge */
    int reset_pending;     /* a bus reset the guest has not re-armed endpoint 0 after */
    /* SETUPs the computer (or the bridge) sent that the guest has not had yet. */
    struct { uint8_t s[8]; uint8_t *data; uint32_t len; int local; } q[SETUP_Q];
    int qn;
    /* The control request the guest is answering now. */
    struct {
        int live;          /* a SETUP was delivered */
        int local;         /* the bridge's own request: do not forward the answer */
        int answered;      /* data, status or stall came back */
        int in;            /* device-to-host data stage */
        int status;        /* an IN request answered: the status packet is owed */
        uint16_t wlen;     /* the computer's wLength */
        uint8_t *data;     /* an OUT data stage not yet delivered */
        uint32_t len;
        uint8_t buf[EP0_BUF];   /* the IN data stage collected so far */
        uint32_t got;
    } c;
    int in_busy[DWC2_EP_MAX];      /* an IN transfer is with the bridge */
    int out_armed[DWC2_EP_MAX];    /* the guest offered a receive buffer */
    struct out_unit oq[DWC2_EP_MAX][OUT_Q];
    int oqh[DWC2_EP_MAX], oqn[DWC2_EP_MAX];
} b;

/* Forget the control request in flight (its undelivered data included). */
static void ctl_forget(void)
{
    free(b.c.data);
    b.c.data = NULL;
    b.c.len = 0;
    b.c.live = b.c.local = b.c.answered = b.c.in = b.c.status = 0;
    b.c.wlen = 0;
    b.c.got = 0;
}

/* Drop every held SETUP, every queued OUT transfer and every endpoint claim:
 * a bus reset or the end of the session leaves none of them meaningful. */
static void forget_all(void)
{
    for (int i = 0; i < b.qn; i++)
        free(b.q[i].data);
    b.qn = 0;
    ctl_forget();
    for (int ep = 0; ep < DWC2_EP_MAX; ep++) {
        while (b.oqn[ep]) {
            free(b.oq[ep][b.oqh[ep]].data);
            b.oqh[ep] = (b.oqh[ep] + 1) % OUT_Q;
            b.oqn[ep]--;
        }
        b.oqh[ep] = 0;
        b.in_busy[ep] = 0;
        b.out_armed[ep] = 0;
    }
}

/* Give the guest the next held SETUP once it can take one. The bridge's own
 * request (SET_ADDRESS after a reset, CLEAR_FEATURE after a stall) is answered
 * before the computer's next one goes in, because the computer's request was
 * sent on the assumption that the address or the halt had already changed. A
 * request of the computer's that the guest never answered is superseded: the
 * bridge sends a new one only after it gave up on the old one, as a host does. */
static void pump(void)
{
    while (b.qn && !b.reset_pending && dwc2_bridge_setup_ready()) {
        if (b.c.live && b.c.local && !b.c.answered)
            return;
        /* The status packet of the last read goes before the next SETUP, as it
         * does on the wire; the core refuses it if endpoint 0 is not armed. */
        if (b.c.status)
            dwc2_host_send_status();
        ctl_forget();
        b.c.live = 1;
        b.c.local = b.q[0].local;
        b.c.in = (b.q[0].s[0] & 0x80) != 0;
        b.c.wlen = (uint16_t)(b.q[0].s[6] | (b.q[0].s[7] << 8));
        b.c.data = b.q[0].data;
        b.c.len = b.q[0].len;
        {
            uint8_t s[8];

            memcpy(s, b.q[0].s, 8);
            memmove(&b.q[0], &b.q[1], sizeof b.q[0] * (size_t)(b.qn - 1));
            b.qn--;
            dwc2_host_send_setup(s);
        }
    }
}

/* Move queued computer bytes into the receive buffer the guest armed on `ep`.
 * Each queued unit is one whole computer transfer, so its end is the short
 * packet that ends the guest's transfer; a unit larger than the buffer fills
 * it and the rest waits for the next arm. */
static void feed(int ep)
{
    while (b.out_armed[ep] && b.oqn[ep]) {
        struct out_unit *u = &b.oq[ep][b.oqh[ep]];
        int done = 0;
        uint32_t n = dwc2_bridge_out_put((unsigned)ep, u->data + u->off,
                                         u->len - u->off, 1, &done);
        {
            static unsigned said[DWC2_EP_MAX];
            if (!said[ep]++) usb_bridge_log("classic: feed OUT %u: %u bytes -> %u, done %d",
                                            ep, u->len - u->off, n, done);
        }

        u->off += n;
        if (u->off >= u->len) {
            free(u->data);
            u->data = NULL;
            b.oqh[ep] = (b.oqh[ep] + 1) % OUT_Q;
            b.oqn[ep]--;
        }
        if (done)
            b.out_armed[ep] = 0;
        else if (!n)
            return;        /* the core refused it (no DMA buffer): wait for the next arm */
    }
}

/* The guest armed endpoint 0 IN: a data packet of a read, or the zero-length
 * status of a request without a data stage. The core sends a control packet
 * without waiting, so the guest's transfer completes at once and the bridge
 * answers the computer from the copy. */
static int ep0_in(void)
{
    uint8_t *p;
    int n = dwc2_bridge_in_take(0, &p);

    if (n < 0)
        return 0;
    dwc2_bridge_in_done(0);
    if (!b.c.live || b.c.answered) {
        free(p);
        return 1;          /* a packet nobody asked for: the core still sends it */
    }
    if (!b.c.in) {
        b.c.answered = 1;
        if (!b.c.local)
            usb_bridge_ctrl_ack();
    } else {
        uint32_t take = (uint32_t)n;

        if (take > sizeof b.c.buf - b.c.got)
            take = sizeof b.c.buf - b.c.got;
        if (take)
            memcpy(b.c.buf + b.c.got, p, take);
        b.c.got += take;
        /* A packet shorter than endpoint 0's size, or the length the computer
         * asked for, ends the data stage; a full packet means more follow. */
        if ((uint32_t)n < dwc2_bridge_ep0_mps() || b.c.got >= b.c.wlen) {
            b.c.answered = 1;
            b.c.status = 1;
            if (!b.c.local)
                usb_bridge_ctrl_in(b.c.buf, b.c.got < b.c.wlen ? b.c.got : b.c.wlen);
        }
    }
    free(p);
    pump();
    return 1;
}

/* The guest armed endpoint 0 OUT: for the data stage of a write, for the
 * status packet of a read, or for its next SETUP. */
static void ep0_out(void)
{
    int done = 0;

    b.reset_pending = 0;   /* re-armed after the reset: its handling is over */
    if (b.c.live && b.c.data) {
        dwc2_bridge_out_put(0, b.c.data, b.c.len, 1, &done);
        free(b.c.data);
        b.c.data = NULL;
    } else if (b.c.status) {
        b.c.status = 0;
        dwc2_host_send_status();
    }
    pump();
}

/* dwc2_set_bridge() handler: what the guest just did, inside its own write. */
static int guest_event(int ev, unsigned ep, uint32_t arg)
{
    if (ev == DWC2_EV_RUN) {
        /* The pull-up is reported whether or not the bridge holds the port
         * yet: a bridge that starts later connects at once if it is on. */
        if ((int)arg != b.run) {
            b.run = (int)arg;
            usb_bridge_guest_run(b.run);
        }
        return 0;
    }
    if (!b.attached || ep >= DWC2_EP_MAX)
        return 0;
    switch (ev) {
    case DWC2_EV_IN_ARM:
        if (ep == 0)
            return ep0_in();
        {
            uint8_t *p;
            int n = dwc2_bridge_in_take(ep, &p);
            uint32_t chunk;

            if (n < 0) {
                static int said;
                if (!said++)
                    usb_bridge_log("classic: the guest's USB driver does not use the core's DMA; "
                                   "its IN data cannot reach the computer");
                return 0;
            }
            /* One guest transfer is one computer transfer: the bridge ends it
             * at this boundary instead of running it into the next one. */
            chunk = (uint32_t)n;
            b.in_busy[ep] = 1;
            usb_bridge_ep_write((int)ep, p, (uint32_t)n, &chunk, 1);
        }
        return 1;
    case DWC2_EV_OUT_ARM:
        {
            static unsigned said[DWC2_EP_MAX];
            if (!said[ep]++) usb_bridge_log("classic: guest armed OUT %u", ep);
        }
        b.out_armed[ep] = 1;
        if (ep == 0) {
            ep0_out();
            return 0;
        }
        feed((int)ep);
        if (b.out_armed[ep])
            usb_bridge_ep_read((int)ep, dwc2_bridge_out_room(ep));
        return 0;
    case DWC2_EV_STALL:
        if (ep == 0) {
            /* A stall on the control endpoint refuses the request in flight. */
            if ((arg & 1) && b.c.live && !b.c.answered) {
                b.c.answered = 1;
                free(b.c.data);
                b.c.data = NULL;
                if (!b.c.local)
                    usb_bridge_ctrl_stall();
                pump();
            }
            return 0;
        }
        usb_bridge_ep_stall((int)ep, (arg >> 1) & 1, arg & 1);
        return 0;
    case DWC2_EV_ACK:
    default:
        return 0;
    }
}

/* --- the controller ops (see struct usb_bridge_controller) --- */

static void op_connect(int on)
{
    b.attached = on;
    dwc2_bridge_vbus(on);
}

static void op_disconnect(void)
{
    forget_all();
    b.attached = 0;
    b.reset_pending = 0;
    dwc2_bridge_vbus(0);
}

static void op_reset(void)
{
    /* The bridge drops any transfer from before the reset, so nothing queued
     * survives it; the guest re-arms endpoint 0 when its reset handling is
     * done, and only then does the next SETUP go in (a real host also waits
     * after a reset before it addresses the device). */
    forget_all();
    b.reset_pending = 1;
    dwc2_host_bus_reset();
}

static void op_setup(const uint8_t setup[8], const uint8_t *data, uint32_t len, int local)
{
    if (b.qn == SETUP_Q) {
        usb_bridge_log("classic: %d SETUPs waiting for the guest; dropping the oldest", SETUP_Q);
        free(b.q[0].data);
        memmove(&b.q[0], &b.q[1], sizeof b.q[0] * (SETUP_Q - 1));
        b.qn--;
    }
    memcpy(b.q[b.qn].s, setup, 8);
    b.q[b.qn].data = NULL;
    b.q[b.qn].len = 0;
    if (data && len && (b.q[b.qn].data = malloc(len)) != NULL) {
        memcpy(b.q[b.qn].data, data, len);
        b.q[b.qn].len = len;
    }
    b.q[b.qn].local = local;
    b.qn++;
    /* A guest that keeps endpoint 0 armed across the reset never re-arms it;
     * by the time the computer's next request arrives, an acknowledged reset
     * is over for it too. */
    if (b.reset_pending && b.qn > 1 && dwc2_bridge_setup_ready())
        b.reset_pending = 0;
    pump();
}

static void op_ep_done(int ep, int in, const uint8_t *data, uint32_t len)
{
    if (ep <= 0 || ep >= DWC2_EP_MAX)
        return;
    if (in) {
        if (b.in_busy[ep]) {
            b.in_busy[ep] = 0;
            dwc2_bridge_in_done((unsigned)ep);
        }
        return;
    }
    {
        static unsigned said[DWC2_EP_MAX];
        if (!said[ep]++) usb_bridge_log("classic: host OUT %u: %u bytes (%02x %02x %02x %02x)",
                                        ep, len, len > 0 ? data[0] : 0, len > 1 ? data[1] : 0,
                                        len > 2 ? data[2] : 0, len > 3 ? data[3] : 0);
    }
    if (b.oqn[ep] == OUT_Q) {
        usb_bridge_log("classic: OUT 0x%02x: %d transfers waiting for the guest; dropping %u bytes",
                       ep, OUT_Q, len);
        return;
    }
    {
        struct out_unit *u = &b.oq[ep][(b.oqh[ep] + b.oqn[ep]) % OUT_Q];

        u->data = malloc(len ? len : 1);
        if (!u->data)
            return;
        if (len)
            memcpy(u->data, data, len);
        u->len = len;
        u->off = 0;
        b.oqn[ep]++;
    }
    feed(ep);
}

static int op_connected(void) { return b.attached; }

static const struct usb_bridge_controller g_dwc2 = {
    op_connect, op_disconnect, op_reset, op_setup, op_ep_done, op_connected,
};

/* Put the Classic's core behind the bridge. Called once by the machine, before
 * the guest runs; idempotent. */
void usb_bridge_dwc2_install(void)
{
    usb_bridge_set_controller(&g_dwc2);
    dwc2_set_bridge(guest_event);
}
