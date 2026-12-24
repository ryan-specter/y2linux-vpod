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
/* usb_bridge.c calls this on WRITE BUFFER; this test has no S5L machine. */
int s5l8702_clock_from_write_buffer(const uint8_t payload[12])
{
    (void)payload;
    return 0;
}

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
    int n = usb_bridge_remap_config(cfg, sizeof(cfg), udc, 4, maps, 8, 0);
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

/* The iPod's USB enumeration has two configurations: 1 is the disk alone, 2 is
 * the "iPod USB interface" a sync host selects to get audio and the HID pipe
 * that carries the accessory protocol. Configuration 2 is where a constrained
 * controller can silently produce something a host refuses, because the audio
 * streaming endpoint (0x81) lives in alternate setting 1 and is never
 * remapped: an alt 0 endpoint must not be given that number, or the host reads
 * a configuration with two endpoints at one address. */
static void test_ipod_second_configuration(void)
{
    /* The player's own controller table: ep1in/ep1out, ep2in, ep3in/ep3out,
     * ep4in and ep5in, all bulk and interrupt capable at 512 bytes. */
    struct usb_bridge_ep_cap udc[6] = {
        { .addr = 1, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 512 },
        { .addr = 1, .type_bulk = 1, .type_int = 1, .dir_out = 1, .maxpacket = 512 },
        { .addr = 2, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 512 },
        { .addr = 3, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 512 },
        { .addr = 4, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 512 },
        { .addr = 5, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 512 },
    };
    /* Configuration 2 as a retail iPod declares it: audio control, audio
     * streaming (alt 0 without endpoints, alt 1 with the isochronous pipe) and
     * the HID interface. Class-specific audio descriptors are not needed to
     * exercise the mapping and are left out. */
    uint8_t cfg[] = {
        9, 2, 0, 0, 3, 2, 4, 0xc0, 250,
        9, 4, 0, 0, 0, 0x01, 0x01, 0x00, 0,      /* audio control */
        9, 4, 1, 0, 0, 0x01, 0x02, 0x00, 0,      /* audio streaming, alt 0 */
        9, 4, 1, 1, 1, 0x01, 0x02, 0x00, 0,      /* audio streaming, alt 1 */
        7, 5, 0x81, 0x01, 0xc0, 0x00, 4,         /*   isochronous IN 192 B */
        9, 4, 2, 0, 1, 0x03, 0x00, 0x00, 0,      /* HID */
        7, 5, 0x82, 0x03, 0x40, 0x00, 1,         /*   interrupt IN 64 B */
    };
    cfg[2] = (uint8_t)(sizeof cfg & 0xff);
    cfg[3] = (uint8_t)(sizeof cfg >> 8);

    struct usb_bridge_ep_map maps[4];
    int n = usb_bridge_remap_config(cfg, sizeof cfg, udc, 6, maps, 4, 1);
    assert(n == 1);
    assert(cfg[4] == 3);                       /* three interfaces, as a real iPod */
    assert(cfg[38] == 0x81);                   /* the audio endpoint keeps its address */
    assert(maps[0].guest_addr == 0x82);
    assert(maps[0].host_addr == 0x82);         /* and the HID pipe does not reuse 0x81 */
    assert(maps[0].maxpacket == 64);
    assert(cfg[54] == 0x82);

    /* On a controller whose only IN endpoint is address 1, the HID pipe cannot
     * be served without taking the audio endpoint's number, so that interface
     * is dropped: a configuration with two endpoints at 0x81 is one a host may
     * refuse whole, and a valid configuration without HID is worth more than
     * that. */
    struct usb_bridge_ep_cap small[2] = {
        { .addr = 1, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 512 },
        { .addr = 1, .type_bulk = 1, .type_int = 1, .dir_out = 1, .maxpacket = 512 },
    };
    uint8_t cfg2[sizeof cfg];
    memcpy(cfg2, cfg, sizeof cfg);
    cfg2[2] = (uint8_t)(sizeof cfg2 & 0xff);
    cfg2[3] = (uint8_t)(sizeof cfg2 >> 8);
    n = usb_bridge_remap_config(cfg2, sizeof cfg2, small, 2, maps, 4, 1);
    assert(n == 0);
    assert(cfg2[4] == 2);                      /* audio control and audio streaming */
    assert(((int)cfg2[2] | ((int)cfg2[3] << 8)) == 43);
}

/* A controller with one bulk IN and one bulk OUT cannot serve a Mass Storage
 * interface plus a HID interrupt ENDPOINT IN. The HID interface is dropped
 * whole, so the host gets a disk it can mount instead of two interfaces whose
 * second endpoint never enables (the 2026-12-03 failure: "the host's kernel
 * gets the interfaces but no SCSI disk"). */
static void test_drop_unservable_interface(void)
{
    struct usb_bridge_ep_cap udc[2] = {
        { .addr = 1, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 512 },
        { .addr = 2, .type_bulk = 1, .type_int = 1, .dir_out = 1, .maxpacket = 512 },
    };
    uint8_t cfg[] = {
        9, 2, 39, 0, 2, 1, 0, 0x80, 250,   /* 2 interfaces */
        9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,/* Mass Storage */
        7, 5, 0x82, 0x02, 0x00, 0x02, 0,   /* Bulk IN 512 */
        7, 5, 0x01, 0x02, 0x00, 0x02, 0,   /* Bulk OUT 512 */
        9, 4, 1, 0, 1, 0x03, 0x00, 0x00, 0,/* HID */
        7, 5, 0x83, 0x03, 0x08, 0x00, 10,  /* Int IN 8 */
    };
    struct usb_bridge_ep_map maps[8];
    int n = usb_bridge_remap_config(cfg, sizeof(cfg), udc, 2, maps, 8, 0);

    assert(n == 2);
    assert(cfg[4] == 1);                       /* the HID interface is gone */
    assert(((int)cfg[2] | ((int)cfg[3] << 8)) == 9 + 9 + 7 + 7);
    assert(maps[0].iface == 0);
    assert(maps[1].iface == 0);
}

/* Nothing servable: the host gets a configuration with no interfaces, which
 * is a device it can identify and leave alone, rather than dead endpoints. */
static void test_drop_everything(void)
{
    struct usb_bridge_ep_cap udc[1] = {
        { .addr = 1, .type_bulk = 1, .dir_out = 1, .maxpacket = 512 },
    };
    uint8_t cfg[] = {
        9, 2, 25, 0, 1, 1, 0, 0x80, 250,
        9, 4, 0, 0, 1, 0x03, 0x00, 0x00, 0,
        7, 5, 0x81, 0x03, 0x08, 0x00, 10,  /* Int IN: the only slot is OUT */
    };
    struct usb_bridge_ep_map maps[8];
    int n = usb_bridge_remap_config(cfg, sizeof(cfg), udc, 1, maps, 8, 0);

    assert(n == 0);
    assert(cfg[4] == 0);
    assert(((int)cfg[2] | ((int)cfg[3] << 8)) == 9);
}

/* Rockbox's USB keypad mode presents one interface: a HID boot keyboard with
 * an 8-byte interrupt IN report every 10 ms. It has to survive the mapping
 * untouched — an interface dropped here is a keyboard the computer never sees,
 * which is what "USB Keypad Mode: Multimedia" with dead buttons looks like. */
static void test_keypad_hid_only(void)
{
    struct usb_bridge_ep_cap udc[3] = {
        { .addr = 1, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 512 },
        { .addr = 1, .type_bulk = 1, .type_int = 1, .dir_out = 1, .maxpacket = 512 },
        { .addr = 2, .type_bulk = 1, .type_int = 1, .dir_in = 1, .maxpacket = 64 },
    };
    uint8_t cfg[] = {
        9, 2, 25, 0, 1, 1, 0, 0x80, 50,
        9, 4, 0, 0, 1, 0x03, 0x01, 0x01, 0,  /* HID, boot subclass, keyboard */
        7, 5, 0x81, 0x03, 0x08, 0x00, 10,    /* Int IN, 8 bytes, 10 ms */
    };
    struct usb_bridge_ep_map maps[4];
    int n = usb_bridge_remap_config(cfg, sizeof(cfg), udc, 3, maps, 4, 0);

    assert(n == 1);
    assert(cfg[4] == 1);
    assert(((int)cfg[2] | ((int)cfg[3] << 8)) == 25);
    assert(maps[0].guest_addr == 0x81);
    assert(maps[0].host_addr == 0x81);      /* ep1 IN serves it as it is */
    assert((maps[0].attr & 0x03) == 0x03);  /* still interrupt */
    assert(maps[0].maxpacket == 8);
    assert(maps[0].interval == 10);
    assert(cfg[9 + 9 + 2] == 0x81);         /* the host reads the same address */
}

/* The guest writes a full-speed configuration (bulk 64). The Y2's musb port
 * runs at high speed, where 64-byte bulk packets are invalid; the bridge must
 * raise served bulk endpoints to 512 on a high-speed init while leaving the
 * guest's own full-speed view alone. */
static void test_high_speed_bulk(void)
{
    struct usb_bridge_ep_cap udc[2] = {
        { .addr = 1, .type_bulk = 1, .dir_in = 1, .maxpacket = 512 },
        { .addr = 1, .type_bulk = 1, .dir_out = 1, .maxpacket = 512 },
    };
    uint8_t cfg[] = {
        9, 2, 32, 0, 1, 1, 0, 0x80, 250,
        9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,
        7, 5, 0x81, 0x02, 0x00, 0x40, 0,   /* Bulk IN 64 */
        7, 5, 0x01, 0x02, 0x00, 0x40, 0,   /* Bulk OUT 64 */
    };
    struct usb_bridge_ep_map maps[4];
    int n = usb_bridge_remap_config(cfg, sizeof(cfg), udc, 2, maps, 4, 1);

    assert(n == 2);
    assert(((int)cfg[22] | ((int)cfg[23] << 8)) == 512);
    assert(((int)cfg[29] | ((int)cfg[30] << 8)) == 512);
    assert(maps[0].maxpacket == 512);
    assert(maps[1].maxpacket == 512);

    /* A full-speed port keeps the guest's descriptors as they are. */
    cfg[22] = 0x40; cfg[23] = 0;
    cfg[29] = 0x40; cfg[30] = 0;
    n = usb_bridge_remap_config(cfg, sizeof(cfg), udc, 2, maps, 4, 0);
    assert(n == 2);
    assert(maps[0].maxpacket == 64);
    assert(maps[1].maxpacket == 64);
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

/* The computer must see the guest's own functions and nothing else. The
 * bridge may drop an interface whose endpoints cannot be served and renumber
 * endpoints, but it never adds a function the guest did not declare, and a
 * surviving interface keeps the guest's own class, subclass and protocol —
 * which is what makes a retail firmware enumerate as an iPod, Rockbox as its
 * disk and keyboard, and any future firmware as whatever it presents. */
static int iface_triples(const uint8_t *cfg, unsigned len, uint8_t out[][3], int max)
{
    int n = 0;
    unsigned i = 0;

    while (i + 2 <= len && cfg[i] >= 2 && i + cfg[i] <= len) {
        if (cfg[i + 1] == 4 && i + 8 < len && n < max) {   /* INTERFACE */
            out[n][0] = cfg[i + 5];
            out[n][1] = cfg[i + 6];
            out[n][2] = cfg[i + 7];
            n++;
        }
        i += cfg[i];
    }
    return n;
}

static void test_never_adds_a_function(void)
{
    struct usb_bridge_ep_cap udc[2] = {
        { .addr = 1, .type_bulk = 1, .dir_in = 1, .maxpacket = 512 },
        { .addr = 2, .type_bulk = 1, .dir_out = 1, .maxpacket = 512 },
    };
    /* Three guest functions: a disk, a HID keyboard the endpoint slots cannot
     * serve, and a vendor interface with no endpoints. */
    uint8_t cfg[] = {
        9, 2, 62, 0, 3, 1, 0, 0x80, 250,
        9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,
        7, 5, 0x81, 0x02, 0x00, 0x02, 0,
        7, 5, 0x01, 0x02, 0x00, 0x02, 0,
        9, 4, 1, 0, 1, 0x03, 0x00, 0x00, 0,
        7, 5, 0x82, 0x03, 0x08, 0x00, 10,
        9, 4, 2, 0, 0, 0xff, 0x00, 0x00, 0,
    };
    uint8_t declared[8][3], host[8][3];
    struct usb_bridge_ep_map maps[8];
    int nd = iface_triples(cfg, sizeof(cfg), declared, 8);
    int n = usb_bridge_remap_config(cfg, sizeof(cfg), udc, 2, maps, 8, 0);
    unsigned total = (unsigned)cfg[2] | ((unsigned)cfg[3] << 8);
    int nh = iface_triples(cfg, total, host, 8);

    assert(nd == 3);
    assert(n == 2);                            /* the disk and the vendor interface */
    assert(cfg[4] == 2);                       /* never more than the guest's */
    assert(nh == 2);
    /* The disk survives byte for byte. */
    int disk = 0, hid = 0, vendor = 0;
    for (int i = 0; i < nh; i++) {
        if (host[i][0] == 0x08 && host[i][1] == 0x06 && host[i][2] == 0x50) disk++;
        if (host[i][0] == 0x03) hid++;
        if (host[i][0] == 0xff) vendor++;
    }
    assert(disk == 1);
    assert(vendor == 1);                       /* a function with no endpoints maps whole */
    assert(hid == 0);                          /* the unservable keyboard is dropped, not faked */
    /* Every function the computer sees was declared by the guest. */
    for (int i = 0; i < nh; i++) {
        int found = 0;
        for (int j = 0; j < nd; j++)
            if (host[i][0] == declared[j][0] && host[i][1] == declared[j][1] &&
                host[i][2] == declared[j][2]) found = 1;
        assert(found);
    }
}

/* The eject grace is a millisecond contract: a RUN clear shorter than two
 * seconds is a transient (a reset, a probe that gave the port back) and must
 * not stop the session. A comparison in the wrong unit once expired after one
 * poll, and the computer saw the disconnect. */
static void test_eject_grace(void)
{
    assert(!usb_bridge_eject_is_due(0, 123456));       /* no clear seen */
    assert(!usb_bridge_eject_is_due(10000, 11999));    /* 1 ms short */
    assert(usb_bridge_eject_is_due(10000, 12000));     /* exactly the grace */
    assert(usb_bridge_eject_is_due(10000, 12600));     /* the poll after */
}

int main(void)
{
    test_musb_remap();
    test_ipod_second_configuration();
    test_never_adds_a_function();
    test_eject_grace();
    test_drop_unservable_interface();
    test_drop_everything();
    test_keypad_hid_only();
    test_high_speed_bulk();
    test_arc_vbus_and_reset();
    test_arc_in_segmentation();
    printf("test-usb-remap: ok\n");
    return 0;
}
