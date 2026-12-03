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

void intc_set_irq(int irq, int level) { (void)irq; (void)level; }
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
    struct {
        int ep;
        uint32_t len;
        int nchunks;
    } calls[8];
} got;

void usb_bridge_ep_write(int ep, uint8_t *data, uint32_t len,
                         const uint32_t *chunks, int nchunks) {
    (void)chunks;
    if (got.count < 8) {
        int i = got.count++;
        got.calls[i].ep = ep;
        got.calls[i].len = len;
        got.calls[i].nchunks = nchunks;
    }
    free(data);
}

void usb_bridge_ep_read(int ep, uint32_t max) { (void)ep; (void)max; }
void usb_bridge_ep_stall(int ep, int in, int stalled) { (void)ep; (void)in; (void)stalled; }
void usb_bridge_flush(uint32_t pipes) { (void)pipes; }
void usb_bridge_guest_run(int run) { (void)run; }
void usb_bridge_ctrl_in(const uint8_t *data, uint32_t len) { (void)data; (void)len; }
void usb_bridge_ctrl_ack(void) {}
void usb_bridge_ctrl_stall(void) {}
int usb_bridge_vbus(void) { return 1; }
void usb_bridge_log(const char *fmt, ...) { (void)fmt; }

static void set_td(uint32_t td, uint32_t next, uint32_t want) {
    wr32(td, next);
    wr32(td + 4, 0x80u | (want << 16));   /* active, no IOC, want bytes */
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

int main(void) {
    run_chain(192, 13);   /* MODE_SENSE data + CSW */
    run_chain(512, 13);   /* READ data + CSW */
    run_chain(1024, 0);   /* single 1024-byte data TD */
    puts("test-usb-in-chunks: ok");
    return 0;
}
