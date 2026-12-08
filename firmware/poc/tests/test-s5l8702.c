/* Host unit test for S5L8702 machine logic and MSR immediate privtrap encoding.
 * Uses stubbed runner hooks so all hardware paths run cleanly on the host CPU.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dev.h"
#include "frameout.h"
#include "machine.h"
#include "privtrap.h"
#include "s5l8702.h"

/* Stubbed runner globals/hooks needed by s5l8702.c without linking cpu.c/machine.c */
int g_frame_presented = 0;
static uint64_t g_test_us = 1000000ull;
static int g_last_bl = -1;
static uint32_t g_last_vol_l = 0, g_last_vol_r = 0;
static uint32_t g_i2s_bytes = 0;
static uint32_t g_last_frame_w = 0, g_last_frame_h = 0;
static int g_poweroff_called = 0, g_reboot_called = 0;
static int g_jit_flushes = 0;
static uint8_t g_disk[16384];

void jit_flush(void) { g_jit_flushes++; }

uint64_t cpu_guest_time_us(void) { return g_test_us; }
void cpu_clock_poll(void) {}
void mach_backlight(int level) { g_last_bl = level; }
void mach_volume(uint32_t l, uint32_t r) { g_last_vol_l = l; g_last_vol_r = r; }
void mach_request_poweroff(void) { g_poweroff_called++; }
void mach_request_reboot(void) { g_reboot_called++; }
void mach_key_log_present(void) {}
uint64_t mach_disk_sectors(void) { return sizeof g_disk / 512u; }
void mach_disk_read(uint64_t lba, uint32_t n, uint8_t *buf) {
    memset(buf, 0, n * 512u);
    if ((lba + n) * 512u <= sizeof g_disk) memcpy(buf, g_disk + lba * 512u, n * 512u);
}
int mach_disk_write(uint64_t lba, uint32_t n, const uint8_t *buf) {
    if ((lba + n) * 512u <= sizeof g_disk) memcpy(g_disk + lba * 512u, buf, n * 512u);
    return 0;
}
void i2s_out(const void *pcm, uint32_t len) { (void)pcm; g_i2s_bytes += len; }
void frameout_send(const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride, uint32_t bpp) {
    (void)px; (void)stride; (void)bpp;
    g_last_frame_w = w; g_last_frame_h = h;
}
void frameout_poll(void) {}
uint32_t dev_access_pc(void) { return 0; }
void vcpu_reset(struct vcpu *v, uint32_t cpsr) { (void)v; (void)cpsr; }
void rb_root_read(uint64_t lba, uint32_t n, uint8_t *buf) { (void)lba; (void)n; (void)buf; }
const uint8_t *rb_root_write(uint64_t lba, uint32_t n, const uint8_t *buf, uint8_t **copy) {
    (void)lba; (void)n;
    *copy = NULL;
    return buf;
}

int main(void) {
    /* 1. privtrap MSR immediate + APSR pass-through */
    uint32_t msr_c_d3 = 0xe321f0d3u; /* msr cpsr_c, #0xd3 */
    uint32_t t1 = priv_encode(msr_c_d3);
    assert(t1 != 0 && priv_decode(t1) == msr_c_d3);
    uint32_t msr_f = 0xe328f000u;    /* msr APSR_nzcvq, #0 (must stay native) */
    assert(priv_encode(msr_f) == 0);

    /* 2. CP15 ID, DCache test-and-clean, and WFI */
    s5l8702_select(1);
    int p0 = 0;
    (void)s5l8702_init_memory(&p0);
    assert(s5l8702_ram_ptr(0x08400000u, 512u) != NULL);
    struct arm_cpu cpu;
    memset(&cpu, 0, sizeof cpu);
    assert(s5l8702_cp15_op(NULL, &cpu, 0xee100f10u) == 1 && cpu.r[0] == 0x41069265u);
    assert(s5l8702_cp15_op(NULL, &cpu, 0xee070f90u) == 1 && s5l8702_sleeping() == 1);
    cpu.cpsr = 0;
    assert(s5l8702_cp15_op(NULL, &cpu, 0xee17ff7au) == 1 && (cpu.cpsr & ARM_CPSR_Z));
    int fl_before = g_jit_flushes;
    assert(s5l8702_cp15_op(NULL, &cpu, 0xee070f15u) == 1 && g_jit_flushes == fl_before + 1);

    /* 3. Timer TECNT 1 MHz monotonicity + Timer F match IRQ 7 */
    uint32_t t_a = 0, t_b = 0;
    s5l8702_mem_read(0x3c7000b4u, 4, &t_a);
    g_test_us += 5000ull;
    s5l8702_mem_read(0x3c7000b4u, 4, &t_b);
    assert(t_b - t_a == 5000u);

    s5l8702_mem_write(0x38e00010u, 4, 1u << 7);        /* enable VIC0 IRQ 7 */
    s5l8702_mem_write(0x3c7000d0u, 4, 11u);            /* prescale 12 -> 1 MHz */
    s5l8702_mem_write(0x3c7000c8u, 4, 10000u);         /* 10 ms period */
    s5l8702_mem_write(0x3c7000c0u, 4, 0x1440u);        /* CS=4 (ECLK), IRQ enable */
    s5l8702_mem_write(0x3c7000c4u, 4, 1u);             /* start Timer F */
    g_test_us += 10500ull;
    s5l8702_tick(g_test_us);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 7 && s5l8702_sleeping() == 0);
    s5l8702_mem_write(0x3c700118u, 4, 0x00070000u);    /* clear Timer F status */
    s5l8702_mem_write(0x3c7000c4u, 4, 0u);             /* stop Timer F */
    assert(s5l8702_irq_pending() == 0);

    /* 4. LCD status, window setup, WDATA pixels, and frame present */
    uint32_t lcd_st = 0;
    s5l8702_mem_read(0x3830001cu, 4, &lcd_st);
    assert((lcd_st & 0x02u) != 0 && (lcd_st & 0x10u) == 0);
    s5l8702_mem_write(0x38300004u, 4, 0x2au);
    s5l8702_mem_write(0x38300040u, 4, 0x3f010000u);    /* x0=0, x1=319 */
    s5l8702_mem_write(0x38300004u, 4, 0x2bu);
    s5l8702_mem_write(0x38300040u, 4, 0xef000000u);    /* y0=0, y1=239 */
    s5l8702_mem_write(0x38300004u, 4, 0x2cu);
    s5l8702_mem_write(0x38300040u, 2, 0xf800u);
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_frame_w == 320 && g_last_frame_h == 240 && g_frame_presented == 1);
    assert(s5l8702_presents() == 1);

    /* 5. ClickWheel IRQ 23, hold/click separation, scroll spacing, and TX decoding */
    s5l8702_mem_write(0x38e00010u, 4, 1u << 23);
    s5l8702_wheel_key('M');
    s5l8702_wheel_key(0);                              /* tap release must NOT drop held 'M' */
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 23);
    uint32_t wpkt = 0;
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert((wpkt & 0x800010ffu) == 0x8000101au);
    s5l8702_mem_write(0x3c200014u, 4, 7u);
    assert(s5l8702_irq_pending() == 0);
    g_test_us += 70000ull;
    s5l8702_wheel_key('m');                            /* delayed release succeeds after 60 ms */
    s5l8702_mem_write(0x3c200014u, 4, 7u);             /* pre-read ack must preserve queued packet */
    assert(s5l8702_irq_pending() == 1);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert((wpkt & 0x80001fffu) == 0x8000001au);
    assert(s5l8702_irq_pending() == 0);

    /* Scrollwheel ('e' -> touch packet + 4 units reaching delta=4) */
    s5l8702_wheel_key('e');
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert((wpkt & 0x407f00ffu) == 0x4000001au);       /* stationary touch anchor first */
    for (int i = 0; i < 4; i++) {
        g_test_us += 16000ull;
        s5l8702_wheel_poll(g_test_us);
    }
    for (int i = 0; i < 4; i++)
        s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(((wpkt >> 16) & 0x7fu) == 4u && (wpkt & 0x40000000u) != 0);
    g_test_us += 150000ull;
    s5l8702_wheel_poll(g_test_us);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert((wpkt & 0x40000000u) == 0u);                /* lift packet clears touch bit */

    /* Both unshifted (0x8000023a) and shifted (0xc000011d) TX commands, and silent 0x062a ACK */
    s5l8702_mem_write(0x3c20001cu, 4, 0x8000023au);
    s5l8702_mem_write(0x3c200004u, 4, 1u);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(wpkt == 0x8000023au);
    s5l8702_mem_write(0x3c20001cu, 4, 0xc000011du);
    s5l8702_mem_write(0x3c200004u, 4, 1u);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(wpkt == 0x8000023au);
    s5l8702_mem_write(0x3c20001cu, 4, 0xc0000315u);   /* shifted 0x8000062a ACK */
    s5l8702_mem_write(0x3c200004u, 4, 1u);
    assert(s5l8702_irq_pending() == 0);
    s5l8702_mem_write(0x3c20001cu, 4, 0x8000062au);   /* unshifted 0x8000062a ACK */
    s5l8702_mem_write(0x3c200004u, 4, 1u);
    assert(s5l8702_irq_pending() == 0);

    /* 6. Hold switch PMU 0x87 / GPIO pin 86 independence + battery ADC + deferred I2C0 IRQ 21 */
    uint32_t g144 = 0;
    s5l8702_set_hold(1);
    s5l8702_mem_read(0x3cf00144u, 4, &g144);
    assert((g144 >> 6) & 1u);                         /* pin 86 media-present stays independent */
    s5l8702_set_hold(0);

    /* Battery telemetry message updates PMU ADC 0x55/0x57 & MBCS1 0x4b */
    const char *batt_msg = "%050c";
    for (int i = 0; batt_msg[i]; i++) s5l8702_wheel_key(batt_msg[i]);

    /* Write I2C0 0x73 reg 0x28 = 0x3f -> max backlight (32), deferred IRQ 21, no double-step */
    s5l8702_mem_write(0x38e00010u, 4, 1u << 21);       /* enable VIC0 IRQ 21 */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 30ull;
    s5l8702_tick(g_test_us);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 21);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    assert(s5l8702_irq_pending() == 0);
    /* Write reg 0x28 -> 0x3f, testing secondary IICCON write while armed does not double-step */
    s5l8702_mem_write(0x3c60000cu, 4, 0x28u);
    s5l8702_mem_write(0x3c600000u, 4, 0x184u);
    s5l8702_mem_write(0x3c600000u, 4, 0x184u);
    g_test_us += 30ull;
    s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x3fu);
    s5l8702_mem_write(0x3c600000u, 4, 0x184u);
    g_test_us += 30ull;
    s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
    assert(g_last_bl == 32);

    /* Read PMU 0x87 (0x02 unheld) and 0x55/0x57 (1023 when charging 'c') via I2C0 */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 30ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x55u);
    s5l8702_mem_write(0x3c600000u, 4, 0x184u);
    g_test_us += 30ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, (0x73u << 1) | 1u);
    s5l8702_mem_write(0x3c600004u, 4, 0xb0u);
    g_test_us += 30ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x1100u);
    s5l8702_mem_write(0x3c600000u, 4, 0x184u);
    g_test_us += 30ull; s5l8702_tick(g_test_us);
    uint32_t adc_hi = 0;
    s5l8702_mem_read(0x3c60000cu, 4, &adc_hi);
    assert(adc_hi == 0xffu);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c600004u, 4, 0x90u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    /* Write I2C0 0x4A reg 0x1A = 0x80 -> HP left muted */
    s5l8702_mem_write(0x3c60000cu, 4, 0x4au << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 30ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c60000cu, 4, 0x1au);
    s5l8702_mem_write(0x3c600000u, 4, 0u);
    g_test_us += 30ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c60000cu, 4, 0x80u);
    s5l8702_mem_write(0x3c600000u, 4, 0u);
    g_test_us += 30ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    assert(g_last_vol_l == VOLUME_MUTE);

    /* Polling pre-START setup sequence (IICSTAT=0xc0 -> START 0xf0 -> reg 0x1a -> 0x68 (-24 dB) -> STOP) */
    s5l8702_mem_write(0x3c600020u, 4, 0x3f00u);
    s5l8702_mem_write(0x3c600004u, 4, 0xc0u);          /* pre-START idle setup must NOT set STOP bit */
    uint32_t st2_pre = 0;
    s5l8702_mem_read(0x3c600020u, 4, &st2_pre);
    assert((st2_pre & 0x2000u) == 0u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x4au << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);          /* START */
    s5l8702_mem_read(0x3c600020u, 4, &st2_pre);
    assert((st2_pre & 0x2100u) == 0u);
    g_test_us += 30ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x1au);
    s5l8702_mem_write(0x3c600000u, 4, 0u);
    g_test_us += 30ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x68u);          /* -24 dB (240 cB) */
    s5l8702_mem_write(0x3c600000u, 4, 0u);
    g_test_us += 30ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600004u, 4, 0xc0u);          /* STOP */
    s5l8702_mem_read(0x3c600020u, 4, &st2_pre);
    assert((st2_pre & 0x2000u) == 0x2000u && g_last_vol_l == 240u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);

    /* 7. CE-ATA CLOCKDOWN, Identify (+0x78 ready bits, +0x54->+0x7c, +0x10 0x05u IRQ), SPI0, CLKCON, RNG */
    uint32_t ata_ctl = 0, pll_lock = 0;
    s5l8702_mem_read(0x38700000u, 4, &ata_ctl);
    assert((ata_ctl & 2u) == 2u);
    s5l8702_mem_write(0x3c500044u, 4, 0x05u);          /* enable PLL0 & PLL2 */
    s5l8702_mem_read(0x3c500040u, 4, &pll_lock);
    assert((pll_lock & 0x55u) == 0x55u);
    s5l8702_mem_write(0x3c100000u, 4, 0u);             /* RNG write accepted without unmapped fault */
    s5l8702_mem_write(0x3c100008u, 4, 0x12345678u);

    uint32_t spi_st = 0;
    s5l8702_mem_read(0x3c300008u, 4, &spi_st);
    assert((spi_st & 0x3e00u) != 0);
    /* The volume declares its own geometry before the guest asks: partition
     * entry 1 starts at LBA 1, and its boot sector (BPB jump, then 0x55AA) is
     * at LBA 1 x 4096, which makes this a 4Kn volume and not a 512-byte one. */
    memset(g_disk, 0, sizeof g_disk);
    g_disk[446 + 16 + 4] = 0x0bu;                      /* type 0x0b: FAT32 */
    g_disk[446 + 16 + 8] = 1u;                         /* partition start LBA */
    g_disk[4096] = 0xebu; g_disk[4097] = 0x3cu; g_disk[4098] = 0x90u;
    g_disk[4096 + 510] = 0x55u; g_disk[4096 + 511] = 0xaau;

    s5l8702_mem_write(0x38e00010u, 4, 1u << 29);       /* enable VIC0 IRQ 29 (ATA) */
    s5l8702_mem_write(0x38700014u, 4, 0x05u);
    s5l8702_mem_write(0x38700070u, 4, 0xecu);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 29);
    uint32_t ata_irq = 0;
    s5l8702_mem_read(0x38700010u, 4, &ata_irq);
    assert((ata_irq & 0x05u) == 0x05u);
    uint32_t pio_rdy = 0, ata_st = 0, ata_r0 = 0, ata_w27 = 0;
    s5l8702_mem_read(0x38700078u, 4, &pio_rdy);
    assert((pio_rdy & 0x03u) == 0x03u);
    s5l8702_mem_read(0x38700070u, 4, &ata_st);
    assert((ata_st & 0xc9u) == 0x48u);
    s5l8702_mem_read(0x38700054u, 2, &ata_r0);
    s5l8702_mem_read(0x3870007cu, 2, &ata_r0);
    assert(ata_r0 == 0u);
    uint32_t ata_w106 = 0, ata_w117 = 0;
    for (int i = 1; i <= 117; i++) {
        s5l8702_mem_read(0x38700054u, 2, &ata_w27);
        s5l8702_mem_read(0x3870007cu, 2, &ata_w27);
        if (i == 27) assert(ata_w27 == 0x4150u);       /* word 27: "AP" */
        if (i == 106) ata_w106 = ata_w27;
        if (i == 117) ata_w117 = ata_w27;
    }
    /* The Classic's disk is 4Kn: word 106 bit 13 declares a 2^12-byte logical
     * sector and word 117 gives its size in words. */
    assert(ata_w106 == 0x6000u && ata_w117 == 2048u);
    s5l8702_mem_write(0x38700010u, 4, 0x05u);
    assert(s5l8702_irq_pending() == 0);

    /* 7b. Byte-width ATA status (+0x70 -> +0x7c) + SBUF (+0x88, CFG bit 12) DMA read */
    /* Guest LBA 1 is one 4 KiB sector, i.e. offset 4096 in the runtime's
     * 512-byte disk layer: a 512-byte LBA unit would read offset 512. */
    for (uint32_t i = 0; i < 4096u; i++) g_disk[4096u + i] = (uint8_t)(i ^ 0x5au);
    s5l8702_mem_write(0x3870005cu, 4, 1u);
    s5l8702_mem_write(0x38700060u, 4, 1u);
    s5l8702_mem_write(0x38700064u, 4, 0u);
    s5l8702_mem_write(0x38700068u, 4, 0u);
    s5l8702_mem_write(0x3870006cu, 4, 0x40u);
    s5l8702_mem_write(0x38700070u, 1, 0xc8u);          /* READ DMA */
    uint32_t st_b0 = 0, st_b1 = 0;
    s5l8702_mem_read(0x38700070u, 1, &st_b0);
    s5l8702_mem_read(0x3870007cu, 1, &st_b1);
    assert((st_b0 & 0xdfu) == 0x58u && (st_b1 & 0xdfu) == 0x58u);
    s5l8702_mem_write(0x38700088u, 4, 0x08400000u);    /* SBUF */
    s5l8702_mem_write(0x38700034u, 4, 4095u);          /* one 4 KiB sector */
    s5l8702_mem_write(0x38700018u, 4, 0x1400u);        /* CFG: SBUF bit 12 | READ */
    s5l8702_mem_write(0x38700008u, 4, 1u);             /* start DMA */
    uint32_t dma_word = 0;
    s5l8702_mem_read(0x08400000u, 4, &dma_word);
    assert(dma_word == (0x5au | (0x5bu << 8) | (0x58u << 16) | (0x59u << 24)));
    s5l8702_mem_write(0x38700010u, 4, 0x05u);
    assert(s5l8702_irq_pending() == 0);

    /* 8. SHA-1 known-answer test ("abc" padded block -> a9993e36 4706816a ...) */
    s5l8702_mem_write(0x38000004u, 4, 1u);
    s5l8702_mem_write(0x38000080u, 4, 0u);             /* HWBUF mode */
    s5l8702_mem_write(0x38000040u, 4, 0x80636261u);    /* "abc\x80" little-endian */
    for (uint32_t off = 0x44u; off < 0x7cu; off += 4u)
        s5l8702_mem_write(0x38000000u + off, 4, 0u);
    s5l8702_mem_write(0x3800007cu, 4, 0x18000000u);    /* 24 bits big-endian at block end */
    s5l8702_mem_write(0x38000000u, 4, 2u);
    uint32_t h0 = 0, h1 = 0;
    s5l8702_mem_read(0x38000020u, 4, &h0);
    s5l8702_mem_read(0x38000024u, 4, &h1);
    assert(h0 == 0x363e99a9u && h1 == 0x6a810647u);

    puts("s5l8702 unit tests: PASS");
    return 0;
}
