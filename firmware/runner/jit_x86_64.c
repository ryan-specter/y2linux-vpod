/* ARMv5TE / Thumb-1 -> x86-64 dynamic recompiler (JIT) for vPod.
 *
 * Included by jit.c when building for x86-64 hosts (Windows x64 / MSI Claw,
 * Intel macOS universal x86_64 slice, Linux x86-64). Implements the jit.h
 * contract for both SysV AMD64 and Win64 calling conventions with clean
 * interpreter fallback if executable code mapping is unavailable.
 *
 * Register allocation inside translated x86-64 code:
 *   r12   struct arm_cpu *c (r[0..15] at +0..+60, cpsr at +64)
 *   r13   struct jitx64_ctx *ctx
 *   r14   uintptr_t *ram_lut (65536 entries, host base per 64 KiB page or 0)
 *   r15d  instruction budget for this entry
 *   ebx   instructions executed across chained blocks in this entry
 *   ebp   guest NZCV flags in bits 31..28 (bits 27..0 always 0; Q stays in c->cpsr)
 *   rax, rcx, rdx, rsi, rdi, r8..r11  caller-saved scratch and C helper args
 *
 * Stack discipline:
 *   g_enter saves all callee-saved registers, aligns RSP to 0 mod 16, and
 *   reserves 40 bytes (32-byte Win64 shadow space + 8-byte alignment), so
 *   every `call rax` inside translated code satisfies both SysV AMD64 and
 *   Win64 ABIs without per-call stack adjustments.
 *
 * Memory fast path:
 *   ram_lut[guest_addr >> 16] holds the host pointer for that 64 KiB guest
 *   page when backed directly by DRAM, IRAM, or an active 1 MiB MMU section
 *   alias (such as Click-Wheel games at 0x18000000), and 0 for MMIO, ROM, or
 *   unmapped space.
 *
 * Block chaining & indirect branch cache (IBC):
 *   Static exits emit a 5-byte patchable `jmp rel32`; jit_run() patches it to
 *   jump directly to the target block's entry. Indirect branches probe a
 *   4096-entry inline IBC (`{ uint64_t key; uint8_t *entry; }`).
 */
#ifndef VPOD_JIT_X86_64_C
#define VPOD_JIT_X86_64_C

#include "jit.h"
#include "hostprof.h"
#include "privtrap.h"
#include "dev.h"
#include "s5l8702.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#define X64_CODE_SIZE       (8u << 20)
#define X64_TABLE_SIZE      65536u
#define X64_PROBES          8
#define X64_BLOCK_SPACE     (64u * 1024u)
#define X64_IBC_BITS        12
#define X64_IBC_SIZE        (1u << X64_IBC_BITS)

#define X64_EXIT_COUNT      0xffffu
#define X64_EXIT_INTERWORK  0x10000u
#define X64_EXIT_LINK       0x20000u
#define X64_EXIT_MARK       0x40000u
#define X64_MAX_BUDGET      (X64_EXIT_COUNT - 2u * JIT_MAX_BLOCK)

#define X64_JF_SLOW         1u
#define X64_JF_STOP         2u
#define X64_JF_RC           4u

/* x86-64 register numbers. */
enum {
    RAX = 0, RCX = 1, RDX = 2, RBX = 3, RSP = 4, RBP = 5, RSI = 6, RDI = 7,
    R8 = 8, R9 = 9, R10 = 10, R11 = 11, R12 = 12, R13 = 13, R14 = 14, R15 = 15
};

/* C helper argument registers per host ABI. */
#if defined(_WIN32)
#define ARG0 RCX
#define ARG1 RDX
#define ARG2 R8
#define ARG3 R9
#else
#define ARG0 RDI
#define ARG1 RSI
#define ARG2 RDX
#define ARG3 RCX
#endif

struct ibcx64_entry {
    uint64_t key;               /* +0: pc (ARM) or pc | 1 (Thumb); 1 = empty */
    uint8_t *entry;             /* +8: native x86-64 entry point */
};

/* Runtime context pointed to by R13 inside translated code. Fixed offsets. */
struct jitx64_ctx {
    uintptr_t *ram_lut;         /* +0:  65536-entry 64 KiB page host pointer table */
    struct ibcx64_entry *ibc;   /* +8:  4096-entry indirect branch cache */
    uint8_t *link_site;         /* +16: 5-byte jmp rel32 awaiting link patch */
    struct vcpu *vcpu;          /* +24: virtual privileged CPU state */
    uint32_t budget;            /* +32: instruction budget for this entry */
    uint32_t flags;             /* +36: X64_JF_* bits */
    uint32_t tmp_addr;          /* +40: scratch address surviving helper calls */
    uint32_t tmp_idx;           /* +44: scratch writeback value surviving calls */
    uint32_t tmp_val;           /* +48: scratch store value surviving calls */
    uint32_t tmp_stop;          /* +52: scratch write-stop flag */
};

struct blockx64 {
    uint32_t pc;                /* key: pc (ARM) or pc | 1 (Thumb) */
    uint32_t n;                 /* guest instructions in block */
    uint8_t *entry;             /* native x86-64 entry (NULL = empty) */
    int is_thumb;
};

static uint8_t *g_code, *g_code_end, *g_code_after_stubs, *g_code_free;
static int g_wx_mprotect;
static struct blockx64 g_table[X64_TABLE_SIZE];
static struct ibcx64_entry g_ibc[X64_IBC_SIZE];
static uintptr_t g_ram_lut[65536];
static int g_ram_lut_dirty = 1;
static uint32_t g_last_ram_gen;
static const uint8_t *g_last_direct;
static const struct interp_ram *g_last_ram;
static int g_last_n_ram;

static uint8_t *g_epilogue;
static uint32_t (*g_enter)(struct arm_cpu *c, const uint8_t *entry, struct jitx64_ctx *ctx);
static struct jitx64_ctx g_ctx;
static struct vcpu *g_v;
static const struct interp_env *g_env;
static int g_rc;

uint64_t jit_n_translated, jit_n_blocks, jit_n_flushes, jit_n_stale, jit_n_collide;
uint64_t jit_n_page0, jit_n_thumb;
uint64_t jit_n_step, jit_n_read, jit_n_write, jit_n_link, jit_n_validate, jit_n_priv;
uint64_t jit_n_step_run[4];

/* ARM condition truth table indexed by 4-bit NZCV (bit f = 1 if cond passes). */
static const uint16_t k_arm_cond_mask[16] = {
    0xf0f0u, /* 0x0 EQ: Z==1 */
    0x0f0fu, /* 0x1 NE: Z==0 */
    0xccccu, /* 0x2 CS: C==1 */
    0x3333u, /* 0x3 CC: C==0 */
    0xff00u, /* 0x4 MI: N==1 */
    0x00ffu, /* 0x5 PL: N==0 */
    0xaaaau, /* 0x6 VS: V==1 */
    0x5555u, /* 0x7 VC: V==0 */
    0x0c0cu, /* 0x8 HI: C==1 && Z==0 */
    0xf3f3u, /* 0x9 LS: C==0 || Z==1 */
    0xaa55u, /* 0xA GE: N==V */
    0x55aau, /* 0xB LT: N!=V */
    0x0a05u, /* 0xC GT: Z==0 && N==V */
    0xf5fau, /* 0xD LE: Z==1 || N!=V */
    0xffffu, /* 0xE AL */
    0xffffu, /* 0xF */
};

/* ---------- W^X guards ---------- */

static inline void jit_w_begin(void) {
#if !defined(_WIN32)
    if (g_wx_mprotect) mprotect(g_code, X64_CODE_SIZE, PROT_READ | PROT_WRITE);
#endif
}

static inline void jit_w_end(void) {
#if !defined(_WIN32)
    if (g_wx_mprotect) mprotect(g_code, X64_CODE_SIZE, PROT_READ | PROT_EXEC);
#endif
}

/* ---------- RAM page LUT ---------- */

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
            uint32_t start = r->addr, end = start + r->size;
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

static uint32_t hx64_read(struct arm_cpu *c, uint32_t addr, uint32_t kind) {
    uint32_t val = 0, size = kind & 7u;
    (void)c;
    jit_n_read++;
    if (g_rp_on < 0) g_rp_on = getenv("VPOD_READ_PROF") != NULL;
    if (g_rp_on) g_rp[(addr >> 4) & 511u]++;
    g_ctx.flags |= X64_JF_SLOW;
    if (g_env->bus->read(g_env->bus->ctx, addr, (int)size, &val) != 0) {
        g_ctx.flags |= X64_JF_RC;
        g_rc = INTERP_ERROR;
        return 0;
    }
    if (size == 1u) val = (kind & 0x10u) ? (uint32_t)(int32_t)(int8_t)val : (val & 0xffu);
    else if (size == 2u) val = (kind & 0x10u) ? (uint32_t)(int32_t)(int16_t)val : (val & 0xffffu);
    return val;
}

static uint32_t hx64_write(struct arm_cpu *c, uint32_t addr, uint32_t size, uint32_t val) {
    (void)c;
    jit_n_write++;
    g_ctx.flags |= X64_JF_SLOW;
    uint32_t mask = (size == 4u) ? val : (val & ((1u << (8u * size)) - 1u));
    if (g_env->bus->write(g_env->bus->ctx, addr, (int)size, mask) != 0) {
        g_ctx.flags |= X64_JF_RC;
        g_rc = INTERP_ERROR;
        return 1;
    }
    if (g_env->need_stop && !g_env->need_stop(g_env->ctx)) return 0;
    g_ctx.flags |= X64_JF_STOP;
    return 1;
}

static uint32_t hx64_step(struct arm_cpu *c, uint32_t nzcv, uint32_t idx) {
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
        g_ctx.flags |= X64_JF_RC;
        g_rc = rc;
        c->r[15] = pc;
        return idx | X64_EXIT_MARK;
    }
    if (one.last_slow) g_ctx.flags |= X64_JF_SLOW;
    if (one.stop) g_ctx.flags |= X64_JF_STOP;
    uint32_t expect_pc = pc + (was_t ? 2u : 4u);
    int is_t = (c->cpsr & ARM_CPSR_T) != 0;
    if (one.stop || c->r[15] != expect_pc || is_t != was_t)
        return (idx + 1u) | X64_EXIT_MARK;
    return 0;
}

static uint32_t hx64_priv(struct arm_cpu *c, uint32_t nzcv, uint32_t idx, uint32_t orig) {
    uint32_t pc = c->r[15];
    jit_n_priv++;
    c->cpsr = (c->cpsr & 0x0fffffffu) | (nzcv & 0xf0000000u);
    g_ctx.flags |= X64_JF_SLOW;
    if (vcpu_emu_priv(g_v, c, orig, g_env->bus) != ARM_EMU_OK) {
        g_ctx.flags |= X64_JF_RC;
        g_rc = INTERP_ERROR;
        c->r[15] = pc;
        return idx | X64_EXIT_MARK;
    }
    int stop = !g_env->irq_ready || g_env->irq_ready(g_env->ctx);
    int exc_return = (c->r[15] != pc + 4u);
    if (stop || exc_return) g_ctx.flags |= X64_JF_STOP;
    if (stop || exc_return || (c->cpsr & ARM_CPSR_T))
        return (idx + 1u) | X64_EXIT_MARK;
    return 0;
}

static uint32_t hx64_msr_irq_ready(struct arm_cpu *c, uint32_t idx, uint32_t next_pc) {
    if (!g_env->irq_ready || g_env->irq_ready(g_env->ctx)) {
        g_ctx.flags |= X64_JF_STOP;
        c->r[15] = next_pc;
        return (idx + 1u) | X64_EXIT_MARK;
    }
    return 0;
}

static uint32_t hx64_cp15(struct arm_cpu *c, uint32_t nzcv, uint32_t idx, uint32_t insn) {
    uint32_t pc = c->r[15];
    uint64_t flushes_before = jit_n_flushes;
    c->cpsr = (c->cpsr & 0x0fffffffu) | (nzcv & 0xf0000000u);
    g_ctx.flags |= X64_JF_SLOW;
    if (!arm_cond_pass(insn, c->cpsr)) {
        c->r[15] = pc + 4u;
        return 0;
    }
    if (!g_env->coprocessor || !g_env->coprocessor(g_env->ctx, c, insn)) {
        g_ctx.flags |= X64_JF_RC;
        g_rc = INTERP_STOP;
        c->r[15] = pc;
        return idx | X64_EXIT_MARK;
    }
    c->r[15] = pc + 4u;
    if (g_env->need_stop && g_env->need_stop(g_env->ctx)) {
        g_ctx.flags |= X64_JF_STOP;
        return (idx + 1u) | X64_EXIT_MARK;
    }
    if (jit_n_flushes != flushes_before)
        return (idx + 1u) | X64_EXIT_MARK;
    return 0;
}

/* ---------- x86-64 assembler primitives ---------- */

struct trx64 {
    uint8_t *p;
    int idx;
    int is_thumb;
    int has_cp15;
};

#define X64_MAX_FIX 12
struct fixx64 {
    uint8_t *at[X64_MAX_FIX];   /* pointer to rel32 field */
    int n;
};

static inline void b1(struct trx64 *t, uint8_t v) { *t->p++ = v; }
static inline void b2(struct trx64 *t, uint8_t a, uint8_t b) { *t->p++ = a; *t->p++ = b; }
static inline void b3(struct trx64 *t, uint8_t a, uint8_t b, uint8_t c) { *t->p++ = a; *t->p++ = b; *t->p++ = c; }
static inline void b4(struct trx64 *t, uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
    *t->p++ = a; *t->p++ = b; *t->p++ = c; *t->p++ = d;
}
static inline void b32(struct trx64 *t, uint32_t v) { memcpy(t->p, &v, 4); t->p += 4; }
static inline void b64(struct trx64 *t, uint64_t v) { memcpy(t->p, &v, 8); t->p += 8; }

static inline void rex(struct trx64 *t, int w, unsigned reg, unsigned idx, unsigned rm) {
    uint8_t v = 0x40u | ((uint8_t)(w & 1) << 3) | ((uint8_t)((reg >> 3) & 1) << 2) |
                ((uint8_t)((idx >> 3) & 1) << 1) | (uint8_t)((rm >> 3) & 1);
    if (v != 0x40u) b1(t, v);
}

static inline void rex_byte(struct trx64 *t, unsigned reg, unsigned rm) {
    uint8_t v = 0x40u | ((uint8_t)((reg >> 3) & 1) << 2) | (uint8_t)((rm >> 3) & 1);
    if (v != 0x40u || reg >= 4u || rm >= 4u) b1(t, v);
}

static inline void modrm_rr(struct trx64 *t, unsigned reg, unsigned rm) {
    b1(t, (uint8_t)(0xc0u | ((reg & 7u) << 3) | (rm & 7u)));
}

/* Emit ModRM (+ optional SIB for RSP/R12) + disp8/disp32 for [base + disp]. */
static inline void modrm_disp(struct trx64 *t, unsigned reg, unsigned base, int32_t disp) {
    unsigned b = base & 7u;
    if (disp == 0 && b != 5u) {
        b1(t, (uint8_t)(((reg & 7u) << 3) | b));
        if (b == 4u) b1(t, 0x24u);
    } else if (disp >= -128 && disp <= 127) {
        b1(t, (uint8_t)(0x40u | ((reg & 7u) << 3) | b));
        if (b == 4u) b1(t, 0x24u);
        b1(t, (uint8_t)(int8_t)disp);
    } else {
        b1(t, (uint8_t)(0x80u | ((reg & 7u) << 3) | b));
        if (b == 4u) b1(t, 0x24u);
        b32(t, (uint32_t)disp);
    }
}

/* Emit ModRM + SIB for [base + idx * (1<<scale)]. idx must not be RSP(4). */
static inline void modrm_sib(struct trx64 *t, unsigned reg, unsigned base, unsigned idx, unsigned scale) {
    unsigned b = base & 7u, x = idx & 7u;
    uint8_t sib = (uint8_t)(((scale & 3u) << 6) | (x << 3) | b);
    if (b == 5u) {
        b1(t, (uint8_t)(0x44u | ((reg & 7u) << 3)));
        b1(t, sib);
        b1(t, 0u);
    } else {
        b1(t, (uint8_t)(0x04u | ((reg & 7u) << 3)));
        b1(t, sib);
    }
}

static inline void e_jmp_to(struct trx64 *t, const uint8_t *target) {
    int32_t rel = (int32_t)(target - (t->p + 5));
    b1(t, 0xe9u);
    b32(t, (uint32_t)rel);
}
static inline void e_fwd_jmp(struct trx64 *t, struct fixx64 *f) {
    b1(t, 0xe9u);
    f->at[f->n++] = t->p;
    b32(t, 0u);
}
/* x86 cc: O=0, NO=1, B/C=2, AE/NC=3, E/Z=4, NE/NZ=5, BE=6, A=7, S=8, NS=9 */
static inline void e_fwd_jcc(struct trx64 *t, struct fixx64 *f, uint8_t cc) {
    b2(t, 0x0fu, (uint8_t)(0x80u | (cc & 0xfu)));
    f->at[f->n++] = t->p;
    b32(t, 0u);
}
static void fix_here(struct trx64 *t, struct fixx64 *f) {
    for (int i = 0; i < f->n; i++) {
        int32_t rel = (int32_t)(t->p - (f->at[i] + 4));
        memcpy(f->at[i], &rel, 4);
    }
    f->n = 0;
}

static inline void e_mov32_i(struct trx64 *t, unsigned rd, uint32_t v) {
    rex(t, 0, 0, 0, rd);
    b1(t, (uint8_t)(0xb8u | (rd & 7u)));
    b32(t, v);
}
static inline void e_mov64_i(struct trx64 *t, unsigned rd, uint64_t v) {
    rex(t, 1, 0, 0, rd);
    b1(t, (uint8_t)(0xb8u | (rd & 7u)));
    b64(t, v);
}
static inline void e_mov32(struct trx64 *t, unsigned rd, unsigned rs) {
    if (rd == rs) return;
    rex(t, 0, rs, 0, rd);
    b1(t, 0x89u);
    modrm_rr(t, rs, rd);
}
static inline void e_mov64(struct trx64 *t, unsigned rd, unsigned rs) {
    if (rd == rs) return;
    rex(t, 1, rs, 0, rd);
    b1(t, 0x89u);
    modrm_rr(t, rs, rd);
}
static inline void e_push(struct trx64 *t, unsigned r) {
    rex(t, 0, 0, 0, r);
    b1(t, (uint8_t)(0x50u | (r & 7u)));
}
static inline void e_pop(struct trx64 *t, unsigned r) {
    rex(t, 0, 0, 0, r);
    b1(t, (uint8_t)(0x58u | (r & 7u)));
}

static inline void e_ld32(struct trx64 *t, unsigned rd, unsigned base, int32_t disp) {
    rex(t, 0, rd, 0, base);
    b1(t, 0x8bu);
    modrm_disp(t, rd, base, disp);
}
static inline void e_st32(struct trx64 *t, unsigned rs, unsigned base, int32_t disp) {
    rex(t, 0, rs, 0, base);
    b1(t, 0x89u);
    modrm_disp(t, rs, base, disp);
}
static inline void e_ld64(struct trx64 *t, unsigned rd, unsigned base, int32_t disp) {
    rex(t, 1, rd, 0, base);
    b1(t, 0x8bu);
    modrm_disp(t, rd, base, disp);
}
static inline void e_st64(struct trx64 *t, unsigned rs, unsigned base, int32_t disp) {
    rex(t, 1, rs, 0, base);
    b1(t, 0x89u);
    modrm_disp(t, rs, base, disp);
}

static inline void e_alu32_rr(struct trx64 *t, uint8_t op, unsigned rd, unsigned rs) {
    rex(t, 0, rs, 0, rd);
    b1(t, op);
    modrm_rr(t, rs, rd);
}
static inline void e_add32(struct trx64 *t, unsigned rd, unsigned rs) { e_alu32_rr(t, 0x01u, rd, rs); }
static inline void e_or32(struct trx64 *t, unsigned rd, unsigned rs)  { e_alu32_rr(t, 0x09u, rd, rs); }
static inline void e_adc32(struct trx64 *t, unsigned rd, unsigned rs) { e_alu32_rr(t, 0x11u, rd, rs); }
static inline void e_sbb32(struct trx64 *t, unsigned rd, unsigned rs) { e_alu32_rr(t, 0x19u, rd, rs); }
static inline void e_and32(struct trx64 *t, unsigned rd, unsigned rs) { e_alu32_rr(t, 0x21u, rd, rs); }
static inline void e_sub32(struct trx64 *t, unsigned rd, unsigned rs) { e_alu32_rr(t, 0x29u, rd, rs); }
static inline void e_xor32(struct trx64 *t, unsigned rd, unsigned rs) { e_alu32_rr(t, 0x31u, rd, rs); }
static inline void e_cmp32(struct trx64 *t, unsigned rd, unsigned rs) { e_alu32_rr(t, 0x39u, rd, rs); }
static inline void e_test32(struct trx64 *t, unsigned a, unsigned b)  { e_alu32_rr(t, 0x85u, a, b); }

static inline void e_alu32_ri(struct trx64 *t, unsigned subop, unsigned rd, uint32_t imm) {
    rex(t, 0, 0, 0, rd);
    if ((int32_t)imm >= -128 && (int32_t)imm <= 127) {
        b1(t, 0x83u);
        modrm_rr(t, subop, rd);
        b1(t, (uint8_t)(int8_t)imm);
    } else {
        b1(t, 0x81u);
        modrm_rr(t, subop, rd);
        b32(t, imm);
    }
}
static inline void e_add32_i(struct trx64 *t, unsigned rd, uint32_t imm) { e_alu32_ri(t, 0u, rd, imm); }
static inline void e_or32_i(struct trx64 *t, unsigned rd, uint32_t imm)  { e_alu32_ri(t, 1u, rd, imm); }
static inline void e_and32_i(struct trx64 *t, unsigned rd, uint32_t imm) { e_alu32_ri(t, 4u, rd, imm); }
static inline void e_sub32_i(struct trx64 *t, unsigned rd, uint32_t imm) { e_alu32_ri(t, 5u, rd, imm); }
static inline void e_cmp32_i(struct trx64 *t, unsigned rd, uint32_t imm) { e_alu32_ri(t, 7u, rd, imm); }

static inline void e_test32_i(struct trx64 *t, unsigned rd, uint32_t imm) {
    rex(t, 0, 0, 0, rd);
    b1(t, 0xf7u);
    modrm_rr(t, 0u, rd);
    b32(t, imm);
}
static inline void e_not32(struct trx64 *t, unsigned rd) {
    rex(t, 0, 0, 0, rd);
    b1(t, 0xf7u);
    modrm_rr(t, 2u, rd);
}
static inline void e_neg32(struct trx64 *t, unsigned rd) {
    rex(t, 0, 0, 0, rd);
    b1(t, 0xf7u);
    modrm_rr(t, 3u, rd);
}
static inline void e_imul32(struct trx64 *t, unsigned rd, unsigned rs) {
    rex(t, 0, rd, 0, rs);
    b2(t, 0x0fu, 0xafu);
    modrm_rr(t, rd, rs);
}
static inline void e_sh32_i(struct trx64 *t, unsigned subop, unsigned rd, uint8_t amt) {
    if (!amt) return;
    rex(t, 0, 0, 0, rd);
    b1(t, 0xc1u);
    modrm_rr(t, subop, rd);
    b1(t, amt);
}
static inline void e_shl32_i(struct trx64 *t, unsigned rd, uint8_t a) { e_sh32_i(t, 4u, rd, a); }
static inline void e_shr32_i(struct trx64 *t, unsigned rd, uint8_t a) { e_sh32_i(t, 5u, rd, a); }
static inline void e_sar32_i(struct trx64 *t, unsigned rd, uint8_t a) { e_sh32_i(t, 7u, rd, a); }
static inline void e_ror32_i(struct trx64 *t, unsigned rd, uint8_t a) { e_sh32_i(t, 1u, rd, a); }
static inline void e_sh32_cl(struct trx64 *t, unsigned subop, unsigned rd) {
    rex(t, 0, 0, 0, rd);
    b1(t, 0xd3u);
    modrm_rr(t, subop, rd);
}
static inline void e_setcc(struct trx64 *t, uint8_t cc, unsigned r8) {
    rex_byte(t, 0, r8);
    b2(t, 0x0fu, (uint8_t)(0x90u | (cc & 0xfu)));
    modrm_rr(t, 0u, r8);
}
static inline void e_movzx8(struct trx64 *t, unsigned rd, unsigned r8) {
    rex_byte(t, rd, r8);
    b2(t, 0x0fu, 0xb6u);
    modrm_rr(t, rd, r8);
}
static inline void e_movzx16(struct trx64 *t, unsigned rd, unsigned r16) {
    rex(t, 0, rd, 0, r16);
    b2(t, 0x0fu, 0xb7u);
    modrm_rr(t, rd, r16);
}
static inline void e_movsx16(struct trx64 *t, unsigned rd, unsigned r16) {
    rex(t, 0, rd, 0, r16);
    b2(t, 0x0fu, 0xbfu);
    modrm_rr(t, rd, r16);
}

static inline void e_get(struct trx64 *t, unsigned rd, unsigned g, uint32_t pc, uint32_t plus) {
    if (g == 15u) e_mov32_i(t, rd, pc + plus);
    else e_ld32(t, rd, R12, (int32_t)(4u * g));
}
static inline void e_put(struct trx64 *t, unsigned rs, unsigned g) {
    e_st32(t, rs, R12, (int32_t)(4u * g));
}
static inline void e_call(struct trx64 *t, const void *fn) {
    e_mov64_i(t, RAX, (uint64_t)(uintptr_t)fn);
    b2(t, 0xffu, 0xd0u);                                             /* call rax */
}

/* ---------- ARM NZCV flag helpers ---------- */

static void e_capture_nzcv(struct trx64 *t, int invert_c) {
    e_setcc(t, 0x8u, R8);                                            /* N */
    e_setcc(t, 0x4u, R9);                                            /* Z */
    e_setcc(t, invert_c ? 0x3u : 0x2u, R10);                         /* C (!borrow on SUB/SBB) */
    e_setcc(t, 0x0u, R11);                                           /* V */
    e_movzx8(t, RBP, R8);
    e_shl32_i(t, RBP, 1u);
    e_movzx8(t, R9, R9);
    e_or32(t, RBP, R9);
    e_shl32_i(t, RBP, 1u);
    e_movzx8(t, R10, R10);
    e_or32(t, RBP, R10);
    e_shl32_i(t, RBP, 1u);
    e_movzx8(t, R11, R11);
    e_or32(t, RBP, R11);
    e_shl32_i(t, RBP, 28u);
}

static void e_set_nzc(struct trx64 *t, unsigned res_reg, int set_c, unsigned c_reg) {
    e_test32(t, res_reg, res_reg);
    e_setcc(t, 0x8u, R8);
    e_setcc(t, 0x4u, R9);
    e_movzx8(t, R8, R8);
    e_shl32_i(t, R8, 31u);
    e_movzx8(t, R9, R9);
    e_shl32_i(t, R9, 30u);
    e_or32(t, R8, R9);
    if (set_c) {
        e_and32_i(t, RBP, 0x10000000u);
        e_mov32(t, R9, c_reg);
        e_and32_i(t, R9, 1u);
        e_shl32_i(t, R9, 29u);
        e_or32(t, R8, R9);
    } else {
        e_and32_i(t, RBP, 0x30000000u);
    }
    e_or32(t, RBP, R8);
}

static inline void e_load_arm_carry(struct trx64 *t, int invert) {
    b4(t, 0x0fu, 0xbau, 0xe5u, 29u);                                 /* bt ebp, 29 */
    if (invert) b1(t, 0xf5u);                                        /* cmc */
}

static void e_skip_if_false(struct trx64 *t, struct fixx64 *skip, unsigned cond) {
    switch (cond) {
    case 0x0u: e_test32_i(t, RBP, 0x40000000u); e_fwd_jcc(t, skip, 0x4u); break;
    case 0x1u: e_test32_i(t, RBP, 0x40000000u); e_fwd_jcc(t, skip, 0x5u); break;
    case 0x2u: e_test32_i(t, RBP, 0x20000000u); e_fwd_jcc(t, skip, 0x4u); break;
    case 0x3u: e_test32_i(t, RBP, 0x20000000u); e_fwd_jcc(t, skip, 0x5u); break;
    case 0x4u: e_test32_i(t, RBP, 0x80000000u); e_fwd_jcc(t, skip, 0x4u); break;
    case 0x5u: e_test32_i(t, RBP, 0x80000000u); e_fwd_jcc(t, skip, 0x5u); break;
    case 0x6u: e_test32_i(t, RBP, 0x10000000u); e_fwd_jcc(t, skip, 0x4u); break;
    case 0x7u: e_test32_i(t, RBP, 0x10000000u); e_fwd_jcc(t, skip, 0x5u); break;
    default:
        e_mov32(t, R8, RBP);
        e_shr32_i(t, R8, 28u);
        e_mov32_i(t, R9, k_arm_cond_mask[cond]);
        rex(t, 0, R8, 0, R9);
        b2(t, 0x0fu, 0xa3u);                                         /* bt r9d, r8d */
        modrm_rr(t, R8, R9);
        e_fwd_jcc(t, skip, 0x3u);                                    /* jnc skip */
        break;
    }
}

/* ---------- Block exit & chaining emitters ---------- */

static void e_exit_static(struct trx64 *t, uint32_t next_pc, uint32_t count, int target_thumb) {
    struct fixx64 budget = { { 0 }, 0 }, store = { { 0 }, 0 };
    e_add32_i(t, RBX, count);
    if (target_thumb != t->is_thumb) {
        e_ld32(t, R8, R12, 64);
        if (target_thumb) e_or32_i(t, R8, ARM_CPSR_T);
        else              e_and32_i(t, R8, ~ARM_CPSR_T);
        e_st32(t, R8, R12, 64);
        e_mov32_i(t, R8, next_pc);
        e_st32(t, R8, R12, 60);
        e_mov32_i(t, RAX, 0u);
        e_jmp_to(t, g_epilogue);
        return;
    }
    e_cmp32(t, RBX, R15);
    e_fwd_jcc(t, &budget, 0x3u);                                     /* jae budget_out */
    uint8_t *site = t->p;
    b1(t, 0xe9u);
    b32(t, 0u);                                                      /* site: jmp +0 */
    e_mov64_i(t, R8, (uint64_t)(uintptr_t)site);
    e_st64(t, R8, R13, 16);
    e_mov32_i(t, RAX, X64_EXIT_LINK);
    e_fwd_jmp(t, &store);
    fix_here(t, &budget);
    e_mov32_i(t, RAX, 0u);
    fix_here(t, &store);
    e_mov32_i(t, R8, next_pc);
    e_st32(t, R8, R12, 60);
    e_jmp_to(t, g_epilogue);
}

static void e_exit_indirect(struct trx64 *t, unsigned target_reg, uint32_t count, int interwork) {
    struct fixx64 miss = { { 0 }, 0 };
    if (target_reg != R11) e_mov32(t, R11, target_reg);
    e_add32_i(t, RBX, count);
    e_cmp32(t, RBX, R15);
    e_fwd_jcc(t, &miss, 0x3u);
    if (interwork) {
        e_test32_i(t, R11, 1u);
        e_fwd_jcc(t, &miss, t->is_thumb ? 0x4u : 0x5u);
    }
    e_mov32(t, R8, R11);
    if (t->is_thumb) e_or32_i(t, R8, 1u);
    else             e_and32_i(t, R8, ~3u);
    e_mov32(t, R9, R8);
    e_shr32_i(t, R9, 1u);
    e_and32_i(t, R9, X64_IBC_SIZE - 1u);
    e_shl32_i(t, R9, 4u);
    e_ld64(t, R10, R13, 8);                                          /* r10 = ctx->ibc */
    rex(t, 1, R9, 0, R10); b1(t, 0x01u); modrm_rr(t, R9, R10);       /* add r10, r9 */
    rex(t, 1, R8, 0, R10); b1(t, 0x39u); modrm_disp(t, R8, R10, 0);  /* cmp [r10], r8 */
    e_fwd_jcc(t, &miss, 0x5u);
    rex(t, 0, 0, 0, R10); b1(t, 0xffu); modrm_disp(t, 4u, R10, 8);   /* jmp [r10+8] */

    fix_here(t, &miss);
    if (interwork) {
        e_st32(t, R11, R12, 60);
        e_mov32_i(t, RAX, X64_EXIT_INTERWORK);
    } else {
        if (t->is_thumb) e_and32_i(t, R11, ~1u);
        else             e_and32_i(t, R11, ~3u);
        e_st32(t, R11, R12, 60);
        e_mov32_i(t, RAX, 0u);
    }
    e_jmp_to(t, g_epilogue);
}

/* ---------- Memory access emitters ---------- */

static void e_mem_read(struct trx64 *t, uint32_t ipc, uint32_t kind) {
    struct fixx64 slow = { { 0 }, 0 }, done = { { 0 }, 0 }, ok = { { 0 }, 0 };
    uint32_t size = kind & 7u;
    int is_signed = (kind & 0x10u) != 0;

    e_st32(t, R8, R13, 40);
    e_mov32(t, R9, R8);
    e_shr32_i(t, R9, 16u);
    rex(t, 1, R10, R9, R14); b1(t, 0x8bu); modrm_sib(t, R10, R14, R9, 3u);
    rex(t, 1, R10, 0, R10);  b1(t, 0x85u); modrm_rr(t, R10, R10);
    e_fwd_jcc(t, &slow, 0x4u);
    e_movzx16(t, R9, R8);
    if (size > 1u) {
        e_mov32(t, R11, R9);
        e_add32_i(t, R11, size);
        e_cmp32_i(t, R11, 0x10000u);
        e_fwd_jcc(t, &slow, 0x7u);
    }
    if (size == 4u) {
        rex(t, 0, RAX, R9, R10); b1(t, 0x8bu); modrm_sib(t, RAX, R10, R9, 0u);
    } else if (size == 2u) {
        rex(t, 0, RAX, R9, R10); b2(t, 0x0fu, is_signed ? 0xbfu : 0xb7u); modrm_sib(t, RAX, R10, R9, 0u);
    } else {
        rex(t, 0, RAX, R9, R10); b2(t, 0x0fu, is_signed ? 0xbeu : 0xb6u); modrm_sib(t, RAX, R10, R9, 0u);
    }
    e_fwd_jmp(t, &done);

    fix_here(t, &slow);
    e_mov32_i(t, R9, ipc);
    e_st32(t, R9, R12, 60);
    e_mov64(t, ARG0, R12);
    e_ld32(t, ARG1, R13, 40);
    e_mov32_i(t, ARG2, kind);
    e_call(t, (const void *)hx64_read);
    e_ld32(t, R9, R13, 36);
    e_test32_i(t, R9, X64_JF_RC);
    e_fwd_jcc(t, &ok, 0x4u);
    e_mov32_i(t, R9, ipc);
    e_st32(t, R9, R12, 60);
    e_mov32_i(t, RAX, (uint32_t)t->idx | X64_EXIT_MARK);
    e_jmp_to(t, g_epilogue);
    fix_here(t, &ok);
    fix_here(t, &done);
}

static void e_mem_write(struct trx64 *t, uint32_t ipc, uint32_t size) {
    struct fixx64 slow = { { 0 }, 0 }, done = { { 0 }, 0 }, ok = { { 0 }, 0 };
    e_st32(t, R8, R13, 40);
    e_st32(t, R11, R13, 48);
    e_mov32_i(t, R9, 0u);
    e_st32(t, R9, R13, 52);

    e_mov32(t, R9, R8);
    e_shr32_i(t, R9, 16u);
    rex(t, 1, R10, R9, R14); b1(t, 0x8bu); modrm_sib(t, R10, R14, R9, 3u);
    rex(t, 1, R10, 0, R10);  b1(t, 0x85u); modrm_rr(t, R10, R10);
    e_fwd_jcc(t, &slow, 0x4u);
    e_movzx16(t, R9, R8);
    if (size > 1u) {
        e_mov32(t, RAX, R9);
        e_add32_i(t, RAX, size);
        e_cmp32_i(t, RAX, 0x10000u);
        e_fwd_jcc(t, &slow, 0x7u);
    }
    if (size == 4u) {
        rex(t, 0, R11, R9, R10); b1(t, 0x89u); modrm_sib(t, R11, R10, R9, 0u);
    } else if (size == 2u) {
        b1(t, 0x66u); rex(t, 0, R11, R9, R10); b1(t, 0x89u); modrm_sib(t, R11, R10, R9, 0u);
    } else {
        rex(t, 0, R11, R9, R10); b1(t, 0x88u); modrm_sib(t, R11, R10, R9, 0u);
    }
    e_fwd_jmp(t, &done);

    fix_here(t, &slow);
    e_mov32_i(t, R9, ipc);
    e_st32(t, R9, R12, 60);
    e_mov64(t, ARG0, R12);
    e_ld32(t, ARG1, R13, 40);
    e_mov32_i(t, ARG2, size);
    e_ld32(t, ARG3, R13, 48);
    e_call(t, (const void *)hx64_write);
    e_st32(t, RAX, R13, 52);
    e_ld32(t, R9, R13, 36);
    e_test32_i(t, R9, X64_JF_RC);
    e_fwd_jcc(t, &ok, 0x4u);
    e_mov32_i(t, R9, ipc);
    e_st32(t, R9, R12, 60);
    e_mov32_i(t, RAX, (uint32_t)t->idx | X64_EXIT_MARK);
    e_jmp_to(t, g_epilogue);
    fix_here(t, &ok);
    fix_here(t, &done);
}

static void e_check_write_stop(struct trx64 *t, uint32_t next_pc) {
    struct fixx64 cont = { { 0 }, 0 };
    e_ld32(t, R9, R13, 52);
    e_test32(t, R9, R9);
    e_fwd_jcc(t, &cont, 0x4u);
    e_mov32_i(t, R9, next_pc);
    e_st32(t, R9, R12, 60);
    e_mov32_i(t, RAX, ((uint32_t)t->idx + 1u) | X64_EXIT_MARK);
    e_jmp_to(t, g_epilogue);
    fix_here(t, &cont);
}

static void e_reload_nzcv(struct trx64 *t) {
    e_ld32(t, RBP, R12, 64);
    e_and32_i(t, RBP, 0xf0000000u);
}

static void e_step_fallback(struct trx64 *t, uint32_t ipc) {
    struct fixx64 cont = { { 0 }, 0 };
    e_mov32_i(t, R9, ipc);
    e_st32(t, R9, R12, 60);
    e_mov64(t, ARG0, R12);
    e_mov32(t, ARG1, RBP);
    e_mov32_i(t, ARG2, (uint32_t)t->idx);
    e_call(t, (const void *)hx64_step);
    e_reload_nzcv(t);
    e_test32(t, RAX, RAX);
    e_fwd_jcc(t, &cont, 0x4u);
    e_jmp_to(t, g_epilogue);
    fix_here(t, &cont);
}

static void e_priv_call(struct trx64 *t, uint32_t ipc, uint32_t orig) {
    /* Fast inline MRS Rd, CPSR (unconditional, R=0, rd != 15). */
    if ((orig & 0xffff0fffu) == 0xe10f0000u && ((orig >> 12) & 0xfu) != 15u) {
        unsigned rd = (orig >> 12) & 0xfu;
        e_ld32(t, RAX, R12, 64);
        e_and32_i(t, RAX, VCPU_HOST_MASK & ~0xf0000000u);
        e_or32(t, RAX, RBP);
        e_ld64(t, R10, R13, 24);
        e_ld32(t, R8, R10, 0);
        e_ld32(t, R9, R10, 4);
        e_or32(t, RAX, R8);
        e_or32(t, RAX, R9);
        e_put(t, RAX, rd);
        return;
    }
    /* Fast inline MSR CPSR_c, #imm / Rm (unconditional, R=0, field_mask=c). */
    int is_msr_imm = (orig & 0xffff0000u) == 0xe3210000u;
    int is_msr_reg = (orig & 0xffff0ff0u) == 0xe1210000u;
    if (is_msr_imm || is_msr_reg) {
        struct fixx64 slow = { { 0 }, 0 }, done = { { 0 }, 0 }, no_unmask = { { 0 }, 0 };
        if (is_msr_imm) {
            unsigned rot = ((orig >> 8) & 0xfu) * 2u;
            uint32_t imm = orig & 0xffu;
            uint32_t v = rot ? ((imm >> rot) | (imm << (32u - rot))) : imm;
            e_mov32_i(t, RAX, v);
        } else {
            e_get(t, RAX, orig & 0xfu, ipc, 8u);
        }
        e_ld64(t, R10, R13, 24);
        e_ld32(t, R8, R10, 0);
        e_cmp32_i(t, R8, VCPU_USR);
        e_fwd_jcc(t, &done, 0x4u);
        e_mov32(t, R9, RAX);
        e_and32_i(t, R9, VCPU_MODE_MASK);
        e_cmp32(t, R9, R8);
        e_fwd_jcc(t, &slow, 0x5u);
        e_ld32(t, R8, R10, 4);
        e_mov32(t, R9, R8);
        e_and32_i(t, R9, VCPU_A);
        e_and32_i(t, RAX, VCPU_I | VCPU_F);
        e_or32(t, R9, RAX);
        e_st32(t, R9, R10, 4);
        e_not32(t, R9);
        e_and32(t, R8, R9);
        e_test32_i(t, R8, VCPU_I | VCPU_F);
        e_fwd_jcc(t, &no_unmask, 0x4u);
        e_mov64(t, ARG0, R12);
        e_mov32_i(t, ARG1, (uint32_t)t->idx);
        e_mov32_i(t, ARG2, ipc + 4u);
        e_call(t, (const void *)hx64_msr_irq_ready);
        e_test32(t, RAX, RAX);
        e_fwd_jcc(t, &no_unmask, 0x4u);
        e_jmp_to(t, g_epilogue);
        fix_here(t, &no_unmask);
        e_fwd_jmp(t, &done);

        fix_here(t, &slow);
        e_mov32_i(t, R9, ipc);
        e_st32(t, R9, R12, 60);
        e_mov64(t, ARG0, R12);
        e_mov32(t, ARG1, RBP);
        e_mov32_i(t, ARG2, (uint32_t)t->idx);
        e_mov32_i(t, ARG3, orig);
        e_call(t, (const void *)hx64_priv);
        e_reload_nzcv(t);
        e_test32(t, RAX, RAX);
        e_fwd_jcc(t, &done, 0x4u);
        e_jmp_to(t, g_epilogue);
        fix_here(t, &done);
        return;
    }

    struct fixx64 cont = { { 0 }, 0 };
    e_mov32_i(t, R9, ipc);
    e_st32(t, R9, R12, 60);
    e_mov64(t, ARG0, R12);
    e_mov32(t, ARG1, RBP);
    e_mov32_i(t, ARG2, (uint32_t)t->idx);
    e_mov32_i(t, ARG3, orig);
    e_call(t, (const void *)hx64_priv);
    e_reload_nzcv(t);
    e_test32(t, RAX, RAX);
    e_fwd_jcc(t, &cont, 0x4u);
    e_jmp_to(t, g_epilogue);
    fix_here(t, &cont);
}

static void e_cp15_call(struct trx64 *t, uint32_t ipc, uint32_t insn) {
    struct fixx64 cont = { { 0 }, 0 };
    e_mov32_i(t, R9, ipc);
    e_st32(t, R9, R12, 60);
    e_mov64(t, ARG0, R12);
    e_mov32(t, ARG1, RBP);
    e_mov32_i(t, ARG2, (uint32_t)t->idx);
    e_mov32_i(t, ARG3, insn);
    e_call(t, (const void *)hx64_cp15);
    e_reload_nzcv(t);
    e_test32(t, RAX, RAX);
    e_fwd_jcc(t, &cont, 0x4u);
    e_jmp_to(t, g_epilogue);
    fix_here(t, &cont);
}

/* ---------- ARM shifter operand emission ---------- */

static void e_var_shift(struct trx64 *t, unsigned type, int need_carry) {
    struct fixx64 f_zero = { { 0 }, 0 }, f_ge32 = { { 0 }, 0 },
                  f_done = { { 0 }, 0 }, f_gt32 = { { 0 }, 0 };
    if (need_carry) {
        e_mov32(t, R10, RBP);
        e_shr32_i(t, R10, 29u);
        e_and32_i(t, R10, 1u);
    }
    e_and32_i(t, RCX, 0xffu);
    e_test32(t, RCX, RCX);
    e_fwd_jcc(t, &f_zero, 0x4u);
    if (type == 3u) {
        struct fixx64 f_r0 = { { 0 }, 0 };
        e_and32_i(t, RCX, 31u);
        e_test32(t, RCX, RCX);
        e_fwd_jcc(t, &f_r0, 0x4u);
        e_sh32_cl(t, 1u, RDX);
        if (need_carry) { e_mov32(t, R10, RDX); e_shr32_i(t, R10, 31u); }
        e_fwd_jmp(t, &f_done);
        fix_here(t, &f_r0);
        if (need_carry) { e_mov32(t, R10, RDX); e_shr32_i(t, R10, 31u); }
        e_fwd_jmp(t, &f_done);
    } else {
        e_cmp32_i(t, RCX, 32u);
        e_fwd_jcc(t, &f_ge32, 0x3u);
        unsigned subop = (type == 0u) ? 4u : (type == 1u) ? 5u : 7u;
        e_sh32_cl(t, subop, RDX);
        if (need_carry) { e_setcc(t, 0x2u, R10); e_movzx8(t, R10, R10); }
        e_fwd_jmp(t, &f_done);

        fix_here(t, &f_ge32);
        if (type == 2u) {
            e_sar32_i(t, RDX, 31u);
            if (need_carry) { e_mov32(t, R10, RDX); e_and32_i(t, R10, 1u); }
            e_fwd_jmp(t, &f_done);
        } else {
            if (need_carry) {
                e_cmp32_i(t, RCX, 32u);
                e_fwd_jcc(t, &f_gt32, 0x5u);
                e_mov32(t, R10, RDX);
                if (type == 0u) e_and32_i(t, R10, 1u);
                else            e_shr32_i(t, R10, 31u);
                e_mov32_i(t, RDX, 0u);
                e_fwd_jmp(t, &f_done);
                fix_here(t, &f_gt32);
                e_mov32_i(t, R10, 0u);
            }
            e_mov32_i(t, RDX, 0u);
            e_fwd_jmp(t, &f_done);
        }
    }
    fix_here(t, &f_zero);
    fix_here(t, &f_done);
}

static void e_arm_op2(struct trx64 *t, uint32_t insn, uint32_t pc,
                      int need_carry, int *has_carry) {
    *has_carry = 0;
    if (insn & 0x02000000u) {
        unsigned rot = ((insn >> 8) & 0xfu) * 2u;
        uint32_t imm = insn & 0xffu;
        uint32_t v = rot ? ((imm >> rot) | (imm << (32u - rot))) : imm;
        e_mov32_i(t, RDX, v);
        if (need_carry && rot) { e_mov32_i(t, R10, v >> 31); *has_carry = 1; }
        return;
    }
    unsigned rm = insn & 0xfu, type = (insn >> 5) & 3u;
    if (!(insn & 0x10u)) {
        uint8_t amt = (uint8_t)((insn >> 7) & 0x1fu);
        e_get(t, RDX, rm, pc, 8u);
        if (type == 0u) {
            if (!amt) return;
            e_shl32_i(t, RDX, amt);
            if (need_carry) { e_setcc(t, 0x2u, R10); e_movzx8(t, R10, R10); *has_carry = 1; }
        } else if (type == 1u) {
            if (!amt) {
                if (need_carry) { e_mov32(t, R10, RDX); e_shr32_i(t, R10, 31u); *has_carry = 1; }
                e_mov32_i(t, RDX, 0u);
            } else {
                e_shr32_i(t, RDX, amt);
                if (need_carry) { e_setcc(t, 0x2u, R10); e_movzx8(t, R10, R10); *has_carry = 1; }
            }
        } else if (type == 2u) {
            if (!amt) {
                if (need_carry) { e_mov32(t, R10, RDX); e_shr32_i(t, R10, 31u); *has_carry = 1; }
                e_sar32_i(t, RDX, 31u);
            } else {
                e_sar32_i(t, RDX, amt);
                if (need_carry) { e_setcc(t, 0x2u, R10); e_movzx8(t, R10, R10); *has_carry = 1; }
            }
        } else {
            if (!amt) {
                if (need_carry) { e_mov32(t, R10, RDX); e_and32_i(t, R10, 1u); *has_carry = 1; }
                e_shr32_i(t, RDX, 1u);
                e_mov32(t, R8, RBP);
                e_and32_i(t, R8, 0x20000000u);
                e_shl32_i(t, R8, 2u);
                e_or32(t, RDX, R8);
            } else {
                e_ror32_i(t, RDX, amt);
                if (need_carry) { e_mov32(t, R10, RDX); e_shr32_i(t, R10, 31u); *has_carry = 1; }
            }
        }
        return;
    }
    e_get(t, RDX, rm, pc, 12u);
    e_get(t, RCX, (insn >> 8) & 0xfu, pc, 8u);
    e_var_shift(t, type, need_carry);
    *has_carry = need_carry;
}

static void e_arm_shift_imm_off(struct trx64 *t, uint32_t insn, uint32_t pc) {
    unsigned rm = insn & 0xfu, type = (insn >> 5) & 3u;
    uint8_t amt = (uint8_t)((insn >> 7) & 0x1fu);
    e_get(t, RDX, rm, pc, 8u);
    if (type == 0u) e_shl32_i(t, RDX, amt);
    else if (type == 1u) { if (amt) e_shr32_i(t, RDX, amt); else e_mov32_i(t, RDX, 0u); }
    else if (type == 2u) e_sar32_i(t, RDX, amt ? amt : 31u);
    else if (amt) e_ror32_i(t, RDX, amt);
    else {
        e_shr32_i(t, RDX, 1u);
        e_mov32(t, R8, RBP);
        e_and32_i(t, R8, 0x20000000u);
        e_shl32_i(t, R8, 2u);
        e_or32(t, RDX, R8);
    }
}

/* ---------- ARM instruction translation ---------- */

static int translate_arm(struct trx64 *t, uint32_t insn, uint32_t ipc) {
    unsigned cond = insn >> 28;
    struct fixx64 skip = { { 0 }, 0 };
    int conditional = (cond != 0xeu && cond != 0xfu);

    if (cond == 0xfu) {
        if ((insn & 0xfe000000u) == 0xfa000000u) {                   /* BLX imm */
            int32_t off = (int32_t)(insn << 8) >> 6;
            uint32_t target = ipc + 8u + (uint32_t)off + ((insn >> 23) & 2u);
            e_mov32_i(t, R8, ipc + 4u);
            e_put(t, R8, 14u);
            e_exit_static(t, target, (uint32_t)t->idx + 1u, 1);
            return 1;
        }
        e_step_fallback(t, ipc);
        return 0;
    }

    if (((insn >> 25) & 7u) == 5u) {                                 /* B / BL */
        int32_t off = (int32_t)(insn << 8) >> 6;
        uint32_t target = ipc + 8u + (uint32_t)off;
        int link = (insn & 0x01000000u) != 0;
        if (conditional) e_skip_if_false(t, &skip, cond);
        if (link) {
            e_mov32_i(t, R8, ipc + 4u);
            e_put(t, R8, 14u);
        }
        e_exit_static(t, target, (uint32_t)t->idx + 1u, 0);
        if (conditional) {
            fix_here(t, &skip);
            e_exit_static(t, ipc + 4u, (uint32_t)t->idx + 1u, 0);
        }
        return 1;
    }

    if (conditional) e_skip_if_false(t, &skip, cond);

    int ends_block = 0;
    unsigned top = (insn >> 25) & 7u;

    if (top == 0u && (insn & 0x90u) == 0x90u) {
        if ((insn & 0x0f0000f0u) == 0x00000090u) {                   /* MUL/MLA/UMULL/SMULL/UMLAL/SMLAL */
            unsigned rd = (insn >> 16) & 0xfu, rn = (insn >> 12) & 0xfu;
            unsigned rs = (insn >> 8) & 0xfu, rm = insn & 0xfu;
            int s = (insn >> 20) & 1;
            if ((insn & 0x0f800000u) == 0x00000000u) {
                e_get(t, RAX, rm, ipc, 8u);
                e_get(t, RDX, rs, ipc, 8u);
                e_imul32(t, RAX, RDX);
                if (insn & 0x00200000u) {
                    e_get(t, RDX, rn, ipc, 8u);
                    e_add32(t, RAX, RDX);
                }
                e_put(t, RAX, rd);
                if (s) e_set_nzc(t, RAX, 0, RAX);
            } else {
                int is_signed = (insn & 0x00400000u) != 0;
                int is_acc = (insn & 0x00200000u) != 0;
                e_get(t, RAX, rm, ipc, 8u);
                e_get(t, RDX, rs, ipc, 8u);
                if (is_signed) {
                    b3(t, 0x48u, 0x63u, 0xc0u);                      /* movsxd rax, eax */
                    b3(t, 0x48u, 0x63u, 0xd2u);                      /* movsxd rdx, edx */
                }
                b4(t, 0x48u, 0x0fu, 0xafu, 0xc2u);                   /* imul rax, rdx */
                if (is_acc) {
                    e_get(t, RCX, rd, ipc, 8u);
                    b4(t, 0x48u, 0xc1u, 0xe1u, 32u);                 /* shl rcx, 32 */
                    e_get(t, R8, rn, ipc, 8u);
                    rex(t, 1, R8, 0, RCX);  b1(t, 0x09u); modrm_rr(t, R8, RCX);
                    rex(t, 1, RCX, 0, RAX); b1(t, 0x01u); modrm_rr(t, RCX, RAX);
                }
                e_put(t, RAX, rn);                                   /* RdLo */
                e_mov64(t, RDX, RAX);
                b4(t, 0x48u, 0xc1u, 0xeau, 32u);                     /* shr rdx, 32 */
                e_put(t, RDX, rd);                                   /* RdHi */
                if (s) {
                    b3(t, 0x48u, 0x85u, 0xc0u);                      /* test rax, rax */
                    e_setcc(t, 0x8u, R8);
                    e_setcc(t, 0x4u, R9);
                    e_movzx8(t, R8, R8); e_shl32_i(t, R8, 31u);
                    e_movzx8(t, R9, R9); e_shl32_i(t, R9, 30u);
                    e_or32(t, R8, R9);
                    e_and32_i(t, RBP, 0x30000000u);
                    e_or32(t, RBP, R8);
                }
            }
            goto done_insn;
        }
        /* LDRH / STRH / LDRSB / LDRSH. SWP / LDRD / STRD -> hx64_step. */
        unsigned rn = (insn >> 16) & 0xfu, rd = (insn >> 12) & 0xfu, sh = (insn >> 5) & 3u;
        int load = (insn >> 20) & 1;
        if (sh == 0u || (!load && sh != 1u)) {
            e_step_fallback(t, ipc);
            goto done_insn;
        }
        e_get(t, R8, rn, ipc, 8u);
        if (insn & 0x00400000u)
            e_mov32_i(t, RDX, (((insn >> 8) & 0xfu) << 4) | (insn & 0xfu));
        else
            e_get(t, RDX, insn & 0xfu, ipc, 8u);
        e_mov32(t, RCX, R8);
        if (insn & 0x00800000u) e_add32(t, RCX, RDX);
        else                    e_sub32(t, RCX, RDX);
        e_st32(t, RCX, R13, 44);                                     /* tmp_idx */
        int pre = (insn & 0x01000000u) != 0;
        int wback = !pre || ((insn & 0x00200000u) != 0);
        if (pre) e_mov32(t, R8, RCX);
        if (load) {
            uint32_t kind = (sh == 2u) ? (1u | 0x10u) : (sh == 3u) ? (2u | 0x10u) : 2u;
            e_mem_read(t, ipc, kind);
            if (wback && rn != 15u) { e_ld32(t, R9, R13, 44); e_put(t, R9, rn); }
            if (rd != 15u) e_put(t, RAX, rd);
        } else {
            e_get(t, R11, rd, ipc, 12u);
            e_mem_write(t, ipc, 2u);
            if (wback && rn != 15u) { e_ld32(t, R9, R13, 44); e_put(t, R9, rn); }
            e_check_write_stop(t, ipc + 4u);
        }
        goto done_insn;
    }

    if (top == 0u && (insn & 0x01900000u) == 0x01000000u) {
        if ((insn & 0x0ffffff0u) == 0x012fff10u) {                   /* BX Rm */
            e_get(t, R11, insn & 0xfu, ipc, 8u);
            e_exit_indirect(t, R11, (uint32_t)t->idx + 1u, 1);
            ends_block = !conditional;
            goto done_insn;
        }
        if ((insn & 0x0ffffff0u) == 0x012fff30u) {                   /* BLX Rm */
            e_get(t, R11, insn & 0xfu, ipc, 8u);
            e_mov32_i(t, R8, ipc + 4u);
            e_put(t, R8, 14u);
            e_exit_indirect(t, R11, (uint32_t)t->idx + 1u, 1);
            ends_block = !conditional;
            goto done_insn;
        }
        if ((insn & 0x0fff0ff0u) == 0x016f0f10u) {                   /* CLZ (portable BSR) */
            struct fixx64 f_z = { { 0 }, 0 }, f_d = { { 0 }, 0 };
            e_get(t, RDX, insn & 0xfu, ipc, 8u);
            e_test32(t, RDX, RDX);
            e_fwd_jcc(t, &f_z, 0x4u);
            b3(t, 0x0fu, 0xbdu, 0xc2u);                              /* bsr eax, edx */
            e_mov32_i(t, R8, 31u);
            e_sub32(t, R8, RAX);
            e_mov32(t, RAX, R8);
            e_fwd_jmp(t, &f_d);
            fix_here(t, &f_z);
            e_mov32_i(t, RAX, 32u);
            fix_here(t, &f_d);
            e_put(t, RAX, (insn >> 12) & 0xfu);
            goto done_insn;
        }
        if ((insn & 0x0ff00090u) == 0x01600080u) {                   /* SMULxy */
            unsigned rd = (insn >> 16) & 0xfu, rs = (insn >> 8) & 0xfu, rm = insn & 0xfu;
            if (rd == 15u) { e_step_fallback(t, ipc); goto done_insn; }
            e_get(t, RAX, rm, ipc, 8u);
            e_get(t, RDX, rs, ipc, 8u);
            if (insn & 0x20u) e_sar32_i(t, RAX, 16u); else e_movsx16(t, RAX, RAX);
            if (insn & 0x40u) e_sar32_i(t, RDX, 16u); else e_movsx16(t, RDX, RDX);
            e_imul32(t, RAX, RDX);
            e_put(t, RAX, rd);
            goto done_insn;
        }
        if ((insn & 0x0ff00090u) == 0x01000080u) {                   /* SMLAxy */
            unsigned rd = (insn >> 16) & 0xfu, rn = (insn >> 12) & 0xfu;
            unsigned rs = (insn >> 8) & 0xfu, rm = insn & 0xfu;
            if (rd == 15u) { e_step_fallback(t, ipc); goto done_insn; }
            struct fixx64 no_ovf = { { 0 }, 0 };
            e_get(t, RAX, rm, ipc, 8u);
            e_get(t, RDX, rs, ipc, 8u);
            e_get(t, RCX, rn, ipc, 8u);
            if (insn & 0x20u) e_sar32_i(t, RAX, 16u); else e_movsx16(t, RAX, RAX);
            if (insn & 0x40u) e_sar32_i(t, RDX, 16u); else e_movsx16(t, RDX, RDX);
            e_imul32(t, RAX, RDX);
            e_add32(t, RAX, RCX);
            e_put(t, RAX, rd);
            e_fwd_jcc(t, &no_ovf, 0x1u);                             /* jno */
            e_ld32(t, R8, R12, 64);
            e_or32_i(t, R8, ARM_CPSR_Q);
            e_st32(t, R8, R12, 64);
            fix_here(t, &no_ovf);
            goto done_insn;
        }
        if ((insn & 0x0ff00090u) == 0x01200080u) {                   /* SMLAWy / SMULWy */
            unsigned rd = (insn >> 16) & 0xfu, rn = (insn >> 12) & 0xfu;
            unsigned rs = (insn >> 8) & 0xfu, rm = insn & 0xfu;
            if (rd == 15u) { e_step_fallback(t, ipc); goto done_insn; }
            e_get(t, RAX, rm, ipc, 8u);
            e_get(t, RDX, rs, ipc, 8u);
            if (insn & 0x40u) e_sar32_i(t, RDX, 16u); else e_movsx16(t, RDX, RDX);
            b3(t, 0x48u, 0x63u, 0xc0u);                              /* movsxd rax, eax */
            b3(t, 0x48u, 0x63u, 0xd2u);                              /* movsxd rdx, edx */
            b4(t, 0x48u, 0x0fu, 0xafu, 0xc2u);                       /* imul rax, rdx */
            b4(t, 0x48u, 0xc1u, 0xf8u, 16u);                         /* sar rax, 16 */
            if (insn & 0x20u) {
                e_put(t, RAX, rd);
            } else {
                struct fixx64 no_ovf = { { 0 }, 0 };
                e_get(t, RCX, rn, ipc, 8u);
                e_add32(t, RAX, RCX);
                e_put(t, RAX, rd);
                e_fwd_jcc(t, &no_ovf, 0x1u);
                e_ld32(t, R8, R12, 64);
                e_or32_i(t, R8, ARM_CPSR_Q);
                e_st32(t, R8, R12, 64);
                fix_here(t, &no_ovf);
            }
            goto done_insn;
        }
        if ((insn & 0x0fb000f0u) == 0x01000000u || (insn & 0x0fb000f0u) == 0x01200000u) {
            e_priv_call(t, ipc, insn);
            goto done_insn;
        }
        e_step_fallback(t, ipc);
        goto done_insn;
    }

    if (top == 0u || top == 1u) {
        if (top == 1u && (insn & 0x01900000u) == 0x01000000u) {
            if (insn & 0x00200000u) e_priv_call(t, ipc, insn);
            else                    e_step_fallback(t, ipc);
            goto done_insn;
        }
        unsigned op = (insn >> 21) & 0xfu, rn = (insn >> 16) & 0xfu, rd = (insn >> 12) & 0xfu;
        int s = (insn >> 20) & 1;
        if (s && rd == 15u) { e_priv_call(t, ipc, insn); goto done_insn; }
        int is_logical = (op == 0x0u || op == 0x1u || op == 0x8u || op == 0x9u ||
                          op == 0xcu || op == 0xdu || op == 0xeu || op == 0xfu);
        int has_carry = 0;
        e_arm_op2(t, insn, ipc, s && is_logical, &has_carry);
        if (op != 0xdu && op != 0xfu) {
            uint32_t rn_plus = ((insn & 0x02000010u) == 0x10u) ? 12u : 8u;
            e_get(t, RAX, rn, ipc, rn_plus);
        }
        switch (op) {
        case 0x0u: case 0x8u: e_and32(t, RAX, RDX); break;
        case 0x1u: case 0x9u: e_xor32(t, RAX, RDX); break;
        case 0x2u: case 0xau: e_sub32(t, RAX, RDX); if (s) e_capture_nzcv(t, 1); break;
        case 0x3u: e_sub32(t, RDX, RAX); e_mov32(t, RAX, RDX); if (s) e_capture_nzcv(t, 1); break;
        case 0x4u: case 0xbu: e_add32(t, RAX, RDX); if (s) e_capture_nzcv(t, 0); break;
        case 0x5u: e_load_arm_carry(t, 0); e_adc32(t, RAX, RDX); if (s) e_capture_nzcv(t, 0); break;
        case 0x6u: e_load_arm_carry(t, 1); e_sbb32(t, RAX, RDX); if (s) e_capture_nzcv(t, 1); break;
        case 0x7u: e_load_arm_carry(t, 1); e_sbb32(t, RDX, RAX); e_mov32(t, RAX, RDX); if (s) e_capture_nzcv(t, 1); break;
        case 0xcu: e_or32(t, RAX, RDX); break;
        case 0xdu: e_mov32(t, RAX, RDX); break;
        case 0xeu: e_not32(t, RDX); e_and32(t, RAX, RDX); break;
        default:   e_mov32(t, RAX, RDX); e_not32(t, RAX); break;
        }
        if (s && is_logical) e_set_nzc(t, RAX, has_carry, R10);
        if (op < 0x8u || op > 0xbu) {
            if (rd == 15u) {
                e_exit_indirect(t, RAX, (uint32_t)t->idx + 1u, 0);
                ends_block = !conditional;
            } else {
                e_put(t, RAX, rd);
            }
        }
        goto done_insn;
    }

    if (top == 2u || (top == 3u && !(insn & 0x10u))) {               /* LDR/STR/LDRB/STRB */
        unsigned rn = (insn >> 16) & 0xfu, rd = (insn >> 12) & 0xfu;
        int load = (insn & 0x00100000u) != 0;
        int byte = (insn & 0x00400000u) != 0;
        int pre  = (insn & 0x01000000u) != 0;
        int up   = (insn & 0x00800000u) != 0;
        int wback = !pre || ((insn & 0x00200000u) != 0);
        e_get(t, R8, rn, ipc, 8u);
        if (top == 2u) e_mov32_i(t, RDX, insn & 0xfffu);
        else           e_arm_shift_imm_off(t, insn, ipc);
        e_mov32(t, RCX, R8);
        if (up) e_add32(t, RCX, RDX);
        else    e_sub32(t, RCX, RDX);
        e_st32(t, RCX, R13, 44);
        if (pre) e_mov32(t, R8, RCX);
        if (load) {
            e_mem_read(t, ipc, byte ? 1u : 4u);
            if (wback && rn != 15u) { e_ld32(t, R9, R13, 44); e_put(t, R9, rn); }
            if (rd == 15u) {
                e_exit_indirect(t, RAX, (uint32_t)t->idx + 1u, 1);
                ends_block = !conditional;
            } else {
                e_put(t, RAX, rd);
            }
        } else {
            e_get(t, R11, rd, ipc, 12u);
            e_mem_write(t, ipc, byte ? 1u : 4u);
            if (wback && rn != 15u) { e_ld32(t, R9, R13, 44); e_put(t, R9, rn); }
            e_check_write_stop(t, ipc + 4u);
        }
        goto done_insn;
    }

    if (top == 3u && (insn & 0x10u)) {
        uint32_t orig = ((insn & 0xfff000f0u) == 0xe7f000f0u) ? priv_decode(insn) : 0u;
        if (orig && orig != PRIV_SEMIHOST) e_priv_call(t, ipc, orig);
        else                               e_step_fallback(t, ipc);
        goto done_insn;
    }

    if (top == 4u) {                                                 /* LDM / STM */
        if (insn & 0x00400000u) { e_priv_call(t, ipc, insn); goto done_insn; }
        unsigned rn = (insn >> 16) & 0xfu, list = insn & 0xffffu;
        if (rn == 15u || !list) { e_step_fallback(t, ipc); goto done_insn; }
        unsigned count_r = (unsigned)__builtin_popcount(list);
        int load = (insn & 0x00100000u) != 0;
        int pre  = (insn & 0x01000000u) != 0;
        int up   = (insn & 0x00800000u) != 0;
        int wback = (insn & 0x00200000u) != 0;
        struct fixx64 slow = { { 0 }, 0 }, done = { { 0 }, 0 };

        e_get(t, R8, rn, ipc, 8u);
        e_mov32(t, RCX, R8);
        if (up) {
            e_add32_i(t, RCX, 4u * count_r);
            if (pre) e_add32_i(t, R8, 4u);
        } else {
            e_sub32_i(t, RCX, 4u * count_r);
            e_mov32(t, R8, RCX);
            if (!pre) e_add32_i(t, R8, 4u);
        }
        e_mov32(t, R9, R8);
        e_shr32_i(t, R9, 16u);
        rex(t, 1, R10, R9, R14); b1(t, 0x8bu); modrm_sib(t, R10, R14, R9, 3u);
        rex(t, 1, R10, 0, R10);  b1(t, 0x85u); modrm_rr(t, R10, R10);
        e_fwd_jcc(t, &slow, 0x4u);
        e_movzx16(t, R9, R8);
        e_mov32(t, R11, R9);
        e_add32_i(t, R11, 4u * count_r);
        e_cmp32_i(t, R11, 0x10000u);
        e_fwd_jcc(t, &slow, 0x7u);
        rex(t, 1, R9, 0, R10); b1(t, 0x01u); modrm_rr(t, R9, R10);   /* r10 += offset */

        if (load) {
            if (wback) e_put(t, RCX, rn);
            unsigned k = 0;
            for (unsigned i = 0; i < 15u; i++) {
                if (!((list >> i) & 1u)) continue;
                e_ld32(t, RAX, R10, (int32_t)(4u * k++));
                e_put(t, RAX, i);
            }
            if (list & 0x8000u) {
                e_ld32(t, R11, R10, (int32_t)(4u * k));
                e_exit_indirect(t, R11, (uint32_t)t->idx + 1u, 1);
            } else {
                e_fwd_jmp(t, &done);
            }
        } else {
            unsigned k = 0;
            for (unsigned i = 0; i < 15u; i++) {
                if (!((list >> i) & 1u)) continue;
                e_get(t, RAX, i, ipc, 8u);
                e_st32(t, RAX, R10, (int32_t)(4u * k++));
            }
            if (list & 0x8000u) {
                e_mov32_i(t, RAX, ipc + 12u);
                e_st32(t, RAX, R10, (int32_t)(4u * k));
            }
            if (wback) e_put(t, RCX, rn);
            e_fwd_jmp(t, &done);
        }

        fix_here(t, &slow);
        e_step_fallback(t, ipc);
        if (load && (list & 0x8000u)) {
            e_exit_static(t, ipc + 4u, (uint32_t)t->idx + 1u, 0);
            ends_block = !conditional;
        } else {
            fix_here(t, &done);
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
    if (conditional) fix_here(t, &skip);
    return ends_block;
}

/* ---------- Thumb-1 instruction translation ---------- */

static int translate_thumb(struct trx64 *t, uint16_t op, uint32_t ipc) {
    unsigned rd = op & 7u, rs = (op >> 3) & 7u, rd8 = (op >> 8) & 7u;
    unsigned top = op >> 12;

    switch (op >> 13) {
    case 0: {
        unsigned type = (op >> 11) & 3u;
        if (type == 3u) {                                            /* ADD/SUB 3-reg / imm3 */
            unsigned sub = (op >> 9) & 1u, imm_form = (op >> 10) & 1u;
            e_get(t, RAX, rs, ipc, 4u);
            if (imm_form) e_mov32_i(t, RDX, (op >> 6) & 7u);
            else          e_get(t, RDX, (op >> 6) & 7u, ipc, 4u);
            if (sub) { e_sub32(t, RAX, RDX); e_capture_nzcv(t, 1); }
            else     { e_add32(t, RAX, RDX); e_capture_nzcv(t, 0); }
            e_put(t, RAX, rd);
            return 0;
        }
        uint8_t imm5 = (uint8_t)((op >> 6) & 0x1fu);
        e_get(t, RAX, rs, ipc, 4u);
        if (type == 0u) {
            if (!imm5) {
                e_put(t, RAX, rd);
                e_set_nzc(t, RAX, 0, RAX);
            } else {
                e_shl32_i(t, RAX, imm5);
                e_setcc(t, 0x2u, R10); e_movzx8(t, R10, R10);
                e_put(t, RAX, rd);
                e_set_nzc(t, RAX, 1, R10);
            }
        } else if (type == 1u) {
            if (!imm5) {
                e_mov32(t, R10, RAX); e_shr32_i(t, R10, 31u);
                e_mov32_i(t, RAX, 0u);
            } else {
                e_shr32_i(t, RAX, imm5);
                e_setcc(t, 0x2u, R10); e_movzx8(t, R10, R10);
            }
            e_put(t, RAX, rd);
            e_set_nzc(t, RAX, 1, R10);
        } else {
            if (!imm5) {
                e_mov32(t, R10, RAX); e_shr32_i(t, R10, 31u);
                e_sar32_i(t, RAX, 31u);
            } else {
                e_sar32_i(t, RAX, imm5);
                e_setcc(t, 0x2u, R10); e_movzx8(t, R10, R10);
            }
            e_put(t, RAX, rd);
            e_set_nzc(t, RAX, 1, R10);
        }
        return 0;
    }
    case 1: {
        unsigned kind = (op >> 11) & 3u, imm = op & 0xffu;
        if (kind == 0u) {
            e_mov32_i(t, RAX, imm);
            e_put(t, RAX, rd8);
            e_set_nzc(t, RAX, 0, RAX);
        } else {
            e_get(t, RAX, rd8, ipc, 4u);
            if (kind == 1u)      { e_cmp32_i(t, RAX, imm); e_capture_nzcv(t, 1); }
            else if (kind == 2u) { e_add32_i(t, RAX, imm); e_capture_nzcv(t, 0); e_put(t, RAX, rd8); }
            else                 { e_sub32_i(t, RAX, imm); e_capture_nzcv(t, 1); e_put(t, RAX, rd8); }
        }
        return 0;
    }
    case 2:
        if ((op & 0xfc00u) == 0x4000u) {
            unsigned alu = (op >> 6) & 0xfu;
            e_get(t, RAX, rd, ipc, 4u);
            e_get(t, RDX, rs, ipc, 4u);
            switch (alu) {
            case 0x0u: e_and32(t, RAX, RDX); e_put(t, RAX, rd); e_set_nzc(t, RAX, 0, RAX); break;
            case 0x1u: e_xor32(t, RAX, RDX); e_put(t, RAX, rd); e_set_nzc(t, RAX, 0, RAX); break;
            case 0x2u: case 0x3u: case 0x4u: case 0x7u: {
                unsigned st = (alu == 2u) ? 0u : (alu == 3u) ? 1u : (alu == 4u) ? 2u : 3u;
                e_mov32(t, RCX, RDX);
                e_mov32(t, RDX, RAX);
                e_var_shift(t, st, 1);
                e_put(t, RDX, rd);
                e_set_nzc(t, RDX, 1, R10);
                break;
            }
            case 0x5u: e_load_arm_carry(t, 0); e_adc32(t, RAX, RDX); e_capture_nzcv(t, 0); e_put(t, RAX, rd); break;
            case 0x6u: e_load_arm_carry(t, 1); e_sbb32(t, RAX, RDX); e_capture_nzcv(t, 1); e_put(t, RAX, rd); break;
            case 0x8u: e_and32(t, RAX, RDX); e_set_nzc(t, RAX, 0, RAX); break;
            case 0x9u: e_mov32_i(t, RAX, 0u); e_sub32(t, RAX, RDX); e_capture_nzcv(t, 1); e_put(t, RAX, rd); break;
            case 0xau: e_cmp32(t, RAX, RDX); e_capture_nzcv(t, 1); break;
            case 0xbu: e_add32(t, RAX, RDX); e_capture_nzcv(t, 0); break;
            case 0xcu: e_or32(t, RAX, RDX); e_put(t, RAX, rd); e_set_nzc(t, RAX, 0, RAX); break;
            case 0xdu: e_imul32(t, RAX, RDX); e_put(t, RAX, rd); e_set_nzc(t, RAX, 0, RAX); break;
            case 0xeu: e_not32(t, RDX); e_and32(t, RAX, RDX); e_put(t, RAX, rd); e_set_nzc(t, RAX, 0, RAX); break;
            default:   e_mov32(t, RAX, RDX); e_not32(t, RAX); e_put(t, RAX, rd); e_set_nzc(t, RAX, 0, RAX); break;
            }
            return 0;
        }
        if ((op & 0xfc00u) == 0x4400u) {
            unsigned kind = (op >> 8) & 3u;
            unsigned rdh = (op & 7u) | ((op >> 4) & 8u);
            unsigned rsh = rs | ((op >> 3) & 8u);
            if (kind == 3u) {
                unsigned rm = (op >> 3) & 0xfu;
                if (rm == 15u) e_mov32_i(t, R11, (ipc + 4u) & ~3u);
                else           e_get(t, R11, rm, ipc, 4u);
                if (op & 0x80u) { e_mov32_i(t, R8, (ipc + 2u) | 1u); e_put(t, R8, 14u); }
                e_exit_indirect(t, R11, (uint32_t)t->idx + 1u, 1);
                return 1;
            }
            if (kind == 1u) {
                e_get(t, RAX, rdh, ipc, 4u);
                e_get(t, RDX, rsh, ipc, 4u);
                e_cmp32(t, RAX, RDX);
                e_capture_nzcv(t, 1);
                return 0;
            }
            if (kind == 0u) {
                e_get(t, RAX, rdh, ipc, 4u);
                e_get(t, RDX, rsh, ipc, 4u);
                e_add32(t, RAX, RDX);
            } else {
                e_get(t, RAX, rsh, ipc, 4u);
            }
            if (rdh == 15u) { e_exit_indirect(t, RAX, (uint32_t)t->idx + 1u, 0); return 1; }
            e_put(t, RAX, rdh);
            return 0;
        }
        if ((op & 0xf800u) == 0x4800u) {
            e_mov32_i(t, R8, ((ipc + 4u) & ~3u) + (uint32_t)(op & 0xffu) * 4u);
            e_mem_read(t, ipc, 4u);
            e_put(t, RAX, rd8);
            return 0;
        }
        if ((op & 0xf000u) == 0x5000u) {
            unsigned sel = (op >> 9) & 7u;
            e_get(t, R8, (op >> 3) & 7u, ipc, 4u);
            e_get(t, RDX, (op >> 6) & 7u, ipc, 4u);
            e_add32(t, R8, RDX);
            if (sel < 3u) {
                uint32_t sz = (sel == 0u) ? 4u : (sel == 1u) ? 2u : 1u;
                e_get(t, R11, rd, ipc, 4u);
                e_mem_write(t, ipc, sz);
                e_check_write_stop(t, ipc + 2u);
            } else {
                uint32_t kind = (sel == 3u) ? (1u | 0x10u) : (sel == 4u) ? 4u :
                                (sel == 5u) ? 2u : (sel == 6u) ? 1u : (2u | 0x10u);
                e_mem_read(t, ipc, kind);
                e_put(t, RAX, rd);
            }
            return 0;
        }
        e_step_fallback(t, ipc);
        return 0;
    default:
        if (top == 6u || top == 7u || top == 8u) {
            uint32_t sz = (top == 6u) ? 4u : (top == 8u) ? 2u : 1u;
            int load = (op >> 11) & 1;
            uint32_t off = ((uint32_t)((op >> 6) & 0x1fu)) * sz;
            e_get(t, R8, (op >> 3) & 7u, ipc, 4u);
            if (off) e_add32_i(t, R8, off);
            if (load) { e_mem_read(t, ipc, sz); e_put(t, RAX, rd); }
            else { e_get(t, R11, rd, ipc, 4u); e_mem_write(t, ipc, sz); e_check_write_stop(t, ipc + 2u); }
            return 0;
        }
        if (top == 9u) {
            int load = (op >> 11) & 1;
            uint32_t off = (uint32_t)(op & 0xffu) * 4u;
            e_get(t, R8, 13u, ipc, 4u);
            if (off) e_add32_i(t, R8, off);
            if (load) { e_mem_read(t, ipc, 4u); e_put(t, RAX, rd8); }
            else { e_get(t, R11, rd8, ipc, 4u); e_mem_write(t, ipc, 4u); e_check_write_stop(t, ipc + 2u); }
            return 0;
        }
        if (top == 0xau) {
            uint32_t off = (uint32_t)(op & 0xffu) * 4u;
            if (op & 0x0800u) { e_get(t, RAX, 13u, ipc, 4u); if (off) e_add32_i(t, RAX, off); }
            else              { e_mov32_i(t, RAX, ((ipc + 4u) & ~3u) + off); }
            e_put(t, RAX, rd8);
            return 0;
        }
        if ((op & 0xfe00u) == 0xb400u || (op & 0xfe00u) == 0xbc00u) {
            int load = (op & 0xfe00u) == 0xbc00u;
            unsigned list = op & 0xffu;
            int has_lr_pc = (op & 0x100u) != 0;
            unsigned nreg = (unsigned)__builtin_popcount(list) + (unsigned)has_lr_pc;
            if (!nreg) return 0;
            struct fixx64 slow = { { 0 }, 0 }, done = { { 0 }, 0 };
            e_get(t, R8, 13u, ipc, 4u);
            if (load) { e_mov32(t, RCX, R8); e_add32_i(t, RCX, 4u * nreg); }
            else      { e_sub32_i(t, R8, 4u * nreg); e_mov32(t, RCX, R8); }
            e_mov32(t, R9, R8);
            e_shr32_i(t, R9, 16u);
            rex(t, 1, R10, R9, R14); b1(t, 0x8bu); modrm_sib(t, R10, R14, R9, 3u);
            rex(t, 1, R10, 0, R10);  b1(t, 0x85u); modrm_rr(t, R10, R10);
            e_fwd_jcc(t, &slow, 0x4u);
            e_movzx16(t, R9, R8);
            e_mov32(t, R11, R9);
            e_add32_i(t, R11, 4u * nreg);
            e_cmp32_i(t, R11, 0x10000u);
            e_fwd_jcc(t, &slow, 0x7u);
            rex(t, 1, R9, 0, R10); b1(t, 0x01u); modrm_rr(t, R9, R10);
            e_put(t, RCX, 13u);
            unsigned k = 0;
            if (load) {
                for (unsigned i = 0; i < 8u; i++) {
                    if (!((list >> i) & 1u)) continue;
                    e_ld32(t, RAX, R10, (int32_t)(4u * k++));
                    e_put(t, RAX, i);
                }
                if (has_lr_pc) {
                    e_ld32(t, R11, R10, (int32_t)(4u * k));
                    e_exit_indirect(t, R11, (uint32_t)t->idx + 1u, 1);
                } else {
                    e_fwd_jmp(t, &done);
                }
            } else {
                for (unsigned i = 0; i < 8u; i++) {
                    if (!((list >> i) & 1u)) continue;
                    e_get(t, RAX, i, ipc, 4u);
                    e_st32(t, RAX, R10, (int32_t)(4u * k++));
                }
                if (has_lr_pc) {
                    e_get(t, RAX, 14u, ipc, 4u);
                    e_st32(t, RAX, R10, (int32_t)(4u * k));
                }
                e_fwd_jmp(t, &done);
            }
            fix_here(t, &slow);
            e_step_fallback(t, ipc);
            if (load && has_lr_pc) {
                e_exit_static(t, ipc + 2u, (uint32_t)t->idx + 1u, 1);
                return 1;
            }
            fix_here(t, &done);
            return 0;
        }
        if ((op & 0xff00u) == 0xb000u) {
            uint32_t imm = (uint32_t)(op & 0x7fu) * 4u;
            e_get(t, RAX, 13u, ipc, 4u);
            if (op & 0x80u) e_sub32_i(t, RAX, imm);
            else            e_add32_i(t, RAX, imm);
            e_put(t, RAX, 13u);
            return 0;
        }
        if (top == 0xcu) {
            unsigned base = (op >> 8) & 7u, list = op & 0xffu;
            int load = (op >> 11) & 1;
            unsigned nreg = (unsigned)__builtin_popcount(list);
            if (!nreg) return 0;
            struct fixx64 slow = { { 0 }, 0 }, done = { { 0 }, 0 };
            e_get(t, R8, base, ipc, 4u);
            e_mov32(t, RCX, R8); e_add32_i(t, RCX, 4u * nreg);
            e_mov32(t, R9, R8); e_shr32_i(t, R9, 16u);
            rex(t, 1, R10, R9, R14); b1(t, 0x8bu); modrm_sib(t, R10, R14, R9, 3u);
            rex(t, 1, R10, 0, R10);  b1(t, 0x85u); modrm_rr(t, R10, R10);
            e_fwd_jcc(t, &slow, 0x4u);
            e_movzx16(t, R9, R8);
            e_mov32(t, R11, R9); e_add32_i(t, R11, 4u * nreg);
            e_cmp32_i(t, R11, 0x10000u);
            e_fwd_jcc(t, &slow, 0x7u);
            rex(t, 1, R9, 0, R10); b1(t, 0x01u); modrm_rr(t, R9, R10);
            unsigned k = 0;
            if (load) {
                for (unsigned i = 0; i < 8u; i++) {
                    if (!((list >> i) & 1u)) continue;
                    e_ld32(t, RAX, R10, (int32_t)(4u * k++));
                    e_put(t, RAX, i);
                }
                if (!((list >> base) & 1u)) e_put(t, RCX, base);
            } else {
                for (unsigned i = 0; i < 8u; i++) {
                    if (!((list >> i) & 1u)) continue;
                    e_get(t, RAX, i, ipc, 4u);
                    e_st32(t, RAX, R10, (int32_t)(4u * k++));
                }
                e_put(t, RCX, base);
            }
            e_fwd_jmp(t, &done);
            fix_here(t, &slow);
            e_step_fallback(t, ipc);
            fix_here(t, &done);
            return 0;
        }
        if (top == 0xdu) {
            unsigned cond = (op >> 8) & 0xfu;
            if (cond >= 0xeu) { e_step_fallback(t, ipc); return 0; }
            int32_t off = (int32_t)(int8_t)(op & 0xffu) * 2;
            uint32_t target = (uint32_t)((int32_t)ipc + 4 + off);
            struct fixx64 nt = { { 0 }, 0 };
            e_skip_if_false(t, &nt, cond);
            e_exit_static(t, target, (uint32_t)t->idx + 1u, 1);
            fix_here(t, &nt);
            e_exit_static(t, ipc + 2u, (uint32_t)t->idx + 1u, 1);
            return 1;
        }
        if ((op & 0xf800u) == 0xe000u) {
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

static void build_stubs(void) {
    struct trx64 t = { g_code, 0, 0, 0 };
    jit_w_begin();

    /* g_enter(arg0=c, arg1=entry, arg2=ctx): save callee-saved regs, align RSP
     * to 0 mod 16 (+ 32 B Win64 shadow space), load pinned regs, jmp entry. */
    g_enter = (uint32_t (*)(struct arm_cpu *, const uint8_t *, struct jitx64_ctx *))t.p;
    e_push(&t, RBX);
    e_push(&t, RBP);
    e_push(&t, R12);
    e_push(&t, R13);
    e_push(&t, R14);
    e_push(&t, R15);
#if defined(_WIN32)
    e_push(&t, RSI);
    e_push(&t, RDI);
#endif
    /* 6 or 8 pushes (even count) + return addr => RSP is 8 mod 16; sub 40 => 0 mod 16. */
    b4(&t, 0x48u, 0x83u, 0xecu, 40u);                                /* sub rsp, 40 */
    e_mov64(&t, R12, ARG0);                                          /* r12 = c */
    e_mov64(&t, RAX, ARG1);                                          /* rax = entry */
    e_mov64(&t, R13, ARG2);                                          /* r13 = ctx */
    e_ld64(&t, R14, R13, 0);                                         /* r14 = ctx->ram_lut */
    e_ld32(&t, RBP, R12, 64);                                        /* ebp = c->cpsr & 0xf0000000 */
    e_and32_i(&t, RBP, 0xf0000000u);
    e_ld32(&t, R15, R13, 32);                                        /* r15d = ctx->budget */
    e_mov32_i(&t, RBX, 0u);                                          /* ebx = count = 0 */
    b2(&t, 0xffu, 0xe0u);                                            /* jmp rax */

    /* g_epilogue: fold count ebx into eax, store NZCV into c->cpsr, restore & ret. */
    g_epilogue = t.p;
    e_add32(&t, RAX, RBX);
    e_ld32(&t, R8, R12, 64);
    e_and32_i(&t, R8, 0x0fffffffu);
    e_and32_i(&t, RBP, 0xf0000000u);
    e_or32(&t, R8, RBP);
    e_st32(&t, R8, R12, 64);
    b4(&t, 0x48u, 0x83u, 0xc4u, 40u);                                /* add rsp, 40 */
#if defined(_WIN32)
    e_pop(&t, RDI);
    e_pop(&t, RSI);
#endif
    e_pop(&t, R15);
    e_pop(&t, R14);
    e_pop(&t, R13);
    e_pop(&t, R12);
    e_pop(&t, RBP);
    e_pop(&t, RBX);
    b1(&t, 0xc3u);                                                   /* ret */

    g_code_after_stubs = t.p;
    g_code_free = t.p;
    jit_w_end();
}

static void flush_all(void) {
    jit_n_flushes++;
    memset(g_table, 0, sizeof g_table);
    for (uint32_t i = 0; i < X64_IBC_SIZE; i++) {
        g_ibc[i].key = 1u;
        g_ibc[i].entry = NULL;
    }
    g_code_free = g_code_after_stubs;
    g_ram_lut_dirty = 1;
}

int jit_init(void) {
    void *p = NULL;
    g_wx_mprotect = 0;
#if defined(_WIN32)
    p = VirtualAlloc(NULL, X64_CODE_SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!p) return -1;
#else
    p = mmap(NULL, X64_CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        p = mmap(NULL, X64_CODE_SIZE, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return -1;
        if (mprotect(p, X64_CODE_SIZE, PROT_READ | PROT_EXEC) != 0) {
            munmap(p, X64_CODE_SIZE);
            return -1;
        }
        g_wx_mprotect = 1;
    }
#endif
    g_code = (uint8_t *)p;
    g_code_end = g_code + X64_CODE_SIZE;
    build_stubs();
    flush_all();
    return 0;
}

void jit_static_code(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; }

void jit_flush(void) {
    g_ram_lut_dirty = 1;
    if (!g_code || g_code_free == g_code_after_stubs) return;
    flush_all();
}

static inline uint32_t hash_pc(uint32_t key) {
    return ((key >> 1) ^ (key >> 16) ^ (key >> 27)) & (X64_TABLE_SIZE - 1u);
}

static struct blockx64 *slot_for(uint32_t key) {
    uint32_t h = hash_pc(key);
    for (int i = 0; i < X64_PROBES; i++) {
        struct blockx64 *b = &g_table[(h + (uint32_t)i) & (X64_TABLE_SIZE - 1u)];
        if (!b->entry || b->pc == key) return b;
    }
    jit_n_collide++;
    return &g_table[h];
}

static struct blockx64 *translate(uint32_t key) {
    int is_thumb = (key & 1u) != 0;
    uint32_t pc = key & ~1u;
    if (!jit_code_ptr(pc, is_thumb ? 2u : 4u)) return NULL;
    if ((size_t)(g_code_end - g_code_free) < X64_BLOCK_SPACE)
        flush_all();

    struct blockx64 *b = slot_for(key);
    struct trx64 t;
    t.p = g_code_free;
    t.idx = 0;
    t.is_thumb = is_thumb;
    t.has_cp15 = g_env && g_env->coprocessor != NULL;
    uint8_t *entry = t.p;
    uint32_t n = 0;

    jit_w_begin();
    for (;;) {
        if (is_thumb) {
            uint32_t ipc = pc + 2u * n;
            const uint8_t *fp = (n < JIT_MAX_BLOCK) ? jit_code_ptr(ipc, 2u) : NULL;
            if (!fp) { e_exit_static(&t, ipc, n, 1); break; }
            uint16_t insn;
            memcpy(&insn, fp, 2);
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
                        e_mov32_i(&t, R8, (ipc + 4u) | 1u);
                        e_put(&t, R8, 14u);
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
            if (!fp) { e_exit_static(&t, ipc, n, 0); break; }
            uint32_t insn;
            memcpy(&insn, fp, 4);
            t.idx = (int)n;
            n++;
            if (translate_arm(&t, insn, ipc)) break;
        }
    }
    jit_w_end();
    g_code_free = t.p;

    b->pc = key;
    b->n = n;
    b->entry = entry;
    b->is_thumb = is_thumb;
    jit_n_translated++;
    return b;
}

static struct blockx64 *lookup(uint32_t key) {
    struct blockx64 *b = slot_for(key);
    if (b->entry && b->pc == key) return b;
    return translate(key);
}

static inline void load_pcx64(struct arm_cpu *c, uint32_t val) {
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
        struct blockx64 *b = lookup(key);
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
        struct ibcx64_entry *ie = &g_ibc[(key >> 1) & (X64_IBC_SIZE - 1u)];
        ie->key = (uint64_t)key;
        ie->entry = b->entry;

        g_ctx.flags = 0;
        g_ctx.budget = run->budget - n;
        if (g_ctx.budget > X64_MAX_BUDGET) g_ctx.budget = X64_MAX_BUDGET;

        uint32_t ret = g_enter(c, b->entry, &g_ctx);
        uint32_t cnt = ret & X64_EXIT_COUNT;
        jit_n_blocks++;
        n += cnt;

        if (ret & X64_EXIT_INTERWORK) load_pcx64(c, c->r[15]);
        if (ret & X64_EXIT_LINK) {
            jit_n_link++;
            uint64_t flushes_before = jit_n_flushes;
            uint32_t nkey = (c->cpsr & ARM_CPSR_T) ? (c->r[15] | 1u) : c->r[15];
            struct blockx64 *next = lookup(nkey);
            if (next && jit_n_flushes == flushes_before &&
                g_ctx.link_site >= g_code_after_stubs && g_ctx.link_site + 5 <= g_code_free) {
                int32_t rel = (int32_t)(next->entry - (g_ctx.link_site + 5));
                jit_w_begin();
                g_ctx.link_site[0] = 0xe9u;
                memcpy(g_ctx.link_site + 1, &rel, 4);
                jit_w_end();
            }
        }
        if (g_ctx.flags & X64_JF_RC) { rc = g_rc; break; }
        if (g_ctx.flags & X64_JF_SLOW) { idle = 0; run->last_slow = 1; }
        else idle += cnt;
        if (g_ctx.flags & X64_JF_STOP) { run->stop = 1; break; }
        if (run->idle_limit && idle >= run->idle_limit) { run->stop = 1; break; }
    }
    run->n = n;
    run->idle = idle;
    return rc;
}

#endif /* VPOD_JIT_X86_64_C */
