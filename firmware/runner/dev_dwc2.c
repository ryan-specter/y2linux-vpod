/* The S5L8702's USB 2.0 OTG core (DWC2) in device mode at 0x38400000.
 *
 * Register offsets, FIFO layout and packet-status encoding are the core's own:
 * global registers 0x000..0x04c, device registers from 0x800, the IN endpoint
 * registers at 0x900 and the OUT endpoint registers at 0xb00 (stride 0x20), one
 * 4 KiB packet FIFO window per endpoint from 0x1000. A register that acts on
 * traffic acts on it; the rest reads back as written, which is all a driver can
 * tell apart (see the file comment in dev_dwc2.h for why both the guest's stack
 * and the model's own function drive the same machine).
 */
#include "dev_dwc2.h"
#include "dev.h"          /* dev_access_pc(): the pc of the current access */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Global registers. */
#define R_GOTGCTL   0x000
#define R_GOTGINT   0x004
#define R_GAHBCFG   0x008
#define R_GUSBCFG   0x00c
#define R_GRSTCTL   0x010
#define R_GINTSTS   0x014
#define R_GINTMSK   0x018
#define R_GRXSTSR   0x01c
#define R_GRXSTSP   0x020
#define R_GRXFSIZ   0x024
#define R_GNPTXFSIZ 0x028
#define R_DPTXFSIZ  0x02c
#define R_GHWCFG1   0x044
#define R_GHWCFG2   0x048
#define R_GHWCFG3   0x04c
#define R_GHWCFG4   0x050

/* Device registers. */
#define R_DCFG      0x800
#define R_DCTL      0x804
#define R_DSTS      0x808
#define R_DIEPMSK   0x810
#define R_DOEPMSK   0x814
#define R_DAINT     0x818
#define R_DAINTMSK  0x81c
#define R_PCGCCTL   0xe00

/* DCTL bits: soft disconnect (bit 1), global IN/OUT NAK status and strobes. */
#define DCTL_SFTDISCON (1u << 1)
#define DCTL_GINSTS    (1u << 2)
#define DCTL_GONSTS    (1u << 3)
#define DCTL_SGINAK    (1u << 7)
#define DCTL_CGINAK    (1u << 8)
#define DCTL_SGONAK    (1u << 9)
#define DCTL_CGONAK    (1u << 10)
#define DCTL_STROBES   (DCTL_SGINAK | DCTL_CGINAK | DCTL_SGONAK | DCTL_CGONAK)

#define EP_IN_BASE  0x900
#define EP_OUT_BASE 0xb00
#define EP_STRIDE   0x020
#define EP_CTL      0x00
#define EP_INT      0x08
#define EP_TSIZ     0x10
#define EP_DMA      0x14
#define EP_DTXFSTS  0x18
/* The endpoint register file is indexed by offset/4, so a register's slot is
 * its offset: 0x08 is INT, not the next field after CTL. Getting this wrong
 * puts a driver's DIEPINT/DIEPTSIZ/DIEPDMA writes where the driver never reads
 * them, and the transfer never completes. */
#define EPI_CTL     0
#define EPI_INT     2
#define EPI_TSIZ    4
#define EPI_DMA     5
#define FIFO_BASE   0x1000
#define FIFO_STRIDE 0x1000

/* GINTSTS bits. */
#define GINT_SOF        (1u << 3)
#define GINT_RXFLVL     (1u << 4)
#define GINT_GOUTNAKEFF (1u << 7)
#define GINT_USBRST     (1u << 12)
#define GINT_ENUMDNE    (1u << 13)
/* The endpoint event this core's device driver services: its interrupt routine
 * tests 0x40 of the presented status and then walks the OUT and IN endpoint
 * blocks (0xb00 and 0x900), so a core that only ever reports the per-direction
 * bits leaves that driver with nothing to do. */
#define GINT_IEPINT     (1u << 18)
#define GINT_EPEVT      (1u << 6)   /* endpoint event: the bit this core's driver tests */
#define GINT_OEPINT     (1u << 19)

/* DIEPCTL / DOEPCTL bits. */
#define EPCTL_DPID      (1u << 16)
#define EPCTL_NAKSTS    (1u << 17)
#define EPCTL_STALL     (1u << 21)
#define EPCTL_CNAK      (1u << 26)
#define EPCTL_SNAK      (1u << 27)
#define EPCTL_SETD0PID  (1u << 28)
#define EPCTL_SETD1PID  (1u << 29)
#define EPCTL_EPDIS     (1u << 30)
#define EPCTL_EPENA     (1u << 31)
#define EPCTL_STROBES   (EPCTL_CNAK | EPCTL_SNAK | EPCTL_SETD0PID | EPCTL_SETD1PID)

/* DIEPINT / DOEPINT bits. */
#define EPINT_XFERCOMP  (1u << 0)
#define EPINT_EPDISBLD  (1u << 1)
#define EPINT_SETUP     (1u << 3)
#define EPINT_INEPNE    (1u << 6)
#define EPINT_TXFEMP    (1u << 7)

/* GRXSTSP packet status values. */
#define PKTSTS_OUT_DATA   2
#define PKTSTS_OUT_DONE   3
#define PKTSTS_SETUP      6

/* Internal DMA. In DMA mode the core moves packet data between the packet
 * FIFOs and the buffer the driver named in DIEPDMA/DOEPDMA, and never puts it
 * in the FIFO windows: a guest that runs this way reads setup bytes out of its
 * own memory, so without this side of the bus nothing is ever delivered. */
static void (*dma_op)(uint32_t addr, uint8_t *buf, uint32_t len, int to_guest);

/* A computer on the real cable (dwc2_set_bridge) and the core's interrupt
 * output (dwc2_set_irq). Both live outside the register file so a core reset,
 * which the guest does several times per boot, does not unplug them. */
static int (*bridge_fn)(int ev, unsigned ep, uint32_t arg);
static void (*irq_fn)(int level);

/* Tell the bridge what the guest just did; 1 when it took the event over. */
static int bridge_ev(int ev, unsigned ep, uint32_t arg)
{
    return bridge_fn ? bridge_fn(ev, ep, arg) : 0;
}

static struct {
    uint32_t core[0x900 / 4];          /* 0x000..0x8ff, plain register file */
    uint32_t pcgcctl;
    uint32_t iep[DWC2_EP_MAX][8];      /* ctl, int, tsiz, dma, dtxfsts */
    uint32_t oep[DWC2_EP_MAX][8];
    struct pkt {                       /* host -> device receive queue */
        uint8_t ep, pid, psts;
        uint16_t len;
        uint8_t data[DWC2_PKT_MAX];
    } rxq[16];
    unsigned rx_head, rx_tail;
    struct pkt rx_cur;
    unsigned rx_off;
    int rx_popped;
    uint8_t tx[DWC2_EP_MAX][DWC2_PKT_MAX * 8];   /* device -> host, per endpoint */
    unsigned oep_arms[DWC2_EP_MAX];              /* receive buffers armed */
    unsigned tx_len[DWC2_EP_MAX];
    /* Bytes of the armed IN transfer already handed to the host. The core sends
     * one packet per armed transfer as IN tokens arrive, so a transfer larger
     * than one packet must not have its DIEPTSIZ rewritten to a single packet. */
    unsigned tx_off[DWC2_EP_MAX];
    /* Bytes the bridge has put into the OUT transfer armed on each endpoint,
     * so a host transfer delivered in parts lands after the earlier part. */
    unsigned out_off[DWC2_EP_MAX];
    int configured, claimed, connected, address, stalled;
    int host_present;              /* a host is on the port (cable plugged) */
    uint32_t last_setup_dma;       /* where the last setup packet landed */
    unsigned setups_delivered;     /* setup packets the core put in memory */
    unsigned setups_acked;         /* setup completions the guest acknowledged */
} d;

static void set_int(uint32_t bit) { d.core[R_GINTSTS / 4] |= bit; }
static uint32_t gintsts_value(void);
static unsigned long long tr_daint_all, tr_daint_nz, tr_clr[8], tr_set[8],
    tr_arm[8], tr_arm0[8], tr_set0[8];

/* DAINT is computed from the endpoint blocks, not stored. */
static uint32_t daint_value(void)
{
    uint32_t v = 0;
    unsigned ep;
    for (ep = 0; ep < DWC2_EP_MAX; ep++) {
        if (d.iep[ep][EPI_INT] & d.core[R_DIEPMSK / 4])
            v |= 1u << ep;
        if (d.oep[ep][EPI_INT] & d.core[R_DOEPMSK / 4])
            v |= 1u << (16 + ep);
    }
    return v;
}

/* VPOD_USB_IRQ_TRACE=1 prints the live interrupt state twice a second while
 * the core's line is asserting. The guest's handler only looks at bits 6 and
 * 13 of GINTSTS, so an endpoint interrupt it cannot clear keeps the line high
 * and the CPU spins in the handler: this names the endpoint and the bit. */
static void irq_trace(uint32_t pending)
{
    static int on = -1;
    static unsigned long long last_ms;
    static unsigned calls, last_calls;
    struct timespec ts;
    unsigned e;

    if (on < 0) {
        const char *v = getenv("VPOD_USB_IRQ_TRACE");
        on = v && *v && *v != '0';
    }
    if (!on)
        return;
    calls++;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    {
        unsigned long long ms = (unsigned long long)ts.tv_sec * 1000u +
                                (unsigned long long)ts.tv_nsec / 1000000u;
        if (last_ms && ms - last_ms < 500u)
            return;
        fprintf(stderr, "otg irq: calls=%u pend=%08x gint=%08x gmask=%08x "
                "daint=%08x dmask=%08x imsk=%08x omsk=%08x pc=%08x",
                calls - last_calls, pending, gintsts_value(),
                d.core[R_GINTMSK / 4], daint_value(),
                d.core[R_DAINTMSK / 4], d.core[R_DIEPMSK / 4],
                d.core[R_DOEPMSK / 4], dev_access_pc());
        for (e = 0; e < DWC2_EP_MAX; e++)
            fprintf(stderr, " | %u: i%d/%08x/%x o%d/%08x/%x", e,
                    d.iep[e][EPI_INT], d.iep[e][EPI_CTL], d.iep[e][EPI_TSIZ],
                    d.oep[e][EPI_INT], d.oep[e][EPI_CTL], d.oep[e][EPI_TSIZ]);
        fprintf(stderr, "\n        daint_rd=%llu nz=%llu | ep2 arm=%llu arm0=%llu set=%llu clr=%llu set0=%llu | ep3 i-set=%llu clr=%llu | ep0 clr=%llu\n",
                tr_daint_all, tr_daint_nz, tr_arm[2], tr_arm0[2], tr_set[2],
                tr_clr[2], tr_set0[2], tr_set[3], tr_clr[3], tr_clr[0]);
        last_ms = ms;
        last_calls = calls;
    }
}

/* Drive the interrupt output from the presented status (dwc2_irq_pending). */
static void irq_sync(void)
{
    /* Only while a computer is on the port: with no cable this core raises
     * nothing a real one would, and the guest's boot must stay as measured. */
    uint32_t pending = dwc2_irq_pending();

    if (d.host_present && pending)
        irq_trace(pending);
    if (irq_fn && d.host_present)
        irq_fn(pending != 0);
}

/* VPOD_USB_REG_TRACE=1 prints the device-side writes that decide whether the
 * port is up -- the address, the soft disconnect, the core reset and endpoint
 * 0's arm -- with the guest pc that made them. The pc is the point of it: a
 * device that leaves the bus is a device whose own code asked to, and the line
 * names the instruction in the body that did. */
static int reg_trace(void)
{
    static int on = -1;
    if (on < 0) {
        const char *v = getenv("VPOD_USB_REG_TRACE");
        /* The value is a level: 1 names the writes that take the port up or
         * down, 2 adds every access, with the pc of each. Unset is 0. */
        on = v ? (atoi(v) > 1 ? 2 : 1) : 0;
    }
    return on;
}

static int xfer_trace(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("VPOD_USB_XFER_TRACE") != NULL;
    return on;
}

/* The status word the core reports for a received packet: GRXSTSP layout. */
static uint32_t rx_status_word(const struct pkt *p)
{
    return (uint32_t)p->ep | ((uint32_t)p->len << 4) |
           ((uint32_t)p->pid << 15) | ((uint32_t)p->psts << 17);
}

/* Pop the next received packet; 0 when the queue is empty. */
static int pkt_pop(struct pkt **out)
{
    if (d.rx_head == d.rx_tail)
        return 0;
    d.rx_cur = d.rxq[d.rx_head];
    d.rx_head = (d.rx_head + 1) % 16;
    d.rx_off = 0;
    d.rx_popped = 1;
    *out = &d.rx_cur;
    return 1;
}

/* Internal DMA, defined below the register map. */
static int  dma_take_out(uint8_t ep, uint8_t psts, const uint8_t *data,
                         unsigned len);
static int  dma_enabled(void);
static void dma_fill_in(unsigned ep);
static uint32_t gintsts_value(void);
static uint32_t xfer_mask(unsigned ep);

/* Queue a packet for the device, as the host's bus traffic would arrive.
 * Returns 1 when the packet was delivered (into guest memory or the FIFO). */
static int pkt_push(uint8_t ep, uint8_t pid, uint8_t psts, const uint8_t *data,
                    unsigned len)
{
    struct pkt *p;
    if (dma_take_out(ep, psts, data, len)) {
        irq_sync();
        return 1;                        /* the core wrote it into guest memory */
    }
    /* A packet the endpoint cannot take is answered with a NAK, not parked in
     * the receive FIFO, when the driver uses the core's internal DMA: such a
     * driver never reads GRXSTSP, so a parked packet raises RXFLVL for ever and
     * the stack spins clearing a bit that its own queue re-raises (measured as
     * repeated `wr 0x014 <- 0x10` with no GRXSTSP read). */
    if (dma_enabled() && psts != PKTSTS_SETUP)
        return 0;
    if ((d.rx_tail + 1) % 16 == d.rx_head)
        return 0;
    p = &d.rxq[d.rx_tail];
    p->ep = ep;
    p->pid = pid;
    p->psts = psts;
    p->len = (uint16_t)len;
    if (len)
        memcpy(p->data, data, len);
    d.rx_tail = (d.rx_tail + 1) % 16;
    set_int(GINT_RXFLVL);
    irq_sync();
    if (psts == PKTSTS_OUT_DATA || psts == PKTSTS_OUT_DONE) {
        /* The packet reached the endpoint's FIFO: that is its transfer-complete,
         * which is what a driver that enabled the endpoint is waiting for. */
        d.oep[ep & 0x7fu][EPI_INT] |= EPINT_XFERCOMP;
        d.oep[ep & 0x7fu][0] &= ~EPCTL_EPENA;
    }
    return 1;
}

/* Read up to four bytes of the packet in flight out of a FIFO window. */
static uint32_t fifo_read(void)
{
    uint32_t v = 0;
    unsigned i;
    if (!d.rx_popped)
        return 0;
    for (i = 0; i < 4 && d.rx_off + i < d.rx_cur.len; i++)
        v |= (uint32_t)d.rx_cur.data[d.rx_off + i] << (8 * i);
    d.rx_off += i;
    if (d.rx_off >= d.rx_cur.len)
        d.rx_popped = 0;                 /* packet fully consumed */
    return v;
}

/* Write a word into an IN endpoint's packet FIFO. */
static void fifo_write(unsigned ep, unsigned off, uint32_t v)
{
    unsigned i;
    if (ep >= DWC2_EP_MAX)
        return;
    for (i = 0; i < 4; i++) {
        unsigned at = (off & 0xffu) + i;
        if (at < sizeof d.tx[ep])
            d.tx[ep][at] = (uint8_t)(v >> (8 * i));
    }
    if (off + 4 > d.tx_len[ep])
        d.tx_len[ep] = off + 4;
}

/* Register reads: identity, status and the receive path come from the model. */
static int mem_read(uint32_t off, uint32_t *out)
{
    unsigned ep, which;
    switch (off) {
    case R_GRXSTSR:
        *out = d.rx_head == d.rx_tail ? 0 : rx_status_word(&d.rxq[d.rx_head]);
        return 1;
    case R_GRXSTSP: {
        struct pkt *p;
        if (!pkt_pop(&p)) {
            *out = 0;
        } else {
            *out = rx_status_word(p);
            if (d.rx_cur.psts == PKTSTS_SETUP)
                d.oep[0][EPI_INT] |= EPINT_SETUP;
        }
        return 1;
    }
    case R_GINTSTS:
        *out = gintsts_value();
        return 1;
    case R_DSTS:
        /* Suspended clear, enumerated as high speed, frame number 0. */
        *out = 0x00000002u;
        return 1;
    case R_DAINT: {
        uint32_t v = daint_value();
        tr_daint_all++;
        if (v) tr_daint_nz++;
        *out = v;
        return 1;
    }
    default:
        break;
    }
    if (off >= EP_IN_BASE && off < EP_OUT_BASE) {
        ep = (off - EP_IN_BASE) / EP_STRIDE;
        which = (off - EP_IN_BASE) % EP_STRIDE;
        if (ep < DWC2_EP_MAX && which <= EP_DTXFSTS) {
            if (which == EP_DTXFSTS)
                *out = (DWC2_PKT_MAX * 8 - d.tx_len[ep]) / 4;
            else
                *out = d.iep[ep][which / 4];
            return 1;
        }
        return 0;
    }
    if (off >= EP_OUT_BASE && off < FIFO_BASE) {
        ep = (off - EP_OUT_BASE) / EP_STRIDE;
        which = (off - EP_OUT_BASE) % EP_STRIDE;
        if (ep < DWC2_EP_MAX && which <= EP_DTXFSTS) {
            *out = d.oep[ep][which / 4];
            return 1;
        }
        return 0;
    }
    if (off >= FIFO_BASE) {
        *out = fifo_read();
        return 1;
    }
    if (off == R_PCGCCTL) {
        *out = d.pcgcctl;
        return 1;
    }
    if ((off & 3) == 0 && off < sizeof d.core) {
        *out = d.core[off / 4];
        return 1;
    }
    return 0;
}

/* Register writes. Writes the core acts on are acted on; the rest is stored so
 * the guest's stack reads back what it wrote. */
static int mem_write(uint32_t off, uint32_t val, int size)
{
    unsigned ep, which;
    if (size != 4)
        return 0;
    switch (off) {
    case R_GRSTCTL:
        if (val & 1) {                   /* core soft reset */
            /* A soft reset resets the core, not the cable: the host stays on
             * the port and re-enumerates, so the bus reset it is driving stays
             * asserted across the reset. Wiping that state (as a power-on reset
             * does) leaves the guest's stack waiting for a reset event that
             * never arrives, and nothing is ever answered on the bus. */
            int connected = d.connected, claimed = d.claimed;
            int present = d.host_present;

            dwc2_reset();
            d.connected = connected;
            d.claimed = claimed;
            /* The cable is not core state either: VBUS (B-session valid,
             * GOTGCTL bit 19) is the PHY's comparator and survives the reset.
             * Forcing "present" here would drive the interrupt line on a
             * player with no cable at all (irq_sync). */
            d.host_present = present;
            if (present)
                d.core[R_GOTGCTL / 4] |= 0x00080000u;
            if (connected)
                set_int(GINT_USBRST | GINT_ENUMDNE);
            return 1;
        }
        if (val & 0x10)                  /* receive FIFO flush */
            d.rx_head = d.rx_tail = 0;
        if (val & 0x20) {                /* transmit FIFO flush */
            unsigned n = (val >> 6) & 0x1f;
            if (n < DWC2_EP_MAX) {
                d.tx_len[n] = 0;
                d.tx_off[n] = 0;
            }
        }
        d.core[R_GRSTCTL / 4] = 0x80000000u;  /* AHB idle */
        return 1;
    case R_GINTSTS:
    case R_GOTGINT:
        d.core[off / 4] &= ~val;         /* write one to clear */
        if (off == R_GINTSTS)
            bridge_ev(DWC2_EV_ACK, 0, val);
        return 1;
    case R_GRXSTSR:
    case R_GRXSTSP:
        return 1;                        /* read-only */
    case R_DCTL: {
        uint32_t prev = d.core[R_DCTL / 4];
        int was_off = (prev & DCTL_SFTDISCON) != 0;
        /* Preserve read-only NAK status bits across writes; strobes act and
         * self-clear so a driver polling GONSTS/GINSTS sees the new state. */
        uint32_t next = (val & ~(DCTL_STROBES | DCTL_GINSTS | DCTL_GONSTS)) |
                        (prev & (DCTL_GINSTS | DCTL_GONSTS));
        if (val & DCTL_SGINAK)
            next |= DCTL_GINSTS;
        if (val & DCTL_CGINAK)
            next &= ~DCTL_GINSTS;
        if (val & DCTL_SGONAK)
            next |= DCTL_GONSTS;
        if (val & DCTL_CGONAK)
            next &= ~DCTL_GONSTS;

        if (reg_trace())
            fprintf(stderr, "usb reg: DCTL <- 0x%08x from pc 0x%08x (was_off %d, setups %u acked %u)\n",
                    val, dev_access_pc(), was_off, d.setups_delivered, d.setups_acked);
        d.core[R_DCTL / 4] = next;
        if (val & DCTL_SFTDISCON) {      /* SFTDISCONNECT: pull-up off, no bus reset */
            d.connected = 0;
        } else if (was_off) {
            /* The device just put its pull-up on the bus, so the core now sees
             * VBUS on the B side. The reset itself is the host's: a host resets
             * the bus once, when it finds a device on it, and it is the host's
             * driver (dwc2_host_bus_reset) that raises USBRST/ENUMDNE. Raising
             * it here as well makes every connect answer with a reset, and a
             * stack that re-initialises on a reset then loops: connect, reset,
             * re-init, connect, reset (measured: 2,800 register accesses, one
             * SETUP delivered into a buffer the next re-init retired). */
            d.core[R_GOTGCTL / 4] |= 0x00080000u;   /* B-session: VBUS, we are the peripheral */
        }
        /* The pull-up is what a computer sees: soft disconnect (bit 1) clear
         * means the device is on the bus. */
        bridge_ev(DWC2_EV_RUN, 0, !(val & DCTL_SFTDISCON));
        return 1;
    }
    case R_DCFG:
        if (reg_trace())
            fprintf(stderr, "usb reg: DCFG <- 0x%08x from pc 0x%08x (address %d)\n",
                    val, dev_access_pc(), (int)((val >> 4) & 0x7f));
        d.core[R_DCFG / 4] = val;
        d.address = (int)((val >> 4) & 0x7f);
        if (d.address)
            d.claimed = 1;               /* the guest's stack is live */
        return 1;
    default:
        break;
    }
    if (off >= EP_IN_BASE && off < EP_OUT_BASE) {
        ep = (off - EP_IN_BASE) / EP_STRIDE;
        which = (off - EP_IN_BASE) % EP_STRIDE;
        if (ep >= DWC2_EP_MAX || which > EP_DTXFSTS)
            return 0;
        if (which == EP_DTXFSTS)
            return 1;                          /* read-only FIFO space register */
        if (which == EP_INT) {
            d.iep[ep][EPI_INT] &= ~val;        /* write one to clear */
            if (ep == 0 && (val & EPINT_XFERCOMP))
                bridge_ev(DWC2_EV_EP0_ACK, 0, 0);
        } else if (which == EP_CTL) {
            uint32_t was = d.iep[ep][EPI_CTL];
            /* Preserve hardware-owned DPID/NAKSTS unless strobed; write-only
             * strobes self-clear so polling EPDIS/CNAK/SNAK never hangs. */
            uint32_t next = (val & ~(EPCTL_STROBES | EPCTL_DPID | EPCTL_NAKSTS)) |
                            (was & (EPCTL_DPID | EPCTL_NAKSTS));
            if (val & EPCTL_SETD0PID)
                next &= ~EPCTL_DPID;
            if (val & EPCTL_SETD1PID)
                next |= EPCTL_DPID;
            if (val & EPCTL_SNAK) {
                next |= EPCTL_NAKSTS;
                if ((was | val) & EPCTL_EPENA)
                    d.iep[ep][EPI_INT] |= EPINT_INEPNE;
            }
            if (val & EPCTL_CNAK)
                next &= ~EPCTL_NAKSTS;

            if (val & EPCTL_EPDIS) {
                /* Disabling an endpoint retires EPENA/EPDIS immediately and
                 * raises EPDISBLD without starting a new transfer, even when
                 * the driver read-modify-wrote EPCTL with EPENA still set. */
                next &= ~(EPCTL_EPENA | EPCTL_EPDIS);
                d.iep[ep][EPI_CTL] = next;
                d.iep[ep][EPI_INT] |= EPINT_EPDISBLD;
                d.tx_off[ep] = 0;
                d.tx_len[ep] = 0;
                if ((was ^ next) & EPCTL_STALL)
                    bridge_ev(DWC2_EV_STALL, ep, 2u | ((next & EPCTL_STALL) != 0));
                return 1;
            }

            d.iep[ep][EPI_CTL] = next;
            if ((was ^ next) & EPCTL_STALL)
                bridge_ev(DWC2_EV_STALL, ep, 2u | ((next & EPCTL_STALL) != 0));

            if (which == EP_CTL && (val & EPCTL_EPENA)) {
                /* Any endpoint the driver enables means the guest's own stack is
                 * driving the core -- control endpoint included, which is the
                 * first one it arms (and the only one it arms before a transfer
                 * is even on the bus). */
                d.claimed = 1;
                d.stalled = 0;
                d.tx_off[ep] = 0;      /* a fresh arm starts the transfer again */
                if (xfer_trace())
                    fprintf(stderr, "xfer: ep%d IN armed, %u bytes, dma 0x%08x\n",
                            (int)ep, d.iep[ep][EPI_TSIZ] & xfer_mask(ep),
                            d.iep[ep][EPI_DMA]);
                /* With a computer on the cable the bridge sends the whole
                 * transfer itself and completes it when the computer took it. */
                if (!bridge_ev(DWC2_EV_IN_ARM, ep, 0))
                    dma_fill_in(ep);
            } else if (ep == 0 && (next & EPCTL_STALL) && reg_trace()) {
                /* Control endpoint 0 stalled with no transfer armed: the
                 * stack has looked at the request and refused it, which is a
                 * different state from one that never saw the request. */
                fprintf(stderr, "usb reg: ep0 in stalled from pc 0x%08x "
                        "lr 0x%08x (setups %u acked %u)\n",
                        dev_access_pc(), dev_access_lr(),
                        d.setups_delivered, d.setups_acked);
            }
        } else {
            d.iep[ep][which / 4] = val;
        }
        return 1;
    }
    if (off >= EP_OUT_BASE && off < FIFO_BASE) {
        ep = (off - EP_OUT_BASE) / EP_STRIDE;
        which = (off - EP_OUT_BASE) % EP_STRIDE;
        if (ep >= DWC2_EP_MAX || which > EP_DTXFSTS)
            return 0;
        if (which == EP_DTXFSTS)
            return 1;
        if (which == EP_INT) {
            if (val & EPINT_SETUP)
                d.setups_acked++;
            if (val & EPINT_XFERCOMP)
                tr_clr[ep]++;
            d.oep[ep][EPI_INT] &= ~val;
            if (ep == 0 && (val & EPINT_XFERCOMP))
                bridge_ev(DWC2_EV_EP0_ACK, 0, 0);
        } else if (which == EP_CTL) {
            uint32_t was = d.oep[ep][EPI_CTL];
            uint32_t next = (val & ~(EPCTL_STROBES | EPCTL_DPID | EPCTL_NAKSTS)) |
                            (was & (EPCTL_DPID | EPCTL_NAKSTS));
            if (val & EPCTL_SETD0PID)
                next &= ~EPCTL_DPID;
            if (val & EPCTL_SETD1PID)
                next |= EPCTL_DPID;
            if (val & EPCTL_SNAK)
                next |= EPCTL_NAKSTS;
            if (val & EPCTL_CNAK)
                next &= ~EPCTL_NAKSTS;

            if (val & EPCTL_EPDIS) {
                next &= ~(EPCTL_EPENA | EPCTL_EPDIS);
                d.oep[ep][EPI_CTL] = next;
                d.oep[ep][EPI_INT] |= EPINT_EPDISBLD;
                d.out_off[ep] = 0;
                if ((was ^ next) & EPCTL_STALL)
                    bridge_ev(DWC2_EV_STALL, ep, (next & EPCTL_STALL) != 0);
                return 1;
            }

            d.oep[ep][EPI_CTL] = next;
            if ((was ^ next) & EPCTL_STALL)
                bridge_ev(DWC2_EV_STALL, ep, (next & EPCTL_STALL) != 0);

            if (next & EPCTL_EPENA) {
                d.claimed = 1;
                d.stalled = 0;
                /* Each arming of the endpoint is a new receive buffer the device is
                 * offering. A host that has just read a status block cannot tell
                 * from the enable bit alone whether the buffer it is writing into
                 * was armed for the next command or was the one still armed when
                 * the previous transfer completed; counting the armings is that
                 * distinction, and it is the device's own act, not a delay. */
                d.oep_arms[ep]++;
                tr_arm[ep]++;
                if (!(d.oep[ep][EPI_TSIZ] & xfer_mask(ep)))
                    tr_arm0[ep]++;
                /* A new receive buffer: the bridge's bytes land from its start. */
                d.out_off[ep] = 0;
                bridge_ev(DWC2_EV_OUT_ARM, ep, 0);
            }
        } else {
            d.oep[ep][which / 4] = val;
            /* A new DMA address is where the core's next packet lands. */
            if (which == EP_DMA)
                d.out_off[ep] = 0;
        }
        return 1;
    }
    if (off >= FIFO_BASE) {
        fifo_write((off - FIFO_BASE) / FIFO_STRIDE, off & 0xfff, val);
        return 1;
    }
    if (off == R_PCGCCTL) {
        d.pcgcctl = val;
        return 1;
    }
    if ((off & 3) == 0 && off < sizeof d.core) {
        d.core[off / 4] = val;
        return 1;
    }
    return 0;
}


/* VPOD_USB_REG_TRACE=2 logs every access to the window with the guest pc that
 * made it. The port's whole history on this machine is a few hundred accesses,
 * so the sequence that leads to a disconnect can be read instead of guessed. */
int dwc2_mem_read(uint32_t off, uint32_t *out)
{
    int ok = mem_read(off, out);
    if (reg_trace() >= 2)
        fprintf(stderr, "usb acc: rd 0x%03x = 0x%08x from pc 0x%08x\n",
                off, ok ? *out : 0u, dev_access_pc());
    return ok;
}

int dwc2_mem_write(uint32_t off, uint32_t val, int size)
{
    if (reg_trace() >= 2)
        fprintf(stderr, "usb acc: wr 0x%03x <- 0x%08x from pc 0x%08x\n",
                off, val, dev_access_pc());
    {
        int ok = mem_write(off, val, size);

        irq_sync();                      /* the write may have cleared the last cause */
        return ok;
    }
}

/* Power-on state: the core's reset values, no device on the bus. */
void dwc2_reset(void)
{
    /* What the host has delivered and the guest acknowledged is a measurement
     * of the port, not core state: a guest that soft-resets the core must not
     * erase the count that says the setup arrived. */
    unsigned delivered = d.setups_delivered, acked = d.setups_acked;

    memset(&d, 0, sizeof d);
    d.setups_delivered = delivered;
    d.setups_acked = acked;
    /* The core's four description words, at the offsets this guest's driver
     * probes: endpoint map, 9 device endpoints with internal DMA, 0x820 FIFO
     * words, dedicated transmit FIFOs. */
    /* GHWCFG1..GHWCFG4:
     *   0x44 GHWCFG1: 2-bit direction per endpoint
     *   0x48 GHWCFG2: 9 device endpoints, internal DMA
     *   0x4c GHWCFG3: 0x0820 FIFO words, 10-bit PktCnt (bits 6:4 = 6 -> 1023),
     *                 19-bit XferSize (bits 3:0 = 8 -> 524287 B). Leaving bits
     *                 6:0 zero capped DMA transfers at 2016 B (not a 512 B
     *                 multiple), terminating multi-block transfers early. */
    d.core[0x44 / 4] = 0x01f501ebu;
    d.core[0x48 / 4] = 0x00002010u;
    d.core[0x4c / 4] = 0x08200068u;
    /* GHWCFG4 bit 25 says this core has dedicated transmit FIFOs, and bits
     * 29:26 say how many. The five endpoint/interface results above are words;
     * this one is a count, and a count of zero is a core that cannot exist: the
     * driver divides the FIFO memory into dedicated IN FIFOs and puts the
     * quotient in n_ptxfifos, capped by this field, so zero here leaves every
     * IN endpoint unconfigured. usb_dw_configure_ep() then returns -1 for each,
     * the storage class drv's request_endpoints() fails, and the core clears
     * its enabled flag: the guest's own stack is up and its own driver refuses
     * to allocate the endpoints it needs, so no interface is ever composed and
     * the configuration comes back with bNumInterfaces 0.
     *
     * The number is the target's own FIFO plan, not a convenience: 0x820 words
     * of FIFO memory, 0x360 receive, 0x40 non-periodic transmit, and room for
     * three 0x180-word dedicated transmit FIFOs -- (0x820-0x360-0x40)/0x180 = 3,
     * the same three the driver's comment names for IN1, IN3 and IN5. */
    d.core[0x50 / 4] = 0x0e000000u;
    d.core[R_GRXFSIZ / 4] = 0x00000200;      /* 512 words of receive FIFO */
    d.core[R_GNPTXFSIZ / 4] = 0x02000200;
    d.core[R_DCFG / 4] = 0x00000004;         /* 64-byte control packets */
    d.core[R_DCTL / 4] = 0x00000002u;        /* soft-disconnected */
    d.core[R_GRSTCTL / 4] = 0x80000000u;     /* AHB idle */
}

int dwc2_guest_claimed(void) { return d.claimed; }

/* 1 once the guest's stack has connected the device (DCTL soft disconnect
 * clear) and armed its control endpoint: a host sees a device on the bus from
 * that point, and not from the moment the core was merely powered up. */

uint32_t dwc2_last_setup_dma(void) { return d.last_setup_dma; }
unsigned dwc2_setups_delivered(void) { return d.setups_delivered; }
unsigned dwc2_setups_acked(void) { return d.setups_acked; }

/* 1 while the guest's driver holds the controller in soft disconnect (DCTL
 * bit 1). That write is the guest saying it has left the bus; a host on the
 * other end of the cable sees a disconnect and re-enumerates, so the harness
 * needs to read it as state, not guess from its own timers. */
int dwc2_device_off_bus(void)
{
    return (d.core[R_DCTL / 4] & 0x2) != 0;
}

int dwc2_device_attached(void)
{
    /* The setup stage is accepted whether or not the endpoint is enabled: the
     * core always takes a SETUP packet and writes it to the buffer DOEPDMA
     * names, which stays programmed while the driver has the endpoint shut
     * down between transfers. Requiring EPENA here would make the port go
     * silent exactly between a transfer's data stage and the next setup. */
    return d.claimed && !(d.core[R_DCTL / 4] & 0x2) && d.oep[0][EPI_DMA] != 0;
}

void dwc2_set_dma(void (*fn)(uint32_t addr, uint8_t *buf, uint32_t len,
                             int to_guest))
{
    dma_op = fn;
}

/* GAHBCFG.DMAEN: the core owns the memory traffic this way. */
static int dma_enabled(void)
{
    return dma_op && (d.core[R_GAHBCFG / 4] & (1u << 5));
}

/* Deliver a received packet into the buffer the guest armed for that endpoint,
 * which is what the core does in DMA mode instead of leaving it in the FIFO. */
static int dma_take_out(uint8_t ep, uint8_t psts, const uint8_t *data,
                        unsigned len)
{
    uint32_t tsiz, pkts, sups, at;

    ep &= 0x7fu;
    /* Zero-length OUT transfers (such as a control IN status stage) move no
     * bytes to guest memory, so DOEPDMA may legally be 0 when len == 0. */
    if (!dma_enabled() || ep >= DWC2_EP_MAX || (len && !d.oep[ep][EPI_DMA])) {
        /* Which of the three the core was missing, when a packet that should
         * have landed in guest memory did not: the master callback, the
         * guest's DMA enable bit, or the buffer address it never programmed. */
        if (xfer_trace())
            fprintf(stderr, "xfer: ep%u refused: master %d, GAHBCFG 0x%08x, DOEPDMA 0x%08x\n",
                    (unsigned)ep, dma_op != NULL, d.core[R_GAHBCFG / 4],
                    ep < DWC2_EP_MAX ? d.oep[ep][EPI_DMA] : 0u);
        return 0;
    }
    /* The setup stage is not an endpoint transfer: the core takes a SETUP
     * packet for endpoint 0 whether or not the endpoint is enabled and writes
     * it to the buffer DOEPDMA names. A driver that shuts ep0 down between
     * transfers (this one does, to NAK stray tokens) would otherwise never see
     * its next setup, and the port would go silent for ever after the first
     * descriptor. */
    if (psts != PKTSTS_SETUP && !(d.oep[ep][EPI_CTL] & EPCTL_EPENA))
        return 0;
    /* An enabled endpoint with no bytes left in its transfer has no room for
     * another packet and answers the token with a NAK; without this the same
     * buffer of a completed transfer keeps swallowing data the driver never
     * asked for (measured: 58 copies of one command block into 0x0bef4960). */
    if (psts != PKTSTS_SETUP && len && !(d.oep[ep][EPI_TSIZ] & 0x7ffffu))
        return 0;
    /* The core's DMA writes each packet, a setup packet included, at the
     * address DOEPDMA was programmed with plus the bytes this arming already
     * took, and takes those bytes off XFERSIZE. Both drivers on this core read
     * a setup back by that rule. Rockbox reads the buffer it armed. Retail
     * arms 0x60080040 and a base (0x080e4d74), takes 0x40 - DOEPTSIZ0 as the
     * bytes received (0x08076950-0x08076968) and reads the last setup at base
     * + received - 8 (0x080fc954), so one setup is at the base for it too.
     * Writing the setup at base + 0x30 instead fitted only retail's arithmetic:
     * Rockbox read zeroes, answered GET_DESCRIPTOR with 2 bytes and then
     * faulted at 0xeadaead8. */
    at = d.oep[ep][EPI_DMA] + d.out_off[ep];
    if (len)
        dma_op(at, (uint8_t *)data, len, 1);
    d.out_off[ep] += len;
    if (psts == PKTSTS_SETUP) {
        d.last_setup_dma = at;
        d.setups_delivered++;
    }
    tsiz = d.oep[ep][EPI_TSIZ];
    pkts = (tsiz >> 19) & 0x3ff;
    /* SUPCNT (bits 30:29) is how many setup packets this endpoint may still
     * accept, and the core takes one off as each arrives. A driver reads it
     * back to decide whether the endpoint still has room for the setup stage;
     * a count that never falls says the setup it just completed never
     * happened, and this guest's stack answers that by shutting the controller
     * down (DCTL 0x804 = 0x00000002, GINTMSK 0x018 = 0). */
    sups = (tsiz >> 29) & 3u;
    if (pkts)
        pkts--;
    if (psts == PKTSTS_SETUP && sups)
        sups--;
    /* XFERSIZE is what the transfer has left, and the core takes each packet's
     * bytes off it as the packet lands: a driver that reads a size still equal
     * to the 31 bytes of a command block after that block arrived believes the
     * block is incomplete and waits for more data instead of queueing its reply.
     * Measured: with the size assigned rather than decremented, the guest took
     * the CBW (DOEPINT2 cleared at 0x08076ad0), re-armed DOEPCTL2 and never
     * armed the IN endpoint, and 0x080fd35c read DOEPTSIZ2 = 0x2000001f. A setup
     * packet's eight bytes come off it the same way. */
    {
        uint32_t xfer = tsiz & 0x7ffffu;

        if (psts == PKTSTS_OUT_DONE) {
            /* A zero-length status packet ends the control transfer: its size
             * and packet counts are spent even if the driver left the setup
             * arming's size in place (Rockbox only clears NAK on the status
             * arm). Leaving 64 behind makes the driver think the host sent a
             * full packet and report a bogus error completion. */
            xfer = 0;
            pkts = 0;
            sups = 0;
        } else {
            xfer = xfer > len ? xfer - len : 0;
            /* A transfer with no bytes left has no packets left either: the count and
             * the size are one status word, and a driver that reads them together
             * (measured: 0x080fd35c reads DOEPTSIZ2 and masks XFERSIZE) sees a stale
             * packet count as work still to come. */
            if (!xfer && psts != PKTSTS_SETUP)
                pkts = 0;
        }
        d.oep[ep][EPI_TSIZ] = (sups << 29) | (pkts << 19) | xfer;
    }
    d.oep[ep][EPI_INT] |= (psts == PKTSTS_SETUP) ? EPINT_SETUP : EPINT_XFERCOMP;
    /* EPENA is the driver's bit. The core reports the completion and the
     * driver decides when the endpoint stops: this firmware scans EPCTL.EPENA
     * to find work, so clearing it here told the driver its endpoint was shut
     * and it stopped answering setups. A normal OUT transfer does consume the
     * queued sizes, but the enable bit stays as the driver wrote it. */
    /* EPENA is the driver's bit and a completed OUT transfer does not touch it:
     * the core reports the completion and the driver re-arms when it wants
     * another packet. Clearing it here told this driver its endpoint had been
     * shut, so after the command block it neither asked for the next packet nor
     * answered on the IN endpoint (measured: no write to DIEPTSIZ1/DIEPDMA1 at
     * all in a 900 M run, and `rd 0xb50 = 0x20000000` with EPENA already 0). */
    if (xfer_trace())
        fprintf(stderr, "xfer: ep%u %s %u bytes -> 0x%08x\n", (unsigned)ep,
                psts == PKTSTS_SETUP ? "setup" : "out", len, at);
    set_int(GINT_OEPINT);
    return 1;
}

/* An IN endpoint was enabled with a buffer: the core reads those bytes out of
 * guest memory into the transmit FIFO, where the host's IN token takes them. */
static void dma_fill_in(unsigned ep)
{
    uint32_t n;

    if (!dma_enabled() || ep >= DWC2_EP_MAX)
        return;
    if (!(d.iep[ep][EPI_CTL] & EPCTL_EPENA))
        return;
    n = d.iep[ep][EPI_TSIZ] & 0x7ffffu;
    if (!n) {
        /* A driver may enable the endpoint before it programs DIEPDMA: with a
         * size of zero there are no bytes to fetch, so the part completes the
         * transfer at the enable and the DMA register has no say. Requiring it
         * left the arm enabled with no event, and every command behind it --
         * the status block of the same command included -- waited for ever. */
        d.iep[ep][EPI_INT] |= EPINT_XFERCOMP;
        d.iep[ep][EPI_CTL] &= ~EPCTL_EPENA;
        return;
    }
    if (n > DWC2_PKT_MAX)
        n = DWC2_PKT_MAX;             /* one packet; DIEPTSIZ keeps the rest */
    if (n > sizeof d.tx[ep])
        n = sizeof d.tx[ep];
    /* From where the transfer has got to, not from its start: DIEPTSIZ holds
     * what is left to send and tx_off how much the host has taken. */
    dma_op(d.iep[ep][EPI_DMA] + d.tx_off[ep], d.tx[ep], n, 0);
    d.tx_len[ep] = n;
}

/* The interrupt summary bits are level conditions, not latches: the core sets
 * them while an enabled endpoint interrupt or a received packet is still
 * outstanding and drops them the moment the guest clears the last one. The
 * register read and the interrupt line share this one view, because a line
 * driven from a stale latch keeps firing after the guest has acknowledged the
 * endpoint and the guest's handler then serves interrupts for ever instead of
 * getting on with its own work. */
static uint32_t gintsts_value(void)
{
    uint32_t v = d.core[R_GINTSTS / 4];
    unsigned e;
    int any = 0;

    for (e = 0; e < DWC2_EP_MAX; e++)
        if ((d.iep[e][EPI_INT] & d.core[R_DIEPMSK / 4]) &&
            (d.core[R_DAINTMSK / 4] & (1u << e)))
            any = 1;
    if (any)
        v |= GINT_IEPINT;
    else
        v &= ~GINT_IEPINT;
    any = 0;
    for (e = 0; e < DWC2_EP_MAX; e++)
        if ((d.oep[e][EPI_INT] & d.core[R_DOEPMSK / 4]) &&
            (d.core[R_DAINTMSK / 4] & (1u << (16 + e))))
            any = 1;
    if (any)
        v |= GINT_OEPINT;
    else
        v &= ~GINT_OEPINT;
        /* The same endpoints, summarised in one bit. The firmware's interrupt
     * routine tests 0x40 and then reads the endpoint blocks itself, and its
     * dispatch mask (0x5320e45f at 0x08107324) carries bit 6: on this core the
     * endpoint event is a level summary of the pending endpoint interrupts,
     * exactly as IEPINT/OEPINT are, so it drops as soon as the guest clears
     * the last one. */
    if (v & (GINT_IEPINT | GINT_OEPINT))
        v |= GINT_EPEVT;
    else
        v &= ~GINT_EPEVT;
    if (d.rx_head != d.rx_tail || d.rx_popped)
        v |= GINT_RXFLVL;
    else
        v &= ~GINT_RXFLVL;
    if (d.core[R_DCTL / 4] & DCTL_GONSTS)
        v |= GINT_GOUTNAKEFF;
    else
        v &= ~GINT_GOUTNAKEFF;
    return v;
}

/* 1 while the core's own interrupt line is asserted: the presented GINTSTS
 * under GINTMSK is exactly the condition the core drives its IRQ with. */
uint32_t dwc2_irq_pending(void)
{
    return gintsts_value() & d.core[R_GINTMSK / 4];
}

/* The device address the guest's stack has programmed, as DCFG bits 10:4. */
int dwc2_device_address(void) { return d.address; }

/* --- host traffic aimed at a guest-driven core ---
 *
 * The helpers above complete a transfer inside one call because the model's
 * own device function answers them synchronously. A guest's stack cannot: the
 * setup packet has to reach its interrupt, and its reply arrives when its
 * driver writes the FIFO. These three hand the traffic over and let the
 * guest's own steps, running in between, complete it. */
void dwc2_host_send_setup(const uint8_t setup[8])
{
    d.stalled = 0;
    /* A setup packet starts a new control transfer: the previous one's data and
     * completion are retired here, as the core retires them on the token, and
     * the endpoint's halt is cleared -- a SETUP always clears a stall the
     * device asserted on endpoint 0, or the next request would be answered
     * with the previous refusal. */
    d.tx_len[0] = 0;
    d.iep[0][EPI_INT] = 0;
    d.iep[0][EPI_CTL] &= ~(EPCTL_EPENA | (1u << 21));
    d.oep[0][EPI_CTL] &= ~(1u << 21);
    pkt_push(0, 0, PKTSTS_SETUP, setup, 8);
}

/* Complete the status stage of a control read: the host's zero-length OUT.
 * Returns 0 when endpoint 0 OUT is not armed, so the caller can hold it for the
 * guest's next arming. */
int dwc2_host_send_status(void)
{
    return pkt_push(0, 1, PKTSTS_OUT_DONE, NULL, 0);
}

/* Queue an OUT data packet (host -> device) on an endpoint. */
void dwc2_host_send_out(uint8_t ep, const uint8_t *buf, uint32_t len)
{
    pkt_push(ep & 0x7fu, 1, PKTSTS_OUT_DATA, buf, len);
}

/* Bytes the guest has queued on an IN endpoint and the host has not taken. */
unsigned dwc2_host_in_pending(uint8_t ep)
{
    ep &= 0x7fu;
    return ep < DWC2_EP_MAX ? d.tx_len[ep] : 0;
}

/* Take the IN packet the guest queued, as the host's IN token does: the bytes
 * leave the FIFO, the endpoint's transfer-complete fires and EPENA drops --
 * that pair is what the guest's driver waits on to retire the transfer. */
unsigned dwc2_host_in_take(uint8_t ep, uint8_t *buf, uint32_t cap, uint32_t *got)
{
    uint32_t n;
    ep &= 0x7fu;
    if (ep >= DWC2_EP_MAX) {
        *got = 0;
        return 0;
    }
    n = d.tx_len[ep];
    if (n > cap)
        n = cap;
    if (n)
        memcpy(buf, d.tx[ep], n);
    memmove(d.tx[ep], d.tx[ep] + n, d.tx_len[ep] - n);
    d.tx_len[ep] -= n;
    *got = n;
    d.iep[ep][EPI_CTL] &= ~EPCTL_EPENA;
    d.iep[ep][EPI_INT] |= EPINT_XFERCOMP;
    set_int(GINT_IEPINT);
    return n;
}

/* 1 when the guest has enabled an IN endpoint and queued bytes for it. */
int dwc2_host_in_ready(uint8_t ep)
{
    ep &= 0x7fu;
    if (ep >= DWC2_EP_MAX)
        return 0;
    return d.tx_len[ep] > 0 || (d.iep[ep][EPI_CTL] & EPCTL_EPENA) ||
           (d.iep[ep][EPI_INT] & EPINT_XFERCOMP);
}

/* --- the device function's view --- */

int dwc2_device_take_setup(uint8_t setup[8], uint8_t *ep)
{
    struct pkt *p;
    /* Look before popping: a packet this call does not want stays queued for
     * the call that does. */
    if (d.rx_head == d.rx_tail || d.rxq[d.rx_head].psts != PKTSTS_SETUP ||
        d.rxq[d.rx_head].len != 8)
        return 0;
    if (!pkt_pop(&p))
        return 0;
    *ep = p->ep;
    memcpy(setup, p->data, 8);
    d.iep[0][EPI_INT] = EPINT_SETUP;
    return 1;
}

void dwc2_device_in(uint8_t ep, const uint8_t *buf, uint32_t len)
{
    ep &= 0x7fu;                     /* the direction bit is not part of the number */
    if (ep >= DWC2_EP_MAX)
        return;
    if (len > sizeof d.tx[ep])
        len = sizeof d.tx[ep];
    if (len)
        memcpy(d.tx[ep], buf, len);
    d.tx_len[ep] = len;
    d.stalled = 0;
    d.iep[ep][EPI_TSIZ] = len;                  /* DIEPTSIZ, as a driver would set it */
    d.iep[ep][EPI_INT] |= EPINT_XFERCOMP;
    if (!len)
        d.iep[ep][EPI_INT] |= EPINT_TXFEMP;
    set_int(GINT_IEPINT);
}

int dwc2_device_take_out(uint8_t ep, uint8_t *buf, uint32_t cap, uint32_t *len)
{
    struct pkt *p;
    if (d.rx_head == d.rx_tail || d.rxq[d.rx_head].psts != PKTSTS_OUT_DATA ||
        (d.rxq[d.rx_head].ep & 0x7fu) != (ep & 0x7fu))
        return 0;
    if (!pkt_pop(&p))
        return 0;
    *len = p->len < cap ? p->len : cap;
    if (*len)
        memcpy(buf, p->data, *len);
    d.rx_popped = 0;
    return 1;
}

void dwc2_device_status(void)
{
    d.tx_len[0] = 0;
    d.stalled = 0;                       /* the status stage clears a stall */
}

void dwc2_device_stall(void) { d.stalled = 1; }

unsigned dwc2_device_in_pending(uint8_t ep)
{
    ep &= 0x7fu;
    return ep < DWC2_EP_MAX ? d.tx_len[ep] : 0;
}

/* --- the host's view --- */

void dwc2_host_bus_reset(void)
{
    d.address = 0;
    d.configured = 0;
    d.rx_head = d.rx_tail = 0;
    d.rx_popped = 0;
    memset(d.tx_len, 0, sizeof d.tx_len);
    /* DSTS carries the speed the core detected during the reset: a full-speed
     * device reports ENUMSPD = 1 (bits 2:1 = 0x2). A core that leaves DSTS at
     * zero tells its driver the bus runs at high speed, and the driver then
     * takes a path this device cannot be on. The Classic's port is full speed. */
    d.core[R_DSTS / 4] = (d.core[R_DSTS / 4] & ~0x6u) | 0x2u;
    set_int(GINT_USBRST | GINT_ENUMDNE);
    irq_sync();
}

void dwc2_host_connect(int on)
{
    d.host_present = on;
    d.connected = on;
    /* GOTGCTL's session-valid bits are the core's report that VBUS is on the
     * port: BSESVLD (bit 19) for the B side, ASESVLD (bit 16) for the A side.
     * A driver that reads them to decide whether it may connect at all gets
     * "no session" from a core that leaves them at zero, and stays disconnected
     * however many times its pull-up is asked for. */
    if (on)
        d.core[R_GOTGCTL / 4] |= 0x00080000u;
    else
        d.core[R_GOTGCTL / 4] &= ~0x00080000u;
    if (on) {
        d.core[R_DCTL / 4] &= ~2u;
        set_int(GINT_ENUMDNE);
    }
}

/* One step of the device function; it stays out once the guest owns the core. */
void dwc2_device_service(void)
{
    extern void usb_classic_service(void);
    if (d.claimed || !d.connected)
        return;
    usb_classic_service();
}

int dwc2_host_configured(void) { return d.configured; }
/* The buffer the guest armed for an OUT endpoint: the bytes the host offers go
 * there, so this is also where a command block the guest has not executed can
 * be read back from guest memory. */
uint32_t dwc2_device_out_dma(uint8_t ep)
{
    ep &= 0x7fu;
    return ep < DWC2_EP_MAX ? d.oep[ep][EPI_DMA] : 0;
}
/* How many times the guest has armed an OUT endpoint's receive buffer. */
unsigned dwc2_device_out_arms(uint8_t ep)
{
    ep &= 0x7fu;
    return ep < DWC2_EP_MAX ? d.oep_arms[ep] : 0;
}
/* 1 when the guest's stack has stalled the control endpoint (DIEPCTL/DOEPCTL
 * STALL). A stall is a deliberate answer -- the device refusing a request --
 * and a host completes the request on it instead of waiting for data. */
int dwc2_host_stalled(uint8_t ep)
{
    ep &= 0x7fu;
    if (ep >= DWC2_EP_MAX)
        return d.stalled;
    return d.stalled || (d.iep[ep][EPI_CTL] & (1u << 21)) ||
           (d.oep[ep][EPI_CTL] & (1u << 21));
}
void dwc2_host_set_configured(int on) { d.configured = on; }

/* Deliver a setup packet and let the device function answer it. A setup packet
 * clears the control endpoint's error state, as the core does. */
static void host_setup(const uint8_t setup[8])
{
    d.stalled = 0;
    pkt_push(0, 0, PKTSTS_SETUP, setup, 8);
    dwc2_device_service();
}

/* The data stage of a control read: the device's reply is drained in packets of
 * the control endpoint size, then the host completes the status stage. */
static int control_in(uint16_t wLength, uint8_t *in, uint32_t in_len)
{
    uint32_t got = 0;
    while (got < wLength && got < d.tx_len[0]) {
        uint32_t n = d.tx_len[0] - got;
        if (n > (uint32_t)wLength - got)
            n = (uint32_t)wLength - got;
        if (n > DWC2_CTRL_MPS)
            n = DWC2_CTRL_MPS;
        if (got + n <= in_len)
            memcpy(in + got, d.tx[0] + got, n);
        got += n;
        if (n < DWC2_CTRL_MPS)
            break;
    }
    if (in_len < got)
        got = in_len;
    dwc2_device_status();                    /* status stage: host OUT, zero length */
    return d.stalled ? -1 : (int)got;
}

int dwc2_host_control(uint8_t bmRequestType, uint8_t bRequest, uint16_t wValue,
                      uint16_t wIndex, uint16_t wLength,
                      const uint8_t *out, uint32_t out_len,
                      uint8_t *in, uint32_t in_len)
{
    uint8_t setup[8];
    uint32_t i;

    setup[0] = bmRequestType;
    setup[1] = bRequest;
    setup[2] = (uint8_t)wValue;
    setup[3] = (uint8_t)(wValue >> 8);
    setup[4] = (uint8_t)wIndex;
    setup[5] = (uint8_t)(wIndex >> 8);
    setup[6] = (uint8_t)wLength;
    setup[7] = (uint8_t)(wLength >> 8);
    host_setup(setup);
    if (d.stalled)
        return -1;

    if (bmRequestType & 0x80)
        return control_in(wLength, in, in_len);

    for (i = 0; i < out_len; i += DWC2_PKT_MAX) {
        uint32_t n = out_len - i < DWC2_PKT_MAX ? out_len - i : DWC2_PKT_MAX;
        pkt_push(0, 1, PKTSTS_OUT_DATA, out + i, n);
        dwc2_device_service();
        if (d.stalled)
            return -1;
    }
    dwc2_device_status();                    /* status stage: host IN, zero length */
    return d.stalled ? -1 : (int)out_len;
}

int dwc2_host_bulk_out(uint8_t ep, const uint8_t *buf, uint32_t len)
{
    uint32_t i;

    ep &= 0x7fu;
    if (ep >= DWC2_EP_MAX)
        return 0;
    /* An OUT token that arrives before the device has armed the endpoint with a
     * buffer is NAKed, and the host offers the packet again: that is the bus
     * protocol, and it is not the same as dropping it into the receive FIFO.
     * A DMA-mode driver never reads that FIFO, so a command queued there is a
     * command it will never execute -- a device that answers the first command
     * and then goes quiet looks exactly like one whose stack stopped. */
    if (dma_enabled() && !(d.oep[ep][EPI_CTL] & EPCTL_EPENA))
        return -1;
    for (i = 0; i < len; i += DWC2_PKT_MAX) {
        uint32_t n = len - i < DWC2_PKT_MAX ? len - i : DWC2_PKT_MAX;
        pkt_push(ep, 1, PKTSTS_OUT_DATA, buf + i, n);
        dwc2_device_service();
        if (d.stalled)
            return 0;
    }
    return 1;
}

int dwc2_host_bulk_in(uint8_t ep, uint8_t *buf, uint32_t cap, uint32_t *got)
{
    uint32_t n;
    ep &= 0x7fu;
    if (ep >= DWC2_EP_MAX)
        return 0;
    n = d.tx_len[ep];
    if (n > cap)
        n = cap;
    memcpy(buf, d.tx[ep], n);
    memmove(d.tx[ep], d.tx[ep] + n, d.tx_len[ep] - n);
    d.tx_len[ep] -= n;
    *got = n;
    if (n) {
        /* The endpoint transfer completes on the host's IN token that takes its
         * last byte, not when the core fetched the bytes into the FIFO: the
         * core subtracts what left from DIEPTSIZ, and when the count reaches
         * zero it raises XFERCOMP and disables the endpoint. The guest's driver
         * turns that interrupt into the transfer's callback, so a core that
         * only fills the FIFO leaves every bulk IN running for ever -- a
         * command executed and its answer never announced. */
        uint32_t tsiz = d.iep[ep][EPI_TSIZ];
        uint32_t left = tsiz & 0x7ffffu;

        left = left > n ? left - n : 0;
        d.tx_off[ep] += n;
        if (left == 0) {
            /* Packet count and transfer size are one status word: a driver
             * that reads PKTCNT still set after the last byte treats the
             * transfer as unfinished and arms the same buffer again. */
            d.iep[ep][EPI_TSIZ] = tsiz & ~(0x7ffffu | (0x3ffu << 19));
            d.iep[ep][EPI_INT] |= EPINT_XFERCOMP;
            d.iep[ep][EPI_CTL] &= ~EPCTL_EPENA;
            d.tx_off[ep] = 0;
        } else {
            d.iep[ep][EPI_TSIZ] = (tsiz & ~0x7ffffu) | left;
            /* The IN token pulls the next packet out of guest memory, as the
             * core does, instead of leaving the rest of the transfer unread. */
            dma_fill_in(ep);
        }
    }
    dwc2_device_service();      /* the IN token pulls the next packet */
    return (int)n;
}

/* --- the bridge's side of the core (usb_bridge_dwc2.c) --- */

void dwc2_set_bridge(int (*fn)(int ev, unsigned ep, uint32_t arg)) { bridge_fn = fn; }
void dwc2_set_irq(void (*fn)(int level)) { irq_fn = fn; }

/* A computer's cable powers the port: the core reports a valid B-session.
 * No bus event is raised here; the computer resets the bus once the guest's
 * pull-up is on, through dwc2_host_bus_reset(). On the way out the line is
 * dropped, because irq_sync() stops driving it without a host. */
void dwc2_bridge_vbus(int on)
{
    d.host_present = on;
    if (on)
        d.core[R_GOTGCTL / 4] |= 0x00080000u;
    else
        d.core[R_GOTGCTL / 4] &= ~0x00080000u;
    if (!on && irq_fn)
        irq_fn(0);
    irq_sync();
}

int dwc2_bridge_setup_ready(void)
{
    /* On a cable the next SETUP comes after the last status stage, so a driver
     * meets the two as separate events. Hold it while the guest still has a
     * completion of endpoint 0 to take: re-arming the endpoint does not take
     * it. Rockbox's driver arms the status stage in the same interrupt pass
     * that then reads DOEPINT0; a SETUP found there next to XFERCOMP is taken
     * first, the completion then belongs to no stage, and the driver panics. A
     * completion the guest has masked is one it does not wait for. */
    if (((d.iep[0][EPI_INT] & d.core[R_DIEPMSK / 4] & EPINT_XFERCOMP) &&
         (d.core[R_DAINTMSK / 4] & 1u)) ||
        ((d.oep[0][EPI_INT] & d.core[R_DOEPMSK / 4] & EPINT_XFERCOMP) &&
         (d.core[R_DAINTMSK / 4] & (1u << 16))))
        return 0;
    /* A setup is only meaningful after the guest's USB stack has brought the
     * core out of soft disconnect (RUN) and armed endpoint 0. Delivering one
     * during a reset or before the stack is up loses it, or worse, leaves the
     * stack answering a request whose endpoint state has since been reset. */
    return dma_enabled() && dwc2_device_attached() &&
           !(d.core[R_GINTSTS / 4] & d.core[R_GINTMSK / 4] &
             (GINT_USBRST | GINT_ENUMDNE));
}

/* DIEPTSIZ0/DOEPTSIZ0 carry a 7-bit transfer size; the other endpoints 19. */
static uint32_t xfer_mask(unsigned ep) { return ep ? 0x7ffffu : 0x7fu; }

/* The packet size an endpoint was programmed with: DxEPCTL0 bits 1:0 encode
 * 64/32/16/8 on the control endpoint, bits 10:0 hold it on the others. */
static uint32_t ep_mps(unsigned ep, int in)
{
    uint32_t ctl = in ? d.iep[ep][EPI_CTL] : d.oep[ep][EPI_CTL];

    if (!ep)
        return 64u >> (ctl & 3u);
    return (ctl & 0x7ffu) ? (ctl & 0x7ffu) : 64u;
}

unsigned dwc2_bridge_ep0_mps(void) { return ep_mps(0, 1); }

/* -1 when the guest's driver runs the core without internal DMA: its data is
 * then in the FIFO windows, which only the model's own host path serves. */
int dwc2_bridge_in_take(unsigned ep, uint8_t **out)
{
    uint32_t n;

    *out = NULL;
    if (ep >= DWC2_EP_MAX || !dma_enabled())
        return -1;
    n = d.iep[ep][EPI_TSIZ] & xfer_mask(ep);
    if (n) {
        *out = malloc(n);
        if (!*out)
            return -1;
        dma_op(d.iep[ep][EPI_DMA], *out, n, 0);
    }
    return (int)n;
}

void dwc2_bridge_in_done(unsigned ep)
{
    if (ep >= DWC2_EP_MAX)
        return;
    /* XferSize and PktCnt (bits 28:19) both reach zero: the transfer is spent. */
    d.iep[ep][EPI_TSIZ] &= ~(xfer_mask(ep) | (0x3ffu << 19));
    d.iep[ep][EPI_INT] |= EPINT_XFERCOMP;
    d.iep[ep][EPI_CTL] &= ~EPCTL_EPENA;
    d.tx_len[ep] = 0;
    set_int(GINT_IEPINT);
    irq_sync();
}

uint32_t dwc2_bridge_out_room(unsigned ep)
{
    if (ep >= DWC2_EP_MAX || !(d.oep[ep][EPI_CTL] & EPCTL_EPENA))
        return 0;
    return d.oep[ep][EPI_TSIZ] & xfer_mask(ep);
}

uint32_t dwc2_bridge_out_put(unsigned ep, const uint8_t *data, uint32_t len,
                             int last, int *done)
{
    uint32_t tsiz, room, n, pkts, mps, used;

    *done = 0;
    if (ep >= DWC2_EP_MAX || !dma_enabled() ||
        !(d.oep[ep][EPI_CTL] & EPCTL_EPENA))
        return 0;
    tsiz = d.oep[ep][EPI_TSIZ];
    room = tsiz & xfer_mask(ep);
    if (!room)
        tr_set0[ep]++;
    n = len < room ? len : room;
    if (n && !d.oep[ep][EPI_DMA])
        return 0;
    /* After what earlier parts of the same transfer already wrote: the core's
     * DMA moves on through the buffer as packets land. */
    if (n)
        dma_op(d.oep[ep][EPI_DMA] + d.out_off[ep], (uint8_t *)data, n, 1);
    d.out_off[ep] += n;
    room -= n;
    /* The packet count falls by the packets those bytes took (a zero-length
     * packet is one), exactly as the size falls by the bytes. */
    mps = ep_mps(ep, 0);
    used = n ? (n + mps - 1) / mps : 1u;
    pkts = (tsiz >> 19) & 0x3ffu;
    pkts = pkts > used ? pkts - used : 0;
    /* A transfer ends when its buffer is full or the computer's transfer ended
     * short; a driver that reads the size left then knows what arrived. */
    if (!room || (last && n == len)) {
        *done = 1;
        if (!room)
            pkts = 0;
        tr_set[ep]++;
        d.oep[ep][EPI_INT] |= EPINT_XFERCOMP;
        set_int(GINT_OEPINT);
    }
    d.oep[ep][EPI_TSIZ] = (tsiz & ~(xfer_mask(ep) | (0x3ffu << 19))) | (pkts << 19) | room;
    irq_sync();
    return n;
}
