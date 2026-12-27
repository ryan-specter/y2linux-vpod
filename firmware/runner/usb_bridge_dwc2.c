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

static int in_trace_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("USB_IN_TRACE") != NULL;
    return on;
}

static struct {
    int attached;          /* the bridge holds the port: connect(1) until disconnect() */
    int run;               /* the pull-up state last told to the bridge */
    int reattach;          /* a bridge reconnect: give the guest a bus reset */
    int reset_pending;     /* a bus reset the guest has not re-armed endpoint 0 after */
    /* SETUPs the computer (or the bridge) sent that the guest has not had yet. */
    struct { uint8_t s[8]; uint8_t *data; uint32_t len; int local; unsigned token; } q[SETUP_Q];
    int qn;
    /* The control request the guest is answering now. */
    struct {
        int live;          /* a SETUP was delivered */
        int local;         /* the bridge's own request: do not forward the answer */
        int answered;      /* data, status or stall came back */
        unsigned token;    /* host request token for this SETUP */
        int in;            /* device-to-host data stage */
        int status;        /* an IN request answered: the status packet is owed */
        int status_wait;   /* the status packet went out; wait for the guest to re-arm EP0 */
        uint16_t wlen;     /* the computer's wLength */
        uint8_t *data;     /* an OUT data stage not yet delivered */
        uint32_t len;
        uint8_t buf[EP0_BUF];   /* the IN data stage collected so far */
        uint32_t got;
    } c;
    int in_busy[DWC2_EP_MAX];      /* an IN transfer is with the bridge */
    /* Guest IN data waiting to go out at the computer's own lengths. The
     * Classic's stack runs its endpoint at the full-speed 64-byte packet size
     * and splits a read into transfers of at most 960 bytes; a computer at
     * high speed reads in 512-byte packets and ends its data stage on the
     * first short packet. So a guest transfer boundary is not a computer
     * transfer boundary: bytes wait here until a whole 512-byte packet (or
     * the end of the computer's data stage) has arrived. */
    uint8_t *inbuf[DWC2_EP_MAX];
    uint32_t inlen[DWC2_EP_MAX], incap[DWC2_EP_MAX];
    uint32_t in_sent[DWC2_EP_MAX]; /* bytes of the current data stage handed to the bridge */
    uint32_t in_seq[DWC2_EP_MAX];  /* command block those bytes belong to */
    int in_short[DWC2_EP_MAX];     /* the guest's transfer ended the stream short */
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
    b.c.token = 0;
    b.c.status_wait = 0;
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
        b.inlen[ep] = b.incap[ep] = 0;
        free(b.inbuf[ep]);
        b.inbuf[ep] = NULL;
        b.in_sent[ep] = 0;
        b.in_seq[ep] = 0;
        b.in_short[ep] = 0;
        b.out_armed[ep] = 0;
    }
}

/* Give the guest the next held SETUP once it can take one. Only one control
 * transfer may be live in the guest at a time: a SETUP whose guest answer has
 * not arrived is never overwritten (the host worker abandons it through
 * op_abandon()). The host worker itself never calls this: usb_bridge_poll()
 * runs it through op_service() on the guest's thread, outside the guest's
 * register writes, so the guest cannot re-enter a control completion. */
static void pump(void)
{
    /* The status packet of the last read is sent on its own when the guest
     * arms endpoint 0 for it (ep0_out). The next SETUP waits until the guest
     * has handled that completion and armed endpoint 0 again, like a host
     * that waits for the status handshake instead of sending the next setup
     * in the same instant. */
    if (b.c.status || b.c.status_wait)
        return;
    if (b.c.live && !b.c.answered)
        return;                 /* the guest is still answering it */
    while (b.qn && !b.reset_pending && dwc2_bridge_setup_ready()) {
        if (b.c.live)
            ctl_forget();       /* the host moved on to a new request */
        b.c.live = 1;
        b.c.local = b.q[0].local;
        b.c.token = b.q[0].token;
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
        break;                  /* one request at a time */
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

/* Send the zero-length status stage of a control read. The guest arms endpoint
 * 0 OUT for the next SETUP when it handles the SETUP packet, and RepriseOS,
 * OSOS and Rockbox leave that arming active through the data stage. Send the
 * status at the end of the data stage, as the core does on the host's OUT
 * token. RepriseOS does not re-arm endpoint 0 OUT after a multi-packet read
 * before it expects the status (measured: 149-byte GET_DESCRIPTOR then
 * SET_CONFIGURATION). If the guest has disarmed the endpoint, keep the status
 * pending until ep0_out() sees its next arming. */
static int ep0_status(void)
{
    if (!b.c.status)
        return 0;
    if (!dwc2_host_send_status())
        return 0;
    b.c.status = 0;
    b.c.status_wait = 1;
    return 1;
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
            usb_bridge_ctrl_ack_tok(b.c.token);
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
                usb_bridge_ctrl_in_tok(b.c.token, b.c.buf,
                                       b.c.got < b.c.wlen ? b.c.got : b.c.wlen);
            (void)ep0_status();
        }
    }
    free(p);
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
    } else if (ep0_status()) {
        return;                  /* wait for the guest to handle the status */
    }
    if (b.c.status_wait) {
        b.c.status_wait = 0;
    }
}

/* The computer's high-speed bulk packet size (usb_bridge.c rewrites the
 * full-speed template's 64-byte bulk endpoints to 512 on this port). */
#define IN_HOST_MPS 512u
/* The guest endpoint's packet size: its descriptors are the full-speed
 * template, so a transfer whose length is not a multiple of 64 bytes ends
 * the stream with a short packet, exactly as the core would put it on a
 * full-speed wire. */
#define IN_GUEST_MPS 64u

/* Hold one guest IN transfer's bytes in order. */
static void in_append(unsigned ep, const uint8_t *p, uint32_t n)
{
    if (b.inlen[ep] + n > b.incap[ep]) {
        uint32_t cap = b.incap[ep] ? b.incap[ep] : 8192;
        uint8_t *nb;

        while (cap < b.inlen[ep] + n) cap += cap;
        nb = realloc(b.inbuf[ep], cap);
        if (!nb) {
            static int said;
            if (!said++)
                usb_bridge_log("classic: no memory for %u bytes of IN data; dropped", n);
            return;
        }
        b.inbuf[ep] = nb;
        b.incap[ep] = cap;
    }
    memcpy(b.inbuf[ep] + b.inlen[ep], p, n);
    b.inlen[ep] += n;
}

/* Hand the bridge one whole data segment (up to 128 KiB, the Mac's READ(10)
 * stage) at a time, not one 512-byte packet per host request: the 12 KiB FAT
 * reads of a Mac mount took 5.7 ms each because each command issued 24
 * endpoint ioctls. The guest's IN transfers complete at the arm
 * (dwc2_bridge_in_done below), so it can fill inbuf to the whole stage before
 * anything is sent, while the host worker writes it out in 16 KiB raw-gadget
 * chunks (order-2 allocations, stable under low memory). Each extra guest
 * round trip cost about 2.5 ms, so a 128 KiB read sent as eight 16 KiB
 * segments spent about 20 ms in the bridge alone. Data and the trailing CSW
 * still go out as separate segments. */
#define IN_SEGMENT_MAX 131072u
static void in_flush(unsigned ep)
{
    uint32_t len, seq, want;
    int closes = 0;

    if (!b.attached || ep == 0 || ep >= DWC2_EP_MAX || b.in_busy[ep] || !b.inlen[ep])
        return;
    usb_bridge_cbw_in_phase(&len, &seq);
    if (seq != b.in_seq[ep]) {
        b.in_seq[ep] = seq;
        b.in_sent[ep] = 0;
    }
    if (b.in_sent[ep] >= len) {
        /* The data stage is done: a status block (or an answer to a command
         * that reads nothing) is its own short transfer. */
        want = b.inlen[ep];
    } else {
        uint32_t rem = len - b.in_sent[ep];
        uint32_t seg = rem > IN_SEGMENT_MAX ? IN_SEGMENT_MAX : rem;

        if (b.inlen[ep] >= rem)
            want = rem;                      /* finish the data stage exactly */
        else if (b.in_short[ep]) {
            want = b.inlen[ep];              /* the guest ended its answer short */
            closes = 1;                      /* and ended the computer's stage with it */
        } else if (b.inlen[ep] >= seg)
            want = seg;                      /* a full segment: fewer host requests */
        else
            return;                          /* hold until a segment or the stage is ready */
    }
    if (in_trace_on())
        usb_bridge_log("in flush ep=%u len=%u seq=%u sent=%u inlen=%u short=%d want=%u closes=%d",
                       ep, len, seq, b.in_sent[ep], b.inlen[ep], b.in_short[ep], want, closes);
    {
        uint8_t *p = malloc(want);
        uint32_t chunk = want;

        if (!p)
            return;
        memcpy(p, b.inbuf[ep], want);
        b.inlen[ep] -= want;
        memmove(b.inbuf[ep], b.inbuf[ep] + want, b.inlen[ep]);
        b.in_sent[ep] += want;
        if (closes)
            b.in_sent[ep] = len;             /* later bytes are the status block */
        b.in_short[ep] = 0;
        b.in_busy[ep] = 1;
        usb_bridge_ep_write((int)ep, p, want, &chunk, 1);
    }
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
            uint8_t *p = NULL;
            int n = dwc2_bridge_in_take(ep, &p);

            if (n < 0) {
                static int said;
                if (!said++)
                    usb_bridge_log("classic: the guest's USB driver does not use the core's DMA; "
                                   "its IN data cannot reach the computer");
                return 0;
            }
            if (in_trace_on())
                usb_bridge_log("in arm ep=%u n=%d", ep, n);
            if (n > 0) {
                in_append(ep, p, (uint32_t)n);
                if ((uint32_t)n % IN_GUEST_MPS)
                    b.in_short[ep] = 1;
            }
            free(p);
            /* The core has taken the transfer into its FIFO at the arm: the
             * guest's transfer completes now so its next one can arm while
             * the bridge sends these bytes at the computer's own packet size. */
            dwc2_bridge_in_done((unsigned)ep);
            in_flush(ep);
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
                    usb_bridge_ctrl_stall_tok(b.c.token);
            }
            return 0;
        }
        if ((arg & 1) && !b.in_busy[ep]) {
            /* Stalled with bytes still held: those were never sent, and must
             * not go out ahead of the status block after the clear. */
            b.inlen[ep] = 0;
            b.in_short[ep] = 0;
        }
        usb_bridge_ep_stall((int)ep, (arg >> 1) & 1, arg & 1);
        return 0;
    case DWC2_EV_EP0_ACK:
        /* The guest has handled the status completion; the next SETUP may go
         * in once it arms endpoint 0 again (or when the next request arrives). */
        b.c.status_wait = 0;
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
    /* Every new computer session starts with a bus reset. Rockbox's driver
     * arms endpoint 0 from that reset (USBRST/ENUMDNE); a Mac sends its first
     * GET_DESCRIPTOR without another reset, so a guest that raised RUN before
     * the bridge opened would otherwise never arm endpoint 0. Give the guest
     * one reset here, once per connect; a real host reset that follows is
     * harmless and handled the same way. */
    if (on) {
        b.reattach = 0;
        dwc2_host_bus_reset();
    }
}

static void op_disconnect(void)
{
    forget_all();
    b.attached = 0;
    b.reset_pending = 0;
    b.reattach = 1;        /* the next connect owes the guest a bus reset */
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

static void op_setup(const uint8_t setup[8], const uint8_t *data, uint32_t len, int local,
                     unsigned token)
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
    b.q[b.qn].token = token;
    b.qn++;
    /* A guest that keeps endpoint 0 armed across the reset never re-arms it;
     * by the time the computer's next request arrives, an acknowledged reset
     * is over for it too. */
    if (b.reset_pending && b.qn > 1 && dwc2_bridge_setup_ready())
        b.reset_pending = 0;
}

static void op_ep_done(int ep, int in, const uint8_t *data, uint32_t len)
{
    if (ep <= 0 || ep >= DWC2_EP_MAX)
        return;
    if (in) {
        if (in_trace_on())
            usb_bridge_log("in done ep=%d busy=%d", ep, b.in_busy[ep]);
        if (b.in_busy[ep]) {
            b.in_busy[ep] = 0;
            in_flush((unsigned)ep);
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

/* Runs from usb_bridge_poll() on the guest's thread, outside the guest's own
 * register writes: deliver the next queued SETUP when the guest is ready. */
static void op_service(void) { pump(); }

/* The host gave up waiting for this request: drop it so a late answer cannot
 * be taken for the next one, and let the next queued SETUP through. */
static int op_pending(void) { return b.qn > 0; }
static void op_abandon(void) { ctl_forget(); }

static const struct usb_bridge_controller g_dwc2 = {
    op_connect, op_disconnect, op_reset, op_setup, op_ep_done, op_connected,
    op_service, op_pending, op_abandon,
};

/* Put the Classic's core behind the bridge. Called once by the machine, before
 * the guest runs; idempotent. */
void usb_bridge_dwc2_install(void)
{
    usb_bridge_set_controller(&g_dwc2);
    dwc2_set_bridge(guest_event);
}
