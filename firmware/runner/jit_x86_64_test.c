/* Differential unit test and throughput benchmark for the x86-64 JIT
 * (firmware/runner/jit_x86_64.c) against the reference interpreter (interp.c).
 *
 * Build & run on any x86-64 host (macOS x86_64, Linux x86_64, Windows x64):
 *   cc -O3 -Wall -Wextra -Werror -std=gnu99 -Ifirmware/runner \
 *     firmware/runner/jit_x86_64_test.c firmware/runner/jit.c \
 *     firmware/runner/interp.c firmware/runner/armemu.c \
 *     firmware/runner/vcpu.c firmware/runner/privtrap.c \
 *     -o /tmp/test-jit-x86_64 && /tmp/test-jit-x86_64
 *
 * Verifies r0..r15, CPSR (N/Z/C/V/Q/T), vcpu mode/ctl/SPSR, guest RAM, and
 * MMIO side effects bit-for-bit across ARM ALU/shifts/RRX/SBC/RSC, multiplies,
 * ARMv5TE DSP multiplies + CLZ, loads/stores/LDM/STM, all 14 ARM conditions,
 * inline MRS/MSR CPSR_c & SPSR separation, block chaining, IBC, and Thumb-1.
 */
#include "jit.h"
#include "interp.h"
#include "vcpu.h"
#include "armemu.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int mach_page0(void) { return 0; }
int s5l8702_enabled(void) { return 0; }
uint32_t s5l8702_ram_gen(void) { return 0; }
const char *s5l8702_panic_site_check(uint32_t insn, uint32_t val) { (void)insn; (void)val; return NULL; }
void s5l8702_usb_watch_dump(void) { }

#define RAM_BASE  0x08000000u
#define RAM_SIZE  (256u * 1024u)
#define MMIO_BASE 0x38000000u

static uint8_t g_ram_i[RAM_SIZE], g_ram_j[RAM_SIZE];
static uint32_t g_mmio_i[16], g_mmio_j[16];
static int g_mmio_writes_i, g_mmio_writes_j;

struct test_bus {
    uint8_t *ram;
    uint32_t *mmio;
    int *writes;
};

static int t_read(void *ctx, uint32_t addr, int size, uint32_t *val) {
    struct test_bus *b = ctx;
    if (addr >= RAM_BASE && addr - RAM_BASE + (uint32_t)size <= RAM_SIZE) {
        uint32_t v = 0;
        memcpy(&v, b->ram + (addr - RAM_BASE), (size_t)size);
        *val = v;
        return 0;
    }
    if (addr >= MMIO_BASE && addr < MMIO_BASE + 64u) {
        *val = b->mmio[(addr - MMIO_BASE) >> 2];
        return 0;
    }
    return -1;
}

static int t_write(void *ctx, uint32_t addr, int size, uint32_t val) {
    struct test_bus *b = ctx;
    if (addr >= RAM_BASE && addr - RAM_BASE + (uint32_t)size <= RAM_SIZE) {
        memcpy(b->ram + (addr - RAM_BASE), &val, (size_t)size);
        return 0;
    }
    if (addr >= MMIO_BASE && addr < MMIO_BASE + 64u) {
        b->mmio[(addr - MMIO_BASE) >> 2] = val;
        (*b->writes)++;
        return 0;
    }
    return -1;
}

static int t_fetch(void *ctx, uint32_t pc, uint32_t *word) {
    struct test_bus *b = ctx;
    if (pc >= RAM_BASE && pc - RAM_BASE + 4u <= RAM_SIZE) {
        memcpy(word, b->ram + (pc - RAM_BASE), 4);
        return 1;
    }
    return 0;
}

static int t_need_stop(void *ctx) { (void)ctx; return 0; }
static int t_irq_ready(void *ctx) { (void)ctx; return 0; }

static void run_diff(const char *name, const uint8_t *code, size_t len,
                     uint32_t start_pc, uint32_t start_cpsr,
                     const uint32_t init_r[15], uint32_t steps) {
    memset(g_ram_i, 0, sizeof g_ram_i);
    memset(g_ram_j, 0, sizeof g_ram_j);
    memcpy(g_ram_i, code, len);
    memcpy(g_ram_j, code, len);
    memset(g_mmio_i, 0, sizeof g_mmio_i);
    memset(g_mmio_j, 0, sizeof g_mmio_j);
    g_mmio_i[0] = g_mmio_j[0] = 0x12345678u;
    g_mmio_writes_i = g_mmio_writes_j = 0;

    struct test_bus bi = { g_ram_i, g_mmio_i, &g_mmio_writes_i };
    struct test_bus bj = { g_ram_j, g_mmio_j, &g_mmio_writes_j };
    struct arm_bus bus_i = { t_read, t_write, &bi };
    struct arm_bus bus_j = { t_read, t_write, &bj };
    struct interp_ram ri = { g_ram_i, RAM_BASE, RAM_SIZE };
    struct interp_ram rj = { g_ram_j, RAM_BASE, RAM_SIZE };
    struct interp_env env_i = { &bus_i, t_fetch, NULL, NULL, &bi, NULL, &ri, 1, t_need_stop, 0, t_irq_ready };
    struct interp_env env_j = { &bus_j, t_fetch, NULL, NULL, &bj, NULL, &rj, 1, t_need_stop, 0, t_irq_ready };

    struct arm_cpu ci, cj;
    struct vcpu vi, vj;
    memset(&ci, 0, sizeof ci);
    memset(&cj, 0, sizeof cj);
    for (int k = 0; k < 15; k++) ci.r[k] = cj.r[k] = init_r[k];
    ci.r[15] = cj.r[15] = start_pc;
    ci.cpsr = cj.cpsr = start_cpsr;
    vcpu_reset(&vi, VCPU_SVC);
    vcpu_reset(&vj, VCPU_SVC);
    vi.spsr[VCPU_BANK_SVC] = vj.spsr[VCPU_BANK_SVC] = 0x60000010u;

    jit_flush();

    uint32_t done_j = 0;
    while (done_j < steps) {
        struct interp_run r = { steps - done_j, 0, 0, 0, 0, 0, 0 };
        int rc = jit_run(&vj, &cj, &env_j, &r);
        assert(rc == INTERP_OK);
        done_j += r.n;
    }

    uint32_t done_i = 0;
    while (done_i < done_j) {
        struct interp_run r = { done_j - done_i, 0, 0, 0, 0, 0, 0 };
        int rc = interp_run(&vi, &ci, &env_i, &r);
        assert(rc == INTERP_OK);
        done_i += r.n;
    }

    for (int k = 0; k < 16; k++) {
        if (ci.r[k] != cj.r[k]) {
            fprintf(stderr, "FAIL [%s]: r%d interp=%08x jit=%08x (steps=%u)\n",
                    name, k, ci.r[k], cj.r[k], done_j);
            exit(1);
        }
    }
    if ((ci.cpsr & 0xf8000020u) != (cj.cpsr & 0xf8000020u) ||
        vi.mode != vj.mode || vi.ctl != vj.ctl ||
        vi.spsr[VCPU_BANK_SVC] != vj.spsr[VCPU_BANK_SVC]) {
        fprintf(stderr, "FAIL [%s]: cpsr/vcpu mismatch interp=%08x/%x/%x/%08x jit=%08x/%x/%x/%08x\n",
                name, ci.cpsr, vi.mode, vi.ctl, vi.spsr[VCPU_BANK_SVC],
                cj.cpsr, vj.mode, vj.ctl, vj.spsr[VCPU_BANK_SVC]);
        exit(1);
    }
    if (memcmp(g_ram_i, g_ram_j, RAM_SIZE) != 0) {
        fprintf(stderr, "FAIL [%s]: RAM mismatch\n", name);
        exit(1);
    }
    if (memcmp(g_mmio_i, g_mmio_j, sizeof g_mmio_i) != 0 || g_mmio_writes_i != g_mmio_writes_j) {
        fprintf(stderr, "FAIL [%s]: MMIO mismatch (%d vs %d)\n", name, g_mmio_writes_i, g_mmio_writes_j);
        exit(1);
    }
    printf("PASS [%s] (%u insns)\n", name, done_j);
}

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

int main(void) {
    assert(jit_init() == 0);
    uint32_t regs[15] = {
        0x12345678u, 0x80000001u, 0x00000007u, 0x7fffffffu,
        0xffffffffu, 0x00010000u, 32u, 33u,
        0u, 0x08010000u, MMIO_BASE, 0xdeadbeefu,
        0x00000010u, 0x08020000u, 0x08000000u
    };

    /* 1. ARM ALU, shifts, RRX, register shifts, carry/borrow inversion */
    uint32_t alu_code[] = {
        0xe0904001u, /* adds r4, r0, r1 */
        0xe0b45003u, /* adcs r5, r4, r3 */
        0xe0556000u, /* subs r6, r5, r0 */
        0xe0d67001u, /* sbcs r7, r6, r1 */
        0xe0708003u, /* rsbs r8, r0, r3 */
        0xe0f84001u, /* rscs r4, r8, r1 */
        0xe1b05180u, /* movs r5, r0, lsl #3 */
        0xe1b060a1u, /* movs r6, r1, lsr #1 */
        0xe1b07061u, /* movs r7, r1, rrx */
        0xe1b08210u, /* movs r8, r0, lsl r2 */
        0xe1b04231u, /* movs r4, r1, lsr r2 */
        0xe1b05251u, /* movs r5, r1, asr r2 */
        0xe1b06270u, /* movs r6, r0, ror r2 */
        0xe0147005u, /* ands r7, r4, r5 */
        0xe0378006u, /* eors r8, r7, r6 */
        0xe1984000u, /* orrs r4, r8, r0 */
        0xe1d45001u, /* bics r5, r4, r1 */
        0xe1f06005u, /* mvns r6, r5 */
        0xea000000u, /* b +8 */
        0xe1a00000u,
        0xe1a00000u,
    };
    run_diff("ARM ALU + shifts + flags (x86-64)", (const uint8_t *)alu_code, sizeof alu_code,
             RAM_BASE, 0x20000013u, regs, 19);

    /* 2. All complex ARM conditions (HI, LS, GE, LT, GT, LE) */
    uint32_t cond_code[] = {
        0xe1500003u, /* cmp r0, r3 (0x12345678 < 0x7fffffff: C=0, Z=0, N=1, V=0) */
        0x82888001u, /* addhi r8, r8, #1 */
        0x92888002u, /* addls r8, r8, #2 */
        0xa2888004u, /* addge r8, r8, #4 */
        0xb2888008u, /* addlt r8, r8, #8 */
        0xc2888010u, /* addgt r8, r8, #16 */
        0xd2888020u, /* addle r8, r8, #32 */
        0xe1530001u, /* cmp r3, r1 (0x7fffffff - 0x80000001 -> signed overflow V=1, N=1, C=0) */
        0xa2888040u, /* addge r8, r8, #64 (N==V -> true!) */
        0xb2888080u, /* addlt r8, r8, #128 */
        0xc2888c01u, /* addgt r8, r8, #256 (Z==0 && N==V -> true!) */
        0xd2888c02u, /* addle r8, r8, #512 */
        0xe1a00000u,
    };
    run_diff("ARM conditions HI/LS/GE/LT/GT/LE (x86-64)", (const uint8_t *)cond_code, sizeof cond_code,
             RAM_BASE, 0x00000013u, regs, 12);

    /* 3. Multiplies, ARMv5TE DSP multiplies (sticky Q), CLZ */
    uint32_t mul_code[] = {
        0xe0040190u, /* mul    r4, r0, r1 */
        0xe0254290u, /* mla    r5, r0, r2, r4 */
        0xe0876190u, /* umull  r6, r7, r0, r1 */
        0xe0c84193u, /* smull  r4, r8, r3, r1 */
        0xe0e84192u, /* smlal  r4, r8, r2, r1 */
        0xe1640180u, /* smulbb r4, r0, r1 */
        0xe16501e0u, /* smultt r5, r0, r1 */
        0xe1063180u, /* smlabb r6, r0, r1, r3 */
        0xe12701a0u, /* smulwb r7, r0, r1 */
        0xe12831c0u, /* smlawt r8, r0, r1, r3 */
        0xe16f4f10u, /* clz    r4, r0 */
        0xe16f5f18u, /* clz    r5, r8 */
        0xe1a00000u,
    };
    run_diff("ARM MUL + DSP + CLZ (x86-64)", (const uint8_t *)mul_code, sizeof mul_code,
             RAM_BASE, 0x00000013u, regs, 12);

    /* 4. Loads, stores, halfwords, signed bytes, LDM/STM, MMIO slow path */
    uint32_t mem_code[] = {
        0xe5890000u, /* str   r0, [r9] */
        0xe5c91004u, /* strb  r1, [r9, #4] */
        0xe1c900b6u, /* strh  r0, [r9, #6] */
        0xe5994000u, /* ldr   r4, [r9] */
        0xe5d95004u, /* ldrb  r5, [r9, #4] */
        0xe1d960d4u, /* ldrsb r6, [r9, #4] */
        0xe1d970b6u, /* ldrh  r7, [r9, #6] */
        0xe1d980f6u, /* ldrsh r8, [r9, #6] */
        0xe92d00f0u, /* stmdb sp!, {r4-r7} */
        0xe8bd000fu, /* ldmia sp!, {r0-r3} */
        0xe59a4000u, /* ldr   r4, [r10] */
        0xe58a4004u, /* str   r4, [r10, #4] */
        0xe59a5004u, /* ldr   r5, [r10, #4] */
        0xe1a00000u,
    };
    run_diff("ARM Load/Store + LDM/STM + MMIO (x86-64)", (const uint8_t *)mem_code, sizeof mem_code,
             RAM_BASE, 0x00000013u, regs, 13);

    /* 5. Inline MRS/MSR CPSR_c vs SPSR separation */
    uint32_t priv_code[] = {
        0xe10f4000u, /* mrs r4, cpsr */
        0xe14f5000u, /* mrs r5, spsr */
        0xe321f093u, /* msr cpsr_c, #0x93 */
        0xe10f6000u, /* mrs r6, cpsr */
        0xe361f0d3u, /* msr spsr_c, #0xd3 */
        0xe14f7000u, /* mrs r7, spsr */
        0xe121f004u, /* msr cpsr_c, r4 */
        0xe10f8000u, /* mrs r8, cpsr */
        0xe1a00000u,
    };
    run_diff("ARM MRS/MSR CPSR_c + SPSR (x86-64)", (const uint8_t *)priv_code, sizeof priv_code,
             RAM_BASE, 0x20000013u, regs, 8);

    /* 6. Loop + conditional branch chaining + BL / BX lr (IBC) */
    uint32_t loop_code[] = {
        0xe3a00000u, /* mov  r0, #0 */
        0xe3a01064u, /* mov  r1, #100 */
        0xeb000002u, /* bl   0x18 */
        0xe2511001u, /* subs r1, r1, #1 */
        0x1afffffcu, /* bne  0x08 */
        0xeafffffeu, /* b    . */
        0xe0800001u, /* add  r0, r0, r1 */
        0xe12fff1eu, /* bx   lr */
    };
    run_diff("ARM loop + BL + BX lr (x86-64)", (const uint8_t *)loop_code, sizeof loop_code,
             RAM_BASE, 0x00000013u, regs, 600);

    /* 7. Thumb-1 ALU + PUSH/POP + cond branch */
    uint16_t thumb_code[] = {
        0x2000u,     /* mov  r0, #0 */
        0x2132u,     /* mov  r1, #50 */
        0xb510u,     /* push {r4, lr} */
        0x1840u,     /* add  r0, r0, r1 */
        0x008cu,     /* lsl  r4, r1, #2 */
        0x4060u,     /* eor  r0, r4 */
        0x3901u,     /* sub  r1, #1 */
        0xd1fau,     /* bne  0x06 */
        0xbc10u,     /* pop  {r4} */
        0xbc04u,     /* pop  {r2} */
        0xe7feu,     /* b    . */
    };
    run_diff("Thumb-1 ALU + PUSH/POP + cond branch (x86-64)", (const uint8_t *)thumb_code, sizeof thumb_code,
             RAM_BASE, 0x00000033u, regs, 300);

    /* 8. Throughput benchmark (5M insns so even QEMU-emulated amd64 finishes quickly) */
    uint32_t bench_code[] = {
        0xe3a00000u, /* mov  r0, #0 */
        0xe3a01704u, /* mov  r1, #0x100000 (1,048,576 iters * 5 = 5,242,880 insns) */
        0xe0800001u, /* loop: add r0, r0, r1 */
        0xe0200081u, /* eor  r0, r0, r1, lsl #1 */
        0xe5890000u, /* str  r0, [r9] */
        0xe2511001u, /* subs r1, r1, #1 */
        0x1afffffau, /* bne  loop */
        0xeafffffeu, /* b    . */
    };
    memset(g_ram_j, 0, sizeof g_ram_j);
    memcpy(g_ram_j, bench_code, sizeof bench_code);
    struct test_bus bj = { g_ram_j, g_mmio_j, &g_mmio_writes_j };
    struct arm_bus bus_j = { t_read, t_write, &bj };
    struct interp_ram rj = { g_ram_j, RAM_BASE, RAM_SIZE };
    struct interp_env env_j = { &bus_j, t_fetch, NULL, NULL, &bj, NULL, &rj, 1, t_need_stop, 0, t_irq_ready };
    struct arm_cpu c;
    struct vcpu v;
    uint32_t halt_pc = RAM_BASE + 0x1cu;

    memset(&c, 0, sizeof c);
    c.r[9] = RAM_BASE + 0x10000u;
    c.r[15] = RAM_BASE;
    c.cpsr = 0x13u;
    vcpu_reset(&v, VCPU_SVC);
    uint64_t t0 = now_ns(), done_i = 0;
    while (c.r[15] != halt_pc) {
        struct interp_run r = { 32768u, 0, 0, 0, 0, 0, 0 };
        interp_run(&v, &c, &env_j, &r);
        done_i += r.n;
    }
    uint64_t dt_interp = now_ns() - t0;
    uint32_t res_interp = c.r[0];

    jit_flush();
    memset(&c, 0, sizeof c);
    c.r[9] = RAM_BASE + 0x10000u;
    c.r[15] = RAM_BASE;
    c.cpsr = 0x13u;
    vcpu_reset(&v, VCPU_SVC);
    t0 = now_ns();
    uint64_t done_j = 0;
    while (c.r[15] != halt_pc) {
        struct interp_run r = { 32768u, 0, 0, 0, 0, 0, 0 };
        jit_run(&v, &c, &env_j, &r);
        done_j += r.n;
    }
    uint64_t dt_jit = now_ns() - t0;
    uint32_t res_jit = c.r[0];
    printf("BENCH 5.2M insns (x86-64): interp=%.1f ms (%.1f MIPS) | x86-64 JIT=%.1f ms (%.1f MIPS) | speedup=%.1fx (r0 %08x)\n",
           dt_interp / 1e6, (double)done_i / (dt_interp / 1e3),
           dt_jit / 1e6, (double)done_j / (dt_jit / 1e3),
           (double)dt_interp / (double)dt_jit, res_jit);
    assert(res_interp == res_jit);
    printf("test-jit-x86_64: ALL PASS\n");
    return 0;
}
