/* ARMv5TE / Thumb-1 -> AArch64 dynamic recompiler (JIT) for vPod.
 *
 * Included by jit.c when building for AArch64 hosts (Apple Silicon macOS,
 * ARM64 Linux, ARM64 Android). Implements the jit.h contract so cpu.c can
 * execute guest basic blocks natively at host speed with automatic W^X
 * handling and clean interpreter fallback when executable code mapping is
 * unavailable.
 *
 * Register allocation inside translated AArch64 code:
 *   x19      struct arm_cpu *c (r[0..15] at +0..+60, cpsr at +64)
 *   x20      struct jit64_ctx *ctx
 *   x21      uintptr_t *ram_lut (65536 entries, host base per 64 KiB page or 0)
 *   w22      guest NZCV flags in bits 31..28 (bits 27..0 always 0)
 *   w23      instruction budget for this entry
 *   w24      instructions executed across chained blocks in this entry
 *   x25..x28 callee-saved scratch (survives C helper calls)
 *   x0..x3   C helper arguments / return value and short-lived scratch
 *   x9..x17  caller-saved scratch (never live across BLR)
 *
 * Guest registers r0..r14 live in c->r[0..14] (60 bytes, half an Apple M1 L1
 * cache line), keeping architectural state coherent before every slow path,
 * C helper call, data abort, and block exit.
 *
 * Memory fast path:
 *   ram_lut[guest_addr >> 16] holds the host pointer for that 64 KiB guest
 *   page when backed directly by DRAM, IRAM, or an active MMU 1 MiB section
 *   alias, and 0 for MMIO, ROM, or unmapped space. Aligned and in-page RAM
 *   loads/stores compile to 5-6 native AArch64 instructions with no C call.
 *
 * Block chaining & indirect branch cache (IBC):
 *   Static branches and fallthroughs emit a 1-instruction patchable `b` site;
 *   jit_run() patches it directly to the target block's entry. Indirect jumps
 *   (BX, BLX reg, LDR pc, POP {..., pc}) probe a 4096-entry inline IBC with
 *   a single `ldp` + `cmp` + `br`, staying in translated code across calls
 *   and returns.
 *
 * W^X & cache coherency:
 *   - macOS Apple Silicon: MAP_JIT + pthread_jit_write_protect_np() +
 *     sys_icache_invalidate().
 *   - Linux / Android ARM64: RWX mmap when permitted, else RW <-> RX mprotect
 *     toggle + __builtin___clear_cache(). Returns -1 from jit_init() when the
 *     host denies executable mappings so cpu.c falls back to interp_run().
 */
#ifndef VPOD_JIT_ARM64_C
#define VPOD_JIT_ARM64_C

#include "jit.h"
#include "hostprof.h"
#include "privtrap.h"
#include "dev.h"
#include "s5l8702.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#if defined(__APPLE__)
#include <pthread.h>
#include <libkern/OSCacheControl.h>
#endif

#define A64_CODE_SIZE       (8u << 20)      /* 8 MiB native AArch64 code cache */
#define A64_TABLE_SIZE      65536u          /* power of 2 open-addressed block table */
#define A64_PROBES          8
#define A64_BLOCK_SPACE     (64u * 1024u)   /* safety headroom per translated block */
#define A64_IBC_BITS        12              /* 4096-entry indirect branch cache */
#define A64_IBC_SIZE        (1u << A64_IBC_BITS)

#define A64_EXIT_COUNT      0xffffu
#define A64_EXIT_INTERWORK  0x10000u        /* c->r[15] has bit 0 selecting Thumb */
#define A64_EXIT_LINK       0x20000u        /* ctx->link_site wants patching to c->r[15] */
#define A64_EXIT_MARK       0x40000u        /* helper/early exit; never 0 */
#define A64_MAX_BUDGET      (A64_EXIT_COUNT - 2u * JIT_MAX_BLOCK)

#define A64_JF_SLOW         1u
#define A64_JF_STOP         2u
#define A64_JF_RC           4u

/* AArch64 general-purpose register indices (31 = XZR / SP depending on op). */
enum {
    X0 = 0, X1, X2, X3, X4, X5, X6, X7,
    X8, X9, X10, X11, X12, X13, X14, X15,
    X16, X17, X18, X19, X20, X21, X22, X23,
    X24, X25, X26, X27, X28, X29, X30, XZR = 31
};

/* 16-byte IBC entry probed inline by translated indirect jumps. */
struct ibc64_entry {
    uint64_t key;               /* +0: pc (ARM) or pc | 1 (Thumb); 1 = empty */
    uint32_t *entry;            /* +8: native entry point of translated block */
};

/* Runtime context pointed to by X20 inside translated code. Offsets are fixed. */
struct jit64_ctx {
    uintptr_t *ram_lut;         /* +0:  65536-entry host page pointer table */
    struct ibc64_entry *ibc;    /* +8:  indirect branch cache */
    uint32_t *link_site;        /* +16: branch instruction awaiting link patch */
    struct vcpu *vcpu;          /* +24: virtual privileged CPU state */
    uint32_t budget;            /* +32: max instructions for this entry */
    uint32_t flags;             /* +36: A64_JF_* bits */
};

struct block64 {
    uint32_t pc;                /* key: pc (ARM) or pc | 1 (Thumb) */
    uint32_t n;                 /* guest instructions in block */
    uint32_t *entry;            /* native AArch64 entry point (NULL = empty) */
    int is_thumb;
};

static uint32_t *g_code, *g_code_end, *g_code_after_stubs, *g_code_free;
static int g_wx_mprotect;       /* 1 on Linux/Android hosts needing RW <-> RX mprotect */
static struct block64 g_table[A64_TABLE_SIZE];
static struct ibc64_entry g_ibc[A64_IBC_SIZE];
static uintptr_t g_ram_lut[65536];
static int g_ram_lut_dirty = 1;
static uint32_t g_last_ram_gen;
static const uint8_t *g_last_direct;
static const struct interp_ram *g_last_ram;
static int g_last_n_ram;

static uint32_t *g_epilogue;
static uint32_t (*g_enter)(struct arm_cpu *c, const uint32_t *entry, struct jit64_ctx *ctx);
static struct jit64_ctx g_ctx;
static struct vcpu *g_v;
static const struct interp_env *g_env;
static int g_rc;

uint64_t jit_n_translated, jit_n_blocks, jit_n_flushes, jit_n_stale, jit_n_collide;
uint64_t jit_n_page0, jit_n_thumb;
uint64_t jit_n_step, jit_n_read, jit_n_write, jit_n_link, jit_n_validate, jit_n_priv;
uint64_t jit_n_step_run[4];

/* ---------- W^X write guards and cache maintenance ---------- */

static inline void jit_w_begin(void) {
#if defined(__APPLE__)
    pthread_jit_write_protect_np(0);
#else
    if (g_wx_mprotect) mprotect(g_code, A64_CODE_SIZE, PROT_READ | PROT_WRITE);
#endif
}

static inline void jit_w_end(void *lo, void *hi) {
#if defined(__APPLE__)
    sys_icache_invalidate(lo, (size_t)((uint8_t *)hi - (uint8_t *)lo));
    pthread_jit_write_protect_np(1);
#else
    __builtin___clear_cache((char *)lo, (char *)hi);
    if (g_wx_mprotect) mprotect(g_code, A64_CODE_SIZE, PROT_READ | PROT_EXEC);
#endif
}

/* ---------- RAM page lookup table ---------- */

/* Rebuild the 64 KiB page pointer LUT from env->direct and env->ram. */
static void ram_lut_rebuild(const struct interp_env *env) {
    memset(g_ram_lut, 0, sizeof g_ram_lut);
    if (env->direct) {
        int p0 = mach_page0();
        for (uint32_t p = 0; p < 65536u; p++) {
            if (env->direct[p] && (p > 0 || p0))
                g_ram_lut[p] = (uintptr_t)(p << 16);
        }
    }
    if (env->ram && env->n_ram > 0) {
        for (int i = 0; i < env->n_ram; i++) {
            const struct interp_ram *r = &env->ram[i];
            if (!r->host || r->size < 0x10000u) continue;
            uint32_t start = r->addr;
            uint32_t end = start + r->size;
            if (end < start) continue;
            for (uint32_t a = (start + 0xffffu) & ~0xffffu;
                 a < end && (end - a) >= 0x10000u; a += 0x10000u) {
                uint32_t p = a >> 16;
                if (!g_ram_lut[p])
                    g_ram_lut[p] = (uintptr_t)(r->host + (a - start));
            }
        }
    }
    if (s5l8702_enabled()) {
        int p0 = mach_page0();
        int na = s5l8702_alias_count();
        for (int i = 0; i < na; i++) {
            uint32_t va = 0, sz = 0;
            uint8_t *host = NULL;
            if (!s5l8702_alias_get(i, &va, &host, &sz) || !host || sz < 0x10000u)
                continue;
            for (uint32_t off = 0; off + 0x10000u <= sz; off += 0x10000u) {
                uint32_t p = (va + off) >> 16;
                if ((p > 0 || p0) && !g_ram_lut[p])
                    g_ram_lut[p] = (uintptr_t)(host + off);
            }
        }
    }
    g_last_direct = env->direct;
    g_last_ram = env->ram;
    g_last_n_ram = env->n_ram;
    g_last_ram_gen = s5l8702_enabled() ? s5l8702_ram_gen() : 0u;
    g_ram_lut_dirty = 0;
}

static inline const uint8_t *jit_code_ptr(uint32_t addr, uint32_t size) {
    uintptr_t base = g_ram_lut[addr >> 16];
    if (!base) return NULL;
    uint32_t off = addr & 0xffffu;
    if (off + size > 0x10000u) return NULL;
    return (const uint8_t *)(base + off);
}

/* ---------- C helpers called from translated code ---------- */

static uint32_t g_rp[512];
static int g_rp_on = -1;

void jit_read_prof_print(void) {
    if (g_rp_on <= 0) return;
    uint64_t total = 0;
    for (int i = 0; i < 512; i++) total += g_rp[i];
    if (!total) return;
    fprintf(stderr, "rprof (%llu reads):", (unsigned long long)total);
    for (int k = 0; k < 8; k++) {
        int best = 0;
        for (int i = 1; i < 512; i++) if (g_rp[i] > g_rp[best]) best = i;
        if (!g_rp[best]) break;
        fprintf(stderr, " %08x:%llu", best << 4, (unsigned long long)g_rp[best]);
        g_rp[best] = 0;
    }
    fprintf(stderr, "\n");
    memset(g_rp, 0, sizeof g_rp);
}

/* Slow-path guest load (MMIO, ROM, page crossing, or unmapped). */
static uint32_t h64_read(struct arm_cpu *c, uint32_t addr, uint32_t kind) {
    uint32_t val = 0, size = kind & 7u;
    (void)c;
    jit_n_read++;
    if (g_rp_on < 0) g_rp_on = getenv("VPOD_READ_PROF") != NULL;
    if (g_rp_on) g_rp[(addr >> 4) & 511u]++;
    g_ctx.flags |= A64_JF_SLOW;
    if (g_env->bus->read(g_env->bus->ctx, addr, (int)size, &val) != 0) {
        g_ctx.flags |= A64_JF_RC;
        g_rc = INTERP_ERROR;
        return 0;
    }
    if (size == 1u) val = (kind & 0x10u) ? (uint32_t)(int32_t)(int8_t)val : (val & 0xffu);
    else if (size == 2u) val = (kind & 0x10u) ? (uint32_t)(int32_t)(int16_t)val : (val & 0xffffu);
    return val;
}

/* Slow-path guest store. Returns 1 if the block must exit early. */
static uint32_t h64_write(struct arm_cpu *c, uint32_t addr, uint32_t size, uint32_t val) {
    (void)c;
    jit_n_write++;
    g_ctx.flags |= A64_JF_SLOW;
    uint32_t mask = (size == 4u) ? val : (val & ((1u << (8u * size)) - 1u));
    if (g_env->bus->write(g_env->bus->ctx, addr, (int)size, mask) != 0) {
        g_ctx.flags |= A64_JF_RC;
        g_rc = INTERP_ERROR;
        return 1;
    }
    if (g_env->need_stop && !g_env->need_stop(g_env->ctx)) return 0;
    g_ctx.flags |= A64_JF_STOP;
    return 1;
}

/* Interpret one instruction via interp_run(). Returns 0 to keep running the
 * block, or an EXIT_MARK code to return immediately to jit_run(). */
static uint32_t h64_step(struct arm_cpu *c, uint32_t nzcv, uint32_t idx) {
    uint32_t pc = c->r[15];
    int was_t = (c->cpsr & ARM_CPSR_T) != 0;
    struct interp_run one;
    jit_n_step++;
    jit_n_step_run[3]++;
    memset(&one, 0, sizeof one);
    one.budget = 1;
    c->cpsr = (c->cpsr & 0x0fffffffu) | (nzcv & 0xf0000000u);
    int rc = interp_run(g_v, c, g_env, &one);
    if (rc != INTERP_OK) {
        g_ctx.flags |= A64_JF_RC;
        g_rc = rc;
        c->r[15] = pc;
        return idx | A64_EXIT_MARK;
    }
    if (one.last_slow) g_ctx.flags |= A64_JF_SLOW;
    if (one.stop) g_ctx.flags |= A64_JF_STOP;
    uint32_t expect_pc = pc + (was_t ? 2u : 4u);
    int is_t = (c->cpsr & ARM_CPSR_T) != 0;
    if (one.stop || c->r[15] != expect_pc || is_t != was_t)
        return (idx + 1u) | A64_EXIT_MARK;
    return 0;
}

/* Direct privileged instruction handler (MRS/MSR/LDM^/DP-S-pc). */
static uint32_t h64_priv(struct arm_cpu *c, uint32_t nzcv, uint32_t idx, uint32_t orig) {
    uint32_t pc = c->r[15];
    jit_n_priv++;
    c->cpsr = (c->cpsr & 0x0fffffffu) | (nzcv & 0xf0000000u);
    g_ctx.flags |= A64_JF_SLOW;
    if (vcpu_emu_priv(g_v, c, orig, g_env->bus) != ARM_EMU_OK) {
        g_ctx.flags |= A64_JF_RC;
        g_rc = INTERP_ERROR;
        c->r[15] = pc;
        return idx | A64_EXIT_MARK;
    }
    int stop = !g_env->irq_ready || g_env->irq_ready(g_env->ctx);
    int exc_return = (c->r[15] != pc + 4u);
    if (stop || exc_return) g_ctx.flags |= A64_JF_STOP;
    if (stop || exc_return || (c->cpsr & ARM_CPSR_T))
        return (idx + 1u) | A64_EXIT_MARK;
    return 0;
}

/* Fast IRQ-unmask check called by inlined MSR CPSR_c when I or F clears. */
static uint32_t h64_msr_irq_ready(struct arm_cpu *c, uint32_t idx, uint32_t next_pc) {
    if (!g_env->irq_ready || g_env->irq_ready(g_env->ctx)) {
        g_ctx.flags |= A64_JF_STOP;
        c->r[15] = next_pc;
        return (idx + 1u) | A64_EXIT_MARK;
    }
    return 0;
}

/* Direct CP15 coprocessor handler (WFI, cache maintenance, MMU/TLB, IDs). */
static uint32_t h64_cp15(struct arm_cpu *c, uint32_t nzcv, uint32_t idx, uint32_t insn) {
    uint32_t pc = c->r[15];
    uint64_t flushes_before = jit_n_flushes;
    c->cpsr = (c->cpsr & 0x0fffffffu) | (nzcv & 0xf0000000u);
    g_ctx.flags |= A64_JF_SLOW;
    if (!arm_cond_pass(insn, c->cpsr)) {
        c->r[15] = pc + 4u;
        return 0;
    }
    if (!g_env->coprocessor || !g_env->coprocessor(g_env->ctx, c, insn)) {
        g_ctx.flags |= A64_JF_RC;
        g_rc = INTERP_STOP;
        c->r[15] = pc;
        return idx | A64_EXIT_MARK;
    }
    c->r[15] = pc + 4u;
    if (g_env->need_stop && g_env->need_stop(g_env->ctx)) {
        g_ctx.flags |= A64_JF_STOP;
        return (idx + 1u) | A64_EXIT_MARK;
    }
    if (jit_n_flushes != flushes_before)
        return (idx + 1u) | A64_EXIT_MARK;
    return 0;
}

/* ---------- AArch64 assembler primitives ---------- */

/* Write-through intra-block guest register cache across caller-saved W4..W8.
 * Writes always store to c->r[g], so architectural state stays coherent at
 * every slow path, C call, abort, and exit. */
#define A64_RCACHE_BASE X4
#define A64_RCACHE_N    5

struct tr64 {
    uint32_t *p;
    int flags_live;             /* 1 if hardware NZCV holds the live guest flags */
    int idx;                    /* 0-based instruction index within block */
    int is_thumb;
    int has_cp15;
    int8_t slot_of[15];         /* guest r0..r14 -> cache slot 0..4, or -1 */
    int8_t guest_of[A64_RCACHE_N]; /* cache slot 0..4 -> guest r0..r14, or -1 */
    unsigned next_evict;        /* round-robin eviction cursor */
};

static inline void rcache_reset(struct tr64 *t) {
    for (int i = 0; i < 15; i++) t->slot_of[i] = -1;
    for (int i = 0; i < A64_RCACHE_N; i++) t->guest_of[i] = -1;
    t->next_evict = 0;
}

static inline unsigned rcache_bind(struct tr64 *t, unsigned g) {
    int s = t->slot_of[g];
    if (s >= 0) return A64_RCACHE_BASE + (unsigned)s;
    for (unsigned i = 0; i < A64_RCACHE_N; i++) {
        if (t->guest_of[i] < 0) {
            t->guest_of[i] = (int8_t)g;
            t->slot_of[g] = (int8_t)i;
            return A64_RCACHE_BASE + i;
        }
    }
    unsigned ev = t->next_evict;
    t->next_evict = (ev + 1u) % A64_RCACHE_N;
    if (t->guest_of[ev] >= 0) t->slot_of[(unsigned)t->guest_of[ev]] = -1;
    t->guest_of[ev] = (int8_t)g;
    t->slot_of[g] = (int8_t)ev;
    return A64_RCACHE_BASE + ev;
}

#define A64_MAX_FIX 12
struct fix64 {
    uint32_t *at[A64_MAX_FIX];
    uint32_t kind[A64_MAX_FIX]; /* 0: B, 1: B.cond, 2: CBZ/CBNZ, 3: TBZ/TBNZ */
    int n;
};

static inline void e(struct tr64 *t, uint32_t w) { *t->p++ = w; }

static inline uint32_t a64_b(const uint32_t *at, const uint32_t *target) {
    int64_t off = (int64_t)(target - at);
    return 0x14000000u | ((uint32_t)off & 0x03ffffffu);
}

static inline void e_b(struct tr64 *t, const uint32_t *target) {
    e(t, a64_b(t->p, target));
}

static inline void e_fwd_b(struct tr64 *t, struct fix64 *f) {
    f->at[f->n] = t->p;
    f->kind[f->n++] = 0;
    e(t, 0x14000000u);
}

static inline void e_fwd_bcond(struct tr64 *t, struct fix64 *f, unsigned cond) {
    f->at[f->n] = t->p;
    f->kind[f->n++] = 1;
    e(t, 0x54000000u | (cond & 0xfu));
}

static inline void e_fwd_cbz(struct tr64 *t, struct fix64 *f, int sf, unsigned rt) {
    f->at[f->n] = t->p;
    f->kind[f->n++] = 2;
    e(t, ((uint32_t)sf << 31) | 0x34000000u | rt);
}

static inline void e_fwd_cbnz(struct tr64 *t, struct fix64 *f, int sf, unsigned rt) {
    f->at[f->n] = t->p;
    f->kind[f->n++] = 2;
    e(t, ((uint32_t)sf << 31) | 0x35000000u | rt);
}

static inline void e_fwd_tbz(struct tr64 *t, struct fix64 *f, unsigned rt, unsigned bit, int nz) {
    f->at[f->n] = t->p;
    f->kind[f->n++] = 3;
    e(t, (nz ? 0x37000000u : 0x36000000u) | ((bit & 31u) << 19) | rt);
}

static void fix_here(struct tr64 *t, struct fix64 *f) {
    for (int i = 0; i < f->n; i++) {
        int64_t off = (int64_t)(t->p - f->at[i]);
        if (f->kind[i] == 0) *f->at[i] = 0x14000000u | ((uint32_t)off & 0x03ffffffu);
        else if (f->kind[i] == 1 || f->kind[i] == 2)
            *f->at[i] |= ((uint32_t)off & 0x7ffffu) << 5;
        else
            *f->at[i] |= ((uint32_t)off & 0x3fffu) << 5;
    }
    f->n = 0;
}

/* Load a 32-bit constant into Wd (1-2 instructions). */
static void e_mov32(struct tr64 *t, unsigned rd, uint32_t v) {
    e(t, 0x52800000u | ((v & 0xffffu) << 5) | rd);                   /* movz wd, #lo */
    if (v >> 16)
        e(t, 0x72a00000u | (((v >> 16) & 0xffffu) << 5) | rd);       /* movk wd, #hi, lsl #16 */
}

/* Load a 64-bit constant into Xd (1-4 instructions). */
static void e_mov64(struct tr64 *t, unsigned rd, uint64_t v) {
    e(t, 0xd2800000u | ((uint32_t)(v & 0xffffu) << 5) | rd);
    for (unsigned hw = 1; hw < 4; hw++) {
        uint32_t part = (uint32_t)((v >> (hw * 16u)) & 0xffffu);
        if (part) e(t, 0xf2800000u | (hw << 21) | (part << 5) | rd);
    }
}

/* 32-bit register-to-register ALU helpers. */
static inline void e_movw(struct tr64 *t, unsigned rd, unsigned rm) {
    e(t, 0x2a0003e0u | (rm << 16) | rd);                             /* orr wd, wzr, wm */
}
static inline void e_movx(struct tr64 *t, unsigned rd, unsigned rm) {
    e(t, 0xaa0003e0u | (rm << 16) | rd);                             /* orr xd, xzr, xm */
}
static inline void e_addw_i(struct tr64 *t, unsigned rd, unsigned rn, uint32_t imm12) {
    e(t, 0x11000000u | ((imm12 & 0xfffu) << 10) | (rn << 5) | rd);
}
static inline void e_subw_i(struct tr64 *t, unsigned rd, unsigned rn, uint32_t imm12) {
    e(t, 0x51000000u | ((imm12 & 0xfffu) << 10) | (rn << 5) | rd);
}
static inline void e_addsw_i(struct tr64 *t, unsigned rd, unsigned rn, uint32_t imm12) {
    e(t, 0x31000000u | ((imm12 & 0xfffu) << 10) | (rn << 5) | rd);
}
static inline void e_subsw_i(struct tr64 *t, unsigned rd, unsigned rn, uint32_t imm12) {
    e(t, 0x71000000u | ((imm12 & 0xfffu) << 10) | (rn << 5) | rd);
}
static inline void e_cmpw_i(struct tr64 *t, unsigned rn, uint32_t imm12) {
    e_subsw_i(t, XZR, rn, imm12);
}
static inline void e_addw(struct tr64 *t, unsigned rd, unsigned rn, unsigned rm) {
    e(t, 0x0b000000u | (rm << 16) | (rn << 5) | rd);
}
static inline void e_addsw(struct tr64 *t, unsigned rd, unsigned rn, unsigned rm) {
    e(t, 0x2b000000u | (rm << 16) | (rn << 5) | rd);
}
static inline void e_subw(struct tr64 *t, unsigned rd, unsigned rn, unsigned rm) {
    e(t, 0x4b000000u | (rm << 16) | (rn << 5) | rd);
}
static inline void e_subsw(struct tr64 *t, unsigned rd, unsigned rn, unsigned rm) {
    e(t, 0x6b000000u | (rm << 16) | (rn << 5) | rd);
}
static inline void e_cmpw(struct tr64 *t, unsigned rn, unsigned rm) {
    e_subsw(t, XZR, rn, rm);
}
static inline void e_adcw(struct tr64 *t, unsigned rd, unsigned rn, unsigned rm, int s) {
    e(t, (s ? 0x3a000000u : 0x1a000000u) | (rm << 16) | (rn << 5) | rd);
}
static inline void e_sbcw(struct tr64 *t, unsigned rd, unsigned rn, unsigned rm, int s) {
    e(t, (s ? 0x7a000000u : 0x5a000000u) | (rm << 16) | (rn << 5) | rd);
}
static inline void e_andw(struct tr64 *t, unsigned rd, unsigned rn, unsigned rm) {
    e(t, 0x0a000000u | (rm << 16) | (rn << 5) | rd);
}
static inline void e_bicw(struct tr64 *t, unsigned rd, unsigned rn, unsigned rm) {
    e(t, 0x0a200000u | (rm << 16) | (rn << 5) | rd);
}
static inline void e_orrw(struct tr64 *t, unsigned rd, unsigned rn, unsigned rm) {
    e(t, 0x2a000000u | (rm << 16) | (rn << 5) | rd);
}
static inline void e_eorw(struct tr64 *t, unsigned rd, unsigned rn, unsigned rm) {
    e(t, 0x4a000000u | (rm << 16) | (rn << 5) | rd);
}
static inline void e_mvn(struct tr64 *t, unsigned rd, unsigned rm) {
    e(t, 0x2a2003e0u | (rm << 16) | rd);                             /* orn wd, wzr, wm */
}
static inline void e_tstw(struct tr64 *t, unsigned rn, unsigned rm) {
    e(t, 0x6a00001fu | (rm << 16) | (rn << 5));                      /* ands wzr, wn, wm */
}
static inline void e_lslw_i(struct tr64 *t, unsigned rd, unsigned rn, unsigned amt) {
    if (!amt) { if (rd != rn) e_movw(t, rd, rn); return; }
    e(t, 0x53000000u | (((32u - amt) & 31u) << 16) | ((31u - amt) << 10) | (rn << 5) | rd);
}
static inline void e_lsrw_i(struct tr64 *t, unsigned rd, unsigned rn, unsigned amt) {
    if (!amt) { if (rd != rn) e_movw(t, rd, rn); return; }
    e(t, 0x53007c00u | ((amt & 31u) << 16) | (rn << 5) | rd);
}
static inline void e_asrw_i(struct tr64 *t, unsigned rd, unsigned rn, unsigned amt) {
    if (!amt) { if (rd != rn) e_movw(t, rd, rn); return; }
    e(t, 0x13007c00u | ((amt & 31u) << 16) | (rn << 5) | rd);
}
static inline void e_rorw_i(struct tr64 *t, unsigned rd, unsigned rn, unsigned amt) {
    if (!amt) { if (rd != rn) e_movw(t, rd, rn); return; }
    e(t, 0x13800000u | (rn << 16) | ((amt & 31u) << 10) | (rn << 5) | rd);
}

/* Memory helpers on base pointers (X19 cpu, X20 ctx, X16 RAM page). */
static inline void e_ldrw_i(struct tr64 *t, unsigned rt, unsigned rn, uint32_t bytes) {
    e(t, 0xb9400000u | (((bytes >> 2) & 0xfffu) << 10) | (rn << 5) | rt);
}
static inline void e_strw_i(struct tr64 *t, unsigned rt, unsigned rn, uint32_t bytes) {
    e(t, 0xb9000000u | (((bytes >> 2) & 0xfffu) << 10) | (rn << 5) | rt);
}
static inline void e_ldrx_i(struct tr64 *t, unsigned rt, unsigned rn, uint32_t bytes) {
    e(t, 0xf9400000u | (((bytes >> 3) & 0xfffu) << 10) | (rn << 5) | rt);
}
static inline void e_strx_i(struct tr64 *t, unsigned rt, unsigned rn, uint32_t bytes) {
    e(t, 0xf9000000u | (((bytes >> 3) & 0xfffu) << 10) | (rn << 5) | rt);
}

/* Guest register load/store from struct arm_cpu (X19) with write-through cache. */
static inline void e_get(struct tr64 *t, unsigned wd, unsigned g, uint32_t pc, uint32_t plus) {
    if (g == 15u) { e_mov32(t, wd, pc + plus); return; }
    int s = t->slot_of[g];
    if (s >= 0) {
        unsigned hr = A64_RCACHE_BASE + (unsigned)s;
        if (wd != hr) e_movw(t, wd, hr);
        return;
    }
    e_ldrw_i(t, wd, X19, 4u * g);
    unsigned hr = rcache_bind(t, g);
    if (hr != wd) e_movw(t, hr, wd);
}
static inline void e_put(struct tr64 *t, unsigned ws, unsigned g) {
    e_strw_i(t, ws, X19, 4u * g);
    if (g < 15u) {
        unsigned hr = rcache_bind(t, g);
        if (hr != ws) e_movw(t, hr, ws);
    }
}

/* Synchronize guest NZCV between W22 and hardware NZCV. */
static inline void e_flags_in(struct tr64 *t) {
    if (!t->flags_live) {
        e(t, 0xd51b4200u | X22);                                     /* msr nzcv, x22 */
        t->flags_live = 1;
    }
}
static inline void e_flags_out(struct tr64 *t) {
    e(t, 0xd53b4200u | X22);                                         /* mrs x22, nzcv */
}
static inline void e_flags_sync_to_w22(struct tr64 *t) {
    if (t->flags_live) {
        e_flags_out(t);
        t->flags_live = 0;
    }
}

/* Update guest N and Z in W22 from W_res, optionally updating C from W_c (bit 0)
 * when set_c != 0, and always preserving V (bit 28). */
static void e_set_nzc(struct tr64 *t, unsigned w_res, int set_c, unsigned w_c) {
    e_flags_sync_to_w22(t);
    e_tstw(t, w_res, w_res);                                         /* hw N, Z; C=0, V=0 */
    e(t, 0xd53b4200u | X10);                                         /* mrs x10, nzcv */
    if (set_c) {
        e(t, 0x12040000u | (X22 << 5) | X22);                        /* and w22, w22, #0x10000000 (keep V) */
        e(t, 0x2a007400u | (w_c << 16) | (X22 << 5) | X22);          /* orr w22, w22, w_c, lsl #29 */
    } else {
        e(t, 0x12040400u | (X22 << 5) | X22);                        /* and w22, w22, #0x30000000 (keep C, V) */
    }
    e_orrw(t, X22, X22, X10);                                        /* merge N, Z */
    t->flags_live = 0;
}

/* Call a C helper function. Clobbers X0..X17 and hardware NZCV. */
static void e_call(struct tr64 *t, const void *fn) {
    e_flags_sync_to_w22(t);
    e_mov64(t, X16, (uint64_t)(uintptr_t)fn);
    e(t, 0xd63f0000u | (X16 << 5));                                  /* blr x16 */
    t->flags_live = 0;
    rcache_reset(t);
}

/* Reload guest registers held in caller-saved cache slots after a C call.
 * Guest state in c->r[] is always coherent (write-through), so only the
 * compile-time cache metadata has to survive across a cold helper path. */
static void e_rcache_reload(struct tr64 *t) {
    for (int i = 0; i < A64_RCACHE_N; i++) {
        int g = t->guest_of[i];
        if (g >= 0) e_ldrw_i(t, A64_RCACHE_BASE + (unsigned)i, X19, 4u * (unsigned)g);
    }
}

/* Call a slow-path helper while keeping both the register-cache layout and
 * hardware NZCV live across fast-path merges. Before the call W22 receives
 * the live flags; after it both W22 and hardware NZCV hold the same flags. */
static void e_call_preserve(struct tr64 *t, const void *fn) {
    int live = t->flags_live;
    if (live) e(t, 0xd53b4200u | X22);                               /* mrs x22, nzcv */
    e_mov64(t, X16, (uint64_t)(uintptr_t)fn);
    e(t, 0xd63f0000u | (X16 << 5));                                  /* blr x16 */
    if (live) e(t, 0xd51b4200u | X22);                               /* msr nzcv, x22 */
    e_rcache_reload(t);
}

/* ---------- Block exit & chaining emitters ---------- */

/* Chainable static exit to next_pc after `count` instructions.
 * When cross_isa != 0, toggles the T bit in c->cpsr before jumping/exiting. */
static void e_exit_static(struct tr64 *t, uint32_t next_pc, uint32_t count, int target_thumb) {
    struct fix64 budget = { { 0 }, { 0 }, 0 }, store = { { 0 }, { 0 }, 0 };
    e_flags_sync_to_w22(t);
    e_addw_i(t, X24, X24, count);
    if (target_thumb != t->is_thumb) {
        /* Switch ISA cleanly via c->cpsr bit 5 and return to jit_run(). */
        e_ldrw_i(t, X9, X19, 64u);
        if (target_thumb) e(t, 0x321b0000u | (X9 << 5) | X9);        /* orr w9, w9, #0x20 (immr=27,imms=0) */
        else              e(t, 0x121a7800u | (X9 << 5) | X9);        /* and w9, w9, #~0x20 (immr=26,imms=30) */
        e_strw_i(t, X9, X19, 64u);
        e_mov32(t, X9, next_pc);
        e_strw_i(t, X9, X19, 60u);
        e_mov32(t, X0, 0u);
        e_b(t, g_epilogue);
        return;
    }
    e_cmpw(t, X24, X23);
    e_fwd_bcond(t, &budget, 0x2);                                    /* b.hs budget_out */
    e(t, 0x14000001u);                                               /* site: b +4 (patched later!) */
    e(t, 0x10ffffe9u);                                               /* adr x9, #-4 (addr of site) */
    e_strx_i(t, X9, X20, 16u);                                       /* ctx->link_site = site */
    e_mov32(t, X0, A64_EXIT_LINK);
    e_fwd_b(t, &store);
    fix_here(t, &budget);
    e_mov32(t, X0, 0u);
    fix_here(t, &store);
    e_mov32(t, X9, next_pc);
    e_strw_i(t, X9, X19, 60u);
    e_b(t, g_epilogue);
}

/* Indirect branch exit with inline IBC probe. Target guest PC is in W_target
 * (must be X0..X7 or X25..X28; moved to X15 internally). */
static void e_exit_indirect(struct tr64 *t, unsigned w_target, uint32_t count, int interwork) {
    struct fix64 miss = { { 0 }, { 0 }, 0 };
    e_flags_sync_to_w22(t);
    if (w_target != X15) e_movw(t, X15, w_target);
    e_addw_i(t, X24, X24, count);
    e_cmpw(t, X24, X23);
    e_fwd_bcond(t, &miss, 0x2);                                      /* b.hs: budget exhausted */
    if (interwork) {
        /* Stay in translated code via IBC only when ISA does not change. */
        e_fwd_tbz(t, &miss, X15, 0u, !t->is_thumb);                  /* cross-ISA -> slow interwork */
    }
    if (t->is_thumb) {
        e(t, 0x32000000u | (X15 << 5) | X14);                        /* orr w14, w15, #1 (key = pc|1) */
    } else {
        e(t, 0x121e7400u | (X15 << 5) | X14);                        /* and w14, w15, #~3 (key = pc) */
    }
    e(t, 0x53013000u | (X14 << 5) | X9);                             /* ubfx w9, w14, #1, #12 */
    e_ldrx_i(t, X16, X20, 8u);                                       /* x16 = ctx->ibc */
    e(t, 0x8b295210u);                                               /* add x16, x16, w9, uxtw #4 */
    e(t, 0xa940460au);                                               /* ldp x10, x17, [x16] */
    e(t, 0xeb0e015fu);                                               /* cmp x10, x14 (w14 zero-ext) */
    e_fwd_bcond(t, &miss, 0x1);                                      /* b.ne miss */
    e(t, 0xd61f0220u);                                               /* br x17 */
    fix_here(t, &miss);
    if (interwork) {
        e_strw_i(t, X15, X19, 60u);
        e_mov32(t, X0, A64_EXIT_INTERWORK);
    } else {
        if (t->is_thumb) e(t, 0x121f7800u | (X15 << 5) | X15);       /* and w15, w15, #~1 */
        else             e(t, 0x121e7400u | (X15 << 5) | X15);       /* and w15, w15, #~3 */
        e_strw_i(t, X15, X19, 60u);
        e_mov32(t, X0, 0u);
    }
    e_b(t, g_epilogue);
}

/* ---------- Memory access emitters ---------- */

/* Fast RAM read from address in W25 -> W0 (also survives in W27 if needed).
 * kind: size (1,2,4) | (0x10 if signed). On bus error, exits block cleanly
 * with c->r[15] = ipc before any writeback. */
static void e_mem_read(struct tr64 *t, uint32_t ipc, uint32_t kind) {
    struct fix64 slow = { { 0 }, { 0 }, 0 }, done = { { 0 }, { 0 }, 0 }, ok = { { 0 }, { 0 }, 0 };
    uint32_t size = kind & 7u;
    int is_signed = (kind & 0x10u) != 0;

    e_flags_sync_to_w22(t);
    e_lsrw_i(t, X9, X25, 16u);
    e(t, 0xf8695ab0u);                                               /* ldr x16, [x21, w9, uxtw #3] */
    e_fwd_cbz(t, &slow, 1, X16);
    e(t, 0x12003c00u | (X25 << 5) | X9);                             /* and w9, w25, #0xffff */
    if (size > 1u) {
        e_addw_i(t, X10, X9, size);
        e_lsrw_i(t, X10, X10, 16u);                                  /* off+size > 0xffff? */
        e_fwd_cbnz(t, &slow, 0, X10);                                /* preserves NZCV */
    }
    if (size == 4u)                  e(t, 0xb8694a00u);              /* ldr   w0, [x16, w9, uxtw] */
    else if (size == 2u && is_signed) e(t, 0x78e94a00u);             /* ldrsh w0, [x16, w9, uxtw] */
    else if (size == 2u)             e(t, 0x78694a00u);              /* ldrh  w0, [x16, w9, uxtw] */
    else if (is_signed)              e(t, 0x38e94a00u);              /* ldrsb w0, [x16, w9, uxtw] */
    else                             e(t, 0x38694a00u);              /* ldrb  w0, [x16, w9, uxtw] */
    e_fwd_b(t, &done);

    fix_here(t, &slow);
    e_mov32(t, X9, ipc);
    e_strw_i(t, X9, X19, 60u);                                       /* bus sees access PC */
    e_movx(t, X0, X19);
    e_movw(t, X1, X25);
    e_mov32(t, X2, kind);
    e_call_preserve(t, (const void *)h64_read);
    /* Check A64_JF_RC (bit 2 of ctx->flags at +36) for data abort. */
    e_ldrw_i(t, X9, X20, 36u);
    e_fwd_tbz(t, &ok, X9, 2u, 0);
    e_mov32(t, X9, ipc);
    e_strw_i(t, X9, X19, 60u);
    e_mov32(t, X0, (uint32_t)t->idx | A64_EXIT_MARK);
    e_b(t, g_epilogue);
    fix_here(t, &ok);
    fix_here(t, &done);
}

/* Fast RAM write of W26 to address in W25. On bus error exits at ipc; on
 * device-write stop exits at ipc + step (after applying writeback if any,
 * so the caller passes the writeback register or applies it after).
 * Returns with W28 = 1 if slow path requested block stop, else 0. */
static void e_mem_write(struct tr64 *t, uint32_t ipc, uint32_t size, int *out_can_stop) {
    struct fix64 slow = { { 0 }, { 0 }, 0 }, done = { { 0 }, { 0 }, 0 }, ok = { { 0 }, { 0 }, 0 };
    *out_can_stop = 1;

    e_flags_sync_to_w22(t);
    e_mov32(t, X28, 0u);
    e_lsrw_i(t, X9, X25, 16u);
    e(t, 0xf8695ab0u);                                               /* ldr x16, [x21, w9, uxtw #3] */
    e_fwd_cbz(t, &slow, 1, X16);
    e(t, 0x12003c00u | (X25 << 5) | X9);                             /* and w9, w25, #0xffff */
    if (size > 1u) {
        e_addw_i(t, X10, X9, size);
        e_lsrw_i(t, X10, X10, 16u);                                  /* off+size > 0xffff? */
        e_fwd_cbnz(t, &slow, 0, X10);                                /* preserves NZCV */
    }
    if (size == 4u)      e(t, 0xb8294a1au);                          /* str  w26, [x16, w9, uxtw] */
    else if (size == 2u) e(t, 0x78294a1au);                          /* strh w26, [x16, w9, uxtw] */
    else                 e(t, 0x38294a1au);                          /* strb w26, [x16, w9, uxtw] */
    e_fwd_b(t, &done);

    fix_here(t, &slow);
    e_mov32(t, X9, ipc);
    e_strw_i(t, X9, X19, 60u);
    e_movx(t, X0, X19);
    e_movw(t, X1, X25);
    e_mov32(t, X2, size);
    e_movw(t, X3, X26);
    e_call_preserve(t, (const void *)h64_write);
    e_movw(t, X28, X0);
    /* If data abort (JF_RC), abort immediately BEFORE writeback! */
    e_ldrw_i(t, X9, X20, 36u);
    e_fwd_tbz(t, &ok, X9, 2u, 0);
    e_mov32(t, X9, ipc);
    e_strw_i(t, X9, X19, 60u);
    e_mov32(t, X0, (uint32_t)t->idx | A64_EXIT_MARK);
    e_b(t, g_epilogue);
    fix_here(t, &ok);
    fix_here(t, &done);
}

/* Exit the block if W28 != 0 (a slow device write requested stop). */
static void e_check_write_stop(struct tr64 *t, uint32_t next_pc) {
    struct fix64 cont = { { 0 }, { 0 }, 0 };
    e_fwd_cbz(t, &cont, 0, X28);
    e_flags_sync_to_w22(t);
    e_mov32(t, X9, next_pc);
    e_strw_i(t, X9, X19, 60u);
    e_mov32(t, X0, ((uint32_t)t->idx + 1u) | A64_EXIT_MARK);
    e_b(t, g_epilogue);
    fix_here(t, &cont);
}

/* Fallback to h64_step() for one instruction; continues block if helper returns 0. */
static void e_step_fallback(struct tr64 *t, uint32_t ipc) {
    struct fix64 cont = { { 0 }, { 0 }, 0 };
    e_flags_sync_to_w22(t);
    e_mov32(t, X9, ipc);
    e_strw_i(t, X9, X19, 60u);
    e_movx(t, X0, X19);
    e_movw(t, X1, X22);
    e_mov32(t, X2, (uint32_t)t->idx);
    e_call(t, (const void *)h64_step);
    e_fwd_cbz(t, &cont, 0, X0);
    /* Helper exited: reload W22 from c->cpsr (in case step changed flags). */
    e_ldrw_i(t, X22, X19, 64u);
    e(t, 0x12040c00u | (X22 << 5) | X22);                            /* and w22, w22, #0xf0000000 */
    e_b(t, g_epilogue);
    fix_here(t, &cont);
    e_ldrw_i(t, X22, X19, 64u);
    e(t, 0x12040c00u | (X22 << 5) | X22);
    t->flags_live = 0;
}

/* Direct h64_priv() call with fast inline paths for MRS Rd, CPSR and
 * same-mode MSR CPSR_c, #imm/Rm (the hot RTXC IRQ mask/unmask pair). */
static void e_priv_call(struct tr64 *t, uint32_t ipc, uint32_t orig) {
    /* Fast inline MRS Rd, CPSR (unconditional, R=0, rd != 15). */
    if ((orig & 0xffff0fffu) == 0xe10f0000u && ((orig >> 12) & 0xfu) != 15u) {
        unsigned rd = (orig >> 12) & 0xfu;
        e_flags_sync_to_w22(t);
        e_ldrw_i(t, X9, X19, 64u);                                   /* c->cpsr */
        e_mov32(t, X10, VCPU_HOST_MASK & ~0xf0000000u);              /* Q, GE, T */
        e_andw(t, X9, X9, X10);
        e_orrw(t, X9, X9, X22);                                      /* | NZCV */
        e_ldrx_i(t, X16, X20, 24u);                                  /* vcpu */
        e_ldrw_i(t, X10, X16, 0u);                                   /* vcpu->mode */
        e_ldrw_i(t, X11, X16, 4u);                                   /* vcpu->ctl */
        e_orrw(t, X9, X9, X10);
        e_orrw(t, X9, X9, X11);
        e_put(t, X9, rd);
        return;
    }
    /* Fast inline MSR CPSR_c, #imm / Rm (unconditional, R=0, field_mask=c only). */
    int is_msr_imm = (orig & 0xffff0000u) == 0xe3210000u;
    int is_msr_reg = (orig & 0xffff0ff0u) == 0xe1210000u;
    if (is_msr_imm || is_msr_reg) {
        struct fix64 slow = { { 0 }, { 0 }, 0 }, done = { { 0 }, { 0 }, 0 },
                     no_unmask = { { 0 }, { 0 }, 0 };
        e_flags_sync_to_w22(t);
        if (is_msr_imm) {
            unsigned rot = ((orig >> 8) & 0xfu) * 2u;
            uint32_t imm = orig & 0xffu;
            uint32_t v = rot ? ((imm >> rot) | (imm << (32u - rot))) : imm;
            e_mov32(t, X0, v);
        } else {
            e_get(t, X0, orig & 0xfu, ipc, 8u);
        }
        e_ldrx_i(t, X16, X20, 24u);                                  /* x16 = vcpu */
        e_ldrw_i(t, X9, X16, 0u);                                    /* w9 = vcpu->mode */
        e_cmpw_i(t, X9, VCPU_USR);
        e_fwd_bcond(t, &done, 0x0);                                  /* USR mode: MSR_c is NOP */
        e(t, 0x12001000u | (X0 << 5) | X10);                         /* w10 = val & 0x1f */
        e_cmpw(t, X10, X9);
        e_fwd_bcond(t, &slow, 0x1);                                  /* mode change -> h64_priv */
        /* Same mode: update I/F bits in vcpu->ctl while preserving A bit (bit 8). */
        e_ldrw_i(t, X10, X16, 4u);                                   /* w10 = old ctl */
        e_mov32(t, X11, VCPU_A);
        e_andw(t, X11, X10, X11);                                    /* preserve A */
        e_mov32(t, X12, VCPU_I | VCPU_F);
        e_andw(t, X12, X0, X12);                                     /* new I | F */
        e_orrw(t, X11, X11, X12);                                    /* w11 = new ctl */
        e_strw_i(t, X11, X16, 4u);                                   /* store vcpu->ctl */
        /* Did I or F clear from 1 to 0? */
        e_bicw(t, X12, X10, X11);                                    /* bits cleared */
        e_mov32(t, X9, VCPU_I | VCPU_F);
        e_tstw(t, X12, X9);
        e_fwd_bcond(t, &no_unmask, 0x0);                             /* b.eq: nothing unmasked */
        /* Unmasked I/F: check if an IRQ/FIQ is pending right now. */
        e_movx(t, X0, X19);
        e_mov32(t, X1, (uint32_t)t->idx);
        e_mov32(t, X2, ipc + 4u);
        e_call(t, (const void *)h64_msr_irq_ready);
        e_fwd_cbz(t, &no_unmask, 0, X0);
        e_b(t, g_epilogue);
        fix_here(t, &no_unmask);
        e_fwd_b(t, &done);

        fix_here(t, &slow);
        e_mov32(t, X9, ipc);
        e_strw_i(t, X9, X19, 60u);
        e_movx(t, X0, X19);
        e_movw(t, X1, X22);
        e_mov32(t, X2, (uint32_t)t->idx);
        e_mov32(t, X3, orig);
        e_call(t, (const void *)h64_priv);
        e_fwd_cbz(t, &done, 0, X0);
        e_ldrw_i(t, X22, X19, 64u);
        e(t, 0x12040c00u | (X22 << 5) | X22);
        e_b(t, g_epilogue);
        fix_here(t, &done);
        t->flags_live = 0;
        rcache_reset(t);
        return;
    }

    struct fix64 cont = { { 0 }, { 0 }, 0 };
    e_flags_sync_to_w22(t);
    e_mov32(t, X9, ipc);
    e_strw_i(t, X9, X19, 60u);
    e_movx(t, X0, X19);
    e_movw(t, X1, X22);
    e_mov32(t, X2, (uint32_t)t->idx);
    e_mov32(t, X3, orig);
    e_call(t, (const void *)h64_priv);
    e_fwd_cbz(t, &cont, 0, X0);
    e_ldrw_i(t, X22, X19, 64u);
    e(t, 0x12040c00u | (X22 << 5) | X22);
    e_b(t, g_epilogue);
    fix_here(t, &cont);
    e_ldrw_i(t, X22, X19, 64u);
    e(t, 0x12040c00u | (X22 << 5) | X22);
    t->flags_live = 0;
}

/* Direct h64_cp15() call for CP15 MCR/MRC. */
static void e_cp15_call(struct tr64 *t, uint32_t ipc, uint32_t insn) {
    struct fix64 cont = { { 0 }, { 0 }, 0 };
    e_flags_sync_to_w22(t);
    e_mov32(t, X9, ipc);
    e_strw_i(t, X9, X19, 60u);
    e_movx(t, X0, X19);
    e_movw(t, X1, X22);
    e_mov32(t, X2, (uint32_t)t->idx);
    e_mov32(t, X3, insn);
    e_call(t, (const void *)h64_cp15);
    e_fwd_cbz(t, &cont, 0, X0);
    e_ldrw_i(t, X22, X19, 64u);
    e(t, 0x12040c00u | (X22 << 5) | X22);
    e_b(t, g_epilogue);
    fix_here(t, &cont);
    e_ldrw_i(t, X22, X19, 64u);
    e(t, 0x12040c00u | (X22 << 5) | X22);
    t->flags_live = 0;
}

/* ---------- ARM shifter operand emission ---------- */

/* Emit ARM variable shift (type 0=LSL, 1=LSR, 2=ASR, 3=ROR) of val in W_val
 * by shift count in W_amt (bottom 8 bits). Result -> W_out (may alias W_val).
 * If need_carry != 0, sets W_carry (bit 0) to the ARMv5 shifter carry-out
 * (leaving W_carry as old C from W22 if amt == 0). Clobbers X9, X10. */
static void e_var_shift(struct tr64 *t, unsigned type, unsigned w_out,
                        unsigned w_val, unsigned w_amt, int need_carry, unsigned w_carry) {
    struct fix64 f_zero = { { 0 }, { 0 }, 0 }, f_ge32 = { { 0 }, { 0 }, 0 },
                 f_done = { { 0 }, { 0 }, 0 }, f_gt32 = { { 0 }, { 0 }, 0 };
    e_flags_sync_to_w22(t);
    if (need_carry) {
        e(t, 0x531d76c0u | w_carry);                                 /* ubfx w_carry, w22, #29, #1 */
    }
    e(t, 0x12001c00u | (w_amt << 5) | X9);                           /* and w9, w_amt, #0xff */
    e_fwd_cbz(t, &f_zero, 0, X9);
    if (type == 3u) {
        /* ROR by register: amount &= 31; if 0 -> val unchanged, carry = val[31]. */
        struct fix64 f_r0 = { { 0 }, { 0 }, 0 };
        e(t, 0x12001000u | (X9 << 5) | X9);                          /* and w9, w9, #31 */
        e_fwd_cbz(t, &f_r0, 0, X9);
        if (need_carry) {
            e_subw_i(t, X10, X9, 1u);
            e(t, 0x1ac02400u | (X10 << 16) | (w_val << 5) | w_carry);/* lsrv w_carry, w_val, w10 */
            e(t, 0x12000000u | (w_carry << 5) | w_carry);            /* and w_carry, w_carry, #1 */
        }
        e(t, 0x1ac02c00u | (X9 << 16) | (w_val << 5) | w_out);       /* rorv w_out, w_val, w9 */
        e_fwd_b(t, &f_done);
        fix_here(t, &f_r0);
        if (need_carry) e_lsrw_i(t, w_carry, w_val, 31u);
        if (w_out != w_val) e_movw(t, w_out, w_val);
        e_fwd_b(t, &f_done);
    } else {
        e_cmpw_i(t, X9, 32u);
        e_fwd_bcond(t, &f_ge32, 0x2);                                /* b.hs >= 32 */
        /* 1 <= amt <= 31 */
        if (need_carry) {
            if (type == 0u) {
                e_mov32(t, X10, 32u);
                e_subw(t, X10, X10, X9);                             /* 32 - amt */
            } else {
                e_subw_i(t, X10, X9, 1u);                            /* amt - 1 */
            }
            e(t, 0x1ac02400u | (X10 << 16) | (w_val << 5) | w_carry);
            e(t, 0x12000000u | (w_carry << 5) | w_carry);
        }
        uint32_t op = (type == 0u) ? 0x1ac02000u : (type == 1u) ? 0x1ac02400u : 0x1ac02800u;
        e(t, op | (X9 << 16) | (w_val << 5) | w_out);
        e_fwd_b(t, &f_done);

        /* amt >= 32 */
        fix_here(t, &f_ge32);
        if (type == 2u) {
            if (need_carry) e_lsrw_i(t, w_carry, w_val, 31u);
            e_asrw_i(t, w_out, w_val, 31u);
            e_fwd_b(t, &f_done);
        } else {
            if (need_carry) {
                e_cmpw_i(t, X9, 32u);
                e_fwd_bcond(t, &f_gt32, 0x1);                        /* b.ne (>32 -> carry=0) */
                if (type == 0u) e(t, 0x12000000u | (w_val << 5) | w_carry); /* val & 1 */
                else            e_lsrw_i(t, w_carry, w_val, 31u);
                e_mov32(t, w_out, 0u);
                e_fwd_b(t, &f_done);
                fix_here(t, &f_gt32);
                e_mov32(t, w_carry, 0u);
            }
            e_mov32(t, w_out, 0u);
            e_fwd_b(t, &f_done);
        }
    }
    fix_here(t, &f_zero);
    if (w_out != w_val) e_movw(t, w_out, w_val);
    fix_here(t, &f_done);
    t->flags_live = 0;
}

/* Emit ARM DP operand 2 into W_out (X1). If need_carry != 0, sets *has_carry
 * to 1 if W_carry (X3) holds a new shifter carry bit (0/1), or 0 if old C is
 * unchanged. Clobbers X9, X10, X11. */
static void e_arm_op2(struct tr64 *t, uint32_t insn, uint32_t pc,
                      unsigned w_out, int need_carry, unsigned w_carry, int *has_carry) {
    *has_carry = 0;
    if (insn & 0x02000000u) {
        unsigned rot = ((insn >> 8) & 0xfu) * 2u;
        uint32_t imm = insn & 0xffu;
        uint32_t v = rot ? ((imm >> rot) | (imm << (32u - rot))) : imm;
        e_mov32(t, w_out, v);
        if (need_carry && rot) {
            e_mov32(t, w_carry, v >> 31);
            *has_carry = 1;
        }
        return;
    }
    unsigned rm = insn & 0xfu, type = (insn >> 5) & 3u;
    if (!(insn & 0x10u)) {
        unsigned amt = (insn >> 7) & 0x1fu;
        e_get(t, X11, rm, pc, 8u);
        if (type == 0u) {
            if (!amt) { e_movw(t, w_out, X11); return; }
            if (need_carry) {
                e(t, 0x53000000u | ((32u - amt) << 16) | ((32u - amt) << 10) | (X11 << 5) | w_carry);
                *has_carry = 1;
            }
            e_lslw_i(t, w_out, X11, amt);
        } else if (type == 1u) {
            if (!amt) {
                if (need_carry) { e_lsrw_i(t, w_carry, X11, 31u); *has_carry = 1; }
                e_mov32(t, w_out, 0u);
            } else {
                if (need_carry) {
                    e(t, 0x53000000u | ((amt - 1u) << 16) | ((amt - 1u) << 10) | (X11 << 5) | w_carry);
                    *has_carry = 1;
                }
                e_lsrw_i(t, w_out, X11, amt);
            }
        } else if (type == 2u) {
            if (!amt) {
                if (need_carry) { e_lsrw_i(t, w_carry, X11, 31u); *has_carry = 1; }
                e_asrw_i(t, w_out, X11, 31u);
            } else {
                if (need_carry) {
                    e(t, 0x53000000u | ((amt - 1u) << 16) | ((amt - 1u) << 10) | (X11 << 5) | w_carry);
                    *has_carry = 1;
                }
                e_asrw_i(t, w_out, X11, amt);
            }
        } else {
            if (!amt) {
                /* RRX: (old_C << 31) | (Rm >> 1); carry_out = Rm[0]. */
                e_flags_sync_to_w22(t);
                if (need_carry) {
                    e(t, 0x12000000u | (X11 << 5) | w_carry);        /* and w_carry, w11, #1 */
                    *has_carry = 1;
                }
                e_lsrw_i(t, w_out, X11, 1u);
                e(t, 0x531d76c9u);                                   /* ubfx w9, w22, #29, #1 */
                e(t, 0x2a097c00u | (w_out << 5) | w_out);            /* orr w_out, w_out, w9, lsl #31 */
            } else {
                if (need_carry) {
                    e(t, 0x53000000u | ((amt - 1u) << 16) | ((amt - 1u) << 10) | (X11 << 5) | w_carry);
                    *has_carry = 1;
                }
                e_rorw_i(t, w_out, X11, amt);
            }
        }
        return;
    }
    /* Register-specified shift: PC reads as pc + 12. */
    e_get(t, X11, rm, pc, 12u);
    e_get(t, X12, (insn >> 8) & 0xfu, pc, 8u);
    e_var_shift(t, type, w_out, X11, X12, need_carry, w_carry);
    *has_carry = need_carry;
}

/* Emit ARM single-load/store immediate-shifted register offset into W_out. */
static void e_arm_shift_imm_off(struct tr64 *t, uint32_t insn, uint32_t pc, unsigned w_out) {
    unsigned rm = insn & 0xfu, type = (insn >> 5) & 3u, amt = (insn >> 7) & 0x1fu;
    e_get(t, X11, rm, pc, 8u);
    if (type == 0u) e_lslw_i(t, w_out, X11, amt);
    else if (type == 1u) { if (amt) e_lsrw_i(t, w_out, X11, amt); else e_mov32(t, w_out, 0u); }
    else if (type == 2u) e_asrw_i(t, w_out, X11, amt ? amt : 31u);
    else if (amt) e_rorw_i(t, w_out, X11, amt);
    else {
        e_flags_sync_to_w22(t);
        e_lsrw_i(t, w_out, X11, 1u);
        e(t, 0x531d76c9u);
        e(t, 0x2a097c00u | (w_out << 5) | w_out);
    }
}

/* ---------- ARM instruction translation ---------- */

/* Translate one ARM instruction at ipc. Returns 1 if it terminates the block. */
static int translate_arm(struct tr64 *t, uint32_t insn, uint32_t ipc) {
    unsigned cond = insn >> 28;
    struct fix64 skip = { { 0 }, { 0 }, 0 };
    int conditional = (cond != 0xeu && cond != 0xfu);

    /* Unconditional space (cond == 0xF): BLX immediate (ARM -> Thumb). */
    if (cond == 0xfu) {
        if ((insn & 0xfe000000u) == 0xfa000000u) {
            int32_t off = (int32_t)(insn << 8) >> 6;
            uint32_t target = ipc + 8u + (uint32_t)off + ((insn >> 23) & 2u);
            e_mov32(t, X9, ipc + 4u);
            e_put(t, X9, 14u);
            e_exit_static(t, target, (uint32_t)t->idx + 1u, 1);
            return 1;
        }
        e_step_fallback(t, ipc);
        return 0;
    }

    /* Direct B / BL: handle conditional branches with 2-way block chaining! */
    if (((insn >> 25) & 7u) == 5u) {
        int32_t off = (int32_t)(insn << 8) >> 6;
        uint32_t target = ipc + 8u + (uint32_t)off;
        int link = (insn & 0x01000000u) != 0;
        if (conditional) {
            e_flags_in(t);
            e_fwd_bcond(t, &skip, cond ^ 1u);
        }
        if (link) {
            e_mov32(t, X9, ipc + 4u);
            e_put(t, X9, 14u);
        }
        e_exit_static(t, target, (uint32_t)t->idx + 1u, 0);
        if (conditional) {
            fix_here(t, &skip);
            t->flags_live = 1;
            e_exit_static(t, ipc + 4u, (uint32_t)t->idx + 1u, 0);
        }
        return 1;
    }

    /* Guard any other conditional instruction with B.!cond skip. */
    if (conditional) {
        e_flags_in(t);
        e_flags_out(t);                                              /* keep W22 synced if skipped */
        e_fwd_bcond(t, &skip, cond ^ 1u);
    }

    int ends_block = 0;
    unsigned top = (insn >> 25) & 7u;

    if (top == 0u && (insn & 0x90u) == 0x90u) {
        if ((insn & 0x0f0000f0u) == 0x00000090u) {
            /* MUL, MLA, UMULL, UMLAL, SMULL, SMLAL */
            unsigned rd = (insn >> 16) & 0xfu, rn = (insn >> 12) & 0xfu;
            unsigned rs = (insn >> 8) & 0xfu, rm = insn & 0xfu;
            int s = (insn >> 20) & 1;
            if ((insn & 0x0f800000u) == 0x00000000u) {
                e_get(t, X0, rm, ipc, 8u);
                e_get(t, X1, rs, ipc, 8u);
                if (insn & 0x00200000u) {
                    e_get(t, X2, rn, ipc, 8u);
                    e(t, 0x1b010800u);                               /* madd w0, w0, w1, w2 */
                } else {
                    e(t, 0x1b017c00u);                               /* mul w0, w0, w1 */
                }
                e_put(t, X0, rd);
                if (s) e_set_nzc(t, X0, 0, XZR);
            } else {
                int is_signed = (insn & 0x00400000u) != 0;
                int is_acc = (insn & 0x00200000u) != 0;
                e_get(t, X0, rm, ipc, 8u);
                e_get(t, X1, rs, ipc, 8u);
                if (is_acc) {
                    e_get(t, X2, rn, ipc, 8u);
                    e_get(t, X3, rd, ipc, 8u);
                    e(t, 0xaa038042u);                               /* orr x2, x2, x3, lsl #32 */
                    e(t, (is_signed ? 0x9b210800u : 0x9ba10800u));   /* s/umaddl x0, w0, w1, x2 */
                } else {
                    e(t, (is_signed ? 0x9b217c00u : 0x9ba17c00u));   /* s/umull x0, w0, w1 */
                }
                e_put(t, X0, rn);                                    /* RdLo */
                e(t, 0xd360fc01u);                                   /* lsr x1, x0, #32 */
                e_put(t, X1, rd);                                    /* RdHi */
                if (s) {
                    /* N = bit 63, Z = (x0 == 0), C and V unchanged. */
                    e_flags_sync_to_w22(t);
                    e(t, 0xea00001fu);                               /* tst x0, x0 (64-bit N, Z) */
                    e(t, 0xd53b4200u | X10);                         /* mrs x10, nzcv */
                    e(t, 0x12040400u | (X22 << 5) | X22);            /* keep C, V */
                    e_orrw(t, X22, X22, X10);
                    t->flags_live = 0;
                }
            }
            goto done_insn;
        }
        /* Extra load/store: LDRH, STRH, LDRSB, LDRSH. SWP/LDRD/STRD -> h64_step. */
        unsigned rn = (insn >> 16) & 0xfu, rd = (insn >> 12) & 0xfu, sh = (insn >> 5) & 3u;
        int load = (insn >> 20) & 1;
        if (sh == 0u || (!load && sh != 1u)) {
            e_step_fallback(t, ipc);
            goto done_insn;
        }
        e_get(t, X25, rn, ipc, 8u);
        if (insn & 0x00400000u) {
            uint32_t imm = (((insn >> 8) & 0xfu) << 4) | (insn & 0xfu);
            e_mov32(t, X1, imm);
        } else {
            e_get(t, X1, insn & 0xfu, ipc, 8u);
        }
        if (insn & 0x00800000u) e_addw(t, X27, X25, X1);
        else                    e_subw(t, X27, X25, X1);
        int pre = (insn & 0x01000000u) != 0;
        int wback = !pre || ((insn & 0x00200000u) != 0);
        if (pre) e_movw(t, X25, X27);
        if (load) {
            uint32_t kind = (sh == 2u) ? (1u | 0x10u) : (sh == 3u) ? (2u | 0x10u) : 2u;
            e_mem_read(t, ipc, kind);
            if (wback && rn != 15u) e_put(t, X27, rn);
            if (rd != 15u) e_put(t, X0, rd);
        } else {
            int can_stop = 0;
            e_get(t, X26, rd, ipc, 12u);
            e_mem_write(t, ipc, 2u, &can_stop);
            if (wback && rn != 15u) e_put(t, X27, rn);
            if (can_stop) e_check_write_stop(t, ipc + 4u);
        }
        goto done_insn;
    }

    if (top == 0u && (insn & 0x01900000u) == 0x01000000u) {
        /* Misc: BX, BLX reg, CLZ, ARMv5TE DSP multiplies, MRS/MSR. */
        if ((insn & 0x0ffffff0u) == 0x012fff10u) {                   /* BX Rm */
            e_get(t, X15, insn & 0xfu, ipc, 8u);
            e_exit_indirect(t, X15, (uint32_t)t->idx + 1u, 1);
            ends_block = !conditional;
            goto done_insn;
        }
        if ((insn & 0x0ffffff0u) == 0x012fff30u) {                   /* BLX Rm */
            e_get(t, X15, insn & 0xfu, ipc, 8u);
            e_mov32(t, X9, ipc + 4u);
            e_put(t, X9, 14u);
            e_exit_indirect(t, X15, (uint32_t)t->idx + 1u, 1);
            ends_block = !conditional;
            goto done_insn;
        }
        if ((insn & 0x0fff0ff0u) == 0x016f0f10u) {                   /* CLZ */
            e_get(t, X0, insn & 0xfu, ipc, 8u);
            e(t, 0x5ac01000u);                                       /* clz w0, w0 */
            e_put(t, X0, (insn >> 12) & 0xfu);
            goto done_insn;
        }
        if ((insn & 0x0ff00090u) == 0x01600080u) {                   /* SMULxy */
            unsigned rd = (insn >> 16) & 0xfu, rs = (insn >> 8) & 0xfu, rm = insn & 0xfu;
            if (rd == 15u) { e_step_fallback(t, ipc); goto done_insn; }
            e_get(t, X0, rm, ipc, 8u);
            e_get(t, X1, rs, ipc, 8u);
            e(t, (insn & 0x20u) ? 0x13107c00u : 0x13003c00u);        /* asr #16 or sxth w0, w0 */
            e(t, (insn & 0x40u) ? 0x13107c21u : 0x13003c21u);        /* asr #16 or sxth w1, w1 */
            e(t, 0x1b017c00u);                                       /* mul w0, w0, w1 */
            e_put(t, X0, rd);
            goto done_insn;
        }
        if ((insn & 0x0ff00090u) == 0x01000080u) {                   /* SMLAxy */
            unsigned rd = (insn >> 16) & 0xfu, rn = (insn >> 12) & 0xfu;
            unsigned rs = (insn >> 8) & 0xfu, rm = insn & 0xfu;
            if (rd == 15u) { e_step_fallback(t, ipc); goto done_insn; }
            struct fix64 no_ovf = { { 0 }, { 0 }, 0 };
            e_get(t, X0, rm, ipc, 8u);
            e_get(t, X1, rs, ipc, 8u);
            e_get(t, X2, rn, ipc, 8u);
            e(t, (insn & 0x20u) ? 0x13107c00u : 0x13003c00u);
            e(t, (insn & 0x40u) ? 0x13107c21u : 0x13003c21u);
            e(t, 0x1b017c00u);                                       /* mul w0, w0, w1 */
            e_flags_sync_to_w22(t);
            e_addsw(t, X0, X0, X2);                                  /* sets hw V on signed ovf */
            e_put(t, X0, rd);
            e_fwd_bcond(t, &no_ovf, 0x7);                            /* b.vc no_ovf */
            e_ldrw_i(t, X9, X19, 64u);
            e(t, 0x32050129u);                                       /* orr w9, w9, #0x08000000 (Q) */
            e_strw_i(t, X9, X19, 64u);
            fix_here(t, &no_ovf);
            t->flags_live = 0;
            goto done_insn;
        }
        if ((insn & 0x0ff00090u) == 0x01200080u) {                   /* SMLAWy / SMULWy */
            unsigned rd = (insn >> 16) & 0xfu, rn = (insn >> 12) & 0xfu;
            unsigned rs = (insn >> 8) & 0xfu, rm = insn & 0xfu;
            if (rd == 15u) { e_step_fallback(t, ipc); goto done_insn; }
            e_get(t, X0, rm, ipc, 8u);
            e_get(t, X1, rs, ipc, 8u);
            e(t, (insn & 0x40u) ? 0x13107c21u : 0x13003c21u);
            e(t, 0x9b217c00u);                                       /* smull x0, w0, w1 */
            e(t, 0x9350fc00u);                                       /* asr x0, x0, #16 */
            if (insn & 0x20u) {
                e_put(t, X0, rd);
            } else {
                struct fix64 no_ovf = { { 0 }, { 0 }, 0 };
                e_get(t, X2, rn, ipc, 8u);
                e_flags_sync_to_w22(t);
                e_addsw(t, X0, X0, X2);
                e_put(t, X0, rd);
                e_fwd_bcond(t, &no_ovf, 0x7);
                e_ldrw_i(t, X9, X19, 64u);
                e(t, 0x32050129u);
                e_strw_i(t, X9, X19, 64u);
                fix_here(t, &no_ovf);
                t->flags_live = 0;
            }
            goto done_insn;
        }
        if ((insn & 0x0fb000f0u) == 0x01000000u || (insn & 0x0fb000f0u) == 0x01200000u) {
            /* Unpatched MRS/MSR. */
            e_priv_call(t, ipc, insn);
            goto done_insn;
        }
        e_step_fallback(t, ipc);
        goto done_insn;
    }

    if (top == 0u || top == 1u) {
        if (top == 1u && (insn & 0x01900000u) == 0x01000000u) {
            if (insn & 0x00200000u) e_priv_call(t, ipc, insn);       /* MSR imm */
            else                    e_step_fallback(t, ipc);
            goto done_insn;
        }
        /* Data processing (all 16 ops). */
        unsigned op = (insn >> 21) & 0xfu, rn = (insn >> 16) & 0xfu, rd = (insn >> 12) & 0xfu;
        int s = (insn >> 20) & 1;
        if (s && rd == 15u) {
            e_priv_call(t, ipc, insn);                               /* exception return */
            goto done_insn;
        }
        int is_logical = (op == 0x0u || op == 0x1u || op == 0x8u || op == 0x9u ||
                          op == 0xcu || op == 0xdu || op == 0xeu || op == 0xfu);
        int has_carry = 0;
        e_arm_op2(t, insn, ipc, X1, s && is_logical, X3, &has_carry);
        if (op != 0xdu && op != 0xfu) {
            uint32_t rn_plus = ((insn & 0x02000010u) == 0x10u) ? 12u : 8u;
            e_get(t, X0, rn, ipc, rn_plus);
        }
        switch (op) {
        case 0x0u: case 0x8u: e_andw(t, X0, X0, X1); break;
        case 0x1u: case 0x9u: e_eorw(t, X0, X0, X1); break;
        case 0x2u: case 0xau:
            if (s) { e_subsw(t, X0, X0, X1); t->flags_live = 1; }
            else   { e_subw(t, X0, X0, X1); }
            break;
        case 0x3u:
            if (s) { e_subsw(t, X0, X1, X0); t->flags_live = 1; }
            else   { e_subw(t, X0, X1, X0); }
            break;
        case 0x4u: case 0xbu:
            if (s) { e_addsw(t, X0, X0, X1); t->flags_live = 1; }
            else   { e_addw(t, X0, X0, X1); }
            break;
        case 0x5u:
            e_flags_in(t);
            e_adcw(t, X0, X0, X1, s);
            if (s) t->flags_live = 1;
            break;
        case 0x6u:
            e_flags_in(t);
            e_sbcw(t, X0, X0, X1, s);
            if (s) t->flags_live = 1;
            break;
        case 0x7u:
            e_flags_in(t);
            e_sbcw(t, X0, X1, X0, s);
            if (s) t->flags_live = 1;
            break;
        case 0xcu: e_orrw(t, X0, X0, X1); break;
        case 0xdu: e_movw(t, X0, X1); break;
        case 0xeu: e_bicw(t, X0, X0, X1); break;
        default:   e_mvn(t, X0, X1); break;
        }
        if (s && is_logical) e_set_nzc(t, X0, has_carry, X3);
        if (op < 0x8u || op > 0xbu) {
            if (rd == 15u) {
                e_exit_indirect(t, X0, (uint32_t)t->idx + 1u, 0);
                ends_block = !conditional;
            } else {
                e_put(t, X0, rd);
            }
        }
        goto done_insn;
    }

    if (top == 2u || (top == 3u && !(insn & 0x10u))) {
        /* Single load/store: LDR, STR, LDRB, STRB. */
        unsigned rn = (insn >> 16) & 0xfu, rd = (insn >> 12) & 0xfu;
        int load = (insn & 0x00100000u) != 0;
        int byte = (insn & 0x00400000u) != 0;
        int pre  = (insn & 0x01000000u) != 0;
        int up   = (insn & 0x00800000u) != 0;
        int wback = !pre || ((insn & 0x00200000u) != 0);
        e_get(t, X25, rn, ipc, 8u);
        if (top == 2u) {
            uint32_t imm = insn & 0xfffu;
            if (up) e_addw_i(t, X27, X25, imm);
            else    e_subw_i(t, X27, X25, imm);
        } else {
            e_arm_shift_imm_off(t, insn, ipc, X1);
            if (up) e_addw(t, X27, X25, X1);
            else    e_subw(t, X27, X25, X1);
        }
        if (pre) e_movw(t, X25, X27);
        if (load) {
            e_mem_read(t, ipc, byte ? 1u : 4u);
            if (wback && rn != 15u) e_put(t, X27, rn);
            if (rd == 15u) {
                e_exit_indirect(t, X0, (uint32_t)t->idx + 1u, 1);
                ends_block = !conditional;
            } else {
                e_put(t, X0, rd);
            }
        } else {
            int can_stop = 0;
            e_get(t, X26, rd, ipc, 12u);
            e_mem_write(t, ipc, byte ? 1u : 4u, &can_stop);
            if (wback && rn != 15u) e_put(t, X27, rn);
            if (can_stop) e_check_write_stop(t, ipc + 4u);
        }
        goto done_insn;
    }

    if (top == 3u && (insn & 0x10u)) {
        /* Trap word (priv_decode) or undefined instruction. */
        uint32_t orig = ((insn & 0xfff000f0u) == 0xe7f000f0u) ? priv_decode(insn) : 0u;
        if (orig && orig != PRIV_SEMIHOST) e_priv_call(t, ipc, orig);
        else                               e_step_fallback(t, ipc);
        goto done_insn;
    }

    if (top == 4u) {
        /* LDM / STM (fast inline RAM path for non-^ forms). */
        if (insn & 0x00400000u) {
            e_priv_call(t, ipc, insn);                               /* LDM/STM with ^ */
            goto done_insn;
        }
        unsigned rn = (insn >> 16) & 0xfu, list = insn & 0xffffu;
        if (rn == 15u || !list) {
            e_step_fallback(t, ipc);
            goto done_insn;
        }
        unsigned count_r = (unsigned)__builtin_popcount(list);
        int load = (insn & 0x00100000u) != 0;
        int pre  = (insn & 0x01000000u) != 0;
        int up   = (insn & 0x00800000u) != 0;
        int wback = (insn & 0x00200000u) != 0;
        struct fix64 slow = { { 0 }, { 0 }, 0 }, done = { { 0 }, { 0 }, 0 };

        e_get(t, X25, rn, ipc, 8u);
        if (up) {
            e_addw_i(t, X27, X25, 4u * count_r);
            if (pre) e_addw_i(t, X25, X25, 4u);
        } else {
            e_subw_i(t, X27, X25, 4u * count_r);
            if (pre) e_movw(t, X25, X27);
            else     e_addw_i(t, X25, X27, 4u);
        }
        /* Fast page check: whole span [start, start + 4*count_r) inside one RAM page. */
        e_flags_sync_to_w22(t);
        e_lsrw_i(t, X9, X25, 16u);
        e(t, 0xf8695ab0u);                                           /* ldr x16, [x21, w9, uxtw #3] */
        e_fwd_cbz(t, &slow, 1, X16);
        e(t, 0x12003c00u | (X25 << 5) | X9);                         /* and w9, w25, #0xffff */
        e_addw_i(t, X10, X9, 4u * count_r);
        e(t, 0x7140415fu);                                           /* cmp w10, #0x10000 */
        e_fwd_bcond(t, &slow, 0x8);                                  /* b.hi slow */
        e(t, 0x8b294210u);                                           /* add x16, x16, w9, uxtw */

        if (load) {
            if (wback) e_put(t, X27, rn);                            /* loaded base wins over writeback */
            unsigned k = 0;
            for (unsigned i = 0; i < 15u; i++) {
                if (!((list >> i) & 1u)) continue;
                e_ldrw_i(t, X9, X16, 4u * k++);
                e_put(t, X9, i);
            }
            if (list & 0x8000u) {
                e_ldrw_i(t, X15, X16, 4u * k);
                e_exit_indirect(t, X15, (uint32_t)t->idx + 1u, 1);
            } else {
                e_fwd_b(t, &done);
            }
        } else {
            unsigned k = 0;
            for (unsigned i = 0; i < 15u; i++) {
                if (!((list >> i) & 1u)) continue;
                e_get(t, X9, i, ipc, 8u);
                e_strw_i(t, X9, X16, 4u * k++);
            }
            if (list & 0x8000u) {
                e_mov32(t, X9, ipc + 12u);
                e_strw_i(t, X9, X16, 4u * k);
            }
            if (wback) e_put(t, X27, rn);
            e_fwd_b(t, &done);
        }

        fix_here(t, &slow);
        e_step_fallback(t, ipc);
        if (load && (list & 0x8000u)) {
            /* h64_step always exits when PC changes; if it returned, guard exit. */
            e_exit_static(t, ipc + 4u, (uint32_t)t->idx + 1u, 0);
            ends_block = !conditional;
        } else {
            fix_here(t, &done);
            t->flags_live = 0;
            rcache_reset(t);
        }
        goto done_insn;
    }

    if (top == 7u && t->has_cp15 && (insn & 0x0f000010u) == 0x0e000010u &&
        ((insn >> 8) & 15u) == 15u) {
        e_cp15_call(t, ipc, insn);
        goto done_insn;
    }

    e_step_fallback(t, ipc);

done_insn:
    if (conditional) {
        e_flags_sync_to_w22(t);
        fix_here(t, &skip);
        t->flags_live = 0;
        rcache_reset(t);
    }
    return ends_block;
}

/* ---------- Thumb-1 instruction translation ---------- */

/* Translate one 16-bit Thumb-1 instruction at ipc. Returns 1 if block ends. */
static int translate_thumb(struct tr64 *t, uint16_t op, uint32_t ipc) {
    unsigned rd = op & 7u, rs = (op >> 3) & 7u, rd8 = (op >> 8) & 7u;
    unsigned top = op >> 12;

    switch (op >> 13) {
    case 0: {
        unsigned type = (op >> 11) & 3u;
        if (type == 3u) {                                            /* ADD/SUB 3-reg or imm3 */
            unsigned sub = (op >> 9) & 1u, imm_form = (op >> 10) & 1u;
            e_get(t, X0, rs, ipc, 4u);
            if (imm_form) e_mov32(t, X1, (op >> 6) & 7u);
            else          e_get(t, X1, (op >> 6) & 7u, ipc, 4u);
            if (sub) e_subsw(t, X0, X0, X1);
            else     e_addsw(t, X0, X0, X1);
            t->flags_live = 1;
            e_put(t, X0, rd);
            return 0;
        }
        /* Format 1: LSL/LSR/ASR #imm5 */
        unsigned imm5 = (op >> 6) & 0x1fu;
        e_get(t, X0, rs, ipc, 4u);
        if (type == 0u) {
            if (!imm5) {
                e_put(t, X0, rd);
                e_set_nzc(t, X0, 0, XZR);
            } else {
                e(t, 0x53000000u | ((32u - imm5) << 16) | ((32u - imm5) << 10) | (X0 << 5) | X3);
                e_lslw_i(t, X0, X0, imm5);
                e_put(t, X0, rd);
                e_set_nzc(t, X0, 1, X3);
            }
        } else if (type == 1u) {
            if (!imm5) {
                e_lsrw_i(t, X3, X0, 31u);
                e_mov32(t, X0, 0u);
            } else {
                e(t, 0x53000000u | ((imm5 - 1u) << 16) | ((imm5 - 1u) << 10) | (X0 << 5) | X3);
                e_lsrw_i(t, X0, X0, imm5);
            }
            e_put(t, X0, rd);
            e_set_nzc(t, X0, 1, X3);
        } else {
            if (!imm5) {
                e_lsrw_i(t, X3, X0, 31u);
                e_asrw_i(t, X0, X0, 31u);
            } else {
                e(t, 0x53000000u | ((imm5 - 1u) << 16) | ((imm5 - 1u) << 10) | (X0 << 5) | X3);
                e_asrw_i(t, X0, X0, imm5);
            }
            e_put(t, X0, rd);
            e_set_nzc(t, X0, 1, X3);
        }
        return 0;
    }
    case 1: {                                                        /* MOV/CMP/ADD/SUB #imm8 */
        unsigned kind = (op >> 11) & 3u, imm = op & 0xffu;
        if (kind == 0u) {
            e_mov32(t, X0, imm);
            e_put(t, X0, rd8);
            e_set_nzc(t, X0, 0, XZR);
        } else {
            e_get(t, X0, rd8, ipc, 4u);
            if (kind == 1u)      { e_cmpw_i(t, X0, imm); }
            else if (kind == 2u) { e_addsw_i(t, X0, X0, imm); e_put(t, X0, rd8); }
            else                 { e_subsw_i(t, X0, X0, imm); e_put(t, X0, rd8); }
            t->flags_live = 1;
        }
        return 0;
    }
    case 2:
        if ((op & 0xfc00u) == 0x4000u) {                             /* ALU ops */
            unsigned alu = (op >> 6) & 0xfu;
            e_get(t, X0, rd, ipc, 4u);
            e_get(t, X1, rs, ipc, 4u);
            switch (alu) {
            case 0x0u: e_andw(t, X0, X0, X1); e_put(t, X0, rd); e_set_nzc(t, X0, 0, XZR); break;
            case 0x1u: e_eorw(t, X0, X0, X1); e_put(t, X0, rd); e_set_nzc(t, X0, 0, XZR); break;
            case 0x2u: case 0x3u: case 0x4u: case 0x7u: {
                unsigned st = (alu == 2u) ? 0u : (alu == 3u) ? 1u : (alu == 4u) ? 2u : 3u;
                e_var_shift(t, st, X0, X0, X1, 1, X3);
                e_put(t, X0, rd);
                e_set_nzc(t, X0, 1, X3);
                break;
            }
            case 0x5u: e_flags_in(t); e_adcw(t, X0, X0, X1, 1); t->flags_live = 1; e_put(t, X0, rd); break;
            case 0x6u: e_flags_in(t); e_sbcw(t, X0, X0, X1, 1); t->flags_live = 1; e_put(t, X0, rd); break;
            case 0x8u: e_andw(t, X0, X0, X1); e_set_nzc(t, X0, 0, XZR); break;
            case 0x9u: e_subsw(t, X0, XZR, X1); t->flags_live = 1; e_put(t, X0, rd); break;
            case 0xau: e_cmpw(t, X0, X1); t->flags_live = 1; break;
            case 0xbu: e_addsw(t, XZR, X0, X1); t->flags_live = 1; break;
            case 0xcu: e_orrw(t, X0, X0, X1); e_put(t, X0, rd); e_set_nzc(t, X0, 0, XZR); break;
            case 0xdu: e(t, 0x1b017c00u); e_put(t, X0, rd); e_set_nzc(t, X0, 0, XZR); break;
            case 0xeu: e_bicw(t, X0, X0, X1); e_put(t, X0, rd); e_set_nzc(t, X0, 0, XZR); break;
            default:   e_mvn(t, X0, X1); e_put(t, X0, rd); e_set_nzc(t, X0, 0, XZR); break;
            }
            return 0;
        }
        if ((op & 0xfc00u) == 0x4400u) {                             /* Hi reg ops / BX / BLX */
            unsigned kind = (op >> 8) & 3u;
            unsigned rdh = (op & 7u) | ((op >> 4) & 8u);
            unsigned rsh = rs | ((op >> 3) & 8u);
            if (kind == 3u) {
                unsigned rm = (op >> 3) & 0xfu;
                if (rm == 15u) e_mov32(t, X15, (ipc + 4u) & ~3u);
                else           e_get(t, X15, rm, ipc, 4u);
                if (op & 0x80u) { e_mov32(t, X9, (ipc + 2u) | 1u); e_put(t, X9, 14u); }
                e_exit_indirect(t, X15, (uint32_t)t->idx + 1u, 1);
                return 1;
            }
            if (kind == 1u) {
                e_get(t, X0, rdh, ipc, 4u);
                e_get(t, X1, rsh, ipc, 4u);
                e_cmpw(t, X0, X1);
                t->flags_live = 1;
                return 0;
            }
            if (kind == 0u) {
                e_get(t, X0, rdh, ipc, 4u);
                e_get(t, X1, rsh, ipc, 4u);
                e_addw(t, X0, X0, X1);
            } else {
                e_get(t, X0, rsh, ipc, 4u);
            }
            if (rdh == 15u) {
                e_exit_indirect(t, X0, (uint32_t)t->idx + 1u, 0);
                return 1;
            }
            e_put(t, X0, rdh);
            return 0;
        }
        if ((op & 0xf800u) == 0x4800u) {                             /* LDR Rd, [pc, #imm] */
            uint32_t addr = ((ipc + 4u) & ~3u) + (uint32_t)(op & 0xffu) * 4u;
            e_mov32(t, X25, addr);
            e_mem_read(t, ipc, 4u);
            e_put(t, X0, rd8);
            return 0;
        }
        if ((op & 0xf000u) == 0x5000u) {                             /* Reg-offset LDR/STR */
            unsigned sel = (op >> 9) & 7u;
            e_get(t, X0, (op >> 3) & 7u, ipc, 4u);
            e_get(t, X1, (op >> 6) & 7u, ipc, 4u);
            e_addw(t, X25, X0, X1);
            if (sel < 3u) {
                int can_stop = 0;
                uint32_t sz = (sel == 0u) ? 4u : (sel == 1u) ? 2u : 1u;
                e_get(t, X26, rd, ipc, 4u);
                e_mem_write(t, ipc, sz, &can_stop);
                if (can_stop) e_check_write_stop(t, ipc + 2u);
            } else {
                uint32_t kind = (sel == 3u) ? (1u | 0x10u) : (sel == 4u) ? 4u :
                                (sel == 5u) ? 2u : (sel == 6u) ? 1u : (2u | 0x10u);
                e_mem_read(t, ipc, kind);
                e_put(t, X0, rd);
            }
            return 0;
        }
        e_step_fallback(t, ipc);
        return 0;
    default:
        if (top == 6u || top == 7u || top == 8u) {                   /* Imm LDR(B/H)/STR(B/H) */
            uint32_t sz = (top == 6u) ? 4u : (top == 8u) ? 2u : 1u;
            int load = (op >> 11) & 1;
            uint32_t off = ((uint32_t)((op >> 6) & 0x1fu)) * sz;
            e_get(t, X25, (op >> 3) & 7u, ipc, 4u);
            if (off) e_addw_i(t, X25, X25, off);
            if (load) {
                e_mem_read(t, ipc, sz);
                e_put(t, X0, rd);
            } else {
                int can_stop = 0;
                e_get(t, X26, rd, ipc, 4u);
                e_mem_write(t, ipc, sz, &can_stop);
                if (can_stop) e_check_write_stop(t, ipc + 2u);
            }
            return 0;
        }
        if (top == 9u) {                                             /* SP-rel LDR/STR */
            int load = (op >> 11) & 1;
            uint32_t off = (uint32_t)(op & 0xffu) * 4u;
            e_get(t, X25, 13u, ipc, 4u);
            if (off) e_addw_i(t, X25, X25, off);
            if (load) {
                e_mem_read(t, ipc, 4u);
                e_put(t, X0, rd8);
            } else {
                int can_stop = 0;
                e_get(t, X26, rd8, ipc, 4u);
                e_mem_write(t, ipc, 4u, &can_stop);
                if (can_stop) e_check_write_stop(t, ipc + 2u);
            }
            return 0;
        }
        if (top == 0xau) {                                           /* ADD Rd, pc/sp, #imm */
            uint32_t off = (uint32_t)(op & 0xffu) * 4u;
            if (op & 0x0800u) {
                e_get(t, X0, 13u, ipc, 4u);
                if (off) e_addw_i(t, X0, X0, off);
            } else {
                e_mov32(t, X0, ((ipc + 4u) & ~3u) + off);
            }
            e_put(t, X0, rd8);
            return 0;
        }
        if ((op & 0xfe00u) == 0xb400u || (op & 0xfe00u) == 0xbc00u) { /* PUSH / POP */
            int load = (op & 0xfe00u) == 0xbc00u;
            unsigned list = op & 0xffu;
            int has_lr_pc = (op & 0x100u) != 0;
            unsigned nreg = (unsigned)__builtin_popcount(list) + (unsigned)has_lr_pc;
            if (!nreg) return 0;
            struct fix64 slow = { { 0 }, { 0 }, 0 }, done = { { 0 }, { 0 }, 0 };
            e_get(t, X25, 13u, ipc, 4u);
            if (load) e_addw_i(t, X27, X25, 4u * nreg);
            else { e_subw_i(t, X25, X25, 4u * nreg); e_movw(t, X27, X25); }
            e_flags_sync_to_w22(t);
            e_lsrw_i(t, X9, X25, 16u);
            e(t, 0xf8695ab0u);
            e_fwd_cbz(t, &slow, 1, X16);
            e(t, 0x12003c00u | (X25 << 5) | X9);
            e_addw_i(t, X10, X9, 4u * nreg);
            e(t, 0x7140415fu);
            e_fwd_bcond(t, &slow, 0x8);
            e(t, 0x8b294210u);
            if (load) {
                e_put(t, X27, 13u);
                unsigned k = 0;
                for (unsigned i = 0; i < 8u; i++) {
                    if (!((list >> i) & 1u)) continue;
                    e_ldrw_i(t, X9, X16, 4u * k++);
                    e_put(t, X9, i);
                }
                if (has_lr_pc) {
                    e_ldrw_i(t, X15, X16, 4u * k);
                    e_exit_indirect(t, X15, (uint32_t)t->idx + 1u, 1);
                } else {
                    e_fwd_b(t, &done);
                }
            } else {
                e_put(t, X27, 13u);
                unsigned k = 0;
                for (unsigned i = 0; i < 8u; i++) {
                    if (!((list >> i) & 1u)) continue;
                    e_get(t, X9, i, ipc, 4u);
                    e_strw_i(t, X9, X16, 4u * k++);
                }
                if (has_lr_pc) {
                    e_get(t, X9, 14u, ipc, 4u);
                    e_strw_i(t, X9, X16, 4u * k);
                }
                e_fwd_b(t, &done);
            }
            fix_here(t, &slow);
            e_step_fallback(t, ipc);
            if (load && has_lr_pc) {
                e_exit_static(t, ipc + 2u, (uint32_t)t->idx + 1u, 1);
                return 1;
            }
            fix_here(t, &done);
            t->flags_live = 0;
            rcache_reset(t);
            return 0;
        }
        if ((op & 0xff00u) == 0xb000u) {                             /* ADD/SUB sp, #imm7*4 */
            uint32_t imm = (uint32_t)(op & 0x7fu) * 4u;
            e_get(t, X0, 13u, ipc, 4u);
            if (op & 0x80u) e_subw_i(t, X0, X0, imm);
            else            e_addw_i(t, X0, X0, imm);
            e_put(t, X0, 13u);
            return 0;
        }
        if (top == 0xcu) {                                           /* LDMIA / STMIA */
            unsigned base = (op >> 8) & 7u, list = op & 0xffu;
            int load = (op >> 11) & 1;
            unsigned nreg = (unsigned)__builtin_popcount(list);
            if (!nreg) return 0;
            struct fix64 slow = { { 0 }, { 0 }, 0 }, done = { { 0 }, { 0 }, 0 };
            e_get(t, X25, base, ipc, 4u);
            e_addw_i(t, X27, X25, 4u * nreg);
            e_flags_sync_to_w22(t);
            e_lsrw_i(t, X9, X25, 16u);
            e(t, 0xf8695ab0u);
            e_fwd_cbz(t, &slow, 1, X16);
            e(t, 0x12003c00u | (X25 << 5) | X9);
            e_addw_i(t, X10, X9, 4u * nreg);
            e(t, 0x7140415fu);
            e_fwd_bcond(t, &slow, 0x8);
            e(t, 0x8b294210u);
            unsigned k = 0;
            if (load) {
                for (unsigned i = 0; i < 8u; i++) {
                    if (!((list >> i) & 1u)) continue;
                    e_ldrw_i(t, X9, X16, 4u * k++);
                    e_put(t, X9, i);
                }
                if (!((list >> base) & 1u)) e_put(t, X27, base);
            } else {
                for (unsigned i = 0; i < 8u; i++) {
                    if (!((list >> i) & 1u)) continue;
                    e_get(t, X9, i, ipc, 4u);
                    e_strw_i(t, X9, X16, 4u * k++);
                }
                e_put(t, X27, base);
            }
            e_fwd_b(t, &done);
            fix_here(t, &slow);
            e_step_fallback(t, ipc);
            fix_here(t, &done);
            t->flags_live = 0;
            rcache_reset(t);
            return 0;
        }
        if (top == 0xdu) {                                           /* Cond B / SWI */
            unsigned cond = (op >> 8) & 0xfu;
            if (cond >= 0xeu) { e_step_fallback(t, ipc); return 0; }
            int32_t off = (int32_t)(int8_t)(op & 0xffu) * 2;
            uint32_t target = (uint32_t)((int32_t)ipc + 4 + off);
            struct fix64 nt = { { 0 }, { 0 }, 0 };
            e_flags_in(t);
            e_fwd_bcond(t, &nt, cond ^ 1u);
            e_exit_static(t, target, (uint32_t)t->idx + 1u, 1);
            fix_here(t, &nt);
            t->flags_live = 1;
            e_exit_static(t, ipc + 2u, (uint32_t)t->idx + 1u, 1);
            return 1;
        }
        if ((op & 0xf800u) == 0xe000u) {                             /* Unconditional B */
            int32_t off = ((int32_t)((uint32_t)op << 21)) >> 20;
            uint32_t target = (uint32_t)((int32_t)ipc + 4 + off);
            e_exit_static(t, target, (uint32_t)t->idx + 1u, 1);
            return 1;
        }
        e_step_fallback(t, ipc);
        return 0;
    }
}

/* ---------- Trampoline stubs, block cache, and execution loop ---------- */

/* Build entry trampoline g_enter(x0=c, x1=entry, x2=ctx) and shared g_epilogue. */
static void build_stubs(void) {
    struct tr64 t;
    memset(&t, 0, sizeof t);
    t.p = g_code;
    rcache_reset(&t);
    jit_w_begin();

    /* g_enter: save x19..x30 (96 bytes), load pinned regs, jump to block entry. */
    g_enter = (uint32_t (*)(struct arm_cpu *, const uint32_t *, struct jit64_ctx *))t.p;
    e(&t, 0xa9ba7bfdu);                                              /* stp x29, x30, [sp, #-96]! */
    e(&t, 0xa90153f3u);                                              /* stp x19, x20, [sp, #16] */
    e(&t, 0xa9025bf5u);                                              /* stp x21, x22, [sp, #32] */
    e(&t, 0xa90363f7u);                                              /* stp x23, x24, [sp, #48] */
    e(&t, 0xa9046bf9u);                                              /* stp x25, x26, [sp, #64] */
    e(&t, 0xa90573fbu);                                              /* stp x27, x28, [sp, #80] */
    e_movx(&t, X19, X0);                                             /* x19 = c */
    e_movx(&t, X20, X2);                                             /* x20 = ctx */
    e_ldrx_i(&t, X21, X20, 0u);                                      /* x21 = ctx->ram_lut */
    e_ldrw_i(&t, X22, X19, 64u);                                     /* w22 = c->cpsr & 0xf0000000 */
    e(&t, 0x12040c00u | (X22 << 5) | X22);
    e_ldrw_i(&t, X23, X20, 32u);                                     /* w23 = ctx->budget */
    e_mov32(&t, X24, 0u);                                            /* w24 = count = 0 */
    e(&t, 0xd61f0020u);                                              /* br x1 */

    /* g_epilogue: fold count w24 into w0, store NZCV to c->cpsr, restore & ret. */
    g_epilogue = t.p;
    e_addw(&t, X0, X0, X24);
    e_ldrw_i(&t, X9, X19, 64u);
    e(&t, 0x12006c00u | (X9 << 5) | X9);                             /* and w9, w9, #0x0fffffff */
    e(&t, 0x12040c00u | (X22 << 5) | X10);                           /* and w10, w22, #0xf0000000 */
    e_orrw(&t, X9, X9, X10);
    e_strw_i(&t, X9, X19, 64u);
    e(&t, 0xa94573fbu);                                              /* ldp x27, x28, [sp, #80] */
    e(&t, 0xa9446bf9u);                                              /* ldp x25, x26, [sp, #64] */
    e(&t, 0xa94363f7u);                                              /* ldp x23, x24, [sp, #48] */
    e(&t, 0xa9425bf5u);                                              /* ldp x21, x22, [sp, #32] */
    e(&t, 0xa94153f3u);                                              /* ldp x19, x20, [sp, #16] */
    e(&t, 0xa8c67bfdu);                                              /* ldp x29, x30, [sp], #96 */
    e(&t, 0xd65f03c0u);                                              /* ret */

    g_code_after_stubs = t.p;
    g_code_free = t.p;
    jit_w_end(g_code, t.p);
}

static void flush_all(void) {
    jit_n_flushes++;
    memset(g_table, 0, sizeof g_table);
    for (uint32_t i = 0; i < A64_IBC_SIZE; i++) {
        g_ibc[i].key = 1u;
        g_ibc[i].entry = NULL;
    }
    g_code_free = g_code_after_stubs;
    g_ram_lut_dirty = 1;
}

int jit_init(void) {
    void *p = MAP_FAILED;
    g_wx_mprotect = 0;
#if defined(__APPLE__)
    p = mmap(NULL, A64_CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
             MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT, -1, 0);
#else
    p = mmap(NULL, A64_CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        p = mmap(NULL, A64_CODE_SIZE, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p != MAP_FAILED) {
            if (mprotect(p, A64_CODE_SIZE, PROT_READ | PROT_EXEC) != 0) {
                munmap(p, A64_CODE_SIZE);
                return -1;
            }
            g_wx_mprotect = 1;
        }
    }
#endif
    if (p == MAP_FAILED) return -1;
    g_code = (uint32_t *)p;
    g_code_end = g_code + A64_CODE_SIZE / 4u;
    build_stubs();
    flush_all();
    return 0;
}

void jit_static_code(uint32_t lo, uint32_t hi) {
    (void)lo;
    (void)hi;
}

void jit_flush(void) {
    g_ram_lut_dirty = 1;
    if (!g_code || g_code_free == g_code_after_stubs) return;
    flush_all();
}

static inline uint32_t hash_pc(uint32_t key) {
    return ((key >> 1) ^ (key >> 16) ^ (key >> 27)) & (A64_TABLE_SIZE - 1u);
}

static struct block64 *slot_for(uint32_t key) {
    uint32_t h = hash_pc(key);
    for (int i = 0; i < A64_PROBES; i++) {
        struct block64 *b = &g_table[(h + (uint32_t)i) & (A64_TABLE_SIZE - 1u)];
        if (!b->entry || b->pc == key) return b;
    }
    jit_n_collide++;
    return &g_table[h];
}

static struct block64 *translate(uint32_t key) {
    int is_thumb = (key & 1u) != 0;
    uint32_t pc = key & ~1u;
    if (!jit_code_ptr(pc, is_thumb ? 2u : 4u)) return NULL;
    if ((size_t)((uint8_t *)g_code_end - (uint8_t *)g_code_free) < A64_BLOCK_SPACE)
        flush_all();

    struct block64 *b = slot_for(key);
    struct tr64 t;
    t.p = g_code_free;
    t.flags_live = 0;
    t.idx = 0;
    t.is_thumb = is_thumb;
    t.has_cp15 = g_env && g_env->coprocessor != NULL;
    rcache_reset(&t);
    uint32_t *entry = t.p;
    uint32_t n = 0;

    jit_w_begin();
    for (;;) {
        if (is_thumb) {
            uint32_t ipc = pc + 2u * n;
            const uint8_t *fp = (n < JIT_MAX_BLOCK) ? jit_code_ptr(ipc, 2u) : NULL;
            if (!fp) {
                e_exit_static(&t, ipc, n, 1);
                break;
            }
            uint16_t insn;
            memcpy(&insn, fp, 2);
            /* Combine 32-bit Thumb BL / BLX pair (0xF000 + 0xF800/0xE800). */
            if ((insn & 0xf800u) == 0xf000u && n + 2u <= JIT_MAX_BLOCK) {
                const uint8_t *fp2 = jit_code_ptr(ipc + 2u, 2u);
                if (fp2) {
                    uint16_t insn2;
                    memcpy(&insn2, fp2, 2);
                    if ((insn2 & 0xf800u) == 0xf800u || (insn2 & 0xf801u) == 0xe800u) {
                        int to_arm = (insn2 & 0x1000u) == 0u;
                        int32_t hi_off = ((int32_t)((uint32_t)insn << 21)) >> 9;
                        uint32_t target = ipc + 4u + (uint32_t)hi_off +
                                          (uint32_t)((insn2 & 0x7ffu) << 1);
                        target = to_arm ? (target & ~3u) : (target & ~1u);
                        t.idx = (int)n + 1;
                        n += 2u;
                        e_mov32(&t, X9, (ipc + 4u) | 1u);
                        e_put(&t, X9, 14u);
                        e_exit_static(&t, target, n, !to_arm);
                        break;
                    }
                }
            }
            t.idx = (int)n;
            n++;
            if (translate_thumb(&t, insn, ipc)) break;
        } else {
            uint32_t ipc = pc + 4u * n;
            const uint8_t *fp = (n < JIT_MAX_BLOCK) ? jit_code_ptr(ipc, 4u) : NULL;
            if (!fp) {
                e_exit_static(&t, ipc, n, 0);
                break;
            }
            uint32_t insn;
            memcpy(&insn, fp, 4);
            t.idx = (int)n;
            n++;
            if (translate_arm(&t, insn, ipc)) break;
        }
    }
    jit_w_end(entry, t.p);
    g_code_free = t.p;

    b->pc = key;
    b->n = n;
    b->entry = entry;
    b->is_thumb = is_thumb;
    jit_n_translated++;
    return b;
}

static struct block64 *lookup(uint32_t key) {
    struct block64 *b = slot_for(key);
    if (b->entry && b->pc == key) return b;
    return translate(key);
}

static inline void load_pc64(struct arm_cpu *c, uint32_t val) {
    if (val & 1u) { c->cpsr |= ARM_CPSR_T; c->r[15] = val & ~1u; }
    else          { c->cpsr &= ~ARM_CPSR_T; c->r[15] = val & ~3u; }
}

int jit_run(struct vcpu *v, struct arm_cpu *c, const struct interp_env *env, struct interp_run *run) {
    uint32_t n = 0, idle = run->idle;
    int rc = INTERP_OK;
    g_v = v;
    g_env = env;

    uint32_t cur_gen = s5l8702_enabled() ? s5l8702_ram_gen() : 0u;
    if (g_ram_lut_dirty || env->direct != g_last_direct ||
        env->ram != g_last_ram || env->n_ram != g_last_n_ram ||
        cur_gen != g_last_ram_gen) {
        ram_lut_rebuild(env);
    }
    g_ctx.ram_lut = g_ram_lut;
    g_ctx.ibc = g_ibc;
    g_ctx.vcpu = v;
    run->stop = 0;
    run->last_slow = 0;

    while (n < run->budget) {
        int was_thumb = (c->cpsr & ARM_CPSR_T) != 0;
        uint32_t key = was_thumb ? (c->r[15] | 1u) : c->r[15];
        struct block64 *b = lookup(key);
        if (!b) {
            struct interp_run one;
            memset(&one, 0, sizeof one);
            one.budget = 1u;
            one.idle = idle;
            one.idle_limit = run->idle_limit;
            rc = interp_run(v, c, env, &one);
            if (rc != INTERP_OK) break;
            if (was_thumb) jit_n_thumb += one.n;
            else jit_n_page0 += one.n;
            n += one.n;
            idle = one.idle;
            if (one.last_slow) run->last_slow = 1;
            if (one.stop) { run->stop = 1; break; }
            continue;
        }
        struct ibc64_entry *ie = &g_ibc[(key >> 1) & (A64_IBC_SIZE - 1u)];
        ie->key = (uint64_t)key;
        ie->entry = b->entry;

        g_ctx.flags = 0;
        g_ctx.budget = run->budget - n;
        if (g_ctx.budget > A64_MAX_BUDGET) g_ctx.budget = A64_MAX_BUDGET;

        uint32_t ret = g_enter(c, b->entry, &g_ctx);
        uint32_t cnt = ret & A64_EXIT_COUNT;
        jit_n_blocks++;
        n += cnt;

        if (ret & A64_EXIT_INTERWORK) load_pc64(c, c->r[15]);
        if (ret & A64_EXIT_LINK) {
            jit_n_link++;
            uint64_t flushes_before = jit_n_flushes;
            uint32_t nkey = (c->cpsr & ARM_CPSR_T) ? (c->r[15] | 1u) : c->r[15];
            struct block64 *next = lookup(nkey);
            if (next && jit_n_flushes == flushes_before &&
                g_ctx.link_site >= g_code_after_stubs && g_ctx.link_site < g_code_free) {
                jit_w_begin();
                *g_ctx.link_site = a64_b(g_ctx.link_site, next->entry);
                jit_w_end(g_ctx.link_site, g_ctx.link_site + 1);
            }
        }
        if (g_ctx.flags & A64_JF_RC) { rc = g_rc; break; }
        if (g_ctx.flags & A64_JF_SLOW) { idle = 0; run->last_slow = 1; }
        else idle += cnt;
        if (g_ctx.flags & A64_JF_STOP) { run->stop = 1; break; }
        if (run->idle_limit && idle >= run->idle_limit) { run->stop = 1; break; }
    }
    run->n = n;
    run->idle = idle;
    return rc;
}

#endif /* VPOD_JIT_ARM64_C */
