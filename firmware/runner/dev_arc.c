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
#define STS_PORT_CHANGE 0x04u
#define STS_RESET       0x40u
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

/* Queued bulk/interrupt IN segment so chained guest TDs (Data + CSW) never
 * concatenate into a single host USB transfer or overwrite an in-flight TD. */
struct arc_in_seg {
    uint32_t td_addrs[64];
    uint32_t td_wants[64];
    int      n_tds;
    uint8_t *data;
    uint32_t len;
    struct arc_in_seg *next;
};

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

/* Submit the head IN segment for endpoint ep to the USB bridge. */
static void dispatch_in_head(int ep) {
    if (ep <= 0 || ep >= ARC_EPS) return;
    int pipe = ep * 2 + 1;
    uint32_t m = pipe_mask(pipe);
    struct arc_in_seg *seg = arc.in_q[ep];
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
    for (int n = 0; !(td & 1) && n < 64; n++, td = rd32(td)) {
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
    uint32_t td = rd32(qh_addr(pipe) + 8), pos = 0, ioc = 0;
    for (int n = 0; !(td & 1) && n < 64; n++, td = rd32(td)) {
        uint32_t tok = rd32(td + 4);
        if (!(tok & TOKEN_ACTIVE)) continue;
        uint32_t want = (tok >> 16) & 0x7fff;
        uint32_t take = (pipe & 1) ? want : (len - pos < want ? len - pos : want);
        if (take && buf) td_copy(td, buf + pos, take, pipe & 1);
        pos += take;
        ioc |= tok & TOKEN_IOC;
        wr32(td + 4, (tok & ~(TOKEN_ACTIVE | 0x7fff0000u)) | ((want - take) << 16));
        if (!(pipe & 1) && take < want) {
            for (td = rd32(td); !(td & 1) && n < 64; n++, td = rd32(td)) {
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
    (void)ioc;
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
         * Split chained IN TDs into independent USB transfers whenever a TD
         * carries TOKEN_IOC, is zero-length, or ends on a non-512B boundary.
         * Keeping Data and CSW TDs in separate queued segments prevents
         * merging a 512-byte READ(10) sector with its 13-byte CSW (525B babble).
         */
        int ep = pipe / 2;
        uint32_t td = rd32(qh_addr(pipe) + 8);
        struct arc_in_seg *cur = NULL;
        for (int n = 0; !(td & 1) && n < 64; n++, td = rd32(td)) {
            uint32_t tok = rd32(td + 4);
            if (!(tok & TOKEN_ACTIVE)) continue;
            if (td_in_queue(ep, td)) continue;
            uint32_t want = (tok >> 16) & 0x7fff;

            /* If a previous packet-aligned segment is open and this TD is a
             * short packet (like a 13B CSW) or ZLP, flush the prior segment first. */
            if (cur && (want == 0 || (want % 512u) != 0 || cur->n_tds >= 64)) {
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
            cur->td_wants[cur->n_tds] = want;
            cur->n_tds++;
            cur->len += want;

            if ((tok & TOKEN_IOC) || want == 0 || (want % 512u) != 0) {
                enqueue_in_seg(ep, cur);
                cur = NULL;
            }
        }
        if (cur) enqueue_in_seg(ep, cur);
        if (!(arc.waiting & m) && !arc.in_q[ep]) REG(R_EPSTATUS) &= ~m;
    } else {
        arc.waiting |= m;
        usb_bridge_ep_read(pipe / 2, list_bytes(pipe));
    }
}

void arc_connect(int on) {
    int prev = arc.connected;
    arc.connected = on ? 1 : 0;
    if (!arc.initialized) arc_reset_state();
    REG(R_PORTSC1) = arc.connected ? (PORTSC_CCS | PORTSC_PE | PORTSC_HS) : 0;
    REG(R_USBSTS) |= STS_PORT_CHANGE;
    sync_otgsc_lines();
    if (arc.connected && !prev) REG(R_OTGSC) |= OTGSC_BSVIS;
    else if (!arc.connected && prev) REG(R_OTGSC) |= OTGSC_BSEIS;
    update_irq();
}

void arc_reset(void) {
    REG(R_PORTSC1) |= PORTSC_RESET | PORTSC_CCS | PORTSC_HS;
    REG(R_USBSTS) |= STS_RESET | STS_PORT_CHANGE;
    arc.waiting = 0;
    clear_in_queue(-1);
    free(arc.out_data);
    arc.out_data = NULL;
    update_irq();
}

void arc_setup(const uint8_t setup[8], const uint8_t *data, uint32_t len, int local) {
    uint32_t qh = qh_addr(0);
    REG(R_PORTSC1) &= ~PORTSC_RESET;
    arc.ctrl_local = local;
    arc.ctrl_in = (setup[0] & 0x80) != 0;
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
    if (pipe < 0 || pipe >= PIPES || !(arc.waiting & pipe_mask(pipe))) return;
    arc.waiting &= ~pipe_mask(pipe);
    if (in && ep > 0 && ep < ARC_EPS && arc.in_q[ep]) {
        struct arc_in_seg *done = arc.in_q[ep];
        arc.in_q[ep] = done->next;
        complete_in_seg(ep, done);
        free(done->data);
        free(done);
        dispatch_in_head(ep);
        return;
    }
    complete_list(pipe, in ? NULL : (uint8_t *)data, len);
}

int arc_connected(void) { return arc.connected; }

/* Reset ARC registers while preserving the live cable state (arc.connected) so a
 * guest USBCMD.RESET does not drop PORTSC1/OTGSC before enumeration starts. */
void arc_reset_state(void) {
    uint32_t otg_ie = REG(R_OTGSC) & OTGSC_IE_MASK;
    clear_in_queue(-1);
    arc.waiting = 0;
    memset(arc.regs, 0, sizeof arc.regs);
    arc.initialized = 1;
    REG(0x000) = 0x0042fa05u;           /* ARC controller ID */
    REG(R_CAPLENGTH) = 0x40u;
    REG(R_DCCPARAMS) = ARC_EPS | 0x180u;/* device-capable + endpoint count */
    REG(R_OTGSC) = otg_ie;
    sync_otgsc_lines();
    if (arc.connected) {
        REG(R_PORTSC1) = PORTSC_CCS | PORTSC_PE | PORTSC_HS;
        REG(R_USBSTS) |= STS_PORT_CHANGE;
    }
    update_irq();
}

static void arc_trace(uint32_t off, int is_write, uint32_t v) {
    static uint8_t seen[ARC_SIZE / 4][2];
    static int lines;
    int key = off == R_USBCMD || off == R_EPLISTADDR || off == R_USBINTR || off == R_USBMODE ||
              off == R_DEVICEADDR || off == R_PORTSC1 || off == R_OTGSC;
    if (lines >= 300 || (seen[off / 4][is_write] && !(is_write && key))) return;
    seen[off / 4][is_write] = 1;
    lines++;
    usb_bridge_log("guest %s %03x %08x", is_write ? "writes" : "reads", off, v);
}

int arc_access(uint32_t addr, int is_write, uint32_t *value, int size) {
    uint32_t off = (addr - 0xc5000000u) & (ARC_SIZE - 1) & ~3u;
    (void)size;
    if (!arc.initialized) arc_reset_state();
    arc_trace(off, is_write, is_write ? *value : REG(off));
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
        /* Control bits 0..7 + IE bits 24..30 writable; status 16..22 W1C. */
        REG(off) = (REG(off) & ~(0x000000ffu | OTGSC_IE_MASK))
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
