/*
 * Host unit test for usb_bridge_remap_config() and dev_arc reset/OTGSC behavior.
 * Verifies:
 *   1. Guest Bulk IN 0x82 and Bulk OUT 0x01 + Int IN 0x83 remap cleanly onto
 *      a constrained UDC table (simulating musb-hdrc's ep1in/ep1out/ep2in)
 *      where 0x82 would otherwise fail EP_ENABLE(-1).
 *   2. Endpoint descriptor wMaxPacketSize is clamped to UDC limits and each
 *      assigned UDC slot is used at most once across active altsettings.
 *   3. arc_connect(1) + arc_reset_state() + R_USBCMD CMD_RESET preserves
 *      PORTSC_CCS and R_OTGSC BSV/AVV/ASV VBUS session bits.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dev.h"
#include "usb_bridge.h"

/* Fake guest RAM at 0x10000000..0x10004000 for dev_arc TD segmentation test. */
#define TEST_RAM_BASE 0x10000000u
#define TEST_RAM_SIZE 0x4000u
static uint8_t test_ram[TEST_RAM_SIZE];

/* Minimal machine/mach/gpio/bridge stubs so dev_arc.c links standalone. */
uint32_t mach_mem_read(uint32_t addr, int size, uint32_t *val)
{
    uint32_t v = 0;
    if (addr >= TEST_RAM_BASE && addr + (uint32_t)size <= TEST_RAM_BASE + TEST_RAM_SIZE) {
        uint32_t off = addr - TEST_RAM_BASE;
        for (int i = 0; i < size; i++) v |= (uint32_t)test_ram[off + (uint32_t)i] << (8 * i);
    }
    if (val) *val = v;
    return 0;
}
void mach_mem_write(uint32_t addr, int size, uint32_t val)
{
    if (addr >= TEST_RAM_BASE && addr + (uint32_t)size <= TEST_RAM_BASE + TEST_RAM_SIZE) {
        uint32_t off = addr - TEST_RAM_BASE;
        for (int i = 0; i < size; i++) test_ram[off + (uint32_t)i] = (uint8_t)(val >> (8 * i));
    }
}
void intc_set_irq(int irq, int level) { (void)irq; (void)level; }
void gpio_set_input(unsigned port, unsigned bit, int level) { (void)port; (void)bit; (void)level; }

static struct {
    int count;
    int ep[8];
    uint32_t len[8];
    uint8_t first_byte[8];
} g_in_writes;

void __wrap_usb_bridge_ep_write(int ep, uint8_t *data, uint32_t len,
                                const uint32_t *chunks, int nchunks)
{
    (void)chunks;
    (void)nchunks;
    if (g_in_writes.count < 8) {
        int idx = g_in_writes.count++;
        g_in_writes.ep[idx] = ep;
        g_in_writes.len[idx] = len;
        g_in_writes.first_byte[idx] = len ? data[0] : 0;
    }
    free(data);
}

static void test_musb_remap(void)
{
    /* Simulated musb-hdrc endpoint slots:
     * slot 0: ep1 fixed IN (max 512)
     * slot 1: ep1 fixed OUT (max 512)
     * slot 2: ep2 fixed IN (max 512)
     * slot 3: ep3 fixed IN (max 64)
     */
    struct usb_bridge_ep_cap udc[4] = {
        { .addr = 1, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 512 },
        { .addr = 1, .type_bulk = 1, .type_int = 1, .dir_out = 1, .maxpacket = 512 },
        { .addr = 2, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 512 },
        { .addr = 3, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 64 },
    };

    /* Configuration descriptor with 2 interfaces:
     * IF 0 (Mass Storage): Bulk OUT 0x02 (Guest EP2 -> unavailable on musb!), Bulk IN 0x81 (512)
     * IF 1 (HID/iAP): Int IN 0x84 (Guest EP4 -> must remap to ep3in 0x83 and clamp maxpkt 512->64)
     */
    uint8_t cfg[] = {
        /* Config (9) */
        9, 2, 39, 0, 2, 1, 0, 0x80, 250,
        /* Interface 0 (9) */
        9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,
        /* EP 0x02 Bulk OUT 512 */
        7, 5, 0x02, 0x02, 0x00, 0x02, 0,
        /* EP 0x81 Bulk IN 512 */
        7, 5, 0x81, 0x02, 0x00, 0x02, 0,
        /* Interface 1 (9) */
        9, 4, 1, 0, 1, 0x03, 0x00, 0x00, 0,
        /* EP 0x84 Int IN 512 (larger than slot 3's 64 limit) */
        7, 5, 0x84, 0x03, 0x00, 0x02, 4,
    };
    struct usb_bridge_ep_map maps[8];
    int n = usb_bridge_remap_config(cfg, sizeof(cfg), udc, 4, maps, 8);
    assert(n == 3);

    /* Bulk OUT 0x02 must remap to host 0x01 (the only OUT slot) and patch cfg[20]. */
    assert(maps[0].guest_addr == 0x02);
    assert(maps[0].host_addr == 0x01);
    assert(cfg[20] == 0x01);

    /* Bulk IN 0x81 stays 0x81 (exact match on slot 0) at cfg[27]. */
    assert(maps[1].guest_addr == 0x81);
    assert(maps[1].host_addr == 0x81);
    assert(cfg[27] == 0x81);

    /* Int IN 0x84 must take unused IN slot (0x82 max 512 or 0x83 max 64). */
    assert(maps[2].guest_addr == 0x84);
    assert(maps[2].host_addr == 0x82 || maps[2].host_addr == 0x83);
    assert(cfg[43] == maps[2].host_addr);
    uint16_t patched_mps = (uint16_t)cfg[45] | ((uint16_t)cfg[46] << 8);
    assert(patched_mps == maps[2].maxpacket);
    if (maps[2].host_addr == 0x83)
        assert(patched_mps == 64);
}

static void test_arc_vbus_and_reset(void)
{
    uint32_t val = 0;

    arc_connect(1);
    arc_reset_state();

    /* R_PORTSC1 (0x184) must keep PORTSC_CCS (bit 0) set after controller reset. */
    assert(arc_access(0xc5000184u, 0, &val, 4) == 1);
    assert((val & 1u) == 1u);

    /* R_OTGSC (0x1a4) must show ID=1 (bit 8) and BSV/AVV/ASV (bits 9..11), BSE=0 (bit 12). */
    assert(arc_access(0xc50001a4u, 0, &val, 4) == 1);
    assert((val & (1u << 8)) != 0);
    assert((val & (1u << 11)) != 0);
    assert((val & (1u << 12)) == 0);

    /* Guest writes CMD_RESET (bit 1) to R_USBCMD (0x140): must preserve connected state! */
    val = 0x2u;
    assert(arc_access(0xc5000140u, 1, &val, 4) == 1);
    assert(arc_access(0xc5000184u, 0, &val, 4) == 1);
    assert((val & 1u) == 1u);
    assert(arc_access(0xc50001a4u, 0, &val, 4) == 1);
    assert((val & (1u << 11)) != 0);

    /* Unplugging clears BSV and raises BSE. */
    arc_connect(0);
    assert(arc_access(0xc50001a4u, 0, &val, 4) == 1);
    assert((val & (1u << 11)) == 0);
    assert((val & (1u << 12)) != 0);
}

/* Verify chained Bulk-IN TDs (512B Data + 13B CSW) dispatch separately. */
static void test_arc_in_segmentation(void)
{
    memset(test_ram, 0, sizeof(test_ram));
    memset(&g_in_writes, 0, sizeof(g_in_writes));

    arc_connect(1);
    arc_reset_state();

    /* QH list base at 0x10000000; pipe 5 (EP2 IN) QH at +5*64 = +0x140. */
    uint32_t val = TEST_RAM_BASE;
    assert(arc_access(0xc5000158u, 1, &val, 4) == 1); /* R_EPLISTADDR */

    uint32_t td0 = TEST_RAM_BASE + 0x1000u; /* 512B data sector */
    uint32_t td1 = TEST_RAM_BASE + 0x1040u; /* 13B CSW */
    uint32_t buf0 = TEST_RAM_BASE + 0x2000u;
    uint32_t buf1 = TEST_RAM_BASE + 0x3000u;
    test_ram[0x2000] = 0x55;
    test_ram[0x3000] = 0xAA;

    /* Link QH[5].next = td0, td0.next = td1, td1.next = 1 (terminate) */
    mach_mem_write(TEST_RAM_BASE + 5u * 64u + 8u, 4, td0);
    mach_mem_write(td0 + 0u, 4, td1);
    mach_mem_write(td0 + 4u, 4, (512u << 16) | 0x80u); /* TOKEN_ACTIVE, no IOC */
    mach_mem_write(td0 + 8u, 4, buf0);

    mach_mem_write(td1 + 0u, 4, 1u);
    mach_mem_write(td1 + 4u, 4, (13u << 16) | 0x8000u | 0x80u); /* IOC + ACTIVE */
    mach_mem_write(td1 + 8u, 4, buf1);

    /* Prime EP2 IN (pipe 5 -> bit 16 + 2 = 18). */
    val = 1u << 18;
    assert(arc_access(0xc50001b0u, 1, &val, 4) == 1); /* R_PRIME */

    /* Only the 512B Data segment should be dispatched initially (not 525B!). */
    assert(g_in_writes.count == 1);
    assert(g_in_writes.ep[0] == 2);
    assert(g_in_writes.len[0] == 512);
    assert(g_in_writes.first_byte[0] == 0x55);

    /* Complete segment 0 -> TD0 becomes inactive, TD1 stays active & dispatches next. */
    arc_ep_done(2, 1, NULL, 512);
    uint32_t tok0 = 0, tok1 = 0;
    mach_mem_read(td0 + 4u, 4, &tok0);
    mach_mem_read(td1 + 4u, 4, &tok1);
    assert((tok0 & 0x80u) == 0);
    assert(g_in_writes.count == 2);
    assert(g_in_writes.ep[1] == 2);
    assert(g_in_writes.len[1] == 13);
    assert(g_in_writes.first_byte[1] == 0xAA);
    (void)tok1;

    arc_ep_done(2, 1, NULL, 13);
    mach_mem_read(td1 + 4u, 4, &tok1);
    assert((tok1 & 0x80u) == 0);
    assert(g_in_writes.count == 2);
}

int main(void)
{
    test_musb_remap();
    test_arc_vbus_and_reset();
    test_arc_in_segmentation();
    printf("test-usb-remap: ok\n");
    return 0;
}
