/* Host unit test for S5L8702 machine logic and MSR immediate privtrap encoding.
 * Uses stubbed runner hooks so all hardware paths run cleanly on the host CPU.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "dev.h"
#include "frameout.h"
#include "machine.h"
#include "privtrap.h"
#include "s5l8702.h"

/* Stubbed runner globals/hooks needed by s5l8702.c without linking cpu.c/machine.c */
int g_frame_presented = 0;
static uint64_t g_test_us = 1000000ull;

/* The click wheel measures its 60 ms press guard and its step spacing on
 * CLOCK_MONOTONIC, because the guest clock stops in wfi, so advancing the fake
 * guest clock is not enough: the harness must spend that time for real. This
 * file failed here at HEAD for exactly that reason. */
static void wheel_wait_us(uint32_t us) {
    struct timespec ts;
    ts.tv_sec = (time_t)(us / 1000000u);
    ts.tv_nsec = (long)(us % 1000000u) * 1000L;
    while (nanosleep(&ts, &ts) != 0) { }
}

static int g_last_bl = -1;
static uint32_t g_last_vol_l = 0, g_last_vol_r = 0;
static uint32_t g_i2s_bytes = 0;
static uint32_t g_last_frame_w = 0, g_last_frame_h = 0;
static uint16_t g_last_px[8];
static uint16_t g_last_fb[320 * 240];
static int g_poweroff_called = 0, g_reboot_called = 0;
static int g_jit_flushes = 0;
static uint8_t g_disk[16384];

void jit_flush(void) { g_jit_flushes++; }
void jit_static_code(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; }
int pv_active(void) { return 0; }
int pv_patch_scan(uint32_t *image, size_t words) { (void)image; (void)words; return 0; }
/* This build links s5l8702.c without hle.c, and the loader now offers the
 * whole-function hooks to a Classic body. pv_active() is 0 here, so the call
 * is never reached; the stub exists so the link does not depend on that. */
int hle_patch(uint32_t *image, size_t words) { (void)image; (void)words; return 0; }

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
    (void)stride; (void)bpp;
    g_last_frame_w = w; g_last_frame_h = h;
    if (px && w * h >= 8u) memcpy(g_last_px, px, sizeof g_last_px);
    if (px && w == 320u && h == 240u) memcpy(g_last_fb, px, sizeof g_last_fb);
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
    /* The scroll checks below are written for one detent of 4 wire units
     * delivered as 4 single-unit steps 4 ms apart, each step moving the reported
     * position by two scan counts, so a detent reads 0,2,4,6,8. Pin the wire
     * shape here so an environment variable on the host cannot change what is
     * asserted; the model documents these as the front-end's contract. */
    setenv("WHEEL_UNITS", "4", 1);
    setenv("WHEEL_PACKET", "1", 1);
    setenv("WHEEL_STEP_US", "4000", 1);
    s5l8702_select(1);
    int p0 = 0;
    (void)s5l8702_init_memory(&p0);
    assert(s5l8702_ram_ptr(0x08400000u, 512u) != NULL);
    struct arm_cpu cpu;
    memset(&cpu, 0, sizeof cpu);
    assert(s5l8702_cp15_op(NULL, &cpu, 0xee100f10u) == 1 && cpu.r[0] == 0x41069265u);

    /* 2a. A refused guest access must leave the ARM926 fault state where the
     * guest reads it: DFAR at CP15 c6,c0 and DFSR at c5,c0. The retail body
     * aborts at `ldr r1,[r1,#40]` with r1=0, so the address its panic screen has
     * to print is 0x28; DFSR bit 11 (WnR) must follow the access direction. */
    {
        /* MRC p15, <op1>, r<rt>, c<crn>, c<crm>, <op2>. Built from the fields
         * rather than written as a literal: a hand-typed word puts crn and rt
         * in the wrong nibbles and then the check "proves" the wrong register. */
#define MRC_CP15(rt, crn, op1, op2, crm) \
        (0xee000000u | ((op1) << 21) | (1u << 20) | ((crn) << 16) | \
         ((rt) << 12) | (15u << 8) | ((op2) << 5) | (crm))
        const uint32_t RD_DFAR = MRC_CP15(0, 6, 0, 0, 0);
        const uint32_t RD_DFSR = MRC_CP15(0, 5, 0, 0, 0);
        struct arm_cpu fc = {0};
        uint32_t v = 0, refused = 0;
        /* The address the retail body's panic would report if the machine
         * refused its null read, then three windows known to be holes. Page 0 is
         * served on this host, so it is a candidate, not an assumption. */
        static const uint32_t cand[] = {0x28u, 0x3CA00000u, 0x3F000000u, 0x20000000u};
        for (unsigned i = 0; i < sizeof cand / sizeof cand[0] && !refused; i++)
            if (s5l8702_mem_read(cand[i], 4, &v) != 0) refused = cand[i];
        assert(refused != 0);                                   /* something is refused */
        int hr = s5l8702_cp15_op(NULL, &fc, RD_DFSR);
        fprintf(stderr, "s5l8702: refused %08x; MRC(DFSR) %08x -> handled=%d r0=%08x\n",
               refused, RD_DFSR, hr, fc.r[0]);
        assert(hr == 1);
        assert(fc.r[0] == 0x00000005u);                         /* translation fault, read */
        int hw = s5l8702_cp15_op(NULL, &fc, RD_DFAR);
        fprintf(stderr, "s5l8702: MRC(DFAR) %08x -> handled=%d r0=%08x (fault address %08x)\n",
               RD_DFAR, hw, fc.r[0], refused);
        assert(hw == 1);
        assert(fc.r[0] == refused);                             /* DFAR is the true address */
        assert(s5l8702_mem_write(refused, 4, 1) != 0);          /* refused write */
        assert(s5l8702_cp15_op(NULL, &fc, RD_DFSR) == 1 && fc.r[0] == 0x00000805u);
        assert(s5l8702_cp15_op(NULL, &fc, RD_DFAR) == 1 && fc.r[0] == refused);
        fprintf(stderr, "s5l8702: data abort reports DFAR %08x, DFSR 0x5 (read) and 0x805 (write)\n",
               refused);
#undef MRC_CP15
    }
    /* 2b. The panic site's guard, demonstrated rather than asserted: it passes
     * on the values the boot run prints and fails on the photographed slot, so
     * a run that reaches the site with a branch in the pointer slot cannot pass
     * unnoticed. */
    {
        static const struct { uint32_t site, slot; int fails; } g[] = {
            {0xe5911028u, 0x0898baecu, 0},   /* the boot run's own observation */
            {0xe5911028u, 0xea000002u, 1},   /* the photographed slot value */
            {0xe5911028u, 0xeb000002u, 1},   /* a branch-link encoding */
            {0xe1a0000du, 0x0898baecu, 1},   /* the unpatched site word */
            {0xe5911028u, 0x00000028u, 1},   /* page 0 IRAM: maps, but is not DRAM */
        };
        for (unsigned i = 0; i < sizeof g / sizeof g[0]; i++) {
            const char *why = s5l8702_panic_site_check(g[i].site, g[i].slot);

            fprintf(stderr, "s5l8702: guard site=%08x slot=%08x -> %s\n",
                    g[i].site, g[i].slot, why ? why : "pass");
            assert((why != NULL) == g[i].fails);
        }
    }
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
    s5l8702_mem_write(0x38300000u, 4, 0x80000da8u);    /* LCDCON[20]=0: packed 2 pixels / 32-bit write */
    s5l8702_mem_write(0x38300040u, 4, 0x22221111u);
    s5l8702_mem_write(0x38300000u, 4, 0x80100db1u);    /* LCDCON[20]=1: 1 pixel / 32-bit write */
    s5l8702_mem_write(0x38300040u, 4, 0x00003333u);
    s5l8702_mem_write(0x38300040u, 4, 0x00004444u);
    s5l8702_mem_write(0x38300000u, 4, 0x80000da8u);    /* restore packed mode */
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_frame_w == 320 && g_last_frame_h == 240 && g_frame_presented == 1);
    assert(s5l8702_presents() == 1);
    assert(g_last_px[0] == 0x1111u && g_last_px[1] == 0x2222u &&
           g_last_px[2] == 0x3333u && g_last_px[3] == 0x4444u);

    /* 5. ClickWheel IRQ 23, hold/click separation, scroll spacing, and TX decoding */
    s5l8702_mem_write(0x38e00010u, 4, 1u << 23);
    s5l8702_wheel_key('M');
    s5l8702_wheel_key(0);                              /* tap release must NOT drop held 'M' */
    fprintf(stderr, "s5l8702: wheel IRQ pending=%d line=%d\n",
            s5l8702_irq_pending(), s5l8702_irq_line());
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 23);
    uint32_t wpkt = 0;
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert((wpkt & 0x800010ffu) == 0x8000101au);
    s5l8702_mem_write(0x3c200014u, 4, 7u);
    assert(s5l8702_irq_pending() == 0);
    wheel_wait_us(70000u); g_test_us += 70000ull;
    s5l8702_wheel_key('m');                            /* delayed release succeeds after 60 ms */
    s5l8702_mem_write(0x3c200014u, 4, 7u);             /* pre-read ack must preserve queued packet */
    assert(s5l8702_irq_pending() == 1);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert((wpkt & 0x80001fffu) == 0x8000001au);
    assert(s5l8702_irq_pending() == 0);

    /* Scrollwheel ('e' -> touch anchor + 4x 2-unit packets -> lift, queued 2nd 'e', and reverse 'q') */
    s5l8702_wheel_key('e');
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert((wpkt & 0x407f00ffu) == 0x4000001au);       /* stationary touch anchor first (pos=0, touch=1) */
    s5l8702_wheel_key('e');                            /* second 'e' queues cleanly behind active gesture */
    assert(s5l8702_irq_pending() == 0);
    for (int i = 1; i <= 4; i++) {
        wheel_wait_us(8500u); g_test_us += 8500ull;
        s5l8702_wheel_poll(g_test_us);
        s5l8702_mem_read(0x3c200018u, 4, &wpkt);
        fprintf(stderr, "s5l8702: scroll step %d pos=%u touch=%u\n", i,
                (wpkt >> 16) & 0x7fu, (wpkt >> 30) & 1u);
        assert(((wpkt >> 16) & 0x7fu) == (uint32_t)(i * 2) && (wpkt & 0x40000000u) != 0);
    }
    wheel_wait_us(85000u); g_test_us += 85000ull;
    s5l8702_wheel_poll(g_test_us);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    fprintf(stderr, "s5l8702: lift1 pkt=%08x pos=%u touch=%u\n", wpkt,
            (wpkt >> 16) & 0x7fu, (wpkt >> 30) & 1u);
    assert(((wpkt >> 16) & 0x7fu) == 8u && (wpkt & 0x40000000u) == 0u); /* lift clears touch at pos=8 */

    /* One step later, queued second 'e' starts a fresh gesture at pos=8 -> pos=16 */
    wheel_wait_us(8500u); g_test_us += 8500ull;
    s5l8702_wheel_poll(g_test_us);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(((wpkt >> 16) & 0x7fu) == 8u && (wpkt & 0x40000000u) != 0);
    for (int i = 1; i <= 4; i++) {
        wheel_wait_us(8500u); g_test_us += 8500ull;
        s5l8702_wheel_poll(g_test_us);
        s5l8702_mem_read(0x3c200018u, 4, &wpkt);
        assert(((wpkt >> 16) & 0x7fu) == (uint32_t)(8 + i * 2) && (wpkt & 0x40000000u) != 0);
    }
    wheel_wait_us(85000u); g_test_us += 85000ull;
    s5l8702_wheel_poll(g_test_us);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(((wpkt >> 16) & 0x7fu) == 16u && (wpkt & 0x40000000u) == 0u);

    /* Reverse turn ('q') steps cleanly from pos=16 back to pos=8 and lifts */
    wheel_wait_us(8500u); g_test_us += 8500ull;
    s5l8702_wheel_poll(g_test_us);
    s5l8702_wheel_key('q');
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(((wpkt >> 16) & 0x7fu) == 16u && (wpkt & 0x40000000u) != 0);
    for (int i = 1; i <= 4; i++) {
        wheel_wait_us(8500u); g_test_us += 8500ull;
        s5l8702_wheel_poll(g_test_us);
        s5l8702_mem_read(0x3c200018u, 4, &wpkt);
        assert(((wpkt >> 16) & 0x7fu) == (uint32_t)(16 - i * 2) && (wpkt & 0x40000000u) != 0);
    }
    wheel_wait_us(85000u); g_test_us += 85000ull;
    s5l8702_wheel_poll(g_test_us);
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    assert(((wpkt >> 16) & 0x7fu) == 8u && (wpkt & 0x40000000u) == 0u);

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

    /* 6. Hold switch PMU 0x85/0x87 + EIC group 3 (VIC0 line 3) + Standby wakeup */
    uint8_t dummy_direct[1u << 16];
    s5l8702_update_direct(dummy_direct, 0);
    /* The direct map covers what this process mapped: the ARM build maps IRAM
     * at 0x2000 even when page 0 is denied, a host build has no mapping there
     * and reads IRAM through the backing store, so the block is not direct. The
     * model states that in s5l8702_update_direct(); assert the build's own
     * contract and prove the host still reaches the same bytes. */
#if defined(__arm__)
    assert(dummy_direct[0] == 1u);
#else
    assert(dummy_direct[0] == 0u);
    assert(s5l8702_ram_ptr(0x2000u, 4u) != NULL);      /* IRAM is reachable anyway */
#endif

    s5l8702_mem_write(0x38e00014u, 4, 0xffffffffu);    /* clear VIC0 enables */
    s5l8702_mem_write(0x38e00010u, 4, (1u << 3) | (1u << 21)); /* enable VIC0 line 3 (EIC) & 21 (I2C0) */
    s5l8702_mem_write(0x39a000ccu, 4, 1u << 3);        /* enable EIC pin 123 (group 3, reg 3, bit 3) */
    uint32_t g144 = 0, eic_pend = 0;
    s5l8702_set_hold(1);
    s5l8702_mem_read(0x3cf00144u, 4, &g144);
    assert((g144 >> 6) & 1u);                         /* pin 86 media-present stays independent */
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 3);
    s5l8702_mem_read(0x39a000acu, 4, &eic_pend);
    assert((eic_pend & (1u << 3)) != 0u);
    s5l8702_mem_write(0x39a000acu, 4, 1u << 3);        /* W1C clears pending EIC bit and drops VIC0 line 3 */
    assert(s5l8702_irq_pending() == 0);
    /* Verify PMU 0x87 == 0x00 and PMU 0x85 == 0x02 (clear-on-read) via I2C0 read */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x85u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, (0x73u << 1) | 1u);
    s5l8702_mem_write(0x3c600004u, 4, 0xb0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600000u, 4, 0x114u);        /* ACK off -> last read byte */
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    uint32_t pmu85 = 0;
    s5l8702_mem_read(0x3c60000cu, 4, &pmu85);
    assert((pmu85 & 0xffu) == 0x02u);                  /* hold change flag in INT6 */
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0x90u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    s5l8702_set_hold(0);
    s5l8702_mem_write(0x39a000acu, 4, 1u << 3);        /* clear hold-off EIC edge */
    /* Masked-wheel WFI standby wakeup via EIC line 3 */
    struct arm_cpu wfi_cpu;
    memset(&wfi_cpu, 0, sizeof wfi_cpu);
    s5l8702_mem_write(0x38e00014u, 4, 0xffffffffu);
    s5l8702_mem_write(0x38e00010u, 4, (1u << 3) | (1u << 19));
    assert(s5l8702_cp15_op(NULL, &wfi_cpu, 0xee070f90u) == 1); /* WFI */
    assert(s5l8702_sleeping() == 1);
    s5l8702_wheel_key('M');
    s5l8702_wheel_key('m');
    assert(s5l8702_sleeping() == 0);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 3);
    s5l8702_mem_write(0x39a000acu, 4, 1u << 3);
    s5l8702_mem_write(0x38e00014u, 4, 0xffffffffu);
    /* Clear IRQ_WHEEL FIFO left from 'M' so subsequent I2C tests remain isolated */
    s5l8702_mem_read(0x3c200018u, 4, &wpkt);
    s5l8702_mem_write(0x3c200014u, 4, 7u);
    /* Restore VIC0 IRQ 21 enable */
    s5l8702_mem_write(0x38e00010u, 4, 1u << 21);

    /* Battery telemetry message updates PMU ADC 0x55/0x57 & MBCS1 0x4b */
    const char *batt_msg = "%050c";
    for (int i = 0; batt_msg[i]; i++) s5l8702_wheel_key(batt_msg[i]);

    /* Write I2C0 0x73 reg 0x28 = 0x3f -> max backlight (32), deferred IRQ 21, no double-step */
    s5l8702_mem_write(0x38e00010u, 4, 1u << 21);       /* enable VIC0 IRQ 21 */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull;
    uint32_t iic_con = 0;
    s5l8702_mem_read(0x3c600000u, 4, &iic_con);        /* polling IICCON delivers byte-done bit 4 */
    assert((iic_con & 0x10u) == 0x10u);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 21);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    assert(s5l8702_irq_pending() == 0);
    /* Write reg 0x28 -> 0x3f; ACK_GEN change without GO (bit 4) and secondary GO while armed must not step */
    s5l8702_mem_write(0x3c60000cu, 4, 0x28u);
    s5l8702_mem_write(0x3c600000u, 4, 0x104u);         /* bit 4 clear: no step */
    s5l8702_mem_read(0x3c600000u, 4, &iic_con);
    assert((iic_con & 0x10u) == 0x10u);                /* still byte_done */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* GO (bit 4 set): latch reg 0x28 */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* secondary GO while armed: no double-step */
    g_test_us += 300ull;
    s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x3fu);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* GO: write data 0x3f to PMU reg 0x28 */
    g_test_us += 300ull;
    s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
    assert(g_last_bl == 32);

    /* Attempted writes to read-only PMU status/ADC registers (0x12 OOCSTAT, 0x57 ADCS3) must not corrupt them */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x12u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x12u);          /* bogus overwrite of OOCSTAT 0x12 */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    /* Read PMU 0x12 -> 0xe1; verify pointer survives an interleaved reg write (0x28 -> 0x20) */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x55u);          /* set pointer to ADCS1 (0x55) */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);          /* STOP: pointer stays at 0x55 */
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    /* Interleaved PMU write to 0x28 must restore previous 0x55 pointer on STOP */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x28u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x20u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    s5l8702_mem_write(0x3c60000cu, 4, (0x73u << 1) | 1u);
    s5l8702_mem_write(0x3c600004u, 4, 0xb0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x1100u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* read 0x55 -> 0xff */
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    uint32_t adc_hi = 0;
    s5l8702_mem_read(0x3c60000cu, 4, &adc_hi);
    assert(adc_hi == 0xffu);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c600004u, 4, 0x90u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    /* Read PMU 0x12 -> must still be healthy 0xe1 */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x12u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, (0x73u << 1) | 1u);
    s5l8702_mem_write(0x3c600004u, 4, 0xb0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x1100u);
    s5l8702_mem_write(0x3c600000u, 4, 0x114u);         /* GO without ACK_GEN on last byte */
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    uint32_t oocstat = 0;
    s5l8702_mem_read(0x3c60000cu, 4, &oocstat);
    /* The machine boots with a cable on the connector, as the power chip leaves
     * EXT2ON2R latched, so OOCSTAT carries the four health bits 0xe1 plus bit 2
     * (external power) = 0xe5. A run with no cable reads 0xe1; the healthy half
     * is asserted on its own so this stays about the chip, not the cable. */
    fprintf(stderr, "s5l8702: OOCSTAT 0x%02x\n", oocstat & 0xffu);
    assert((oocstat & 0xe1u) == 0xe1u);
    assert((oocstat & 0x04u) != 0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c600004u, 4, 0x90u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);

    /* Write I2C0 0x4A reg 0x1A = 0x80 -> HP left muted */
    s5l8702_mem_write(0x3c60000cu, 4, 0x4au << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c60000cu, 4, 0x1au);
    s5l8702_mem_write(0x3c600000u, 4, 0x10u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c60000cu, 4, 0x80u);
    s5l8702_mem_write(0x3c600000u, 4, 0x10u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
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
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x1au);
    s5l8702_mem_write(0x3c600000u, 4, 0x10u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x68u);          /* -24 dB (240 cB) */
    s5l8702_mem_write(0x3c600000u, 4, 0x10u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600004u, 4, 0xc0u);          /* STOP */
    s5l8702_mem_read(0x3c600020u, 4, &st2_pre);
    assert((st2_pre & 0x2000u) == 0x2000u && g_last_vol_l == 240u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);

    /* I2C0 premature-window immunity: clearing IICSTAT2 during the 250 us
     * transfer window after IICCON GO must not wipe the in-flight byte. */
    s5l8702_mem_write(0x3c60000cu, 4, 0x73u << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x28u);
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);         /* GO: start reg-index byte */
    g_test_us += 50ull; s5l8702_tick(g_test_us);       /* inside 250 us latency window */
    assert(s5l8702_irq_pending() == 0);
    s5l8702_mem_write(0x3c600020u, 4, 0x3f00u);        /* trailing ISR clear */
    g_test_us += 250ull; s5l8702_tick(g_test_us);      /* completes past 250 us total */
    s5l8702_mem_read(0x3c600000u, 4, &iic_con);
    assert((iic_con & 0x10u) == 0x10u);
    assert(s5l8702_irq_pending() == 1 && s5l8702_irq_line() == 21);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
    assert(s5l8702_irq_pending() == 0);

    /* CS42L55 (0x4A) MAP bit 7 (0x80 INCR) auto-increments across 0x1a/0x1b volume pair. */
    g_last_vol_l = 0u;
    g_last_vol_r = 0u;
    s5l8702_mem_write(0x3c60000cu, 4, 0x4au << 1);
    s5l8702_mem_write(0x3c600004u, 4, 0xf0u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x2100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x9au);          /* reg 0x1a | 0x80 (INCR) */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x68u);          /* 0x1a = -24 dB */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c60000cu, 4, 0x68u);          /* 0x1b = -24 dB */
    s5l8702_mem_write(0x3c600000u, 4, 0x194u);
    g_test_us += 300ull; s5l8702_tick(g_test_us);
    s5l8702_mem_write(0x3c600020u, 4, 0x0100u);
    s5l8702_mem_write(0x3c600004u, 4, 0xd0u);
    s5l8702_mem_write(0x3c600020u, 4, 0x2000u);
    assert(g_last_vol_l == 240u && g_last_vol_r == 240u);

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
    /* CE-ATA reports 512-byte ATA logical sectors while USB MSC helpers derive
     * the 4 KiB volume block size from the 4K-unit MBR partition layout. */
    assert(s5l8702_disk_block_bytes() == 4096u);
    assert(ata_w106 == 0x4000u && ata_w117 == 256u);
    s5l8702_mem_write(0x38700010u, 4, 0x05u);
    assert(s5l8702_irq_pending() == 0);

    /* 7b. Byte-width ATA status (+0x70 -> +0x7c) + SBUF (+0x88, CFG bit 12) DMA read */
    /* ATA LBA 8 addresses byte offset 8 * 512 = 4096 (8 x 512-byte sectors) and updates ATA_XFR_CNT. */
    for (uint32_t i = 0; i < 4096u; i++) g_disk[4096u + i] = (uint8_t)(i ^ 0x5au);
    s5l8702_mem_write(0x3870005cu, 4, 8u);             /* sector count: 8 x 512 B */
    s5l8702_mem_write(0x38700060u, 4, 8u);             /* LBA 8 -> byte 4096 */
    s5l8702_mem_write(0x38700064u, 4, 0u);
    s5l8702_mem_write(0x38700068u, 4, 0u);
    s5l8702_mem_write(0x3870006cu, 4, 0x40u);
    s5l8702_mem_write(0x38700070u, 1, 0xc8u);          /* READ DMA */
    uint32_t st_b0 = 0, st_b1 = 0;
    s5l8702_mem_read(0x38700070u, 1, &st_b0);
    s5l8702_mem_read(0x3870007cu, 1, &st_b1);
    assert((st_b0 & 0xdfu) == 0x58u && (st_b1 & 0xdfu) == 0x58u);
    s5l8702_mem_write(0x38700088u, 4, 0x08400000u);    /* SBUF */
    s5l8702_mem_write(0x38700034u, 4, 4095u);          /* 4096 bytes = 8 x 512-byte sectors */
    s5l8702_mem_write(0x38700018u, 4, 0x1400u);        /* CFG: SBUF bit 12 | READ */
    s5l8702_mem_write(0x38700008u, 4, 1u);             /* start DMA */
    uint32_t dma_word = 0, xfr_cnt = 0;
    s5l8702_mem_read(0x08400000u, 4, &dma_word);
    s5l8702_mem_read(0x38700038u, 4, &xfr_cnt);
    assert(dma_word == (0x5au | (0x5bu << 8) | (0x58u << 16) | (0x59u << 24)));
    assert(xfr_cnt == 4096u);
    s5l8702_mem_write(0x38700010u, 4, 0x05u);
    assert(s5l8702_irq_pending() == 0);

    /* 7c. Multi-chunk CE-ATA DMA read under one READ DMA command (16 sectors = 8 + 8) */
    for (uint32_t i = 0; i < 4096u; i++) g_disk[8192u + i] = (uint8_t)(i ^ 0xa5u);
    s5l8702_mem_write(0x3870005cu, 4, 16u);            /* 16 x 512 B sectors starting at LBA 8 */
    s5l8702_mem_write(0x38700060u, 4, 8u);
    s5l8702_mem_write(0x38700064u, 4, 0u);
    s5l8702_mem_write(0x38700068u, 4, 0u);
    s5l8702_mem_write(0x3870006cu, 4, 0x40u);
    s5l8702_mem_write(0x38700070u, 1, 0xc8u);          /* READ DMA */
    s5l8702_mem_write(0x38700010u, 4, 0x05u);
    s5l8702_mem_write(0x38700088u, 4, 0x08400000u);
    s5l8702_mem_write(0x38700034u, 4, 4095u);          /* chunk 1: LBAs 8..15 (byte 4096) */
    s5l8702_mem_write(0x38700008u, 4, 1u);
    s5l8702_mem_write(0x38700010u, 4, 0x05u);
    s5l8702_mem_write(0x38700088u, 4, 0x08401000u);
    s5l8702_mem_write(0x38700034u, 4, 4095u);          /* chunk 2: LBAs 16..23 (byte 8192) */
    s5l8702_mem_write(0x38700008u, 4, 1u);
    uint32_t chunk1_w = 0, chunk2_w = 0;
    s5l8702_mem_read(0x08400000u, 4, &chunk1_w);
    s5l8702_mem_read(0x08401000u, 4, &chunk2_w);
    assert(chunk1_w == (0x5au | (0x5bu << 8) | (0x58u << 16) | (0x59u << 24)));
    assert(chunk2_w == (0xa5u | (0xa4u << 8) | (0xa7u << 16) | (0xa6u << 24)));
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

    /* 9. S5L8702 DISP composer: BG+0x24, Z-order+0xD4, stage blend+0xD8..0xE8, formats 4..7 */
    uint8_t *fb_l0 = s5l8702_ram_ptr(0x08500000u, 320u * 240u * 4u);
    uint8_t *fb_l1 = s5l8702_ram_ptr(0x08600000u, 320u * 240u * 4u);
    assert(fb_l0 && fb_l1);
    /* Layer 0 (group 0): 4x4 ARGB8888 (fmt=7) — px(0,0) transparent, px(1,0) solid blue */
    memset(fb_l0, 0, 320u * 4u);
    ((uint32_t *)fb_l0)[0] = 0x00000000u;              /* transparent -> should reveal DISP+0x24 */
    ((uint32_t *)fb_l0)[1] = 0xff0000ffu;              /* opaque pure blue -> 0x001F */
    /* Layer 1 (group 1): 4x4 XRGB8888 (fmt=6) — top byte 0x00 must still draw opaque red */
    ((uint32_t *)fb_l1)[0] = 0x00ff0000u;              /* red -> 0xF800 */
    ((uint32_t *)fb_l1)[1] = 0x0000ff00u;              /* green -> 0x07E0 */

    s5l8702_mem_write(0x38900024u, 4, 0x00ffffffu);    /* hardware white background */
    s5l8702_mem_write(0x389000d4u, 4, 0u);             /* stage_map[0] = {1, 2, 0}: group 0 on top */
    s5l8702_mem_write(0x389000d8u, 4, (1u << 28) | 0xffu); /* stage 0: opaque (src=1,dst=0) */
    s5l8702_mem_write(0x389000e8u, 4, (5u << 28) | (4u << 12) | 0xffu); /* stage 2: per-pixel alpha */

    s5l8702_mem_write(0x38900058u, 4, 8u);             /* L0 stride = 8B */
    s5l8702_mem_write(0x3890005cu, 4, 7u << 8);        /* L0 fmt = ARGB8888 */
    s5l8702_mem_write(0x38900060u, 4, 0x08500000u);
    s5l8702_mem_write(0x38900064u, 4, (2u << 16) | 1u); /* L0 2x1 */
    s5l8702_mem_write(0x3890006cu, 4, (10u << 16) | 10u);

    s5l8702_mem_write(0x38900070u, 4, 8u);             /* L1 stride = 8B */
    s5l8702_mem_write(0x38900074u, 4, 6u << 8);        /* L1 fmt = XRGB8888 */
    s5l8702_mem_write(0x38900078u, 4, 0x08600000u);
    s5l8702_mem_write(0x3890007cu, 4, (2u << 16) | 1u); /* L1 2x1 at (10,10) */
    s5l8702_mem_write(0x38900084u, 4, (10u << 16) | 10u);

    s5l8702_mem_write(0x38900008u, 4, (1u << 6) | (1u << 5)); /* enable L0 + L1 */
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_fb[0] == 0xffffu);                   /* outside layers = white BG */
    assert(g_last_fb[10 * 320 + 10] == 0xf800u);       /* L0 transparent -> reveals XRGB8888 L1 red */
    assert(g_last_fb[10 * 320 + 11] == 0x001fu);       /* L0 opaque blue wins over L1 green */

    /* Reverse Z-order (stage_map[2] = {0, 2, 1}: group 1 in front of group 0) */
    s5l8702_mem_write(0x389000d4u, 4, 2u);
    s5l8702_mem_write(0x389000d8u, 4, (5u << 28) | (4u << 12) | 0xffu); /* stage 0: L0 pixel alpha */
    s5l8702_mem_write(0x389000e8u, 4, (1u << 28) | 0xffu);              /* stage 2: L1 opaque */
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_fb[10 * 320 + 11] == 0x07e0u);       /* L1 green now on top of L0 blue */

    /* Stage blend (src=9, dst=8) constant global alpha over white BG using RGB565 */
    ((uint16_t *)fb_l1)[0] = 0x0000u;                  /* black RGB565 at 50% alpha over white */
    s5l8702_mem_write(0x38900070u, 4, 4u);
    s5l8702_mem_write(0x38900074u, 4, 2u << 8);        /* fmt=2 RGB565 */
    s5l8702_mem_write(0x38900008u, 4, (1u << 5));      /* L1 only */
    s5l8702_mem_write(0x389000d4u, 4, 0u);             /* group 1 at stage 0 (0xD8) */
    s5l8702_mem_write(0x389000d8u, 4, (9u << 28) | (8u << 12) | 128u);
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    uint16_t mid_px = g_last_fb[10 * 320 + 10];
    assert(((mid_px >> 11) & 0x1fu) >= 14u && ((mid_px >> 11) & 0x1fu) <= 17u);

    /* Formats 4 (ARGB1555) & 5 (ARGB4444) */
    ((uint16_t *)fb_l1)[0] = 0x0000u;                  /* ARGB1555 alpha=0 -> reveal white BG */
    ((uint16_t *)fb_l1)[1] = 0xfc00u;                  /* ARGB1555 alpha=1 pure red -> 0xF800 */
    s5l8702_mem_write(0x38900074u, 4, 4u << 8);
    s5l8702_mem_write(0x389000d8u, 4, (5u << 28) | (4u << 12) | 0xffu);
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_fb[10 * 320 + 10] == 0xffffu && g_last_fb[10 * 320 + 11] == 0xf800u);
    ((uint16_t *)fb_l1)[0] = 0xf0f0u;                  /* ARGB4444 alpha=15 pure green -> 0x07E0 */
    ((uint16_t *)fb_l1)[1] = 0x0f0fu;                  /* ARGB4444 alpha=0 -> white BG */
    s5l8702_mem_write(0x38900074u, 4, 5u << 8);
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_fb[10 * 320 + 10] == 0x07e0u && g_last_fb[10 * 320 + 11] == 0xffffu);

    /* Stage blend (src=0, dst=1) hides stage and shows BG cleanly */
    s5l8702_mem_write(0x389000d8u, 4, (0u << 28) | (1u << 12));
    g_test_us += 20000ull;
    s5l8702_frame_poll(g_test_us);
    assert(g_last_fb[10 * 320 + 10] == 0xffffu);
    s5l8702_mem_write(0x38900008u, 4, 0u);             /* restore DISP off */

    /* 10. In-RAM read-only ATA overlay keeps writes coherent without modifying g_disk */
    uint8_t ro_w[4096], ro_r[4096], orig_zero[4096];
    memcpy(orig_zero, g_disk, sizeof orig_zero);
    memset(ro_w, 0x5au, sizeof ro_w);
    ro_w[0] = 0xebu; ro_w[510] = 0x55u; ro_w[511] = 0xaau;
    setenv("DISK_RO_OVERLAY", "1", 1);
    s5l8702_disk_write(0, 1, ro_w);
    unsetenv("DISK_RO_OVERLAY");
    assert(memcmp(g_disk, orig_zero, sizeof orig_zero) == 0); /* backing disk untouched */
    memset(ro_r, 0, sizeof ro_r);
    s5l8702_disk_read(0, 1, ro_r);
    assert(memcmp(ro_r, ro_w, sizeof ro_w) == 0);             /* session reads back overlay */

    puts("s5l8702 unit tests: PASS");
    /* The device-controller window counter is the only evidence that tells a
     * guest which never started its USB stack from a model that stalled it, so
     * it has to follow the bus. */
    {
        unsigned rd0 = s5l8702_usb_window_accesses(0);
        unsigned wr0 = s5l8702_usb_window_accesses(1);

        s5l8702_mem_write(0x38400000u, 4, 0x00000001u);
        s5l8702_mem_read(0x38400000u, 4, &t_a);
        assert(s5l8702_usb_window_accesses(1) == wr0 + 1);
        assert(s5l8702_usb_window_accesses(0) == rd0 + 1);
    }
    return 0;
}
