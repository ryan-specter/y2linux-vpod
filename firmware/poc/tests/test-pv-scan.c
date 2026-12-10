/* Host unit test for pv_patch_scan(), pv_is_entry(), pv_emulate(), and pv_trap().
 * Verifies all 9 ARM leaf CPSR IRQ helper opcode patterns without firmware-name branching.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "armemu.h"
#include "pv.h"
#include "vcpu.h"

/* Minimal HLE stubs so pv.c links cleanly without the whole runner. */
uint32_t hle_trap_word(unsigned index) { return 0xe7fde000u | (index & 0xffu); }
int hle_run(uint32_t pc, struct arm_cpu *c) { (void)pc; (void)c; return 0; }

static uint8_t g_ram[4096];

static int bus_read(void *ctx, uint32_t addr, int size, uint32_t *out) {
    (void)ctx;
    if (addr + (uint32_t)size > sizeof g_ram) return -1;
    uint32_t v = 0;
    memcpy(&v, g_ram + addr, (size_t)size);
    *out = v;
    return 0;
}

static int bus_write(void *ctx, uint32_t addr, int size, uint32_t val) {
    (void)ctx;
    if (addr + (uint32_t)size > sizeof g_ram) return -1;
    memcpy(g_ram + addr, &val, (size_t)size);
    return 0;
}

static void assert_pv_flags(const uint32_t *code, size_t n, uint32_t expected_stub,
                            uint32_t lr, void (*check)(struct vcpu *, struct arm_cpu *, const struct arm_bus *)) {
    uint32_t buf[16];
    struct vcpu v;
    struct arm_cpu c;
    struct arm_bus bus = { .read = bus_read, .write = bus_write, .ctx = NULL };

    memcpy(buf, code, n * sizeof(uint32_t));
    assert(pv_patch_scan(buf, n) == 1);
    assert(buf[0] == 0xe51ff004u);
    assert(buf[1] == expected_stub);
    assert(pv_is_entry(expected_stub) == 1);
    assert(pv_is_entry(expected_stub + 4u) == 0);

    vcpu_reset(&v, VCPU_SVC);
    memset(&c, 0, sizeof c);
    c.cpsr = ARM_CPSR_N | ARM_CPSR_C; /* NZCV = 1010 -> must survive non-cmp helpers */
    c.r[14] = lr;
    c.r[15] = expected_stub;
    check(&v, &c, &bus);
}

static void chk_if_disable(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    assert(pv_emulate(v, c, bus) == 1);
    assert(c->r[0] == 0u && v->ctl == (VCPU_I | VCPU_F));
    assert((c->cpsr & 0xf0000000u) == (ARM_CPSR_N | ARM_CPSR_C));
    assert(c->r[15] == c->r[14]);
}

static void chk_if_restore(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    v->ctl = VCPU_I | VCPU_F;
    c->r[0] = 0u;
    assert(pv_emulate(v, c, bus) == 1);
    assert(v->ctl == 0u && (c->cpsr & 0xf0000000u) == (ARM_CPSR_N | ARM_CPSR_C));
    assert(c->r[15] == c->r[14]);
}

static void chk_irq_enabled(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    assert(pv_emulate(v, c, bus) == 1);
    assert(c->r[0] == 1u);
    assert((c->cpsr & 0xf0000000u) == (ARM_CPSR_N | ARM_CPSR_C));
}

static void chk_in_int(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    v->mode = VCPU_IRQ;
    assert(pv_emulate(v, c, bus) == 1);
    assert(c->r[0] == VCPU_IRQ);
    assert((c->cpsr & ARM_CPSR_Z) != 0);
}

static void chk_if_disable_ptr(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    v->ctl = VCPU_F;
    c->r[0] = 64u;
    assert(pv_emulate(v, c, bus) == 1);
    uint32_t saved = 0;
    memcpy(&saved, g_ram + 64u, 4u);
    assert(saved == VCPU_F && v->ctl == (VCPU_I | VCPU_F));
    assert((c->cpsr & 0xf0000000u) == (ARM_CPSR_N | ARM_CPSR_C));
}

static void chk_if_disable_full(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    assert(pv_emulate(v, c, bus) == 1);
    assert(c->r[0] == ((ARM_CPSR_N | ARM_CPSR_C) | VCPU_SVC));
    assert(v->ctl == (VCPU_I | VCPU_F));
}

static void chk_rb_save(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    assert(pv_emulate(v, c, bus) == 1);
    assert(c->r[0] == ((ARM_CPSR_N | ARM_CPSR_C) | VCPU_SVC));
    assert(v->ctl == VCPU_I); /* Rockbox IRQ save masks I only, not F */
}

static void chk_rb_off(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    assert(pv_emulate(v, c, bus) == 1);
    assert(v->ctl == VCPU_I);
    assert((c->cpsr & 0xf0000000u) == (ARM_CPSR_N | ARM_CPSR_C));
}

static void chk_rb_on(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    v->ctl = VCPU_I | VCPU_F;
    assert(pv_emulate(v, c, bus) == 1);
    assert(v->ctl == VCPU_F); /* clears I, leaves F untouched */
    assert((c->cpsr & 0xf0000000u) == (ARM_CPSR_N | ARM_CPSR_C));
}

int main(void) {
    if (pv_init() != 0) {
        fprintf(stderr, "pv_init unavailable at 0x%08x; skipping mmap checks\n", PV_BASE);
        return 0;
    }
    assert(pv_active() == 1);

    static const uint32_t p1[] = { 0xe10f1000u, 0xe20100c0u, 0xe38110c0u, 0xe121f001u, 0xe12fff1eu };
    static const uint32_t p2[] = { 0xe10f1000u, 0xe3c110c0u, 0xe1810000u, 0xe121f000u, 0xe12fff1eu };
    static const uint32_t p3[] = { 0xe10f0000u, 0xe3a01001u, 0xe1c103a0u, 0xe12fff1eu };
    static const uint32_t p4[] = { 0xe10f0000u, 0xe200101fu, 0xe3510011u, 0x13510012u, 0xe3a00000u, 0x01a00001u, 0xe12fff1eu };
    static const uint32_t p5[] = { 0xe10f1000u, 0xe20120c0u, 0xe38110c0u, 0xe5802000u, 0xe121f001u, 0xe12fff1eu };
    static const uint32_t p6[] = { 0xe10f0000u, 0xe38010c0u, 0xe121f001u, 0xe12fff1eu };
    static const uint32_t p7[] = { 0xe10f0000u, 0xe3803080u, 0xe121f003u, 0xe12fff1eu };
    static const uint32_t p8[] = { 0xe10f3000u, 0xe3833080u, 0xe121f003u, 0xe12fff1eu };
    static const uint32_t p9[] = { 0xe10f3000u, 0xe3c33080u, 0xe121f003u, 0xe12fff1eu };

    assert_pv_flags(p1, 5, PV_IF_DISABLE,      0x08001000u, chk_if_disable);
    assert_pv_flags(p2, 5, PV_IF_RESTORE,      0x08001004u, chk_if_restore);
    assert_pv_flags(p3, 4, PV_IRQ_ENABLED,     0x08001008u, chk_irq_enabled);
    assert_pv_flags(p4, 7, PV_IN_INT,          0x0800100cu, chk_in_int);
    assert_pv_flags(p5, 6, PV_IF_DISABLE_PTR,  0x08001010u, chk_if_disable_ptr);
    assert_pv_flags(p6, 4, PV_IF_DISABLE_FULL, 0x08001014u, chk_if_disable_full);
    assert_pv_flags(p7, 4, PV_RB_IRQ_SAVE,     0x08001018u, chk_rb_save);
    assert_pv_flags(p8, 4, PV_RB_IRQ_OFF,      0x0800101cu, chk_rb_off);
    assert_pv_flags(p9, 4, PV_RB_IRQ_ON,       0x08001020u, chk_rb_on);

    /* Verify pv_trap() handles newly enabled IRQ deliver traps cleanly. */
    struct vcpu v;
    struct arm_cpu c;
    struct arm_bus bus = { .read = bus_read, .write = bus_write, .ctx = NULL };
    vcpu_reset(&v, VCPU_SVC);
    memset(&c, 0, sizeof c);
    c.r[14] = 0x08002220u;
    c.r[15] = PV_IF_RESTORE + 22u * 4u;
    assert(pv_trap(&v, &c, &bus) == 1 && c.r[15] == 0x08002220u && !(c.cpsr & ARM_CPSR_T));

    c.r[14] = 0x08003333u;
    c.r[15] = PV_RB_IRQ_ON + 14u * 4u;
    assert(pv_trap(&v, &c, &bus) == 1 && c.r[15] == 0x08003332u && (c.cpsr & ARM_CPSR_T));

    /* Verify Thumb interworking bx lr inside pv_emulate() sets CPSR.T and clears bit 0. */
    vcpu_reset(&v, VCPU_SVC);
    memset(&c, 0, sizeof c);
    c.r[14] = 0x0be4a8e7u;
    c.r[15] = PV_IF_DISABLE_FULL;
    assert(pv_emulate(&v, &c, &bus) == 1 && c.r[15] == 0x0be4a8e6u && (c.cpsr & ARM_CPSR_T));

    puts("pv-scan unit tests: PASS");
    return 0;
}
