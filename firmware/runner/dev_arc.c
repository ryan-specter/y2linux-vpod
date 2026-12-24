/* The PP502x USB device controller (ARC/ChipIdea, at 0xC5000000, IRQ 20),
 * on the real USB port through Linux's raw gadget (usb_bridge.c).
 *
 * The guest's own USB stack drives this controller: it answers the
 * computer's requests, shows its own "Connected" screens and runs its own
 * disk mode (SCSI over bulk endpoints), HID/iAP and Apple vendor requests.
 * The model implements queue heads, transfer descriptors, priming, setup
 * latches, OTGSC VBUS session state, and endpoint stall bits in guest RAM.
 *
 *   queue heads   ENDPOINTLISTADDR points to 64-byte queue heads, one per
 *                 pipe (pipe = endpoint * 2 + direction, IN = 1): maximum
 *                 packet size at +0, transfer overlay at +8, setup at +40.
 *   descriptors   32-byte transfer descriptors: next (bit 0 ends the list),
 *                 token (bytes left 30:16, IOC 15, active bit 7), five pages.
 *   priming       ENDPTPRIME moves or queues the pipe's descriptor list and
 *                 sets ENDPTSTATUS; completion clears active, sets
 *                 ENDPTCOMPLETE (OUT: bit ep, IN: bit 16 + ep) and USBSTS.INT.
 *   OTGSC         0x1a4 tracks VBUS session state (B-device ID=1, BSV/AVV/ASV
 *                 when connected, BSE when unplugged) and BSVIS/BSEIS IRQs.
 *
 * Non-goals: host-controller mode (EHCI) and isochronous frame scheduling.
 */
#include "dev.h"
#include "usb_bridge.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>

#define ARC_SIZE        0x1000u
#define IRQ_USB         20
#define ARC_EPS         8
#define PIPES           (ARC_EPS * 2)

/* ARC/ChipIdea operational and capability register offsets. */
#define R_CAPLENGTH     0x100
#define R_DCCPARAMS     0x124
#define R_USBCMD        0x140
#define R_USBSTS        0x144
#define R_USBINTR       0x148
#define R_FRINDEX       0x14c
#define R_DEVICEADDR    0x154
#define R_EPLISTADDR    0x158
#define R_PORTSC1       0x184
#define R_OTGSC         0x1a4
#define R_USBMODE       0x1a8
#define R_SETUPSTAT     0x1ac
#define R_PRIME         0x1b0
#define R_FLUSH         0x1b4
#define R_EPSTATUS      0x1b8
#define R_COMPLETE      0x1bc
#define R_EPCTRL0       0x1c0

#define STS_INT         0x01u
#define STS_WAKE_BITS   0x1c7u          /* USBSTS bits gated by USBINTR */
#define CMD_RUN         0x01u
#define CMD_RESET       0x02u
#define PORTSC_CCS      0x00000001u     /* a host is connected */
#define PORTSC_PE       0x00000004u     /* port enabled */
#define PORTSC_RESET    0x00000100u     /* bus reset active */
#define PORTSC_HS       0x08000000u     /* speed 2 (bits 27:26): high speed */

/* OTGSC bits: read-only session sense (8..12), W1C status (16..22), IE (24..30). */
#define OTGSC_ID        (1u << 8)       /* 1 = B-device (peripheral) */
#define OTGSC_AVV       (1u << 9)       /* A-VBUS valid */
#define OTGSC_ASV       (1u << 10)      /* A-session valid */
#define OTGSC_BSV       (1u << 11)      /* B-session valid (VBUS present) */
#define OTGSC_BSE       (1u << 12)      /* B-session end (VBUS absent) */
#define OTGSC_BSVIS     (1u << 19)      /* B-session valid IRQ status (W1C) */
#define OTGSC_BSEIS     (1u << 20)      /* B-session end IRQ status (W1C) */
#define OTGSC_RO_MASK   0x00007f00u
#define OTGSC_IS_MASK   0x007f0000u
#define OTGSC_IE_MASK   0x7f000000u

#define TOKEN_ACTIVE    0x80u
#define TOKEN_IOC       0x8000u
#define EPCTRL_RX_STALL 0x00000001u
#define EPCTRL_TX_STALL 0x00010000u

/* A host READ(10) of 256 blocks is 131072 bytes.  The retail controller's
 * full-speed data TD is 64 bytes, so one data phase can name 2048 of them;
 * a 64-TD walk (the old limit) delivered only the first 4 KiB and the guest
 * answered the Mac with a status-1 CSW residue of the whole transfer.  Walk
 * far enough for the largest transfer the bridge can carry, while each
 * queued IN segment still holds only the TDs that make one 512-byte packet. */
#define ARC_TD_MAX      4096

/* Queued bulk/interrupt IN segment so chained guest TDs (Data + CSW) never
 * concatenate into a single host USB transfer or overwrite an in-flight TD. */
struct arc_in_seg {
    uint32_t td_addrs[64];
    int      n_tds;
    uint8_t *data;
    uint32_t len;
    struct arc_in_seg *next;
};

/* Bulk/interrupt OUT data the computer sent before the guest armed a TD.
 * A real controller NAKs the host until the guest primes the endpoint, so
 * the host retries and no byte is lost.  The bridge reads the host's data
 * as soon as it is offered, so without this queue a command block that
 * arrived a few microseconds early was dropped and the guest answered the
 * host with the previous command's status (a CSW whose tag did not match
 * the CBW, or status 1 forever). */
struct arc_out_seg {
    uint8_t *data;
    uint32_t len;
    struct arc_out_seg *next;
};
#define OUT_Q_MAX 16            /* one command block plus a data phase */

static struct {
    uint32_t regs[ARC_SIZE / 4];
    int connected;                      /* the bridge holds the port with a host */
    int initialized;                    /* arc_reset_state() has populated ID regs */
    int ctrl_local;                     /* internal SET_ADDRESS: no bridge reply */
    int ctrl_in;                        /* data stage IN */
    uint8_t *out_data;                  /* OUT data stage, from the computer */
    uint32_t out_len, out_pos;
    uint32_t waiting;                   /* bulk/int pipes waiting for bridge */
    struct arc_in_seg *in_q[ARC_EPS];   /* per-endpoint FIFO of bulk/int IN segments */
    struct arc_out_seg *out_q[ARC_EPS]; /* per-endpoint FIFO of host OUT data */
    uint8_t out_q_n[ARC_EPS];           /* queued segments per endpoint */
    int unconfigured;                   /* bus reset seen, no SET_CONFIGURATION yet */
} arc;

#define REG(o) arc.regs[(o) / 4]

static uint32_t pipe_mask(int pipe) { return (pipe & 1) ? 1u << (16 + pipe / 2) : 1u << (pipe / 2); }
static uint32_t rd32(uint32_t a) { uint32_t v = 0; mach_mem_read(a, 4, &v); return v; }
static void wr32(uint32_t a, uint32_t v) { mach_mem_write(a, 4, v); }

/* Keep OTGSC read-only VBUS session bits aligned with arc.connected. */
static void sync_otgsc_lines(void) {
    uint32_t v = REG(R_OTGSC) & ~OTGSC_RO_MASK;
    v |= OTGSC_ID | (arc.connected ? (OTGSC_AVV | OTGSC_ASV | OTGSC_BSV) : OTGSC_BSE);
    REG(R_OTGSC) = v;
}

/* Raise or drop IRQ 20 from USBSTS/USBINTR and OTGSC interrupt bits. */
static void update_irq(void) {
    int usb_irq = (REG(R_USBSTS) & REG(R_USBINTR) & STS_WAKE_BITS) != 0;
    uint32_t otg = REG(R_OTGSC);
    int otg_irq = (((otg & OTGSC_IS_MASK) >> 16) & ((otg & OTGSC_IE_MASK) >> 24)) != 0;
    /* The bridge log already records each setup and transfer, so the IRQ
     * level is not logged per transition (the storm diagnosis is done). */
    intc_set_irq(IRQ_USB, usb_irq || otg_irq);
}

static uint32_t qh_addr(int pipe) { return (REG(R_EPLISTADDR) & ~0x7ffu) + (uint32_t)pipe * 64; }

/* Copy len bytes between a TD's page list and host memory (dir_in: guest -> host). */
static void td_copy(uint32_t td, uint8_t *host, uint32_t len, int dir_in) {
    uint32_t page0 = rd32(td + 8);
    uint32_t addr = page0, done = 0;
    int page = 0;
    while (done < len) {
        uint32_t room = 0x1000 - (addr & 0xfff), n = len - done < room ? len - done : room;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t v;
            if (dir_in) { mach_mem_read(addr + i, 1, &v); host[done + i] = (uint8_t)v; }
            else mach_mem_write(addr + i, 1, host[done + i]);
        }
        done += n;
        if (++page > 4) break;
        addr = rd32(td + 8 + 4 * (uint32_t)page) & ~0xfffu;
    }
}

/* Free queued host OUT segments for one endpoint (or all when ep < 0). */
static void clear_out_queue(int ep) {
    int start = ep < 0 ? 0 : ep;
    int end = ep < 0 ? ARC_EPS : ep + 1;
    for (int e = start; e < end; e++) {
        struct arc_out_seg *s = arc.out_q[e];
        while (s) {
            struct arc_out_seg *nx = s->next;
            free(s->data);
            free(s);
            s = nx;
        }
        arc.out_q[e] = NULL;
        arc.out_q_n[e] = 0;
    }
}

/* Keep host OUT data for endpoint ep until its guest TD is primed.  A full
 * queue drops the new segment and says so once: the guest is not reading
 * at all, and replaying an old command block would be worse than a lost
 * one (the host timeout resets the pipe either way). */
static void queue_out(int ep, const uint8_t *data, uint32_t len) {
    if (ep <= 0 || ep >= ARC_EPS || !data || !len) return;
    if (arc.out_q_n[ep] >= OUT_Q_MAX) {
        static uint8_t said[ARC_EPS];
        if (!said[ep]) {
            said[ep] = 1;
            usb_bridge_log("OUT 0x%02x: the guest is not arming a TD; "
                           "dropping a %u-byte segment", (unsigned)(ep), (unsigned)len);
        }
        return;
    }
    struct arc_out_seg *s = malloc(sizeof *s);
    if (!s) return;
    s->data = malloc(len);
    if (!s->data) { free(s); return; }
    memcpy(s->data, data, len);
    s->len = len;
    s->next = NULL;
    struct arc_out_seg **pp = &arc.out_q[ep];
    while (*pp) pp = &(*pp)->next;
    *pp = s;
    arc.out_q_n[ep]++;
    static uint8_t said[ARC_EPS];
    if (arc.out_q_n[ep] == 1 && !said[ep]) {
        said[ep] = 1;
        usb_bridge_log("OUT 0x%02x: %u bytes arrived before the guest armed a TD; queued",
                       (unsigned)(ep), (unsigned)len);
    }
}

static uint32_t complete_list(int pipe, uint8_t *buf, uint32_t len);
static uint32_t list_bytes(int pipe);

/* Give the oldest queued host OUT segment to the guest's primed TD list.
 * Returns 1 when a segment was delivered.  complete_list() clears the
 * endpoint's status and raises ENDPTCOMPLETE exactly as a controller
 * completion does, so the guest's interrupt handler runs normally. */
static int deliver_out(int ep) {
    if (ep <= 0 || ep >= ARC_EPS || !arc.out_q[ep]) return 0;
    uint32_t want = list_bytes(ep * 2);
    if (!want) return 0;                     /* no TD armed yet: leave it queued */
    /* A Bulk-Only command block is 31 bytes; a data phase is any other
     * length the guest arms a TD for.  The guest posts its TDs in protocol
     * order, so the controller must hand the oldest host packet to the oldest
     * TD and report a short packet when their lengths differ.  It must not
     * guess a phase from the TD length: a valid 31-byte CBW can be armed in
     * a 16 KiB data TD (the USB transfer is then short), and dropping it as
     * "stale" loses the command/LBA while the Mac keeps sending data.  That
     * is the write stall that left fsck_hfs waiting on the guest. */
    struct arc_out_seg *s = arc.out_q[ep];
    if (!s) return 0;
    arc.waiting &= ~pipe_mask(ep * 2);
    if (s->len > want) {
        /* The bridge may have read a whole host transfer into one OUT
         * segment while the guest's driver has only primed its first TD
         * (for example a 4 KiB Write(10) against a 512-byte TD).  Deliver
         * the part the guest armed and keep the remainder at the head of
         * the queue for its next prime.  Dropping the remainder made the
         * guest answer with a short residue and left the Mac's HFS mount
         * waiting forever. */
        if (ep == 1)
            usb_bridge_log("OUT 0x%02x: delivered %u of %u bytes to the guest's TD; %u queued",
                           (unsigned)ep, (unsigned)want, (unsigned)s->len,
                           (unsigned)(s->len - want));
        complete_list(ep * 2, s->data, want);
        memmove(s->data, s->data + want, s->len - want);
        s->len -= want;
        return 1;
    }
    arc.out_q[ep] = s->next;
    arc.out_q_n[ep]--;
    if (ep == 1)
        usb_bridge_log("OUT 0x%02x: delivered %u bytes to the guest's TD", (unsigned)ep, (unsigned)s->len);
    complete_list(ep * 2, s->data, s->len);
    free(s->data);
    free(s);
    return 1;
}

/* Free queued IN segments for one endpoint (or all endpoints when ep < 0). */
static void clear_in_queue(int ep) {
    int start = ep < 0 ? 0 : ep;
    int end = ep < 0 ? ARC_EPS : ep + 1;
    for (int e = start; e < end; e++) {
        struct arc_in_seg *s = arc.in_q[e];
        while (s) {
            struct arc_in_seg *nx = s->next;
            free(s->data);
            free(s);
            s = nx;
        }
        arc.in_q[e] = NULL;
    }
}

/* Return 1 if TD address is already captured in an uncompleted IN segment. */
static int td_in_queue(int ep, uint32_t td) {
    if (ep <= 0 || ep >= ARC_EPS) return 0;
    for (struct arc_in_seg *s = arc.in_q[ep]; s; s = s->next) {
        for (int i = 0; i < s->n_tds; i++) {
            if (s->td_addrs[i] == td) return 1;
        }
    }
    return 0;
}

static void complete_in_seg(int ep, struct arc_in_seg *seg);

/* Submit the head IN segment for endpoint ep to the USB bridge. */
static void dispatch_in_head(int ep) {
    if (ep <= 0 || ep >= ARC_EPS) return;
    int pipe = ep * 2 + 1;
    uint32_t m = pipe_mask(pipe);
    struct arc_in_seg *seg = arc.in_q[ep];
    /* Between a bus reset and the next SET_CONFIGURATION the device is
     * unconfigured and no computer reads a data endpoint.  A firmware that
     * was mid-command when the reset came still finishes it and queues the
     * old CSW; sent later, that CSW became the answer to the computer's
     * first command of the new session (TEST UNIT READY got a CSW with the
     * tag and residue of the interrupted READ), which macOS treats as a
     * phase error and recovers from with another reset, forever.  A
     * controller drops what was primed for the abandoned session, so the
     * segment completes to the guest here and never reaches the bridge. */
    while (arc.unconfigured && seg && !(arc.waiting & m)) {
        usb_bridge_log("IN 0x%02x: %u bytes queued before SET_CONFIGURATION; dropped "
                       "(they belong to the session the bus reset ended)",
                       (unsigned)(ep | 0x80), (unsigned)seg->len);
        arc.in_q[ep] = seg->next;
        complete_in_seg(ep, seg);
        free(seg->data);
        free(seg);
        seg = arc.in_q[ep];
    }
    if (!seg || (arc.waiting & m)) return;
    uint8_t *copy = malloc(seg->len ? seg->len : 1);
    if (!copy) return;
    if (seg->len && seg->data) memcpy(copy, seg->data, seg->len);
    arc.waiting |= m;
    REG(R_EPSTATUS) |= m;
    usb_bridge_ep_write(ep, copy, seg->len, NULL, 0);
}

/* Enqueue one segmented IN transfer for endpoint ep and start if idle. */
static void enqueue_in_seg(int ep, struct arc_in_seg *seg) {
    struct arc_in_seg **pp = &arc.in_q[ep];
    while (*pp) pp = &(*pp)->next;
    *pp = seg;
    if (!(arc.waiting & pipe_mask(ep * 2 + 1))) dispatch_in_head(ep);
}

/* Sum remaining active bytes across a primed pipe's TD chain. */
static uint32_t list_bytes(int pipe) {
    uint32_t td = rd32(qh_addr(pipe) + 8), total = 0;
    for (int n = 0; !(td & 1) && n < ARC_TD_MAX; n++, td = rd32(td)) {
        uint32_t tok = rd32(td + 4);
        if (tok & TOKEN_ACTIVE) total += (tok >> 16) & 0x7fff;
    }
    return total;
}

/* Mark one completed IN segment's TDs inactive and raise ENDPTCOMPLETE. */
static void complete_in_seg(int ep, struct arc_in_seg *seg) {
    int pipe = ep * 2 + 1;
    for (int i = 0; i < seg->n_tds; i++) {
        uint32_t td = seg->td_addrs[i];
        uint32_t tok = rd32(td + 4);
        if (tok & TOKEN_ACTIVE) {
            wr32(td + 4, tok & ~(TOKEN_ACTIVE | 0x7fff0000u));
        }
    }
    uint32_t m = pipe_mask(pipe);
    REG(R_EPSTATUS) &= ~m;
    REG(R_COMPLETE) |= m;
    REG(R_USBSTS) |= STS_INT;
    update_irq();
}

/* Complete a pipe's TD list against buf/len and signal ENDPTCOMPLETE + IRQ. */
static uint32_t complete_list(int pipe, uint8_t *buf, uint32_t len) {
    uint32_t td = rd32(qh_addr(pipe) + 8), pos = 0;
    for (int n = 0; !(td & 1) && n < ARC_TD_MAX; n++, td = rd32(td)) {
        uint32_t tok = rd32(td + 4);
        if (!(tok & TOKEN_ACTIVE)) continue;
        uint32_t want = (tok >> 16) & 0x7fff;
        uint32_t take = (pipe & 1) ? want : (len - pos < want ? len - pos : want);
        if (take && buf) td_copy(td, buf + pos, take, pipe & 1);
        pos += take;
        wr32(td + 4, (tok & ~(TOKEN_ACTIVE | 0x7fff0000u)) | ((want - take) << 16));
        if (!(pipe & 1) && take < want) {
            for (td = rd32(td); !(td & 1) && n < ARC_TD_MAX; n++, td = rd32(td)) {
                uint32_t t2 = rd32(td + 4);
                if (t2 & TOKEN_ACTIVE) wr32(td + 4, t2 & ~TOKEN_ACTIVE);
            }
            break;
        }
    }
    uint32_t m = pipe_mask(pipe);
    REG(R_EPSTATUS) &= ~m;
    REG(R_COMPLETE) |= m;
    REG(R_USBSTS) |= STS_INT;
    update_irq();
    return pos;
}

/* Execute a guest ENDPTPRIME request for one pipe. */
static void prime(int pipe) {
    uint32_t m = pipe_mask(pipe);
    REG(R_EPSTATUS) |= m;
    if (pipe == 1) {                                        /* control IN */
        uint32_t len = list_bytes(1);
        uint8_t *buf = len ? malloc(len) : NULL;
        complete_list(1, buf, 0);
        if (arc.ctrl_local) { free(buf); return; }
        if (arc.ctrl_in) usb_bridge_ctrl_in(buf, len);
        else usb_bridge_ctrl_ack();
        free(buf);
        return;
    }
    if (pipe == 0) {                                        /* control OUT */
        if (arc.out_data && arc.out_pos < arc.out_len) {
            uint32_t n = complete_list(0, arc.out_data + arc.out_pos, arc.out_len - arc.out_pos);
            arc.out_pos += n;
        } else {
            complete_list(0, NULL, 0);
        }
        return;
    }
    if (pipe & 1) {
        /*
         * The guest is a full-speed device: its driver builds a data phase
         * from 64-byte TDs, while the bridge presents high-speed 512-byte
         * packets to the computer.  Coalesce full guest packets up to one
         * host packet, and split only at a TOKEN_IOC, a short TD, a ZLP, or a
         * 512-byte boundary.  Splitting at every 64-byte TD made a 512-byte
         * READ(10) arrive as eight short packets followed by its CSW, which
         * the host sees as a failed transfer: the Mac then reset the port and
         * retried forever.  Data and CSW TDs must still be separate segments
         * so a sector and its 13-byte status never merge.
         */
        int ep = pipe / 2;
        uint32_t td = rd32(qh_addr(pipe) + 8);
        struct arc_in_seg *cur = NULL;
        for (int n = 0; !(td & 1) && n < ARC_TD_MAX; n++, td = rd32(td)) {
            uint32_t tok = rd32(td + 4);
            if (!(tok & TOKEN_ACTIVE)) continue;
            if (td_in_queue(ep, td)) continue;
            uint32_t want = (tok >> 16) & 0x7fff;

            /* A TD shorter than the guest's 64-byte packet (the 13-byte CSW,
             * a ZLP, or the tail of a partial sector) ends the segment before
             * it, so the host gets the short packet at the right boundary. */
            if (cur && (want == 0 || (want % 64u) != 0 || cur->n_tds >= 64)) {
                enqueue_in_seg(ep, cur);
                cur = NULL;
            }
            if (!cur) {
                cur = calloc(1, sizeof *cur);
                if (!cur) break;
            }
            uint8_t *nb = realloc(cur->data, cur->len + want ? cur->len + want : 1);
            if (!nb) {
                free(cur->data);
                free(cur);
                cur = NULL;
                break;
            }
            cur->data = nb;
            if (want) td_copy(td, cur->data + cur->len, want, 1);
            cur->td_addrs[cur->n_tds] = td;
            cur->n_tds++;
            cur->len += want;

            if ((tok & TOKEN_IOC) || want == 0 || (want % 64u) != 0 ||
                cur->len >= 512u) {
                enqueue_in_seg(ep, cur);
                cur = NULL;
            }
        }
        if (cur) enqueue_in_seg(ep, cur);
        if (!(arc.waiting & m) && !arc.in_q[ep]) REG(R_EPSTATUS) &= ~m;
    } else {
        int ep = pipe / 2;
        uint32_t want = list_bytes(pipe);
        /* Only the prime that finds data already waiting is worth a line:
         * an idle guest re-primes its command pipe every second, and each log
         * line is a file append on the SD card. */
        if (ep == 1 && arc.out_q_n[ep])
            usb_bridge_log("OUT 0x%02x: guest primed %u bytes (queued %u)",
                           (unsigned)ep, (unsigned)want, (unsigned)arc.out_q_n[ep]);
        if (!want) return;                   /* nothing armed: no host read */
        /* Data that arrived before this prime is the guest's, in order.  Do
         * not also arm a host read: the host would wait for the next packet
         * while the queued one is still undelivered. */
        if (deliver_out(ep)) {
            if (!arc.out_q[ep]) REG(R_EPSTATUS) &= ~m;
            return;
        }
        arc.waiting |= m;
        usb_bridge_ep_read(ep, want);
    }
}

void arc_connect(int on) {
    int prev = arc.connected;
    arc.connected = on ? 1 : 0;
    if (!arc.initialized) arc_reset_state();
    REG(R_PORTSC1) = arc.connected ? (PORTSC_CCS | PORTSC_PE | PORTSC_HS) : 0;
    /* A cable the guest starts with is already in when its driver initialises
     * the controller: the connect is the OTG session state (B-session valid),
     * not a USBSTS port change. A late port change would interrupt a driver
     * that does not clear it and keep IRQ 20 asserted. */
    sync_otgsc_lines();
    if (arc.connected && !prev) REG(R_OTGSC) |= OTGSC_BSVIS;
    else if (!arc.connected && prev) REG(R_OTGSC) |= OTGSC_BSEIS;
    update_irq();
}

/* Cable out. This is deliberately more than arc_connect(0): the guest can have
 * a command block or data TD armed when the computer goes away, and the ARCs
 * completion and interrupt status (USBSTS.INT, COMPLETE, SETUPSTAT, EPSTATUS)
 * would otherwise stay asserted with nobody left to acknowledge it. The
 * retail firmware's USB task then spins on the level-triggered IRQ 20 with
 * interrupts masked, which keeps the screen on "Do not disconnect" and heats
 * the SoC. A real unplug removes the host transfers too, so drop every queued
 * segment and TD and leave only the B-session-end status for the guest's
 * unplug handler. */
void arc_disconnect(void) {
    int was = arc.connected;
    arc.connected = 0;
    if (!arc.initialized) arc_reset_state();
    REG(R_PORTSC1) = 0;
    arc.waiting = 0;
    arc.unconfigured = 1;
    clear_in_queue(-1);
    clear_out_queue(-1);
    /* The guest's TD chain lives in its own DRAM. Queued host bytes are gone,
     * but an ACTIVE TD left behind would be picked up again by the next prime
     * and replay a command or a CSW into the new session. Complete each pipe
     * with no data: that only clears the ACTIVE bits and restores the byte
     * counts, like a controller flush. Skip the walk before the guest has
     * published an endpoint list (the QH addresses would point at vectors). */
    if (REG(0x158)) {
        for (int pipe = 2; pipe < PIPES; pipe++) {
            /* A QH the guest has not filled in yet has no TD (0) or the
             * end marker (1). Walking from 0 would treat the guest's vector
             * table as a TD chain and write to it. */
            uint32_t head = rd32(qh_addr(pipe) + 8);
            if (head > 1u) complete_list(pipe, NULL, 0);
        }
    }
    free(arc.out_data);
    arc.out_data = NULL;
    arc.out_len = arc.out_pos = 0;
    /* Status bits are write-1-to-clear in arc_access(); write the registers
     * directly here because this is a model-side teardown, not a guest write. */
    REG(R_USBSTS) &= ~STS_WAKE_BITS;
    REG(R_COMPLETE) = 0;
    REG(R_SETUPSTAT) = 0;
    REG(R_EPSTATUS) = 0;
    sync_otgsc_lines();
    if (was) REG(R_OTGSC) |= OTGSC_BSEIS;
    update_irq();
}

/* A host bus reset clears the port's reset bit. It must not latch a status
 * bit that the retail driver does not clear: the driver enables the port
 * change interrupt after its init, and a port change raised later left IRQ 20
 * asserted, so it never read the setup nor answered the computer. The
 * driver learns about the reset through the port state and the setup it
 * receives (the bridge's own SET_ADDRESS follows). */
void arc_reset(void) {
    REG(R_PORTSC1) |= PORTSC_RESET | PORTSC_CCS | PORTSC_HS;
    arc.waiting = 0;
    clear_in_queue(-1);
    clear_out_queue(-1);
    free(arc.out_data);
    arc.out_data = NULL;
    update_irq();
}

void arc_setup(const uint8_t setup[8], const uint8_t *data, uint32_t len, int local,
               unsigned token) {
    uint32_t qh = qh_addr(0);
    (void)token;
    REG(R_PORTSC1) &= ~PORTSC_RESET;
    arc.ctrl_local = local;
    arc.ctrl_in = (setup[0] & 0x80) != 0;
    if (setup[0] == 0x00 && setup[1] == 0x09) arc.unconfigured = 0; /* SET_CONFIGURATION */
    free(arc.out_data);
    arc.out_data = NULL;
    arc.out_len = arc.out_pos = 0;
    if (data && len) {
        arc.out_data = malloc(len);
        if (arc.out_data) {
            memcpy(arc.out_data, data, len);
            arc.out_len = len;
        }
    }
    wr32(qh + 40, (uint32_t)setup[0] | setup[1] << 8 | setup[2] << 16 | (uint32_t)setup[3] << 24);
    wr32(qh + 44, (uint32_t)setup[4] | setup[5] << 8 | setup[6] << 16 | (uint32_t)setup[7] << 24);
    REG(R_SETUPSTAT) |= 1;
    REG(R_USBSTS) |= STS_INT;
    update_irq();
}

void arc_ep_done(int ep, int in, const uint8_t *data, uint32_t len) {
    int pipe = ep * 2 + (in ? 1 : 0);
    if (pipe < 0 || pipe >= PIPES) return;
    uint32_t m = pipe_mask(pipe);
    if (in) {
        if (!(arc.waiting & m)) return;
        arc.waiting &= ~m;
        if (ep > 0 && ep < ARC_EPS && arc.in_q[ep]) {
            struct arc_in_seg *done = arc.in_q[ep];
            arc.in_q[ep] = done->next;
            complete_in_seg(ep, done);
            free(done->data);
            free(done);
            dispatch_in_head(ep);
            return;
        }
        complete_list(pipe, NULL, len);
        return;
    }
    /* The guest did not have a TD armed when the host's data arrived.  Hold
     * it for the next ENDPTPRIME rather than dropping the computer's command
     * block; the host already considers the transfer delivered. */
    if (!(arc.waiting & m)) {
        queue_out(ep, data, len);
        return;
    }
    uint32_t want = list_bytes(pipe);
    if (want < len) {
        /* The bridge read more host bytes than the guest's currently primed
         * TD chain can take.  Complete only the armed part and queue the
         * rest; this is what lets a multi-packet write finish when the guest
         * primes its data TDs one at a time. */
        queue_out(ep, data + want, len - want);
        len = want;
    }
    arc.waiting &= ~m;
    if (len) complete_list(pipe, (uint8_t *)data, len);
    else complete_list(pipe, NULL, 0);
}

int arc_connected(void) { return arc.connected; }

/* Print the registers that decide IRQ 20 (status, enables, OTG status and
 * command) on one line. Called by the status report only while the USB line
 * is storming, so the bit a guest never acknowledges can be named. */
void arc_irq_report(void) {
    fprintf(stderr, "arc: USBCMD %08x USBSTS %08x USBINTR %08x OTGSC %08x PORTSC %08x connected %d\n",
            REG(R_USBCMD), REG(R_USBSTS), REG(R_USBINTR), REG(R_OTGSC), REG(R_PORTSC1), arc.connected);
}

/* Reset ARC registers while preserving the live cable state (arc.connected) so a
 * guest USBCMD.RESET does not drop PORTSC1/OTGSC before enumeration starts. */
void arc_reset_state(void) {
    uint32_t otg_ie = REG(R_OTGSC) & OTGSC_IE_MASK;
    clear_in_queue(-1);
    clear_out_queue(-1);
    arc.waiting = 0;
    memset(arc.regs, 0, sizeof arc.regs);
    arc.initialized = 1;
    REG(0x000) = 0x0042fa05u;           /* ARC controller ID */
    REG(R_CAPLENGTH) = 0x40u;
    REG(R_DCCPARAMS) = ARC_EPS | 0x180u;/* device-capable + endpoint count */
    REG(R_OTGSC) = otg_ie;
    sync_otgsc_lines();
    if (arc.connected) REG(R_PORTSC1) = PORTSC_CCS | PORTSC_PE | PORTSC_HS;
    update_irq();
}

int arc_access(uint32_t addr, int is_write, uint32_t *value, int size) {
    uint32_t off = (addr - 0xc5000000u) & (ARC_SIZE - 1) & ~3u;
    static int otg_trace = -1;
    if (otg_trace < 0) otg_trace = getenv("ARC_OTG_TRACE") || access("/run/podium/arc-otg-trace", F_OK) == 0;
    if (off == R_OTGSC && otg_trace && (is_write || (REG(R_OTGSC) & OTGSC_IS_MASK))) {
        /* Which accesses the guest makes to the OTG status register, for
         * finding how a firmware acknowledges its session interrupts. */
        static int n;
        if (n++ < 200)
            fprintf(stderr, "arc: OTGSC %s at %08x size %d value %08x (reg %08x)\n",
                    is_write ? "write" : "read", addr, size, *value, REG(R_OTGSC));
    }
    if (!arc.initialized) arc_reset_state();
    if (!is_write) {
        if (off == R_OTGSC) sync_otgsc_lines();
        *value = REG(off);
        if (off == R_FRINDEX) *value = (REG(off) += 8) & 0x3fff;
        return 1;
    }
    uint32_t v = *value;
    switch (off) {
    case R_USBSTS:
        REG(off) &= ~v;
        update_irq();
        break;
    case R_SETUPSTAT:
    case R_COMPLETE:
        REG(off) &= ~v;
        break;
    case R_USBINTR:
        REG(off) = v;
        update_irq();
        break;
    case R_OTGSC:
        /* Control bits 0..7 + IE bits 24..30 writable; status 16..22 W1C.
         * The kept part must exclude the status bits too: keeping them there
         * made the W1C term below a no-op, so the retail firmware's
         * read-and-write-back acknowledge of B-session end never cleared it
         * and IRQ 20 stayed asserted after every unplug (~60k IRQs/s). */
        REG(off) = (REG(off) & ~(0x000000ffu | OTGSC_IE_MASK | OTGSC_IS_MASK))
                   | (v & (0x000000ffu | OTGSC_IE_MASK))
                   | ((REG(off) & OTGSC_IS_MASK) & ~(v & OTGSC_IS_MASK));
        sync_otgsc_lines();
        update_irq();
        break;
    case R_USBCMD:
        REG(off) = v & ~CMD_RESET;
        if (v & CMD_RESET) {
            arc.waiting = 0;
            clear_in_queue(-1);
            clear_out_queue(-1);
            arc_reset_state();
        }
        usb_bridge_guest_run((v & CMD_RUN) != 0);
        break;
    case R_PRIME:
        for (int pipe = 0; pipe < PIPES; pipe++)
            if (v & pipe_mask(pipe)) prime(pipe);
        REG(off) = 0;
        break;
    case R_FLUSH:
        REG(R_EPSTATUS) &= ~v;
        arc.waiting &= ~v;
        for (int ep = 1; ep < ARC_EPS; ep++) {
            if (v & pipe_mask(ep * 2 + 1)) clear_in_queue(ep);
            if (v & pipe_mask(ep * 2)) clear_out_queue(ep);
        }
        usb_bridge_flush(v);
        REG(off) = 0;
        break;
    default:
        if (off >= R_EPCTRL0 && off < R_EPCTRL0 + 4 * ARC_EPS) {
            int ep = (int)(off - R_EPCTRL0) / 4;
            uint32_t prev = REG(off);
            REG(off) = v;
            if (ep == 0) {
                if ((v & (EPCTRL_RX_STALL | EPCTRL_TX_STALL)) && !arc.ctrl_local)
                    usb_bridge_ctrl_stall();
            } else {
                if ((v & EPCTRL_RX_STALL) != (prev & EPCTRL_RX_STALL))
                    usb_bridge_ep_stall(ep, 0, (v & EPCTRL_RX_STALL) != 0);
                if ((v & EPCTRL_TX_STALL) != (prev & EPCTRL_TX_STALL))
                    usb_bridge_ep_stall(ep, 1, (v & EPCTRL_TX_STALL) != 0);
            }
        } else {
            REG(off) = v;
        }
        break;
    }
    return 1;
}
