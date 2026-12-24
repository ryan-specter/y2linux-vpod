/*
 * Regression test for the ARC bulk-IN path:
 * one prime with a data TD followed by a CSW TD must queue two independent
 * segments and dispatch one usb_bridge_ep_write() per segment in order:
 * data (192 or 512) completes via arc_ep_done(), clearing its TD ACTIVE bit
 * and raising ENDPTCOMPLETE, before the CSW (13) is dispatched.
 *
 * Also verifies re-priming while the first segment is in flight does not
 * duplicate or concatenate in-flight TDs.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dev.h"
#include "usb_bridge.h"

/* Guest RAM used by the controller model's QH/TD walk. */
static uint8_t guest_ram[0x20000];

static uint32_t mem_off(uint32_t addr) {
    return addr >= 0x10000000u ? addr - 0x10000000u : sizeof guest_ram;
}

uint32_t mach_mem_read(uint32_t addr, int size, uint32_t *val) {
    uint32_t off = mem_off(addr), v = 0;
    for (int i = 0; i < size; i++)
        if (off + (uint32_t)i < sizeof guest_ram)
            v |= (uint32_t)guest_ram[off + (uint32_t)i] << (8 * i);
    if (val) *val = v;
    return 0;
}

void mach_mem_write(uint32_t addr, int size, uint32_t val) {
    uint32_t off = mem_off(addr);
    for (int i = 0; i < size; i++)
        if (off + (uint32_t)i < sizeof guest_ram)
            guest_ram[off + (uint32_t)i] = (uint8_t)(val >> (8 * i));
}

static int usb_irq;                         /* the model's IRQ 20 level */
void intc_set_irq(int irq, int level) { if (irq == 20) usb_irq = level; }
void gpio_set_input(unsigned port, unsigned bit, int level) { (void)port; (void)bit; (void)level; }

static uint32_t rd32(uint32_t addr) {
    uint32_t v = 0;
    mach_mem_read(addr, 4, &v);
    return v;
}

static void wr32(uint32_t addr, uint32_t v) { mach_mem_write(addr, 4, v); }

/* History of sequential bridge IN writes captured by the test. */
static struct {
    int count;
    int overflow;
    struct {
        int ep;
        uint32_t len;
        int nchunks;
        uint8_t first, last;
    } calls[128];
} got;

void usb_bridge_ep_write(int ep, uint8_t *data, uint32_t len,
                         const uint32_t *chunks, int nchunks) {
    (void)chunks;
    if (got.count < 128) {
        int i = got.count++;
        got.calls[i].ep = ep;
        got.calls[i].len = len;
        got.calls[i].nchunks = nchunks;
        got.calls[i].first = len ? data[0] : 0;
        got.calls[i].last = len ? data[len - 1] : 0;
    } else {
        got.overflow++;
    }
    free(data);
}

static int reads;
void usb_bridge_ep_read(int ep, uint32_t max) { (void)ep; (void)max; reads++; }
void usb_bridge_ep_stall(int ep, int in, int stalled) { (void)ep; (void)in; (void)stalled; }
void usb_bridge_flush(uint32_t pipes) { (void)pipes; }
void usb_bridge_guest_run(int run) { (void)run; }
void usb_bridge_ctrl_in(const uint8_t *data, uint32_t len) { (void)data; (void)len; }
void usb_bridge_ctrl_ack(void) {}
void usb_bridge_ctrl_stall(void) {}
void usb_bridge_ctrl_in_tok(unsigned token, const uint8_t *data, uint32_t len) { (void)token; usb_bridge_ctrl_in(data, len); }
void usb_bridge_ctrl_ack_tok(unsigned token) { (void)token; usb_bridge_ctrl_ack(); }
void usb_bridge_ctrl_stall_tok(unsigned token) { (void)token; usb_bridge_ctrl_stall(); }
int usb_bridge_vbus(void) { return 1; }
void usb_bridge_log(const char *fmt, ...) { (void)fmt; }

static void set_td(uint32_t td, uint32_t next, uint32_t want) {
    wr32(td, next);
    wr32(td + 4, 0x80u | (want << 16));   /* active, no IOC, want bytes */
}

/* A chain of full 64-byte guest TDs, optionally followed by a short CSW TD.
 * The retail firmware fills a high-speed host packet from eight 64-byte TDs;
 * the model must hand the bridge one 512-byte segment, not eight 64-byte
 * segments that each look like a short packet to the host. */
static void run_packets(int n, int csw) {
    memset(&got, 0, sizeof got);
    arc_reset_state();
    arc_connect(1);
    uint32_t val = 0x10001000u;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1);  /* R_EPLISTADDR */

    uint32_t qh = 0x10001000u + 5u * 64u;   /* pipe 5: guest EP2 IN */
    uint32_t first_td = 0x10002000u;
    for (int i = 0; i < n; i++) {
        uint32_t td = first_td + (uint32_t)i * 0x20u;
        uint32_t page = 0x10003000u + (uint32_t)i * 0x100u;
        for (int k = 0; k < 64; k++)
            guest_ram[mem_off(page) + (uint32_t)k] = (uint8_t)(0x40 + i);
        wr32(td + 8, page);                 /* page 0 */
        set_td(td, i + 1 < n ? td + 0x20u : (csw ? 0x10002400u : 1u), 64);
    }
    if (csw) {
        uint32_t td = 0x10002400u;
        for (int k = 0; k < 13; k++)
            guest_ram[mem_off(0x10004000u) + (uint32_t)k] = 0x55;
        wr32(td + 8, 0x10004000u);
        set_td(td, 1u, 13);
    }
    wr32(qh + 8, first_td);

    val = 1u << 18;                         /* ENDPTPRIME: IN pipe for EP2 */
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);

    assert(got.count == 1);
    assert(got.calls[0].ep == 2);
    assert(got.calls[0].len == (uint32_t)n * 64u);
    assert(got.calls[0].first == 0x40);
    assert(got.calls[0].last == (uint8_t)(0x40 + n - 1));

    arc_ep_done(2, 1, NULL, (uint32_t)n * 64u);
    if (csw) {
        assert(got.count == 2);
        assert(got.calls[1].len == 13);
        assert(got.calls[1].first == 0x55);
        arc_ep_done(2, 1, NULL, 13);
    } else {
        assert(got.count == 1);
    }
}

/* A large Mac READ is many 64-byte guest TDs.  The model must dispatch every
 * 512-byte segment of the data phase, not stop after the old 64-TD (4 KiB)
 * walk; stopping there produced a status-1 CSW with a full-transfer residue
 * and left the Mac's HFS mount waiting. */
static void run_large_in(void) {
    memset(&got, 0, sizeof got);
    arc_reset_state();
    arc_connect(1);
    uint32_t val = 0x10001000u;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1);

    uint32_t qh = 0x10001000u + 5u * 64u;   /* pipe 5: guest EP2 IN */
    uint32_t first_td = 0x10002000u;
    const int n = 512;                      /* 32 KiB, one Mac READ(10) */
    for (int i = 0; i < n; i++) {
        uint32_t td = first_td + (uint32_t)i * 0x20u;
        uint32_t page = 0x10008000u + (uint32_t)i * 0x40u;
        for (int k = 0; k < 64; k++)
            guest_ram[mem_off(page) + (uint32_t)k] = (uint8_t)(0x40 + i);
        wr32(td + 8, page);
        set_td(td, i + 1 < n ? td + 0x20u : 1u, 64);
    }
    wr32(qh + 8, first_td);

    val = 1u << 18;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert(got.count == 1);
    assert(got.calls[0].len == 512);
    assert(got.calls[0].first == 0x40);
    assert(got.calls[0].last == 0x47);

    for (int i = 1; i < n / 8; i++) {
        arc_ep_done(2, 1, NULL, 512);
        assert(got.count == i + 1);
        assert(got.calls[i].len == 512);
        assert(got.calls[i].first == (uint8_t)(0x40 + i * 8));
        assert(got.calls[i].last == (uint8_t)(0x40 + i * 8 + 7));
    }
    arc_ep_done(2, 1, NULL, 512);
    assert(got.count == n / 8);
    assert(!got.overflow);
}

static void run_chain(uint32_t first_want, uint32_t second_want) {
    memset(&got, 0, sizeof got);
    arc_reset_state();
    arc_connect(1);
    uint32_t val = 0x10001000u;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1);  /* R_EPLISTADDR */

    uint32_t qh = 0x10001000u + 5u * 64u;   /* pipe 5: guest EP2 IN */
    uint32_t td0 = 0x10002000u, td1 = 0x10002020u;
    wr32(qh + 8, td0);
    set_td(td0, second_want ? td1 : 1u, first_want);
    if (second_want) set_td(td1, 1u, second_want);

    val = 1u << 18;                         /* ENDPTPRIME: IN pipe for EP2 */
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);

    /* Only the first segment is dispatched while waiting for completion. */
    assert(got.count == 1);
    assert(got.calls[0].ep == 2);
    assert(got.calls[0].len == first_want);
    assert(got.calls[0].nchunks == 0);

    /* Re-priming before completion must not duplicate or concatenate TD0. */
    val = 1u << 18;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert(got.count == 1);

    /* Completing TD0 clears its ACTIVE bit and dispatches TD1 if present. */
    arc_ep_done(2, 1, NULL, first_want);
    assert((rd32(td0 + 4) & 0x80u) == 0);

    if (second_want) {
        assert(got.count == 2);
        assert(got.calls[1].ep == 2);
        assert(got.calls[1].len == second_want);
        assert(got.calls[1].nchunks == 0);

        arc_ep_done(2, 1, NULL, second_want);
        assert((rd32(td1 + 4) & 0x80u) == 0);
        assert(got.count == 2);
    } else {
        assert(got.count == 1);
    }
}

/* A host bulk-OUT packet can arrive before the guest has armed a TD for it
 * (the bridge reads the host's data as soon as it is offered).  A real
 * controller NAKs the host until the guest primes; the model must hold the
 * bytes and hand them to the next prime.  Dropping them made the guest
 * answer a later CBW with the previous command's CSW. */
static void run_out_before_prime(void) {
    memset(&got, 0, sizeof got);
    reads = 0;
    arc_reset_state();
    arc_connect(1);
    uint32_t val = 0x10001000u;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1);  /* R_EPLISTADDR */

    uint32_t qh = 0x10001000u + 4u * 64u;   /* pipe 4: guest EP2 OUT */
    uint32_t td = 0x10005000u;
    uint32_t page = 0x10006000u;
    wr32(td + 8, page);
    wr32(td + 4, 1u);                       /* inactive: the guest has not primed */
    wr32(qh + 8, td);

    uint8_t cbw[31];
    for (int i = 0; i < 31; i++) cbw[i] = (uint8_t)(0xa0 + i);

    /* The command block arrives with no TD armed: it is queued, and nothing
     * behind it is completed. */
    arc_ep_done(2, 0, cbw, 31);
    assert((rd32(td + 4) & 0x80u) == 0);

    /* Priming the empty endpoint must not arm a host read. */
    val = 1u << 2;                          /* pipe 4 ENDPTPRIME */
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert(reads == 0);
    assert((rd32(td + 4) & 0x80u) == 0);

    /* Arming a TD delivers the queued block, in order, exactly once. */
    set_td(td, 1u, 31);
    val = 1u << 2;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert((rd32(td + 4) & 0x80u) == 0);
    for (int i = 0; i < 31; i++) assert(guest_ram[mem_off(page) + (uint32_t)i] == cbw[i]);
    assert(reads == 0);

    /* A reset drops anything still queued: it must not surface later. */
    arc_ep_done(2, 0, cbw, 31);
    arc_reset_state();
    arc_connect(1);
    val = 0x10001000u;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1);
    qh = 0x10001000u + 4u * 64u;
    wr32(qh + 8, td);
    set_td(td, 1u, 31);
    memset(guest_ram + mem_off(page), 0, 31);
    val = 1u << 2;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    for (int i = 0; i < 31; i++) assert(guest_ram[mem_off(page) + (uint32_t)i] == 0);
    assert(reads == 1);                     /* no queued data: wait for the host */
}

/* A bus reset must discard bytes queued for an endpoint that was never
 * primed; otherwise the next session can receive yesterday's CBW. */
static void run_out_reset(void) {
    memset(&got, 0, sizeof got);
    reads = 0;
    arc_reset_state();
    arc_connect(1);
    uint32_t val = 0x10001000u;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1);

    uint32_t qh = 0x10001000u + 4u * 64u;   /* pipe 4: guest EP2 OUT */
    uint32_t td = 0x10005000u;
    uint32_t page = 0x10006000u;
    wr32(td + 8, page);
    wr32(td + 4, 1u);                       /* inactive */
    wr32(qh + 8, td);

    uint8_t cbw[31];
    for (int i = 0; i < 31; i++) cbw[i] = (uint8_t)(0xc0 + i);
    arc_ep_done(2, 0, cbw, 31);              /* queued, no TD armed */

    arc_reset();                             /* bus reset */
    arc_connect(1);
    wr32(td + 8, page);
    set_td(td, 1u, 31);
    wr32(qh + 8, td);
    val = 1u << 2;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);

    /* The old CBW must be gone: the TD stays armed for a fresh host read. */
    assert(reads == 1);
    assert((rd32(td + 4) & 0x80u) == 0x80u);
    for (int i = 0; i < 31; i++) assert(guest_ram[mem_off(page) + (uint32_t)i] == 0);
}

/* A host write can complete more bytes than the guest's first data TD
 * covers.  The model must give the guest the bytes it armed, keep the rest
 * queued, and hand them to the next primers; dropping the excess is the
 * residue-512 hang a Mac's HFS mount hit. */
static void run_out_live_excess(void) {
    memset(&got, 0, sizeof got);
    reads = 0;
    arc_reset_state();
    arc_connect(1);
    uint32_t val = 0x10001000u;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1);

    uint32_t qh = 0x10001000u + 4u * 64u;   /* pipe 4: guest EP2 OUT */
    uint32_t td = 0x10007000u;
    uint32_t page = 0x10008000u;
    wr32(td + 8, page);
    set_td(td, 1u, 512);
    wr32(qh + 8, td);
    val = 1u << 2;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert(reads == 1);

    uint8_t data[4096];
    for (int i = 0; i < 4096; i++) data[i] = (uint8_t)i;
    arc_ep_done(2, 0, data, sizeof data);
    assert((rd32(td + 4) & 0x80u) == 0);
    assert(guest_ram[mem_off(page)] == 0);
    assert(guest_ram[mem_off(page) + 511] == 255);

    /* Seven more 512-byte TDs drain the queued bytes, one per prime. */
    for (int n = 1; n < 8; n++) {
        set_td(td, 1u, 512);
        wr32(qh + 8, td);
        memset(guest_ram + mem_off(page), 0, 512);
        val = 1u << 2;
        assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
        assert((rd32(td + 4) & 0x80u) == 0);
        assert(guest_ram[mem_off(page)] == (uint8_t)(n * 512));
        assert(guest_ram[mem_off(page) + 511] == (uint8_t)(n * 512 + 511));
    }
    assert(reads == 1);                     /* queued bytes armed no host read */

    /* Once the queue is empty, the next prime waits for the host again. */
    set_td(td, 1u, 512);
    wr32(qh + 8, td);
    val = 1u << 2;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert(reads == 2);
    assert((rd32(td + 4) & 0x80u) == 0x80u);
}

/* A 31-byte command block can arrive while the guest has a 512-byte data
 * TD armed.  It is the current CBW, not a stale phase: the controller must
 * deliver it as a short packet, keep the following data queued, and deliver
 * that data after the guest re-arms.  Dropping the CBW lost the LBA and left
 * the host's write waiting for a CSW. */
static void run_out_cbw_then_data(void) {
    memset(&got, 0, sizeof got);
    reads = 0;
    arc_reset_state();
    arc_connect(1);
    uint32_t val = 0x10001000u;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1);  /* R_EPLISTADDR */

    uint32_t qh = 0x10001000u + 4u * 64u;   /* pipe 4: guest EP2 OUT */
    uint32_t td = 0x10005000u;
    uint32_t page = 0x10006000u;
    wr32(td + 8, page);
    wr32(td + 4, 1u);                       /* inactive until the guest primes */
    wr32(qh + 8, td);

    uint8_t cbw[31];
    uint8_t data[512];
    for (int i = 0; i < 31; i++) cbw[i] = (uint8_t)(0xa0 + i);
    for (int i = 0; i < 512; i++) data[i] = (uint8_t)i;

    arc_ep_done(2, 0, cbw, 31);
    arc_ep_done(2, 0, data, 512);

    /* The CBW is a short packet in the 512-byte TD; the data stays queued. */
    set_td(td, 1u, 512);
    val = 1u << 2;                          /* pipe 4 ENDPTPRIME */
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert((rd32(td + 4) & 0x80u) == 0);
    assert(guest_ram[mem_off(page)] == 0xa0);
    assert(guest_ram[mem_off(page) + 30] == 0xbe);
    assert(reads == 0);

    /* Re-arming the TD drains the queued data phase; no host read is armed. */
    set_td(td, 1u, 512);
    val = 1u << 2;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert((rd32(td + 4) & 0x80u) == 0);
    assert(guest_ram[mem_off(page)] == 0);
    assert(guest_ram[mem_off(page) + 511] == 255);
    assert(reads == 0);

    /* With both phases drained, the next prime waits for the host again. */
    set_td(td, 1u, 512);
    val = 1u << 2;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert(reads == 1);
    assert((rd32(td + 4) & 0x80u) == 0x80u);
}

/* The live Mac path arms a 16 KiB TD while the queued CBW is only 31 bytes.
 * The short CBW must complete that TD; the following 16 KiB data phase must
 * remain queued and be delivered to the guest's next 16 KiB TD. */
static void run_out_cbw_16k(void) {
    memset(&got, 0, sizeof got);
    reads = 0;
    arc_reset_state();
    arc_connect(1);
    uint32_t val = 0x10001000u;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1);

    uint32_t qh = 0x10001000u + 4u * 64u;   /* pipe 4: guest EP2 OUT */
    uint32_t td = 0x10005000u;
    uint32_t page = 0x10006000u;
    wr32(td + 8, page);
    wr32(td + 12, page + 0x1000u);       /* a 16 KiB TD uses four pages */
    wr32(td + 16, page + 0x2000u);
    wr32(td + 20, page + 0x3000u);
    wr32(qh + 8, td);

    uint8_t cbw[31];
    uint8_t data[16384];
    for (int i = 0; i < 31; i++) cbw[i] = (uint8_t)(0xa0 + i);
    for (int i = 0; i < 16384; i++) data[i] = (uint8_t)(i * 7);

    arc_ep_done(2, 0, cbw, 31);
    arc_ep_done(2, 0, data, sizeof data);

    set_td(td, 1u, 16384);
    val = 1u << 2;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert((rd32(td + 4) & 0x80u) == 0);
    assert(guest_ram[mem_off(page)] == 0xa0);
    assert(guest_ram[mem_off(page) + 30] == 0xbe);
    assert(reads == 0);

    set_td(td, 1u, 16384);
    val = 1u << 2;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert((rd32(td + 4) & 0x80u) == 0);
    assert(guest_ram[mem_off(page)] == (uint8_t)0);
    assert(guest_ram[mem_off(page) + 16383] == (uint8_t)(16383 * 7));
    assert(reads == 0);
}

/* Cable out while a transfer is armed. The model must drop the port, clear
 * ENDPTCOMPLETE/USBSTS.INT/SETUPSTAT/EPSTATUS, discard the queued OUT block,
 * and leave only the B-session-end status. Otherwise the retail firmware's
 * USB task spins on the level-triggered USB IRQ with interrupts masked and
 * the screen stays on "Do not disconnect". */
static void run_disconnect_clears(void) {
    memset(&got, 0, sizeof got);
    reads = 0;
    arc_reset_state();
    arc_connect(1);
    uint32_t val = 0x10001000u;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1);  /* R_EPLISTADDR */

    /* One active bulk-IN TD, one host read armed. */
    uint32_t qh = 0x10001000u + 5u * 64u;   /* pipe 5: guest EP2 IN */
    uint32_t td = 0x10009000u;
    uint32_t page = 0x1000a000u;
    wr32(td + 8, page);
    set_td(td, 1u, 64);
    wr32(qh + 8, td);
    val = 1u << 18;                         /* pipe 5 ENDPTPRIME (IN pipes use bit 16 + ep) */
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert(got.count == 1);

    /* Complete it from the bridge: this is what raises USBSTS.INT and the
     * endpoint's COMPLETE bit. */
    arc_ep_done(2, 1, NULL, 64);
    uint32_t sts = 0, complete = 0, epstat = 0;
    assert(arc_access(0xc5000144u, 0, &sts, 4) == 1);
    assert(arc_access(0xc50001bcu, 0, &complete, 4) == 1);
    assert(arc_access(0xc50001b8u, 0, &epstat, 4) == 1);
    assert(sts & 0x1c7u);
    assert(complete);
    assert(epstat == 0);                      /* the completed IN pipe is no longer waiting */

    /* Arm EP2 OUT with nothing queued: its ENDPTPRIME bit stays set while the
     * bridge waits for the computer. */
    qh = 0x10001000u + 4u * 64u;              /* pipe 4: guest EP2 OUT */
    td = 0x1000b000u;
    page = 0x1000c000u;
    wr32(td + 8, page);
    set_td(td, 1u, 31);
    wr32(qh + 8, td);
    val = 1u << 2;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert(arc_access(0xc50001b8u, 0, &epstat, 4) == 1 && (epstat & (1u << 2)));

    /* A command block on the other OUT pipe with no TD armed is queued. */
    uint8_t cbw[31];
    for (int i = 0; i < 31; i++) cbw[i] = (uint8_t)(0xd0 + i);
    uint32_t qh1 = 0x10001000u + 2u * 64u;    /* pipe 2: guest EP1 OUT */
    uint32_t td1 = 0x1000d000u;
    uint32_t page1 = 0x1000e000u;
    wr32(td1 + 8, page1);
    wr32(td1 + 4, 1u);                        /* inactive: no TD armed */
    wr32(qh1 + 8, td1);
    arc_ep_done(1, 0, cbw, 31);

    arc_disconnect();
    assert(!arc_connected());
    assert(arc_access(0xc5000144u, 0, &sts, 4) == 1 && (sts & 0x1c7u) == 0);
    assert(arc_access(0xc50001bcu, 0, &complete, 4) == 1 && complete == 0);
    assert(arc_access(0xc50001b8u, 0, &epstat, 4) == 1 && epstat == 0);
    assert((rd32(td + 4) & 0x80u) == 0);    /* the armed OUT TD was cancelled */
    uint32_t setup = 1, port = 1, otg = 0;
    assert(arc_access(0xc50001acu, 0, &setup, 4) == 1 && setup == 0);
    assert(arc_access(0xc5000184u, 0, &port, 4) == 1 && (port & 1u) == 0);
    assert(arc_access(0xc50001a4u, 0, &otg, 4) == 1);
    assert(otg & (1u << 12));                 /* B-session end remains */
    assert(!(otg & (1u << 11)));              /* B-session valid is gone */

    /* Reconnect: the old EP1 command block must not surface in the new
     * session. The TD is armed and waits for a fresh host read. */
    arc_connect(1);
    reads = 0;
    memset(guest_ram + mem_off(page1), 0, 31);
    set_td(td1, 1u, 31);
    wr32(qh1 + 8, td1);
    val = 1u << 1;                            /* pipe 2: guest EP1 OUT */
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert(reads == 1);                       /* waits for a fresh host read */
    assert((rd32(td1 + 4) & 0x80u) == 0x80u);
    for (int i = 0; i < 31; i++) assert(guest_ram[mem_off(page1) + (uint32_t)i] == 0);
}

/* The retail firmware acknowledges B-session end by reading OTGSC and
 * writing the same value back (write-1-to-clear). The status must clear and
 * IRQ 20 must drop; a model that kept the bit asserted left the firmware in
 * its interrupt handler forever after an unplug. */
static void run_otg_ack(void) {
    uint32_t otg = 1u << 28;                 /* BSEIE: B-session end interrupt on */
    arc_connect(1);
    assert(arc_access(0xc50001a4u, 1, &otg, 4) == 1);
    arc_disconnect();
    assert(usb_irq == 1);
    assert(arc_access(0xc50001a4u, 0, &otg, 4) == 1 && (otg & (1u << 20)));
    assert(arc_access(0xc50001a4u, 1, &otg, 4) == 1);   /* write it back: acknowledge */
    assert(arc_access(0xc50001a4u, 0, &otg, 4) == 1);
    assert(!(otg & (1u << 20)));             /* the status cleared */
    assert(otg & (1u << 28));                /* the enable is kept */
    assert(usb_irq == 0);                    /* and the line dropped */
}

/* After a bus reset the guest finishes the command the reset interrupted and
 * queues its CSW.  The computer has started a new session; that CSW must not
 * reach it (it would answer the next TEST UNIT READY with the old tag), but
 * the guest's TD must still complete.  After SET_CONFIGURATION, IN data flows
 * again. */
static void run_csw_after_reset(void) {
    memset(&got, 0, sizeof got);
    arc_reset_state();
    arc_connect(1);
    uint32_t val = 0x10001000u;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1);  /* R_EPLISTADDR */
    uint32_t qh = 0x10001000u + 5u * 64u, td = 0x10002400u;
    arc_reset();                                         /* bus reset */

    wr32(td + 8, 0x10004000u);
    set_td(td, 1u, 13);
    wr32(qh + 8, td);
    val = 1u << 18;                                      /* ENDPTPRIME EP2 IN */
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert(got.count == 0);                              /* not sent */
    assert(!(rd32(td + 4) & 0x80u));                     /* TD completed */

    const uint8_t set_config[8] = { 0x00, 0x09, 1, 0, 0, 0, 0, 0 };
    arc_setup(set_config, NULL, 0, 0, 0);
    set_td(td, 1u, 13);
    wr32(qh + 8, td);
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1);
    assert(got.count == 1 && got.calls[0].len == 13);    /* new session: sent */
    arc_ep_done(2, 1, NULL, 13);
}

int main(void) {
    run_chain(192, 13);   /* MODE_SENSE data + CSW */
    run_chain(512, 13);   /* READ data + CSW */
    run_chain(1024, 0);   /* single 1024-byte data TD */
    run_packets(8, 0);    /* eight full TDs make one host packet */
    run_packets(8, 1);    /* ... and the CSW remains its own segment */
    run_packets(4, 1);    /* a short data phase stays one segment */
    run_large_in();       /* a Mac READ spans more than 64 guest TDs */
    run_out_before_prime(); /* a CBW that beats the guest's TD is kept */
    run_out_reset();        /* a reset drops bytes queued for an unarmed TD */
    run_out_live_excess(); /* a large write against one small TD */
    run_out_cbw_then_data(); /* short CBW in a data TD, then the data */
    run_out_cbw_16k();      /* the live 31-byte CBW against a 16 KiB TD */
    run_disconnect_clears();/* cable out drops armed transfers and IRQ status */
    run_otg_ack();          /* the firmware's OTGSC acknowledge clears B-session end */
    run_csw_after_reset();  /* a CSW queued after a bus reset never reaches the new session */
    puts("test-usb-in-chunks: ok");
    return 0;
}
