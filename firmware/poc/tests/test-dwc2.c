/* Host test that acts as a USB host against the Classic machine's DWC2 core.
 *
 * It builds the Reprise volume's geometry (4 KiB logical blocks, FAT32 partition
 * at LBA 23381), enumerates the device through the controller's registers and
 * packet FIFOs, and checks that the host ends up with a single-LUN mass-storage
 * device at the guest's own vendor/product id with its own strings, whose READ
 * CAPACITY matches the volume and whose READ(10) of the boot sector returns the
 * image's bytes. Identity is also cross-checked against the guest body itself
 * when that file is present.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "dev.h"
#include "dev_dwc2.h"
#include "frameout.h"
#include "machine.h"
#include "privtrap.h"
#include "s5l8702.h"
#include "usb_classic.h"

#define VOL_BYTES   (88917ull * 4096ull)
#define PART_LBA    23381u
#define BOOT_OFF    ((uint64_t)PART_LBA * 4096ull)

/* --- runner hooks s5l8702.c needs, stubbed for the host --- */
int g_frame_presented = 0;
int g_dev_replay = 0;
static uint64_t g_test_us = 1000000ull;
static int g_jit_flushes = 0;

static uint8_t *g_vol;

void jit_flush(void) { g_jit_flushes++; }
void jit_static_code(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; }
int pv_active(void) { return 0; }
int pv_patch_scan(uint32_t *image, size_t words) { (void)image; (void)words; return 0; }
/* This build links s5l8702.c without hle.c, and the loader now offers the
 * whole-function hooks to a Classic body. pv_active() is 0 here, so the call
 * is never reached; the stub exists so the link does not depend on that. */
int hle_patch(uint32_t *image, size_t words) { (void)image; (void)words; return 0; }
/* The loader applies body patches through machine.c; this host build has no
 * patch directory (test-patches.sh covers the patch code). */
void image_patches_apply_path(uint32_t *image, size_t bytes, const char *path)
{
    (void)image; (void)bytes; (void)path;
}
uint64_t cpu_guest_time_us(void) { return g_test_us; }
void cpu_clock_poll(void) {}
void mach_backlight(int level) { (void)level; }
void mach_volume(uint32_t l, uint32_t r) { (void)l; (void)r; }
void mach_click(void) {}
void mach_click_host(void) {}
void mach_click_tone(uint32_t hz, uint32_t dur_ms) { (void)hz; (void)dur_ms; }
void mach_request_poweroff(void) {}
void mach_request_reboot(void) {}
void mach_key_log_present(void) {}
/* The front-end report and the audio status line have no consumer here. */
void frameout_state(uint32_t kind, uint32_t value) { (void)kind; (void)value; }
void frameout_event(uint32_t kind, uint32_t value) { (void)kind; (void)value; }
void i2s_status(char *buf, int len) { if (len > 0) buf[0] = 0; }
void i2s_set_route(char route) { (void)route; }
void i2s_set_external(int on) { (void)on; }
void media_disk_read(uint64_t lba, uint32_t n, const uint8_t *buf) {
    (void)lba; (void)n; (void)buf;
}
int usb_bridge_vbus(void) { return 1; }
int usb_bridge_host_attached(void) { return 1; }
uint64_t mach_disk_sectors(void) { return VOL_BYTES / 512ull; }
void mach_disk_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    memset(buf, 0, n * 512u);
    if ((lba + n) * 512u <= VOL_BYTES)
        memcpy(buf, g_vol + lba * 512u, n * 512u);
}
int mach_disk_write(uint64_t lba, uint32_t n, const uint8_t *buf) {
    if ((lba + n) * 512u <= VOL_BYTES)
        memcpy(g_vol + lba * 512u, buf, n * 512u);
    return 0;
}
void i2s_out(const void *pcm, uint32_t len) { (void)pcm; (void)len; }
void frameout_send(const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride, uint32_t bpp) {
    (void)px; (void)w; (void)h; (void)stride; (void)bpp;
}
void frameout_poll(void) {}
uint32_t dev_access_pc(void) { return 0; }
/* The player's live cable switch (usb_bridge.c, not linked here): the cable
 * is in, which is what this test's host assumes. */
int usb_bridge_cable(void) { return 1; }
void vcpu_reset(struct vcpu *v, uint32_t cpsr) { (void)v; (void)cpsr; }
void rb_root_read(uint64_t lba, uint32_t n, uint8_t *buf) { (void)lba; (void)n; (void)buf; }
const uint8_t *rb_root_write(uint64_t lba, uint32_t n, const uint8_t *buf, uint8_t **copy) {
    (void)lba; (void)n;
    *copy = NULL;
    return buf;
}

/* --- the volume --- */
static uint8_t boot_sector[4096];

static void build_volume(void) {
    char path[] = "/tmp/vpod-dwc2-volume-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    assert(ftruncate(fd, (off_t)VOL_BYTES) == 0);
    g_vol = mmap(NULL, VOL_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    assert(g_vol != MAP_FAILED);
    unlink(path);
    close(fd);

    /* MBR: one FAT32 LBA partition starting at LBA 23381. */
    g_vol[446 + 4] = 0x0b;
    g_vol[446 + 8] = (uint8_t)PART_LBA;
    g_vol[446 + 9] = (uint8_t)(PART_LBA >> 8);
    g_vol[446 + 10] = (uint8_t)(PART_LBA >> 16);
    g_vol[446 + 11] = (uint8_t)(PART_LBA >> 24);
    g_vol[510] = 0x55;
    g_vol[511] = 0xaa;

    /* The volume's FAT32 boot sector, where the 4 KiB unit puts it. */
    memset(boot_sector, 0, sizeof boot_sector);
    boot_sector[0] = 0xeb;
    boot_sector[1] = 0x3c;
    boot_sector[2] = 0x90;
    memcpy(boot_sector + 3, "MSWIN4.1", 8);
    boot_sector[510] = 0x55;
    boot_sector[511] = 0xaa;
    memcpy(boot_sector + 0x40, "IPOD-CLASSIC-BOOT-SECTOR-23381", 30);
    memcpy(g_vol + BOOT_OFF, boot_sector, sizeof boot_sector);
}

/* --- the host's side --- */
static int get_descriptor(uint8_t type, uint8_t index, uint8_t *buf, uint32_t cap) {
    return dwc2_host_control(0x80, 6, (uint16_t)(type << 8 | index), 0, (uint16_t)cap,
                             NULL, 0, buf, cap);
}

static void expect_string(uint8_t index, const char *want) {
    uint8_t buf[256];
    int n = get_descriptor(3, index, buf, sizeof buf);
    unsigned len = (unsigned)strlen(want), i;
    assert(n == (int)(2 + 2 * len));
    assert(buf[1] == 3 && buf[0] == 2 + 2 * len);
    for (i = 0; i < len; i++)
        assert(buf[2 + 2 * i] == (uint8_t)want[i] && buf[3 + 2 * i] == 0);
}

static void send_cbw(uint32_t tag, int in, uint32_t len, const uint8_t cdb[10]) {
    uint8_t cbw[31];
    memset(cbw, 0, sizeof cbw);
    memcpy(cbw, "USBC", 4);
    memcpy(cbw + 4, &tag, 4);
    cbw[8] = (uint8_t)len;
    cbw[9] = (uint8_t)(len >> 8);
    cbw[10] = (uint8_t)(len >> 16);
    cbw[11] = (uint8_t)(len >> 24);
    cbw[12] = in ? 0x80 : 0x00;
    cbw[14] = 10;
    memcpy(cbw + 15, cdb, 10);
    assert(dwc2_host_bulk_out(0x02, cbw, sizeof cbw));
}

static void expect_csw_ex(uint32_t tag, uint8_t want_status, uint32_t want_residue) {
    uint8_t csw[13];
    uint32_t got = 0, n = 0;
    uint32_t residue;
    while (got < sizeof csw) {
        dwc2_host_bulk_in(0x83, csw + got, (uint32_t)sizeof csw - got, &n);
        assert(n);
        got += n;
    }
    assert(memcmp(csw, "USBS", 4) == 0);
    assert(memcmp(csw + 4, &tag, 4) == 0);
    residue = (uint32_t)csw[8] | ((uint32_t)csw[9] << 8) |
              ((uint32_t)csw[10] << 16) | ((uint32_t)csw[11] << 24);
    assert(residue == want_residue);
    assert(csw[12] == want_status);
    /* The last packet of the status block clears both the transfer size and
     * the packet count; a driver reads that one word to decide whether the
     * transfer is over (see the guest's IN completion path at 0x080fcafc). */
    {
        uint32_t tsiz = 0;
        assert(s5l8702_mem_read(0x38400970u, 4, &tsiz) == 0);
        assert((tsiz & ((0x3ffu << 19) | 0x7ffffu)) == 0);
    }
}

static void expect_csw(uint32_t tag) {
    expect_csw_ex(tag, 0, 0);
}

static uint32_t read_data(uint8_t *buf, uint32_t want) {
    uint32_t got = 0, n;
    while (got < want) {
        dwc2_host_bulk_in(0x83, buf + got, want - got, &n);
        got += n;
        /* A short or zero-length bulk-IN packet ends the USB data stage. */
        if (n < DWC2_PKT_MAX)
            break;
    }
    return got;
}

/* The core's DMA master for the case below: guest memory at the address the
 * guest programmed, through the same view the production machine uses. */
static void test_master(uint32_t addr, uint8_t *buf, uint32_t len, int to_guest) {
    uint8_t *p = s5l8702_ram_ptr(addr, len);
    assert(p != NULL);
    if (to_guest)
        memcpy(p, buf, len);
    else
        memcpy(buf, p, len);
}

/* Cross-check the identity the host saw against the guest body it came from. */
static void check_guest_body(const char *path) {
    static const struct { long off; const char *what; uint8_t bytes[8]; int len; } want[] = {
        { 0x9e3b27, "device descriptor template", { 0x12, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x40 }, 8 },
        { 0x967e4, "vendor id 0x05ac", { 0xac, 0x05, 0x00, 0x00 }, 4 },
        { 0x9680c, "product id 0x1261", { 0x61, 0x12, 0x00, 0x00 }, 4 },
        { 0x967e8, "manufacturer string", { 'A', 'p', 'p', 'l', 'e', ' ', 'I', 'n' }, 8 },
        { 0xa1d590, "mass-storage interface", { 0x09, 0x04, 0x00, 0x00, 0x02, 0x08, 0x06, 0x50 }, 8 },
    };
    FILE *f = fopen(path, "rb");
    unsigned i;
    if (!f) {
        printf("note: guest body absent, identity cross-check skipped\n");
        return;
    }
    for (i = 0; i < sizeof want / sizeof want[0]; i++) {
        uint8_t got[8] = { 0 };
        assert(fseek(f, want[i].off, SEEK_SET) == 0);
        assert(fread(got, 1, (size_t)want[i].len, f) == (size_t)want[i].len);
        if (memcmp(got, want[i].bytes, (size_t)want[i].len) != 0) {
            fprintf(stderr, "%s at 0x%lx does not match the guest image\n",
                    want[i].what, want[i].off);
            abort();
        }
    }
    fclose(f);
    printf("guest identity cross-check: %u tables agree\n", (unsigned)(sizeof want / sizeof want[0]));
}

int main(int argc, char **argv) {
    uint8_t buf[64];
    int p0 = 0;
    int n;

    build_volume();
    check_guest_body(argc > 1 ? argv[1] : NULL);

    s5l8702_select(1);
    (void)s5l8702_init_memory(&p0);

    /* The volume's geometry is what the ATA layer derives: 4 KiB, 88,917 blocks. */
    assert(s5l8702_disk_block_bytes() == 4096);
    assert(s5l8702_disk_blocks() == 88917);

    /* --- enumeration --- */
    dwc2_host_connect(1);
    dwc2_host_bus_reset();

    n = get_descriptor(1, 0, buf, sizeof buf);
    assert(n == 18);
    assert(buf[0] == 18 && buf[1] == 1);
    assert(buf[7] == 64);                       /* control endpoint packet size */
    assert((buf[8] | buf[9] << 8) == 0x05ac);   /* the guest's vendor id */
    assert((buf[10] | buf[11] << 8) == 0x1261); /* the guest's Classic product id */
    assert(buf[14] == 1 && buf[15] == 2 && buf[16] == 3);
    assert(buf[17] == 2);                       /* storage, and Audio/HID like the real Classic */

    assert(dwc2_host_control(0x00, 5, 5, 0, 0, NULL, 0, NULL, 0) == 0);

    n = get_descriptor(2, 0, buf, sizeof buf);
    assert(n == 32);
    assert(buf[1] == 2 && (buf[2] | buf[3] << 8) == 32 && buf[4] == 1);
    /* 0xc0 self-powered, 500 mA: the guest's own config template bytes. */
    assert(buf[7] == 0xc0 && buf[8] == 0xfa);
    assert(buf[9 + 5] == 0x08 && buf[9 + 6] == 0x06 && buf[9 + 7] == 0x50);
    assert(buf[18] == 7 && buf[19] == 5 && buf[20] == 0x83 && buf[21] == 2);
    assert((buf[22] | buf[23] << 8) == 512);
    assert(buf[25] == 7 && buf[26] == 5 && buf[27] == 0x02 && buf[28] == 2);
    assert((buf[29] | buf[30] << 8) == 512);

    n = get_descriptor(3, 0, buf, sizeof buf);
    assert(n == 4 && buf[2] == 0x09 && buf[3] == 0x04);
    expect_string(1, usb_classic_manufacturer());
    expect_string(2, usb_classic_product());
    /* iSerialNumber is the FireWire GUID; the printed 8M... serial is SysInfo. */
    expect_string(3, s5l8702_guid());
    assert(get_descriptor(3, 9, buf, sizeof buf) == -1);   /* no such string */

    assert(dwc2_host_control(0x00, 9, 1, 0, 0, NULL, 0, NULL, 0) == 0);
    assert(dwc2_host_configured());

    n = dwc2_host_control(0xa1, 0xfe, 0, 0, 1, NULL, 0, buf, 1);
    assert(n == 1 && buf[0] == 0);              /* max LUN index 0 (one LUN) */

    /* --- SCSI over the bulk pair --- */
    {
        const uint8_t tur[10] = { 0x00 };
        const uint8_t inquiry[10] = { 0x12, 0, 0, 0, 36, 0 };
        const uint8_t cap10[10] = { 0x25 };
        uint8_t read10[10] = { 0x28, 0, 0, 0, 0, 0, 0, 0, 1, 0 };
        uint8_t write10[10] = { 0x2a, 0, 0, 0, 0, 0, 0, 0, 1, 0 };
        uint8_t data[4096];
        uint32_t cap;

        send_cbw(0x1000, 0, 0, tur);
        expect_csw(0x1000);

        send_cbw(0x1001, 1, 36, inquiry);
        assert(read_data(data, 36) == 36);
        expect_csw(0x1001);
        assert(memcmp(data + 8, "Apple   ", 8) == 0);
        assert(memcmp(data + 16, "iPod            ", 16) == 0);

        send_cbw(0x1002, 1, 8, cap10);
        assert(read_data(data, 8) == 8);
        expect_csw(0x1002);
        cap = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
              ((uint32_t)data[2] << 8) | data[3];
        assert(cap + 1 == 88917u);              /* last LBA */
        assert((((uint32_t)data[4] << 24) | ((uint32_t)data[5] << 16) |
                ((uint32_t)data[6] << 8) | data[7]) == 4096u);

        read10[2] = (uint8_t)(PART_LBA >> 24);
        read10[3] = (uint8_t)(PART_LBA >> 16);
        read10[4] = (uint8_t)(PART_LBA >> 8);
        read10[5] = (uint8_t)PART_LBA;
        send_cbw(0x1003, 1, 4096, read10);
        assert(read_data(data, 4096) == 4096);
        expect_csw(0x1003);
        assert(memcmp(data, boot_sector, 4096) == 0);
        assert(memcmp(data + 0x40, "IPOD-CLASSIC-BOOT-SECTOR-23381", 30) == 0);

        /* Write one block to a scratch LBA and read it back. */
        memset(data, 0x5a, sizeof data);
        write10[2] = write10[3] = write10[4] = 0;
        write10[5] = 0x10;                      /* LBA 16 */
        send_cbw(0x1004, 0, 4096, write10);
        assert(dwc2_host_bulk_out(0x02, data, 4096));
        expect_csw(0x1004);

        read10[2] = read10[3] = read10[4] = 0;
        read10[5] = 0x10;
        send_cbw(0x1005, 1, 4096, read10);
        assert(read_data(data, 4096) == 4096);
        expect_csw(0x1005);
        assert(data[0] == 0x5a && data[4095] == 0x5a);
        assert(memcmp(g_vol + 16u * 4096u, data, 4096) == 0);

        /* A command the function does not implement fails rather than hangs. */
        {
            const uint8_t bad[10] = { 0x7f };
            send_cbw(0x1006, 1, 0, bad);
            expect_csw_ex(0x1006, 1, 0);
        }

        /* CBW/CSW residue edge cases: over-allocated INQUIRY, clamped INQUIRY,
         * MODE SENSE(6)/(10), out-of-range READ(10), and excess-length WRITE(10). */
        {
            uint8_t big_inq[10] = { 0x12, 0, 0, 0, 56, 0 };
            uint8_t small_inq[10] = { 0x12, 0, 0, 0, 16, 0 };
            uint8_t ms6[10] = { 0x1a, 0, 0x3f, 0, 192, 0 };
            uint8_t ms10[10] = { 0x5a, 0, 0x3f, 0, 0, 0, 0, 0, 8, 0 };
            uint8_t req_sense[10] = { 0x03, 0, 0, 0, 18, 0 };
            uint8_t oob_read[10] = { 0x28, 0, 0x01, 0x00, 0x00, 0x00, 0, 0, 1, 0 };
            uint8_t multi_buf[8192];

            send_cbw(0x1007, 1, 56, big_inq);
            assert(read_data(data, 56) == 36);
            expect_csw_ex(0x1007, 0, 20);

            send_cbw(0x1008, 1, 16, small_inq);
            assert(read_data(data, 16) == 16);
            expect_csw_ex(0x1008, 0, 0);

            send_cbw(0x1009, 1, 192, ms6);
            assert(read_data(data, 192) == 4);
            expect_csw_ex(0x1009, 0, 188);

            send_cbw(0x100a, 1, 8, ms10);
            assert(read_data(data, 8) == 8);
            expect_csw_ex(0x100a, 0, 0);

            send_cbw(0x100b, 1, 4096, oob_read);
            assert(read_data(data, 4096) == 0);
            expect_csw_ex(0x100b, 1, 4096);
            send_cbw(0x100c, 1, 18, req_sense);
            assert(read_data(data, 18) == 18);
            expect_csw_ex(0x100c, 0, 0);
            assert((data[2] & 0x0fu) == 0x05u && data[12] == 0x21u && data[13] == 0x00u);

            /* WRITE(10) with 1 block in CDB but 8192 in CBW: drains all 8192 B,
             * writes 4096 B, and reports 4096 B residue. */
            memset(multi_buf, 0xa5, 4096);
            memset(multi_buf + 4096, 0x33, 4096);
            write10[2] = write10[3] = write10[4] = 0;
            write10[5] = 0x12;
            write10[8] = 1;
            send_cbw(0x100d, 0, 8192, write10);
            assert(dwc2_host_bulk_out(0x02, multi_buf, 8192));
            expect_csw_ex(0x100d, 0, 4096);
            assert(g_vol[0x12u * 4096u] == 0xa5);

            /* Multi-block WRITE(10) / READ(10) (2 blocks = 8192 B). */
            memset(multi_buf, 0x42, sizeof multi_buf);
            write10[5] = 0x14;
            write10[8] = 2;
            send_cbw(0x100e, 0, 8192, write10);
            assert(dwc2_host_bulk_out(0x02, multi_buf, 8192));
            expect_csw_ex(0x100e, 0, 0);

            memset(multi_buf, 0, sizeof multi_buf);
            read10[5] = 0x14;
            read10[8] = 2;
            send_cbw(0x100f, 1, 8192, read10);
            assert(read_data(multi_buf, 8192) == 8192);
            expect_csw_ex(0x100f, 0, 0);
            assert(multi_buf[0] == 0x42 && multi_buf[8191] == 0x42);

            /* START STOP UNIT (0x1b LoEj=1, Start=0) host eject and reload. */
            {
                const uint8_t ssu_eject[10] = { 0x1b, 0, 0, 0, 0x02, 0 };
                const uint8_t ssu_load[10]  = { 0x1b, 0, 0, 0, 0x03, 0 };

                assert(usb_classic_ejected() == 0);
                send_cbw(0x1010, 0, 0, ssu_eject);
                expect_csw_ex(0x1010, 0, 0);
                assert(usb_classic_ejected() == 1);

                send_cbw(0x1011, 0, 0, tur);
                expect_csw_ex(0x1011, 1, 0);
                send_cbw(0x1012, 1, 18, req_sense);
                assert(read_data(data, 18) == 18);
                expect_csw_ex(0x1012, 0, 0);
                assert((data[2] & 0x0fu) == 0x02u && data[12] == 0x3au && data[13] == 0x00u);

                read10[5] = 0x14;
                read10[8] = 1;
                send_cbw(0x1013, 1, 4096, read10);
                assert(read_data(data, 4096) == 0);
                expect_csw_ex(0x1013, 1, 4096);
                send_cbw(0x1014, 1, 18, req_sense);
                assert(read_data(data, 18) == 18);
                expect_csw_ex(0x1014, 0, 0);
                assert((data[2] & 0x0fu) == 0x02u && data[12] == 0x3au && data[13] == 0x00u);

                send_cbw(0x1015, 0, 0, ssu_load);
                expect_csw_ex(0x1015, 0, 0);
                assert(usb_classic_ejected() == 0);
                send_cbw(0x1016, 0, 0, tur);
                expect_csw_ex(0x1016, 0, 0);
            }
        }
    }

    /* Once the guest's own stack programs an endpoint it owns the core. */
    s5l8702_mem_write(0x38400920u, 4, 0x80000000u);   /* DIEPCTL1: endpoint enable */
    assert(dwc2_guest_claimed());

    /* --- the guest's own driver in DMA mode ---
     * The core's descriptor word GHWCFG2 says internal DMA, so a driver writes
     * DIEPDMA/DOEPDMA and never touches DFIFO. With no master the packet can
     * only go to the packet FIFO and the guest's buffer stays untouched; with
     * one it lands at the address the guest programmed, and the guest's own IN
     * bytes come back through dwc2_host_in_take(). This is the contract the
     * production machine lost when the classic model went away. */
    {
        const uint8_t setup[8] = { 0x80, 6, 0, 1, 0, 0, 0x40, 0 };
        uint8_t got[18];
        uint32_t n = 0, k = 0;
        uint8_t *buf = s5l8702_ram_ptr(0x08100000u, 64u);

        assert(buf != NULL);
        dwc2_reset();
        assert(dwc2_device_off_bus() == 1);              /* reset leaves SftDiscon set */
        s5l8702_mem_write(0x38400804u, 4, 0u);           /* DCTL: connect */
        s5l8702_mem_write(0x38400008u, 4, 0x2bu);        /* GAHBCFG: DMAEN */
        s5l8702_mem_write(0x38400b14u, 4, 0x08100000u);  /* DOEPDMA0 */
        s5l8702_mem_write(0x38400b10u, 4, 0x60080040u);  /* DOEPTSIZ0 */
        s5l8702_mem_write(0x38400b00u, 4, 0x88000000u);  /* DOEPCTL0: EPENA|CNAK */
        /* The machine installs its master on every core access above; take it
         * away again to show what a core with none does with the packet. */
        dwc2_set_dma(NULL);
        dwc2_host_send_setup(setup);
        assert(dwc2_setups_delivered() == 0);
        assert(buf[0] == 0 && buf[1] == 0 && buf[2] == 0);

        dwc2_set_dma(test_master);           /* the fix */
        dwc2_host_send_setup(setup);
        assert(dwc2_setups_delivered() == 1);
        /* The setup lands at the buffer the driver armed, which is where
         * Rockbox reads it, and XFERSIZE falls by its eight bytes, which is how
         * retail finds it: its ISR takes 0x40 - XFERSIZE as the bytes received
         * (0x08076964) and its reader fetches base + received - 8 (0x080fc954). */
        assert(dwc2_last_setup_dma() == 0x08100000u);
        {
            uint8_t *s = s5l8702_ram_ptr(0x08100000u, 8u);
            uint32_t tsiz = 0;

            assert(s != NULL && memcmp(s, setup, 8) == 0);
            assert(s5l8702_mem_read(0x38400b10u, 4, &tsiz) == 0);
            assert((tsiz & 0x7fu) == 0x38u);
            assert(0x08100000u + (0x40u - (tsiz & 0x7fu)) - 8u == 0x08100000u);
        }
        /* SUPCNT (DOEPTSIZ0 bits 30:29) falls by one per setup packet, as the
         * core takes it: armed with three, it reads two after one arrived, and
         * a count that never moves is a driver's reason to abandon the port. */
        {
            uint32_t tsiz = 0;
            assert(s5l8702_mem_read(0x38400b10u, 4, &tsiz) == 0);
            assert((tsiz & 0x60000000u) == 0x40000000u);
        }
        /* A second setup before the driver re-arms (a host retrying) lands
         * eight bytes on, which is where retail's arithmetic then points. */
        dwc2_host_send_setup(setup);
        {
            uint32_t tsiz = 0;

            assert(s5l8702_mem_read(0x38400b10u, 4, &tsiz) == 0);
            assert(dwc2_last_setup_dma() == 0x08100008u);
            assert(0x08100000u + (0x40u - (tsiz & 0x7fu)) - 8u == 0x08100008u);
        }

        /* The endpoint event the guest's own interrupt routine services: with
         * the masks its driver programs (DIEPMSK 9, DOEPMSK 9, DAINTMSK
         * 0x00010001) a pending endpoint interrupt shows as bit 6 of GINTSTS,
         * beside the per-direction bit 19. */
        s5l8702_mem_write(0x38400810u, 4, 0x00000009u);
        s5l8702_mem_write(0x38400814u, 4, 0x00000009u);
        s5l8702_mem_write(0x3840081cu, 4, 0x00010001u);
        {
            uint32_t g = 0;
            assert(s5l8702_mem_read(0x38400014u, 4, &g) == 0);
            assert((g & 0x80000u) == 0x80000u);
            assert((g & 0x40u) == 0x40u);    /* bit 6: the endpoint event */
        }

        /* The line the core drives is one view: status under mask. An enabled
         * endpoint interrupt must assert it, and the guest's own write-one-to-
         * clear on DOEPINT0 must take the summary bit down with it. */
        s5l8702_mem_write(0x38400018u, 4, 0x00080000u);   /* GINTMSK: OEPINT */
        assert(dwc2_irq_pending() != 0);
        s5l8702_mem_write(0x38400b08u, 4, 0xffffffffu);   /* DOEPINT0: W1C */
        {
            uint32_t g = 0;
            assert(s5l8702_mem_read(0x38400014u, 4, &g) == 0);
            assert((g & 0x80000u) == 0);
        }


        /* The guest answers with its own descriptor bytes on EP0 IN. */
        memset(buf + 0x100, 0, 18);
        for (n = 0; n < 18; n++)
            buf[0x100 + n] = (uint8_t)(0x12 + n);
        s5l8702_mem_write(0x38400910u, 4, 18u | (1u << 19));   /* DIEPTSIZ0 */
        s5l8702_mem_write(0x38400914u, 4, 0x08100100u);        /* DIEPDMA0 */
        s5l8702_mem_write(0x38400900u, 4, 0x80000000u);        /* DIEPCTL0: EPENA */
        assert(dwc2_host_in_pending(0x80) == 18);
        dwc2_host_in_take(0x80, got, sizeof got, &k);
        assert(k == 18);
        assert(got[0] == 0x12 && got[17] == 0x12 + 17);
        /* EPENA belongs to the driver: a setup completes on the endpoint
         * without the core shutting it, or a driver that scans EPCTL for work
         * stops answering. */
        {
            uint32_t ctl = 0;
            assert(s5l8702_mem_read(0x38400b00u, 4, &ctl) == 0);
            assert(ctl & 0x80000000u);
            assert(dwc2_device_off_bus() == 0);
            s5l8702_mem_write(0x38400804u, 4, 2u);        /* DCTL: soft disconnect */
            assert(dwc2_device_off_bus() == 1);
            s5l8702_mem_write(0x38400010u, 4, 1u);        /* back to the core reset */
            s5l8702_mem_write(0x38400804u, 4, 0u);
            assert(dwc2_device_off_bus() == 0);
        }

        /* A delivery count is a measurement of the port, not core state: the
         * guest's own soft reset must not erase it. */
        s5l8702_mem_write(0x38400010u, 4, 1u);
        assert(dwc2_setups_delivered() == 2);

        /* The port's state bits: session valid while a host is on it, and the
         * speed the core detected during its reset (full speed, DSTS 2:1 = 1). */
        dwc2_host_connect(1);
        {
            uint32_t v = 0;
            assert(s5l8702_mem_read(0x38400000u, 4, &v) == 0);
            assert((v & 0x000f0000u) == 0x00080000u);   /* B-session only */
            dwc2_host_bus_reset();
            assert(s5l8702_mem_read(0x38400808u, 4, &v) == 0);
            assert((v & 0x6u) == 0x2u);

            /* GHWCFG3: 10-bit PktCnt (1023) and 19-bit XferSize (524287). */
            assert(s5l8702_mem_read(0x3840004cu, 4, &v) == 0);
            assert(v == 0x08200068u);

            /* Soft disconnect clears pull-up without raising spurious USBRST. */
            assert(s5l8702_mem_write(0x38400014u, 4, 0xffffffffu) == 0);
            assert(s5l8702_mem_write(0x38400804u, 4, 2u) == 0);
            assert(s5l8702_mem_read(0x38400014u, 4, &v) == 0);
            assert((v & (1u << 12)) == 0);

            /* Global OUT NAK handshake (SGONAK -> GONSTS + GOUTNAKEFF; CGONAK clears). */
            assert(s5l8702_mem_write(0x38400804u, 4, 1u << 9) == 0);
            assert(s5l8702_mem_read(0x38400804u, 4, &v) == 0);
            assert((v & (1u << 3)) && !(v & (1u << 9)));
            assert(s5l8702_mem_read(0x38400014u, 4, &v) == 0);
            assert(v & (1u << 7));
            assert(s5l8702_mem_write(0x38400804u, 4, 1u << 10) == 0);
            assert(s5l8702_mem_read(0x38400804u, 4, &v) == 0);
            assert(!(v & (1u << 3)));
            assert(s5l8702_mem_read(0x38400014u, 4, &v) == 0);
            assert(!(v & (1u << 7)));

            /* Endpoint SNAK -> INEPNE + NAKSTS; EPDIS clears EPENA/EPDIS and sets EPDISBLD. */
            assert(s5l8702_mem_write(0x38400930u, 4, (1u << 19) | 64u) == 0); /* DIEPTSIZ1 */
            assert(s5l8702_mem_write(0x38400934u, 4, 0x08100100u) == 0);        /* DIEPDMA1 */
            assert(s5l8702_mem_write(0x38400920u, 4, 0x80000000u) == 0);        /* DIEPCTL1: EPENA */
            assert(s5l8702_mem_write(0x38400920u, 4, 0x88000000u) == 0);        /* DIEPCTL1: SNAK */
            assert(s5l8702_mem_read(0x38400920u, 4, &v) == 0);
            assert((v & (1u << 17)) && !(v & (1u << 27)));
            assert(s5l8702_mem_read(0x38400928u, 4, &v) == 0);
            assert(v & (1u << 6));                                              /* INEPNE */
            assert(s5l8702_mem_write(0x38400920u, 4, 0xc0000000u) == 0);        /* DIEPCTL1: EPENA|EPDIS */
            assert(s5l8702_mem_read(0x38400920u, 4, &v) == 0);
            assert(!(v & 0xc0000000u));
            assert(s5l8702_mem_read(0x38400928u, 4, &v) == 0);
            assert(v & (1u << 1));                                              /* EPDISBLD */

            /* Zero-length OUT status transfer succeeds with DOEPDMA0 == 0. */
            assert(s5l8702_mem_write(0x38400b08u, 4, 0xffffffffu) == 0);
            assert(s5l8702_mem_write(0x38400b14u, 4, 0u) == 0);                 /* DOEPDMA0 = NULL */
            assert(s5l8702_mem_write(0x38400b10u, 4, 1u << 19) == 0);           /* PKTCNT=1, XFERSIZE=0 */
            assert(s5l8702_mem_write(0x38400b00u, 4, 0x84000000u) == 0);        /* EPENA | CNAK */
            dwc2_host_send_status();
            assert(s5l8702_mem_read(0x38400b08u, 4, &v) == 0);
            assert(v & 1u);                                                     /* XFERCOMP */
        }
        printf("dwc2 DMA-mode guest: setup delivered to 0x08100000, %u bytes returned\n",
               (unsigned)k);
    }

    printf("dwc2 device enumeration: PASS\n");
    return 0;
}
