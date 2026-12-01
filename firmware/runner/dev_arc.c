/* The PP502x USB device controller (ARC/ChipIdea, at 0xC5000000, IRQ 20),
 * on the real USB port through Linux's raw gadget (usb_bridge.c).
 *
 * The guest's own USB stack drives this controller: it answers the
 * computer's requests, shows its own "Connected" screens and runs its own
 * disk mode (SCSI over bulk endpoints) and Apple's vendor requests. The model
 * does what the controller does with the guest's memory:
 *
 *   queue heads   ENDPOINTLISTADDR points to 64-byte queue heads, one per
 *                 pipe (pipe = endpoint * 2 + direction, IN = 1): the
 *                 maximum packet size at +0, the transfer overlay at +8
 *                 (next descriptor first), the setup packet at +40.
 *   descriptors   32-byte transfer descriptors: next (bit 0 ends the list),
 *                 token (bytes left 30:16, interrupt-on-complete 15, active
 *                 bit 7), five page pointers (the first with an offset).
 *   priming       a write to ENDPTPRIME takes the pipe's list at once
 *                 (ENDPTPRIME reads 0 again, ENDPTSTATUS has the pipe while
 *                 data is outstanding). Completion writes each descriptor's
 *                 bytes left and clears its active bit, sets ENDPTCOMPLETE
 *                 (OUT: bit endpoint, IN: bit 16 + endpoint) and USBSTS.INT.
 *   setup         the 8 bytes go to queue head 0 at +40 with ENDPTSETUPSTAT
 *                 bit 0 and USBSTS.INT.
 *   reset         USBSTS.RESET and PORT_CHANGE; PORTSC1 says connected,
 *                 high speed, reset in progress.
 *
 * The control endpoint's data stage goes to the computer through the
 * bridge; the status stage is the bridge's (raw gadget acknowledges it).
 * The Y2's controller answers SET_ADDRESS itself, so the guest gets a
 * SET_ADDRESS of its own after each reset (its status stage stays local).
 *
 * The cable: GPIO L bit 4 is the iPod Video's USB detect (VBUS). The bridge
 * holds it high while it owns the port; the guest's driver then starts the
 * controller, and only its USBCMD.RUN puts the Y2 on the bus.
 */
#include "dev.h"
#include "usb_bridge.h"
#include "machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARC_SIZE        0x1000u
#define IRQ_USB         20
#define PIPES           (ARC_EPS * 2)
#define ARC_EPS         3

/* registers (offsets) */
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
#define STS_WAKE_BITS   0x1c7u          /* the bits that raise the line when enabled */
#define CMD_RUN         0x01u
#define CMD_RESET       0x02u
#define PORTSC_CCS      0x00000001u     /* a host is connected */
#define PORTSC_PE       0x00000004u     /* port enabled */
#define PORTSC_RESET    0x00000100u
#define PORTSC_HS       0x08000000u     /* speed 2 (bits 27:26): high speed */
#define TOKEN_ACTIVE    0x80u
#define TOKEN_IOC       0x8000u
#define EPCTRL_RX_STALL 0x00000001u
#define EPCTRL_TX_STALL 0x00010000u


static struct {
    uint32_t regs[ARC_SIZE / 4];
    int connected;                      /* the bridge has a computer */
    /* control transfer in progress */
    int ctrl_local;                     /* the guest's own SET_ADDRESS: nothing to the computer */
    int ctrl_in;                        /* data stage IN */
    uint8_t *out_data;                  /* OUT data stage, from the computer */
    uint32_t out_len, out_pos;
    /* bulk transfers waiting for the bridge, by pipe */
    uint32_t waiting;                   /* pipe mask */
} arc;

#define REG(o) arc.regs[(o) / 4]

static uint32_t pipe_mask(int pipe) { return (pipe & 1) ? 1u << (16 + pipe / 2) : 1u << (pipe / 2); }

/* Guest memory, a word at a time (queue heads and descriptors). */
static uint32_t rd32(uint32_t a) { uint32_t v = 0; mach_mem_read(a, 4, &v); return v; }
static void wr32(uint32_t a, uint32_t v) { mach_mem_write(a, 4, v); }

/* Raise or drop line 20 from USBSTS and USBINTR. */
static void update_irq(void) {
    intc_set_irq(IRQ_USB, (REG(R_USBSTS) & REG(R_USBINTR) & STS_WAKE_BITS) != 0);
}

static uint32_t qh_addr(int pipe) { return (REG(R_EPLISTADDR) & ~0x7ffu) + (uint32_t)pipe * 64; }

/* Copy len bytes between guest buffers of a descriptor and host memory,
 * from the descriptor's page pointers. dir_in: guest to host. */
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

/* The descriptors of a pipe's primed list, total bytes asked for. */
static uint32_t list_bytes(int pipe) {
    uint32_t td = rd32(qh_addr(pipe) + 8), total = 0;
    for (int n = 0; !(td & 1) && n < 64; n++, td = rd32(td)) {
        uint32_t tok = rd32(td + 4);
        if (tok & TOKEN_ACTIVE) total += (tok >> 16) & 0x7fff;
    }
    return total;
}

/* Finish a pipe's list: data moves between it and buf (IN: from the guest
 * into buf, len = all of it; OUT: len bytes from buf into the guest, the
 * rest of the list left empty). Returns the bytes moved. */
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
        if (!(pipe & 1) && take < want) {                   /* a short packet ends the list */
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

/* The guest primed pipe: move what can be moved now. */
static void prime(int pipe) {
    uint32_t m = pipe_mask(pipe);
    REG(R_EPSTATUS) |= m;
    if (pipe == 1) {                                        /* control IN */
        uint32_t len = list_bytes(1);
        uint8_t *buf = len ? malloc(len) : NULL;
        complete_list(1, buf, 0);
        if (arc.ctrl_local) { free(buf); return; }          /* the guest's own SET_ADDRESS status */
        if (arc.ctrl_in) usb_bridge_ctrl_in(buf, len);      /* the data stage */
        else usb_bridge_ctrl_ack();                         /* the status stage of an OUT request */
        free(buf);
        return;
    }
    if (pipe == 0) {                                        /* control OUT */
        if (arc.out_data && arc.out_pos < arc.out_len) {    /* the data stage of an OUT request */
            uint32_t n = complete_list(0, arc.out_data + arc.out_pos, arc.out_len - arc.out_pos);
            arc.out_pos += n;
        } else {
            complete_list(0, NULL, 0);                      /* the status stage of an IN request */
        }
        return;
    }
    /* bulk/interrupt: the bridge moves the data, completion comes back */
    arc.waiting |= m;
    if (pipe & 1) {
        uint32_t len = list_bytes(pipe);
        uint8_t *buf = malloc(len ? len : 1);
        uint32_t td = rd32(qh_addr(pipe) + 8), pos = 0;
        for (int n = 0; !(td & 1) && n < 64; n++, td = rd32(td)) {
            uint32_t tok = rd32(td + 4);
            if (!(tok & TOKEN_ACTIVE)) continue;
            uint32_t want = (tok >> 16) & 0x7fff;
            td_copy(td, buf + pos, want, 1);
            pos += want;
        }
        usb_bridge_ep_write(pipe / 2, buf, pos);            /* takes buf */
    } else {
        usb_bridge_ep_read(pipe / 2, list_bytes(pipe));
    }
}

/* Events from the bridge (usb_bridge_poll calls these). */
void arc_connect(int on) {
    arc.connected = on;
    /* GPIO L4 (USB detect) is VBUS, which the bridge sets for as long as it
     * holds the port: a computer resetting or leaving the bus is not the
     * cable coming out. */
    REG(R_PORTSC1) = on ? (PORTSC_CCS | PORTSC_PE | PORTSC_HS) : 0;
    REG(R_USBSTS) |= STS_PORT_CHANGE;
    update_irq();
}

void arc_reset(void) {
    REG(R_PORTSC1) |= PORTSC_RESET | PORTSC_CCS | PORTSC_HS;
    REG(R_USBSTS) |= STS_RESET | STS_PORT_CHANGE;
    arc.waiting = 0;
    free(arc.out_data);
    arc.out_data = NULL;
    update_irq();
}

/* A setup packet for the guest. data: the OUT data stage (the bridge has
 * read it already), or NULL. local: the guest's own SET_ADDRESS. */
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
        memcpy(arc.out_data, data, len);
        arc.out_len = len;
    }
    wr32(qh + 40, (uint32_t)setup[0] | setup[1] << 8 | setup[2] << 16 | (uint32_t)setup[3] << 24);
    wr32(qh + 44, (uint32_t)setup[4] | setup[5] << 8 | setup[6] << 16 | (uint32_t)setup[7] << 24);
    REG(R_SETUPSTAT) |= 1;
    REG(R_USBSTS) |= STS_INT;
    update_irq();
}

/* The bridge finished a bulk transfer: IN sent, or OUT data arrived. */
void arc_ep_done(int ep, int in, const uint8_t *data, uint32_t len) {
    int pipe = ep * 2 + (in ? 1 : 0);
    if (!(arc.waiting & pipe_mask(pipe))) return;            /* flushed meanwhile */
    arc.waiting &= ~pipe_mask(pipe);
    complete_list(pipe, in ? NULL : (uint8_t *)data, len);
}

int arc_connected(void) { return arc.connected; }

void arc_reset_state(void) {
    memset(arc.regs, 0, sizeof arc.regs);
    REG(0x000) = 0x0042fa05;            /* ID: the ARC controller's identification */
    REG(0x100) = 0x40;                  /* CAPLENGTH */
    REG(0x124) = ARC_EPS | 0x180;       /* DCCPARAMS: device capable, endpoints */
}

/* The first access to each register, and every write to the run/stop,
 * list, interrupt-enable and port registers, to the bridge's log: which
 * parts of the controller the guest's USB driver really uses. */
static void arc_trace(uint32_t off, int is_write, uint32_t v) {
    static uint8_t seen[ARC_SIZE / 4][2];
    static int lines;
    int key = off == R_USBCMD || off == R_EPLISTADDR || off == R_USBINTR || off == R_USBMODE ||
              off == R_DEVICEADDR || off == R_PORTSC1;
    if (lines >= 300 || (seen[off / 4][is_write] && !(is_write && key))) return;
    seen[off / 4][is_write] = 1;
    lines++;
    usb_bridge_log("guest %s %03x %08x", is_write ? "writes" : "reads", off, v);
}

int arc_access(uint32_t addr, int is_write, uint32_t *value, int size) {
    uint32_t off = (addr - 0xc5000000u) & (ARC_SIZE - 1) & ~3u;
    (void)size;
    if (!REG(0x000)) arc_reset_state();
    arc_trace(off, is_write, is_write ? *value : REG(off));
    if (!is_write) {
        *value = REG(off);
        if (off == R_FRINDEX) *value = (REG(off) += 8) & 0x3fff;   /* frames go on */
        return 1;
    }
    uint32_t v = *value;
    switch (off) {
    case R_USBSTS:                      /* write 1 to clear */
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
    case R_USBCMD:
        REG(off) = v & ~CMD_RESET;      /* the reset finishes at once */
        if (v & CMD_RESET) { uint32_t id = REG(0x000); arc_reset_state(); REG(0x000) = id; }
        usb_bridge_guest_run((v & CMD_RUN) != 0);
        break;
    case R_PRIME:
        for (int pipe = 0; pipe < PIPES; pipe++)
            if (v & pipe_mask(pipe)) prime(pipe);
        REG(off) = 0;                   /* accepted */
        break;
    case R_FLUSH:
        REG(R_EPSTATUS) &= ~v;
        arc.waiting &= ~v;
        usb_bridge_flush(v);
        REG(off) = 0;
        break;
    default:
        if (off >= R_EPCTRL0 && off < R_EPCTRL0 + 4 * ARC_EPS) {
            int ep = (int)(off - R_EPCTRL0) / 4;
            REG(off) = v;
            if (ep == 0 && (v & (EPCTRL_RX_STALL | EPCTRL_TX_STALL)) && !arc.ctrl_local)
                usb_bridge_ctrl_stall();
        } else {
            REG(off) = v;
        }
        break;
    }
    return 1;
}
