/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* Template JIT for interpreted guest code (ARM and Thumb-1). See jit.h.
 *
 * Host register use in translated code:
 *   r11  struct arm_cpu of the guest (r[0..15] at 0..60, cpsr at 64)
 *   r10  struct jit_ctx (direct table, epoch, budget, vcpu, page0 alias, flags)
 *   r9   the guest flags (NZCVQ in bits 31..27). The host APSR holds them
 *        only where the translator knows it ("flags live").
 *   r8   the budget: a chained jump stops when r7 reaches it
 *   r7   guest instructions executed by the chained blocks before this one
 *   r4-r6  callee-saved scratch: t_single uses r4-r5, t_multi uses r4-r6;
 *        all three survive helper calls.
 *   r0-r3, r12  caller-saved scratch
 *
 * Intra-block register cache:
 *   Write-through read cache across r0..r6: writes always store to cpu->r[g],
 *   so cpu->r[] is always coherent at exits, slow paths, and helper calls.
 *   Cached values eliminate redundant ldr [r11, #4*g] reloads within a block.
 *
 * An exit returns the number of guest instructions that its block executed,
 * and EXIT_* bits. The epilogue adds r7, the count of the chained blocks
 * before: EXIT_COUNT must hold the budget plus one block. The exit stores
 * the next pc in cpu->r[15].
 *
 * Chaining: a static exit (a branch, the next instruction) jumps straight
 * to the next block, once jit_run() patched it. The target block starts
 * with a check of its epoch word: jit_run() validates a block (compares its
 * guest words) once per epoch. A guest code change invalidates the caches and
 * the machine answers that with jit_flush(), so that is the block-validity
 * signal, not a handler entry.
 * Block layout: epoch word, chain entry (the check), entry (the body).
 *
 * Indirect jumps (a function return, ldr pc, bx) look in the indirect-branch
 * cache: {key, chain entry} indexed by key bits 1..12, where key = pc for ARM
 * (bit 0 = 0) and pc | 1 for Thumb (bit 0 = 1). Cross-ISA jumps take
 * EXIT_INTERWORK back to jit_run() so cpsr.T stays consistent with the block.
 */
#define _GNU_SOURCE
#if defined(__aarch64__) && !defined(_WIN32) && !defined(VPOD_HOST_NO_JIT)
#include "jit_arm64.c"
#elif (defined(__x86_64__) || defined(_M_X64)) && !defined(VPOD_HOST_NO_JIT)
#include "jit_x86_64.c"
#elif !defined(__arm__) || defined(VPOD_HOST_NO_JIT)   /* hosts that forbid generated code */
#include "jit.h"
uint64_t jit_n_translated, jit_n_blocks, jit_n_flushes, jit_n_stale, jit_n_collide;
uint64_t jit_n_page0, jit_n_thumb;
uint64_t jit_n_step, jit_n_read, jit_n_write, jit_n_link, jit_n_validate, jit_n_priv;
uint64_t jit_n_step_run[4];
int jit_init(void) { return -1; }
void jit_static_code(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; }
void jit_flush(void) { }
void jit_read_prof_print(void) { }
int jit_run(struct vcpu *v, struct arm_cpu *c, const struct interp_env *env, struct interp_run *run) {
    return interp_run(v, c, env, run);
}
#else
#include "jit.h"
#include "hostprof.h"
#include "privtrap.h"
#include "dev.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define CODE_SIZE       (4u << 20)
#define WORDS_SIZE      (1u << 18)          /* guest words of all blocks */
#define TABLE_SIZE      65536u              /* a flush comes before it fills: at most ~20% used */
#define PROBES          8
#define BLOCK_SPACE     (64u * 1024u)       /* bytes that one block can use at most */
#define PAGE0_END       0x2000u
#define IBC_BITS        12                  /* indirect-branch cache: 4096 entries */
#define IBC_SIZE        (1u << IBC_BITS)

#define EXIT_COUNT      0xffffu             /* instructions: see MAX_ENTRY_BUDGET */
#define EXIT_INTERWORK  0x10000u            /* cpu->r[15] is a loaded value: bit 0 selects Thumb */
#define EXIT_LINK       0x20000u            /* jit_ctx.link_site wants the block of cpu->r[15] */
#define EXIT_MARK       0x40000u            /* a helper's exit: never 0 */
/* the budget of one entry: the count of a chain, plus the last block, plus a
 * helper's index, must fit EXIT_COUNT */
#define MAX_ENTRY_BUDGET (EXIT_COUNT - 2u * JIT_MAX_BLOCK)

/* g_ctx.flags: what happened in the last block */
#define JF_SLOW         1u                  /* a slow access or instruction: the idle count starts again */
#define JF_STOP         2u                  /* a device write or a privileged instruction */
#define JF_RC           4u                  /* an instruction could not execute: g_rc */

/* host registers */
enum { R0, R1, R2, R3, R4, R5, R6, R7, R8, R9, R10, R11, R12 };

/* r10 points here: the offsets are in the generated code */
struct jit_ctx {
    const uint8_t *direct;      /*  0 */
    uint32_t epoch;             /*  4 */
    uint32_t budget;            /*  8: instructions for this entry */
    uint32_t *link_site;        /* 12: the branch of an EXIT_LINK exit */
    const struct ibc_entry *ibc;/* 16: the indirect-branch cache */
    struct vcpu *vcpu;          /* 20: guest virtual CPSR (mode at +0, ctl at +4) */
    uint32_t page0_alias;       /* 24: alias base when page 0 < 0x2000 is mirrored & direct, else 0 */
    uint32_t flags;             /* 28: JF_* bits */
};

struct ibc_entry {
    uint32_t pc;                /*  0: pc (ARM) or pc | 1 (Thumb); 1 = empty */
    uint32_t *chain;            /*  4: the chain entry of the block of pc */
};
static struct ibc_entry g_ibc[IBC_SIZE];

struct block {
    uint32_t pc;                /* key: pc for ARM, pc | 1 for Thumb */
    uint32_t n;                 /* guest instructions (words for ARM, halfwords for Thumb) */
    uint32_t *words;            /* copy of the guest words/halfwords */
    uint32_t *code;             /* the epoch word */
    uint32_t *chain;            /* the chain entry: the epoch check, or the body for static code */
    uint32_t *entry;            /* the body */
    int is_static;              /* inside a range of jit_static_code(): never compared again */
    int is_thumb;               /* 1 for Thumb-1 block */
};

static struct { uint32_t lo, hi; } g_static[JIT_MAX_STATIC];
static int g_n_static;

void jit_static_code(uint32_t lo, uint32_t hi) {
    if (g_n_static < JIT_MAX_STATIC && lo < hi) {
        g_static[g_n_static].lo = lo;
        g_static[g_n_static].hi = hi;
        g_n_static++;
    }
}

/* 1 if the guest byte range [pc, pc + bytes) is inside one static range */
static int in_static(uint32_t pc, uint32_t bytes) {
    for (int i = 0; i < g_n_static; i++)
        if (pc >= g_static[i].lo && pc - g_static[i].lo + bytes <= g_static[i].hi - g_static[i].lo) return 1;
    return 0;
}

static uint32_t *g_code, *g_code_end, *g_code_free;
static uint32_t *g_words, *g_words_free;
static struct block g_table[TABLE_SIZE];
static uint32_t *g_epilogue;
static uint32_t (*g_enter)(struct arm_cpu *c, const uint32_t *code, struct jit_ctx *ctx);
static struct jit_ctx g_ctx;
static uint32_t g_epoch = 1;

static struct vcpu *g_v;
static const struct interp_env *g_env;
static int g_rc;

uint64_t jit_n_translated, jit_n_blocks, jit_n_flushes, jit_n_stale, jit_n_collide;
uint64_t jit_n_page0;
uint64_t jit_n_thumb;
uint64_t jit_n_step, jit_n_read, jit_n_write, jit_n_link, jit_n_validate, jit_n_priv;
/* runtime classes of the instructions h_step interprets: SWP, LDRD/STRD,
 * other coprocessor, everything else */
uint64_t jit_n_step_run[4];

/* ---------- helpers that translated code calls ---------- */

/* VPOD_READ_PROF=1: histogram of non-direct read addresses in 16-byte units.
 * A boot spin is one register polled in a tight loop; this names the address
 * and the count so the device model can be checked against the guest's test. */
static uint32_t g_rp[512];
static int g_rp_on = -1;
static int g_low_logged;
static int g_spin_logged;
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

/* a load that is not direct: kind is the size, | 0x10 for sign extension */
static uint32_t h_read(struct arm_cpu *c, uint32_t addr, uint32_t kind) {
    uint32_t val = 0, size = kind & 7;
    jit_n_read++;
    /* The boot poll at 0x22008948 is ldr r0,[r4]; a base below 0x100 is the
     * field the caller left unset. Log the first exact address and the
     * return address (lr) so the caller that set r4 can be disassembled. */
    if (addr < 0x100 && !g_low_logged) {
        g_low_logged = 1;
        fprintf(stderr, "low read: addr=%08x pc=%08x lr=%08x r4=%08x r5=%08x sp=%08x\n",
                addr, c->r[15], c->r[14], c->r[4], c->r[5], c->r[13]);
    }
    /* The 0x22008948 loop is ldr r0,[r4]: name the exact address and caller. */
    if (c->r[15] == 0x22008948u && !g_spin_logged) {
        g_spin_logged = 1;
        fprintf(stderr, "spin read: addr=%08x pc=%08x lr=%08x r4=%08x r5=%08x r6=%08x sp=%08x\n",
                addr, c->r[15], c->r[14], c->r[4], c->r[5], c->r[6], c->r[13]);
    }
    if (g_rp_on < 0) g_rp_on = getenv("VPOD_READ_PROF") != NULL;
    if (g_rp_on) g_rp[(addr >> 4) & 511]++;
    g_ctx.flags |= JF_SLOW;
    if (g_env->bus->read(g_env->bus->ctx, addr, (int)size, &val) != 0) {
        /* A refused access is the guest's data abort; stop before the
         * instruction writes a register or changes write-back state. */
        g_ctx.flags |= JF_RC;
        g_rc = INTERP_ERROR;
        return 0;
    }
    if (size == 1) val = (kind & 0x10) ? (uint32_t)(int32_t)(int8_t)val : val & 0xff;
    else if (size == 2) val = (kind & 0x10) ? (uint32_t)(int32_t)(int16_t)val : val & 0xffff;
    return val;
}

/* a store that is not direct: returns 1 if the block must stop */
static uint32_t h_write(struct arm_cpu *c, uint32_t addr, uint32_t size, uint32_t val) {
    (void)c;
    jit_n_write++;
    g_ctx.flags |= JF_SLOW;
    if (g_env->bus->write(g_env->bus->ctx, addr, (int)size, size == 4 ? val : val & ((1u << (8 * size)) - 1)) != 0) {
        g_ctx.flags |= JF_RC;
        g_rc = INTERP_ERROR;
        return 1;
    }
    if (g_env->need_stop && !g_env->need_stop(g_env->ctx)) return 0;
    g_ctx.flags |= JF_STOP;
    return 1;
}

/* Interpret the instruction at c->r[15]. Returns 0 to continue the block,
 * else the exit code of the block. */
static uint32_t h_step(struct arm_cpu *c, uint32_t flags, uint32_t idx) {
    uint32_t pc = c->r[15], w = 0;
    int was_t = (c->cpsr & ARM_CPSR_T) != 0;
    struct interp_run one;
    jit_n_step++;
    /* Count the class at run time, not at translation time: a translation
     * count cannot name the interpreter's share, because the hot forms are
     * the ones that actually run. Order: SWP, LDRD/STRD, other coprocessor,
     * everything else (MRS/MSR, ^-form LDM/STM, SVC). */
    if (!was_t && g_env->fetch && g_env->fetch(g_env->ctx, pc, &w)) {
        if ((w & 0x0fb00ff0u) == 0x01000090u) jit_n_step_run[0]++;
        else if ((w & 0x0e0000f0u) == 0x000000d0u) jit_n_step_run[1]++;
        else if (((w >> 25) & 7) == 3 && (w & 0x10u)) jit_n_step_run[2]++;
        else jit_n_step_run[3]++;
    } else {
        jit_n_step_run[3]++;
    }
    memset(&one, 0, sizeof one);
    one.budget = 1;
    c->cpsr = (c->cpsr & 0x07ffffffu) | (flags & 0xf8000000u);
    int rc = interp_run(g_v, c, g_env, &one);
    if (rc != INTERP_OK) {
        g_ctx.flags |= JF_RC;
        g_rc = rc;
        c->r[15] = pc;
        return idx | EXIT_MARK;
    }
    if (one.last_slow) g_ctx.flags |= JF_SLOW;
    if (one.stop) g_ctx.flags |= JF_STOP;
    uint32_t expect_pc = pc + (was_t ? 2u : 4u);
    int is_t = (c->cpsr & ARM_CPSR_T) != 0;
    if (one.stop || c->r[15] != expect_pc || is_t != was_t) return (idx + 1) | EXIT_MARK;
    return 0;
}

/* A privileged instruction (orig: the original of a trap word, or an
 * unpatched MRS/MSR/LDM^/DP-S-pc) at c->r[15]. Returns 0 to continue the
 * block, else the exit code of the block. */
static uint32_t h_priv(struct arm_cpu *c, uint32_t flags, uint32_t idx, uint32_t orig) {
    uint32_t pc = c->r[15];
    jit_n_priv++;
    c->cpsr = (c->cpsr & 0x07ffffffu) | (flags & 0xf8000000u);
    g_ctx.flags |= JF_SLOW;
    if (vcpu_emu_priv(g_v, c, orig, g_env->bus) != ARM_EMU_OK) {
        g_ctx.flags |= JF_RC;
        g_rc = INTERP_ERROR;
        c->r[15] = pc;
        return idx | EXIT_MARK;
    }
    int stop = !g_env->irq_ready || g_env->irq_ready(g_env->ctx);
    int exc_return = c->r[15] != pc + 4;
    if (stop || exc_return) g_ctx.flags |= JF_STOP;
    if (stop || exc_return || (c->cpsr & ARM_CPSR_T)) return (idx + 1) | EXIT_MARK;
    return 0;
}

/* Called by inlined MSR CPSR_c when I or F bit becomes unmasked (0): stops the
 * block immediately if an interrupt is ready so irq delivery never misses a
 * 1-instruction unmask window. */
static uint32_t h_msr_irq_ready(struct arm_cpu *c, uint32_t idx, uint32_t next_pc) {
    if (!g_env->irq_ready || g_env->irq_ready(g_env->ctx)) {
        g_ctx.flags |= JF_STOP;
        c->r[15] = next_pc;
        return (idx + 1u) | EXIT_MARK;
    }
    return 0;
}

/* Direct CP15 MCR/MRC execution without entering interp_run(). Exits the block
 * if the core stops (e.g. WFI) or if the op flushed translated code. */
static uint32_t h_cp15(struct arm_cpu *c, uint32_t flags, uint32_t idx, uint32_t insn) {
    uint32_t pc = c->r[15];
    uint64_t flushes_before = jit_n_flushes;
    c->cpsr = (c->cpsr & 0x07ffffffu) | (flags & 0xf8000000u);
    g_ctx.flags |= JF_SLOW;
    if (!arm_cond_pass(insn, c->cpsr)) {
        c->r[15] = pc + 4u;
        return 0;
    }
    if (!g_env->coprocessor || !g_env->coprocessor(g_env->ctx, c, insn)) {
        g_ctx.flags |= JF_RC;
        g_rc = INTERP_STOP;
        c->r[15] = pc;
        return idx | EXIT_MARK;
    }
    c->r[15] = pc + 4u;
    if (g_env->need_stop && g_env->need_stop(g_env->ctx)) {
        g_ctx.flags |= JF_STOP;
        return (idx + 1u) | EXIT_MARK;
    }
    if (jit_n_flushes != flushes_before) return (idx + 1u) | EXIT_MARK;
    return 0;
}

/* ---------- code emission & intra-block register cache ---------- */

struct tr {
    uint32_t *p;
    int flags_live;             /* the host APSR holds the guest flags */
    int idx;                    /* guest instruction in the block */
    int is_thumb;               /* 1 if translating Thumb-1 */
    int has_cp15;               /* 1 if env->coprocessor != NULL */
    int8_t host_of[15];         /* guest r0..r14 -> host R0..R6, or -1 */
    int8_t guest_of[7];         /* host R0..R6 -> guest r0..r14, or -1 */
};

#define MAX_FIX 8
struct fixups { uint32_t *at[MAX_FIX]; int n; };

static void cache_reset(struct tr *t) {
    for (int i = 0; i < 15; i++) t->host_of[i] = -1;
    for (int i = 0; i < 7; i++) t->guest_of[i] = -1;
}

static void cache_clobber_host(struct tr *t, unsigned hr) {
    if (hr < 7 && t->guest_of[hr] >= 0) {
        t->host_of[(unsigned)t->guest_of[hr]] = -1;
        t->guest_of[hr] = -1;
    }
}

static void cache_clobber_guest(struct tr *t, unsigned g) {
    if (g < 15 && t->host_of[g] >= 0) {
        t->guest_of[(unsigned)t->host_of[g]] = -1;
        t->host_of[g] = -1;
    }
}

static void cache_clobber_caller(struct tr *t) {
    for (unsigned hr = R0; hr <= R3; hr++) cache_clobber_host(t, hr);
}

static void cache_set(struct tr *t, unsigned hr, unsigned g) {
    cache_clobber_host(t, hr);
    cache_clobber_guest(t, g);
    if (hr < 7 && g < 15) {
        t->host_of[g] = (int8_t)hr;
        t->guest_of[hr] = (int8_t)g;
    }
}

/* Pick a host register from {R0..R3, R6} avoiding any register in avoid_mask,
 * preferring an uncached slot over evicting a cached guest register. */
static unsigned pick_reg(const struct tr *t, unsigned avoid_mask, int prefer_r0) {
    static const uint8_t order_r0[] = { R0, R6, R1, R2, R3 };
    static const uint8_t order_op[] = { R1, R2, R3, R6, R0 };
    const uint8_t *ord = prefer_r0 ? order_r0 : order_op;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < 5; i++) {
            unsigned r = ord[i];
            if (avoid_mask & (1u << r)) continue;
            if (pass == 0 && t->guest_of[r] >= 0) continue;
            return r;
        }
    }
    return R0;
}

static void emit(struct tr *t, uint32_t w) { *t->p++ = w; }

static uint32_t b_insn(uint32_t cond, const uint32_t *at, const uint32_t *target) {
    int32_t off = (int32_t)((const uint8_t *)target - ((const uint8_t *)at + 8)) >> 2;
    return (cond << 28) | 0x0a000000u | ((uint32_t)off & 0x00ffffffu);
}

static void emit_b(struct tr *t, uint32_t cond, const uint32_t *target) {
    *t->p = b_insn(cond, t->p, target);
    t->p++;
}

/* a forward branch: the target is set by fix_here() */
static void emit_fwd(struct tr *t, struct fixups *f, uint32_t cond) {
    f->at[f->n++] = t->p;
    emit(t, cond << 28);                                /* the condition, for fix_here() */
}

static void fix_here(struct tr *t, struct fixups *f) {
    for (int i = 0; i < f->n; i++) *f->at[i] = b_insn(*f->at[i] >> 28, f->at[i], t->p);
    f->n = 0;
}

/* movw, and movt if the top half is not 0 (movw clears it) */
static void emit_const(struct tr *t, unsigned rd, uint32_t v) {
    emit(t, 0xe3000000u | ((v >> 12) & 0xf) << 16 | rd << 12 | (v & 0xfff));            /* movw */
    if (v >> 16) emit(t, 0xe3400000u | ((v >> 28) & 0xf) << 16 | rd << 12 | ((v >> 16) & 0xfff));  /* movt */
}

static void emit_ldr_cpu(struct tr *t, unsigned rd, unsigned off) { emit(t, 0xe59b0000u | rd << 12 | off); }
static void emit_str_cpu(struct tr *t, unsigned rs, unsigned off) { emit(t, 0xe58b0000u | rs << 12 | off); }
static void emit_mov(struct tr *t, unsigned rd, unsigned rm) { emit(t, 0xe1a00000u | rd << 12 | rm); }

/* guest register g into host register rd; r15 reads as pc + plus */
static void emit_get(struct tr *t, unsigned rd, unsigned g, uint32_t pc, uint32_t plus) {
    if (g == 15) {
        cache_clobber_host(t, rd);
        emit_const(t, rd, pc + plus);
        return;
    }
    if (t->host_of[g] == (int)rd) return;
    if (t->host_of[g] >= 0) {
        unsigned hr = (unsigned)t->host_of[g];
        cache_clobber_host(t, rd);
        emit_mov(t, rd, hr);
        return;
    }
    cache_clobber_host(t, rd);
    emit_ldr_cpu(t, rd, 4 * g);
    cache_set(t, rd, g);
}

/* Return a host register holding guest register g (either already cached, or
 * loaded into a scratch register not in avoid_mask). */
static unsigned emit_get_cached(struct tr *t, unsigned avoid_mask, unsigned g, uint32_t pc, uint32_t plus) {
    if (g != 15 && t->host_of[g] >= 0) return (unsigned)t->host_of[g];
    unsigned rd = pick_reg(t, avoid_mask, 0);
    emit_get(t, rd, g, pc, plus);
    return rd;
}

static void emit_put(struct tr *t, unsigned rs, unsigned g) {
    emit_str_cpu(t, rs, 4 * g);
    cache_set(t, rs, g);
}

/* Mark JF_SLOW in g_ctx.flags (offset 28 on r10). Clobbers r12 only. */
static void emit_set_slow(struct tr *t) {
    emit(t, 0xe59ac01cu);                               /* ldr r12, [r10, #28] */
    emit(t, 0xe38cc001u);                               /* orr r12, r12, #1 */
    emit(t, 0xe58ac01cu);                               /* str r12, [r10, #28] */
}

static void emit_flags_in(struct tr *t) {
    if (!t->flags_live) emit(t, 0xe128f009u);           /* msr APSR_nzcvq, r9 */
    t->flags_live = 1;
}

static void emit_flags_out(struct tr *t) { emit(t, 0xe10f9000u); }     /* mrs r9, APSR */

static void emit_call(struct tr *t, const void *fn) {
    emit_const(t, R12, (uint32_t)(uintptr_t)fn);
    emit(t, 0xe12fff3cu);                               /* blx r12 */
    t->flags_live = 0;
    cache_clobber_caller(t);
}

/* exit with a known next pc, after count more instructions: a chain site.
 * The branch at "site" goes to the link request until jit_run() patches it
 * to the chain entry of the next block. */
static void emit_exit(struct tr *t, uint32_t next_pc, uint32_t count) {
    struct fixups budget = { { 0 }, 0 }, store = { { 0 }, 0 };
    emit(t, 0xe2877000u | count);                       /* add r7, r7, #count */
    emit(t, 0xe1570008u);                               /* cmp r7, r8 */
    emit_fwd(t, &budget, 0x2);                          /* bhs: the budget is used */
    uint32_t *site = t->p;
    emit(t, b_insn(0xe, site, site + 1));               /* b: patched later */
    emit_const(t, R12, (uint32_t)(uintptr_t)site);     /* the link request */
    emit(t, 0xe58ac00cu);                               /* str r12, [r10, #12] */
    emit_const(t, R0, EXIT_LINK);
    emit_fwd(t, &store, 0xe);
    fix_here(t, &budget);
    emit_const(t, R0, 0);                               /* r7 has the count */
    fix_here(t, &store);
    emit_const(t, R12, next_pc);
    emit_str_cpu(t, R12, 60);
    emit_b(t, 0xe, g_epilogue);
    t->flags_live = 0;
}

/* exit with a known next pc, never chained: the runner must look first */
static void emit_exit_stop(struct tr *t, uint32_t next_pc, uint32_t count) {
    emit_const(t, R12, next_pc);
    emit_str_cpu(t, R12, 60);
    emit_const(t, R0, count);
    emit_b(t, 0xe, g_epilogue);
    t->flags_live = 0;
}

/* After a slow-path helper: if it refused the access (JF_RC), leave the
 * block with c->r[15] at the faulting instruction so cpu.c takes the guest's
 * data abort. The normal path falls through with the helper's result intact. */
static void emit_fault_guard(struct tr *t, uint32_t pc, uint32_t count) {
    struct fixups ok = { { 0 }, 0 };
    emit(t, 0xe59ac01cu);                               /* ldr r12, [r10, #28]: flags */
    emit(t, 0xe31c0004u);                               /* tst r12, #4 (JF_RC) */
    emit_fwd(t, &ok, 0x0);                              /* beq ok */
    emit_exit_stop(t, pc, count);
    fix_here(t, &ok);
}

/* Exit to the pc in host register r0, after count more instructions,
 * through the indirect-branch cache if the target stays in the current ISA. */
static void emit_exit_reg(struct tr *t, uint32_t count, int interwork) {
    struct fixups raw = { { 0 }, 0 }, counted = { { 0 }, 0 };
    if (t->is_thumb) {
        if (interwork) {
            emit(t, 0xe3100001u);                       /* tst r0, #1: 0 = switch to ARM */
            emit_fwd(t, &raw, 0x0);                     /* beq */
        } else {
            emit(t, 0xe3800001u);                       /* orr r0, r0, #1: Thumb IBC key */
        }
    } else {
        if (interwork) {
            emit(t, 0xe3100003u);                       /* tst r0, #3: Thumb, or not aligned */
            emit_fwd(t, &raw, 0x1);                     /* bne */
        } else {
            emit(t, 0xe3c00003u);                       /* bic r0, r0, #3 */
        }
    }
    emit(t, 0xe2877000u | count);                       /* add r7, r7, #count */
    emit(t, 0xe1570008u);                               /* cmp r7, r8 */
    emit_fwd(t, &counted, 0x2);                         /* bhs: the budget is used */
    emit(t, 0xe59ac010u);                               /* ldr r12, [r10, #16]: the cache */
    emit(t, 0xe7e010d0u | (IBC_BITS - 1u) << 16);       /* ubfx r1, r0, #1, #IBC_BITS */
    emit(t, 0xe08cc181u);                               /* add r12, r12, r1, lsl #3 */
    emit(t, 0xe59c1000u);                               /* ldr r1, [r12]: its key */
    emit(t, 0xe1510000u);                               /* cmp r1, r0 */
    emit(t, 0x059cf004u);                               /* ldreq pc, [r12, #4]: its chain entry */
    fix_here(t, &counted);                              /* a miss: r7 has the count */
    if (t->is_thumb) emit(t, 0xe3c00001u);              /* bic r0, r0, #1: store even pc */
    emit_str_cpu(t, R0, 60);
    emit_const(t, R0, (!t->is_thumb && interwork) ? EXIT_INTERWORK : 0);
    emit_b(t, 0xe, g_epilogue);
    if (interwork) {
        fix_here(t, &raw);
        emit_str_cpu(t, R0, 60);
        emit_const(t, R0, count | EXIT_INTERWORK);
        emit_b(t, 0xe, g_epilogue);
    }
    t->flags_live = 0;
}

/* store the guest pc of instruction idx: the bus reads it as the pc of an access */
static void emit_set_pc(struct tr *t, uint32_t pc) {
    emit_const(t, R12, pc);
    emit_str_cpu(t, R12, 60);
}

/* branch to f if [a, a + size) is not direct (or to page0 if a < PAGE0_END
 * when page 0 is not mapped). Changes the host flags. */
static void emit_check(struct tr *t, unsigned a, unsigned size, struct fixups *f, struct fixups *page0) {
    emit(t, 0xe59ac000u);                               /* ldr r12, [r10]: the direct table */
    emit(t, 0xe7dcc820u | a);                           /* ldrb r12, [r12, a, lsr #16] */
    emit(t, 0xe35c0000u);                               /* cmp r12, #0 */
    emit_fwd(t, f, 0x0);                                /* beq */
    if (!mach_page0()) {
        emit(t, 0xe3500a02u | a << 16);                 /* cmp a, #0x2000 */
        emit_fwd(t, page0 ? page0 : f, 0x3);            /* blo */
    }
    if (size > 1) {
        emit(t, 0xe280c000u | a << 16 | (size - 1));    /* add r12, a, #size-1 */
        emit(t, 0xe02cc000u | a);                       /* eor r12, r12, a */
        emit(t, 0xe1b0c82cu);                           /* movs r12, r12, lsr #16 */
        emit_fwd(t, f, 0x1);                            /* bne */
    }
    t->flags_live = 0;
}

/* call the interpreter for this instruction */
static void emit_step(struct tr *t, uint32_t pc) {
    emit_set_pc(t, pc);
    emit_mov(t, R0, R11);
    emit_mov(t, R1, R9);
    emit_const(t, R2, (uint32_t)t->idx);
    emit_call(t, (const void *)h_step);
    cache_reset(t);
    emit_ldr_cpu(t, R9, 64);                            /* the interpreter can change the flags */
    emit(t, 0xe3500000u);                               /* cmp r0, #0 */
    emit_b(t, 0x1, g_epilogue);                         /* bne: r0 is the exit code */
}

/* a privileged instruction: vcpu.c through h_priv(), without the interpreter */
static void emit_priv(struct tr *t, uint32_t pc, uint32_t orig) {
    emit_set_pc(t, pc);
    emit_mov(t, R0, R11);
    emit_mov(t, R1, R9);
    emit_const(t, R2, (uint32_t)t->idx);
    emit_const(t, R3, orig);
    emit_call(t, (const void *)h_priv);
    cache_reset(t);
    emit_ldr_cpu(t, R9, 64);                            /* MSR and exception returns change the flags */
    emit(t, 0xe3500000u);                               /* cmp r0, #0 */
    emit_b(t, 0x1, g_epilogue);                         /* bne: r0 is the exit code */
}

static uint32_t ror32(uint32_t v, unsigned n) {
    n &= 31u;
    return n ? (v >> n) | (v << (32u - n)) : v;
}

/* ---------- templates. Each returns 1 if the block ends, 0 to continue,
 * -1 if it has no template for the instruction. ---------- */

/* Inline MRS rd, CPSR (or trap fallback for SPSR / rd == 15) */
static int t_mrs(struct tr *t, uint32_t insn, uint32_t pc, int is_trap) {
    unsigned cond = insn >> 28, rd = (insn >> 12) & 0xf, r = (insn >> 22) & 1;
    struct fixups skip = { { 0 }, 0 };
    (void)pc;
    if (cond == 0xf || r || rd == 15) return -1;
    if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
    if (is_trap) emit_set_slow(t);
    emit(t, 0xe59a1014u);                               /* ldr r1, [r10, #20]: vcpu */
    emit(t, 0xe5912000u);                               /* ldr r2, [r1, #0]: v->mode */
    emit(t, 0xe5913004u);                               /* ldr r3, [r1, #4]: v->ctl */
    emit_ldr_cpu(t, R0, 64);                            /* ldr r0, [r11, #64]: c->cpsr */
    emit(t, 0xe1821003u);                               /* orr r1, r2, r3 */
    emit_const(t, R12, 0x000f0020u);                    /* GE + T bits */
    emit(t, 0xe000000cu);                               /* and r0, r0, r12 */
    emit(t, 0xe1800001u);                               /* orr r0, r0, r1 */
    emit(t, 0xe20914f8u);                               /* and r1, r9, #0xf8000000: live NZCVQ */
    emit(t, 0xe1800001u);                               /* orr r0, r0, r1 */
    cache_clobber_caller(t);
    emit_put(t, R0, rd);
    if (skip.n) { fix_here(t, &skip); cache_clobber_guest(t, rd); }
    return 0;
}

/* Inline MSR CPSR_<fields>, #imm / Rm when staying in privileged mode and
 * not changing mode; falls back to h_priv on mode switches or USR mode. */
static int t_msr(struct tr *t, uint32_t insn, uint32_t pc, int is_trap) {
    unsigned cond = insn >> 28, r = (insn >> 22) & 1, mask = (insn >> 16) & 0xf;
    int imm = (insn >> 25) & 1;
    struct fixups skip = { { 0 }, 0 }, slow = { { 0 }, 0 }, done = { { 0 }, 0 };
    if (cond == 0xf || r || !mask) return -1;
    if (!imm && (insn & 0xf) == 15) return -1;

    if (!(mask & 7u)) {
        /* Flags-only (f field): never changes mode or interrupts */
        if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
        if (imm) {
            uint32_t v = ror32(insn & 0xffu, ((insn >> 8) & 0xfu) * 2u) & 0xf8000000u;
            emit_const(t, R0, v);
        } else {
            emit_get(t, R0, insn & 0xf, pc, 8);
            emit(t, 0xe20004f8u);                       /* and r0, r0, #0xf8000000 */
        }
        emit(t, 0xe3c994f8u);                           /* bic r9, r9, #0xf8000000 */
        emit(t, 0xe1899000u);                           /* orr r9, r9, r0 */
        t->flags_live = 0;
        cache_clobber_host(t, R0);
        fix_here(t, &skip);
        return 0;
    }

    uint32_t imm_val = imm ? ror32(insn & 0xffu, ((insn >> 8) & 0xfu) * 2u) : 0;
    if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
    if (imm) emit_const(t, R0, imm_val);
    else emit_get(t, R0, insn & 0xf, pc, 8);

    emit(t, 0xe59a1014u);                               /* ldr r1, [r10, #20]: vcpu */
    emit(t, 0xe5912000u);                               /* ldr r2, [r1, #0]: v->mode */
    emit(t, 0xe3520010u);                               /* cmp r2, #0x10 (VCPU_USR) */
    emit_fwd(t, &slow, 0x0);                            /* beq slow */
    if (mask & 1u) {
        if (imm) {
            emit(t, 0xe3520000u | (imm_val & 0x1fu));   /* cmp r2, #(imm_val & 0x1f) */
            emit_fwd(t, &slow, 0x1);                    /* bne slow */
        } else {
            emit(t, 0xe0223000u);                       /* eor r3, r2, r0 */
            emit(t, 0xe313001fu);                       /* tst r3, #0x1f */
            emit_fwd(t, &slow, 0x1);                    /* bne slow */
        }
    }

    if (is_trap) emit_set_slow(t);
    if (mask & 8u) {
        emit(t, 0xe20034f8u);                           /* and r3, r0, #0xf8000000 */
        emit(t, 0xe3c994f8u);                           /* bic r9, r9, #0xf8000000 */
        emit(t, 0xe1899003u);                           /* orr r9, r9, r3 */
        t->flags_live = 0;
    }
    if (mask & 4u) {
        emit_ldr_cpu(t, R3, 64);                        /* ldr r3, [r11, #64] */
        emit(t, 0xe3c3380fu);                           /* bic r3, r3, #0x000f0000 */
        emit(t, 0xe200c80fu);                           /* and r12, r0, #0x000f0000 */
        emit(t, 0xe183300cu);                           /* orr r3, r3, r12 */
        emit_str_cpu(t, R3, 64);
    }
    uint32_t ctl_bits = ((mask & 1u) ? 0xc0u : 0u) | ((mask & 2u) ? 0x100u : 0u);
    if (ctl_bits) {
        uint32_t enc = ctl_bits == 0xc0u ? 0x0c0u : ctl_bits == 0x100u ? 0xc01u : 0xf70u;
        emit(t, 0xe5912004u);                           /* ldr r2, [r1, #4]: v->ctl */
        emit(t, 0xe3c23000u | enc);                     /* bic r3, r2, #ctl_bits */
        emit(t, 0xe200c000u | enc);                     /* and r12, r0, #ctl_bits */
        emit(t, 0xe183300cu);                           /* orr r3, r3, r12 */
        emit(t, 0xe5813004u);                           /* str r3, [r1, #4] */
    }
    if ((mask & 1u) && !(imm && (imm_val & 0xc0u) == 0xc0u)) {
        if (!imm) {
            emit(t, 0xe203c0c0u);                       /* and r12, r3, #0xc0 */
            emit(t, 0xe35c00c0u);                       /* cmp r12, #0xc0 */
            emit_fwd(t, &done, 0x0);                    /* beq done */
        }
        emit_mov(t, R0, R11);
        emit_const(t, R1, (uint32_t)t->idx);
        emit_const(t, R2, pc + 4u);
        emit_call(t, (const void *)h_msr_irq_ready);
        emit(t, 0xe3500000u);                           /* cmp r0, #0 */
        emit_b(t, 0x1, g_epilogue);                     /* bne epilogue */
    }
    emit_fwd(t, &done, 0xe);

    fix_here(t, &slow);
    emit_priv(t, pc, insn);

    fix_here(t, &done);
    fix_here(t, &skip);
    cache_reset(t);                                     /* slow path can switch banked regs */
    return 0;
}

static int t_dp(struct tr *t, uint32_t insn, uint32_t pc) {
    unsigned op = (insn >> 21) & 0xf, rd = (insn >> 12) & 0xf, rn = (insn >> 16) & 0xf;
    unsigned cond = insn >> 28, s = (insn >> 20) & 1;
    int imm = (insn >> 25) & 1, regshift = !imm && (insn & 0x10);
    int uses_rn = op != 0xd && op != 0xf, writes = op < 0x8 || op > 0xb;
    int rrx = !imm && !regshift && ((insn >> 5) & 3) == 3 && ((insn >> 7) & 0x1f) == 0;
    if (s && rd == 15) {
        emit_priv(t, pc, insn);                         /* exception return: vcpu.c */
        return 0;
    }
    if (regshift && (rn == 15 || (insn & 0xf) == 15 || ((insn >> 8) & 0xf) == 15)) return -1;

    if (writes && rd == 15) {
        struct fixups skip = { { 0 }, 0 };
        if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
        unsigned avoid = 0;
        unsigned hr_n = 0, hr_m = 0, hr_s = 0;
        if (uses_rn) { hr_n = emit_get_cached(t, avoid, rn, pc, 8); avoid |= 1u << hr_n; }
        if (!imm) { hr_m = emit_get_cached(t, avoid, insn & 0xf, pc, 8); avoid |= 1u << hr_m; }
        if (regshift) { hr_s = emit_get_cached(t, avoid, (insn >> 8) & 0xf, pc, 8); avoid |= 1u << hr_s; }
        uint32_t host = 0xe0000000u | (insn & 0x0ff00000u) | (uses_rn ? hr_n << 16 : 0) | (R0 << 12);
        if (imm) host |= insn & 0xfffu;
        else if (regshift) host |= hr_s << 8 | (insn & 0xf0u) | hr_m;
        else host |= (insn & 0xff0u) | hr_m;
        emit(t, host);
        emit_exit_reg(t, (uint32_t)t->idx + 1, 0);
        if (skip.n) { fix_here(t, &skip); emit_exit(t, pc + 4, (uint32_t)t->idx + 1); }
        return 1;
    }

    unsigned avoid = 0;
    unsigned hr_n = 0, hr_m = 0, hr_s = 0, hr_d = 0;
    if (uses_rn) { hr_n = emit_get_cached(t, avoid, rn, pc, 8); avoid |= 1u << hr_n; }
    if (!imm) { hr_m = emit_get_cached(t, avoid, insn & 0xf, pc, 8); avoid |= 1u << hr_m; }
    if (regshift) { hr_s = emit_get_cached(t, avoid, (insn >> 8) & 0xf, pc, 8); avoid |= 1u << hr_s; }
    if (writes) {
        if (cond != 0xe) {
            if (t->host_of[rd] >= 0) {
                hr_d = (unsigned)t->host_of[rd];
            } else {
                hr_d = pick_reg(t, avoid, 1);
                emit_get(t, hr_d, rd, pc, 8);
            }
        } else {
            hr_d = (t->host_of[rd] >= 0) ? (unsigned)t->host_of[rd] : pick_reg(t, 0, 1);
        }
    }
    if (cond != 0xe || s || op == 0x5 || op == 0x6 || op == 0x7 || rrx) emit_flags_in(t);
    uint32_t host = (insn & 0xfff00000u) | (uses_rn ? hr_n << 16 : 0) | (writes ? (hr_d << 12) : 0);
    if (imm) host |= insn & 0xfffu;
    else if (regshift) host |= hr_s << 8 | (insn & 0xf0u) | hr_m;
    else host |= (insn & 0xff0u) | hr_m;
    emit(t, host);
    if (s) emit_flags_out(t);
    if (!writes) return 0;
    emit_put(t, hr_d, rd);
    return 0;
}

static int t_multiply(struct tr *t, uint32_t insn, uint32_t pc) {
    unsigned rd = (insn >> 16) & 0xf, rn = (insn >> 12) & 0xf, rs = (insn >> 8) & 0xf, rm = insn & 0xf;
    unsigned cond = insn >> 28, s = (insn >> 20) & 1;
    int is_long = (insn & 0x0f8000f0u) == 0x00800090u;
    if ((insn & 0x0fc000f0u) != 0x00000090u && !is_long) return -1;
    if (rd == 15 || rs == 15 || rm == 15 || ((is_long || (insn & 0x00200000u)) && rn == 15)) return -1;
    emit_get(t, R2, rm, pc, 8);
    emit_get(t, R3, rs, pc, 8);
    if (is_long) {
        emit_get(t, R0, rd, pc, 8);                     /* RdHi, RdLo: accumulate, or kept */
        emit_get(t, R1, rn, pc, 8);
    } else {
        if (insn & 0x00200000u) emit_get(t, R1, rn, pc, 8);
        if (cond != 0xe) emit_get(t, R0, rd, pc, 8);
    }
    if (cond != 0xe || s) emit_flags_in(t);
    unsigned lo = (is_long || (insn & 0x00200000u)) ? R1 : 0;     /* MUL: the field must be 0 */
    emit(t, (insn & 0xfff000f0u) | R0 << 16 | lo << 12 | R3 << 8 | R2);
    if (s) emit_flags_out(t);
    if (is_long) emit_put(t, R1, rn);
    emit_put(t, R0, rd);
    return 0;
}

/* LDR/STR/LDRB/STRB, and LDRH/STRH/LDRSB/LDRSH (extra = 1) */
static int t_single(struct tr *t, uint32_t insn, uint32_t pc, int extra) {
    unsigned rn = (insn >> 16) & 0xf, rd = (insn >> 12) & 0xf, cond = insn >> 28;
    int pre = (insn >> 24) & 1, up = (insn >> 23) & 1, wback = !pre || ((insn >> 21) & 1);
    int load = (insn >> 20) & 1, regoff;
    unsigned size, kind;
    uint32_t fast_op, pc_plus = extra ? 8 : 12;         /* r15 as the stored value, as interp.c */
    struct fixups skip = { { 0 }, 0 }, page0 = { { 0 }, 0 }, slow = { { 0 }, 0 }, done = { { 0 }, 0 };

    if (wback && rn == 15) return -1;
    if (extra) {
        unsigned sh = (insn >> 5) & 3;
        if (sh == 0 || (!load && sh != 1) || (load && rd == 15)) return -1;   /* SWP, LDRD/STRD */
        regoff = !((insn >> 22) & 1);
        if (regoff && (insn & 0xf) == 15) return -1;
        size = sh == 2 ? 1 : 2;
        kind = size | (sh >= 2 ? 0x10 : 0);
        fast_op = sh == 1 ? (load ? 0xe1d000b0u : 0xe1c000b0u) : sh == 2 ? 0xe1d000d0u : 0xe1d000f0u;
    } else {
        regoff = (insn >> 25) & 1;
        if (regoff && ((insn & 0xf) == 15 || (((insn >> 5) & 3) == 3 && ((insn >> 7) & 0x1f) == 0))) return -1;
        size = (insn >> 22) & 1 ? 1 : 4;
        kind = size;
        fast_op = size == 1 ? (load ? 0xe5d00000u : 0xe5c00000u) : (load ? 0xe5900000u : 0xe5800000u);
    }

    /* PC-relative literal pool access at a known constant address: elide emit_check */
    if (rn == 15 && !regoff && pre && !wback) {
        uint32_t off = extra ? (((insn >> 4) & 0xf0u) | (insn & 0xfu)) : insn & 0xfffu;
        uint32_t addr = up ? (pc + 8u + off) : (pc + 8u - off);
        uint32_t host_addr = 0;
        if (addr < PAGE0_END && !mach_page0()) {
            if (g_ctx.page0_alias && g_ctx.direct[(addr + g_ctx.page0_alias) >> 16])
                host_addr = addr + g_ctx.page0_alias;
        } else if (g_ctx.direct[addr >> 16] &&
                   ((addr & 0xffffu) <= 0x10000u - size || g_ctx.direct[(addr + size - 1u) >> 16])) {
            host_addr = addr;
        }
        if (host_addr) {
            if (load) {
                if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
                emit_const(t, R12, host_addr);
                unsigned hr_d = (rd == 15 || cond != 0xe) ? R0 : pick_reg(t, 0, 1);
                emit(t, fast_op | R12 << 16 | hr_d << 12);
                if (rd == 15) {
                    emit_exit_reg(t, (uint32_t)t->idx + 1, 1);
                    if (skip.n) { fix_here(t, &skip); emit_exit(t, pc + 4, (uint32_t)t->idx + 1); }
                    return 1;
                }
                emit_put(t, hr_d, rd);
                if (skip.n) { fix_here(t, &skip); cache_clobber_host(t, hr_d); cache_clobber_guest(t, rd); }
            } else {
                unsigned hr_s = emit_get_cached(t, 0, rd, pc, pc_plus);
                if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
                emit_const(t, R12, host_addr);
                emit(t, fast_op | R12 << 16 | hr_s << 12);
                fix_here(t, &skip);
            }
            return 0;
        }
    }

    if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
    emit_get(t, R4, rn, pc, 8);
    cache_clobber_host(t, R5);
    if (regoff) {
        emit_get(t, R2, insn & 0xf, pc, 8);
        uint32_t shift = extra ? 0 : insn & 0xff0u;
        emit(t, (up ? 0xe0800000u : 0xe0400000u) | R4 << 16 | R5 << 12 | shift | R2);   /* add/sub r5, r4, r2, shift */
    } else {
        uint32_t off = extra ? (((insn >> 4) & 0xf0u) | (insn & 0xfu)) : insn & 0xfffu;
        emit_const(t, R12, off);
        emit(t, (up ? 0xe0800000u : 0xe0400000u) | R4 << 16 | R5 << 12 | R12);          /* add/sub r5, r4, r12 */
    }
    unsigned a = pre ? R5 : R4;
    if (!load) emit_get(t, R0, rd, pc, pc_plus);
    emit_check(t, a, size, &slow, &page0);
    emit(t, fast_op | a << 16 | R0 << 12);
    emit_fwd(t, &done, 0xe);

    if (page0.n) {
        fix_here(t, &page0);
        emit(t, 0xe59ac018u);                           /* ldr r12, [r10, #24]: page0_alias */
        emit(t, 0xe35c0000u);                           /* cmp r12, #0 */
        emit_fwd(t, &slow, 0x0);                        /* beq slow */
        emit(t, 0xe080c00cu | a << 16);                 /* add r12, a, r12 */
        emit(t, fast_op | R12 << 16 | R0 << 12);
        emit_fwd(t, &done, 0xe);
    }

    fix_here(t, &slow);
    emit_set_pc(t, pc);
    emit_mov(t, R1, a);
    if (load) {
        emit_mov(t, R0, R11);
        emit_const(t, R2, kind);
        emit_call(t, (const void *)h_read);
        emit_fault_guard(t, pc, (uint32_t)t->idx);
    } else {
        emit_mov(t, R3, R0);
        emit_mov(t, R0, R11);
        emit_const(t, R2, size);
        emit_call(t, (const void *)h_write);
        emit_fault_guard(t, pc, (uint32_t)t->idx);
        emit(t, 0xe3500000u);                           /* cmp r0, #0 */
        emit_fwd(t, &done, 0x0);                        /* beq: continue */
        if (wback) emit_put(t, R5, rn);
        emit_exit_stop(t, pc + 4, (uint32_t)t->idx + 1);  /* the write stopped the core */
    }

    fix_here(t, &done);
    t->flags_live = 0;
    for (unsigned r = R0; r <= R5; r++) cache_clobber_host(t, r);
    if (wback) emit_put(t, R5, rn);
    if (load && rd == 15) {
        emit_exit_reg(t, (uint32_t)t->idx + 1, 1);
        if (skip.n) { fix_here(t, &skip); emit_exit(t, pc + 4, (uint32_t)t->idx + 1); }
        return 1;
    }
    if (load) emit_put(t, R0, rd);
    if (skip.n) {
        fix_here(t, &skip);
        if (load) cache_clobber_guest(t, rd);
        if (wback) cache_clobber_guest(t, rn);
    }
    return 0;
}

/* ARMv5TE LDRD/STRD (bits 27:25=0, bit 20=0, bits 7:4=0xd/0xf) */
static int t_ldrd_strd(struct tr *t, uint32_t insn, uint32_t pc) {
    unsigned rn = (insn >> 16) & 0xf, rd = (insn >> 12) & 0xf, cond = insn >> 28;
    unsigned sh = (insn >> 5) & 3;
    int pre = (insn >> 24) & 1, up = (insn >> 23) & 1, wback = !pre || ((insn >> 21) & 1);
    int regoff = !((insn >> 22) & 1), is_load = (sh == 2);
    struct fixups skip = { { 0 }, 0 }, page0 = { { 0 }, 0 }, slow = { { 0 }, 0 }, done = { { 0 }, 0 };

    if ((rd & 1u) || rd == 14u || (wback && rn == 15u)) return -1;
    if (regoff && (insn & 0xf) == 15) return -1;
    if (is_load && wback && (rn == rd || rn == rd + 1u)) return -1;

    if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
    emit_get(t, R4, rn, pc, 8);
    cache_clobber_host(t, R5);
    cache_clobber_host(t, R6);
    if (regoff) {
        emit_get(t, R2, insn & 0xf, pc, 8);
        emit(t, (up ? 0xe0800000u : 0xe0400000u) | R4 << 16 | R5 << 12 | R2);
    } else {
        uint32_t off = ((insn >> 4) & 0xf0u) | (insn & 0xfu);
        emit_const(t, R12, off);
        emit(t, (up ? 0xe0800000u : 0xe0400000u) | R4 << 16 | R5 << 12 | R12);
    }
    unsigned a = pre ? R5 : R4;
    emit_check(t, a, 8, &slow, &page0);
    emit_mov(t, R6, a);

    struct fixups fast = { { 0 }, 0 };
    if (page0.n) {
        emit_fwd(t, &fast, 0xe);
        fix_here(t, &page0);
        emit(t, 0xe59ac018u);                           /* ldr r12, [r10, #24]: page0_alias */
        emit(t, 0xe35c0000u);                           /* cmp r12, #0 */
        emit_fwd(t, &slow, 0x0);                        /* beq slow */
        emit(t, 0xe080000cu | a << 16 | R6 << 12);      /* add r6, a, r12 */
        fix_here(t, &fast);
    }
    if (is_load) {
        emit(t, 0xe5960000u | R0 << 12);                /* ldr r0, [r6, #0] */
        emit(t, 0xe5960004u | R1 << 12);                /* ldr r1, [r6, #4] */
        emit_put(t, R0, rd);
        emit_put(t, R1, rd + 1u);
        if (wback) emit_put(t, R5, rn);
    } else {
        emit_get(t, R0, rd, pc, 8);
        emit_get(t, R1, rd + 1u, pc, 8);
        emit(t, 0xe5860000u | R0 << 12);                /* str r0, [r6, #0] */
        emit(t, 0xe5860004u | R1 << 12);                /* str r1, [r6, #4] */
        if (wback) emit_put(t, R5, rn);
    }
    emit_fwd(t, &done, 0xe);

    fix_here(t, &slow);
    emit_set_pc(t, pc);
    emit_mov(t, R0, R11);
    emit_mov(t, R1, R9);
    emit_const(t, R2, (uint32_t)t->idx);
    emit_call(t, (const void *)h_step);
    emit_ldr_cpu(t, R9, 64);
    emit(t, 0xe3500000u);
    emit_b(t, 0x1, g_epilogue);

    fix_here(t, &done);
    fix_here(t, &skip);
    t->flags_live = 0;
    cache_reset(t);
    return 0;
}

/* LDM/STM without ^ */
static int t_multi(struct tr *t, uint32_t insn, uint32_t pc) {
    unsigned rn = (insn >> 16) & 0xf, list = insn & 0xffff, cond = insn >> 28, n = 0, k;
    int pre = (insn >> 24) & 1, up = (insn >> 23) & 1, wback = (insn >> 21) & 1, load = (insn >> 20) & 1;
    struct fixups skip = { { 0 }, 0 }, page0 = { { 0 }, 0 }, fast = { { 0 }, 0 }, slow = { { 0 }, 0 }, done = { { 0 }, 0 };
    if (rn == 15 || !list) return -1;
    for (unsigned i = 0; i < 16; i++) n += (list >> i) & 1;
    int32_t start = up ? (pre ? 4 : 0) : -(int32_t)(4 * n) + (pre ? 0 : 4);
    int32_t final = up ? (int32_t)(4 * n) : -(int32_t)(4 * n);

    if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
    emit_get(t, R4, rn, pc, 8);
    cache_clobber_host(t, R5);
    cache_clobber_host(t, R6);
    emit_const(t, R12, (uint32_t)(start < 0 ? -start : start));
    emit(t, (start < 0 ? 0xe0400000u : 0xe0800000u) | R4 << 16 | R5 << 12 | R12);   /* r5 = first address */
    if (wback) {
        emit_const(t, R12, (uint32_t)(final < 0 ? -final : final));
        emit(t, (final < 0 ? 0xe0400000u : 0xe0800000u) | R4 << 16 | R6 << 12 | R12);
    }
    emit_check(t, R5, 4 * n, &slow, &page0);
    if (page0.n) {
        emit_fwd(t, &fast, 0xe);
        fix_here(t, &page0);
        emit(t, 0xe59ac018u);                           /* ldr r12, [r10, #24]: page0_alias */
        emit(t, 0xe35c0000u);                           /* cmp r12, #0 */
        emit_fwd(t, &slow, 0x0);                        /* beq slow */
        emit(t, 0xe085500cu);                           /* add r5, r5, r12 */
        fix_here(t, &fast);
    }
    if (load) {
        if (wback) emit_put(t, R6, rn);                 /* a loaded base wins over write-back */
        k = 0;
        for (unsigned i = 0; i < 15; i++) {
            if (!((list >> i) & 1)) continue;
            emit(t, 0xe5950000u | R12 << 12 | 4 * k++);     /* ldr r12, [r5, #4k] */
            emit_put(t, R12, i);
        }
        if (list & 0x8000) emit(t, 0xe5950000u | R0 << 12 | 4 * k);  /* ldr r0, [r5, #4k] */
    } else {
        k = 0;
        for (unsigned i = 0; i < 16; i++) {
            if (!((list >> i) & 1)) continue;
            emit_get(t, R12, i, pc, 12);
            emit(t, 0xe5850000u | R12 << 12 | 4 * k++);     /* str r12, [r5, #4k] */
        }
        if (wback) emit_put(t, R6, rn);
    }
    emit_fwd(t, &done, 0xe);

    fix_here(t, &slow);                                 /* not direct: the interpreter does it, then exit */
    emit_set_pc(t, pc);
    emit_mov(t, R0, R11);
    emit_mov(t, R1, R9);
    emit_const(t, R2, (uint32_t)t->idx);
    emit_call(t, (const void *)h_step);
    emit_ldr_cpu(t, R9, 64);
    emit(t, 0xe3500000u);                               /* cmp r0, #0 */
    emit_b(t, 0x1, g_epilogue);                         /* bne */
    struct fixups cont = { { 0 }, 0 };
    emit_fwd(t, &cont, 0xe);                            /* h_step continued: after this instruction */

    fix_here(t, &done);
    t->flags_live = 0;
    cache_reset(t);
    if (load && (list & 0x8000)) {
        emit_exit_reg(t, (uint32_t)t->idx + 1, 1);
        fix_here(t, &cont);                             /* not reached: h_step exits for a pc load */
        if (skip.n) { fix_here(t, &skip); emit_exit(t, pc + 4, (uint32_t)t->idx + 1); }
        return 1;
    }
    fix_here(t, &skip);
    fix_here(t, &cont);
    return 0;
}

static int t_branch(struct tr *t, uint32_t insn, uint32_t pc) {
    unsigned cond = insn >> 28;
    struct fixups skip = { { 0 }, 0 };
    int32_t off = (int32_t)(insn << 8) >> 6;
    if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
    if (insn & 0x01000000u) {                           /* BL */
        emit_const(t, R12, pc + 4);
        emit_put(t, R12, 14);
    }
    emit_exit(t, pc + 8 + (uint32_t)off, (uint32_t)t->idx + 1);
    if (skip.n) { fix_here(t, &skip); emit_exit(t, pc + 4, (uint32_t)t->idx + 1); }
    return 1;
}

static int t_bx(struct tr *t, uint32_t insn, uint32_t pc) {
    unsigned cond = insn >> 28, rm = insn & 0xf;
    struct fixups skip = { { 0 }, 0 };
    if ((insn & 0x0ffffff0u) == 0x012fff30u && rm == 15) return -1;
    if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
    emit_get(t, R0, rm, pc, 8);
    if ((insn & 0x0ffffff0u) == 0x012fff30u) {          /* BLX: lr after reading rm */
        emit_const(t, R12, pc + 4);
        emit_put(t, R12, 14);
    }
    emit_exit_reg(t, (uint32_t)t->idx + 1, 1);
    if (skip.n) { fix_here(t, &skip); emit_exit(t, pc + 4, (uint32_t)t->idx + 1); }
    return 1;
}

/* ARMv5TE count leading zeros: single-instruction native pass-through so RTOS
 * ready-bitmap scans stay in translated code instead of falling back to h_step(). */
static int t_clz(struct tr *t, uint32_t insn, uint32_t pc) {
    unsigned cond = insn >> 28, rd = (insn >> 12) & 0xf, rm = insn & 0xf;
    if (rd == 15 || rm == 15) return -1;
    if (cond != 0xe) emit_get(t, R0, rd, pc, 8);        /* preserve Rd when condition is false */
    emit_get(t, R2, rm, pc, 8);
    if (cond != 0xe) emit_flags_in(t);
    emit(t, (cond << 28) | 0x016f0f10u | (R0 << 12) | R2);
    emit_put(t, R0, rd);
    return 0;
}

/* Unconditional ARMv5 BLX <label>: writes pc + 4 to LR and branches to Thumb
 * target `(pc + 8 + SignExtend(imm24)*4 + H*2) | 1` via EXIT_INTERWORK. */
static int t_blx_imm(struct tr *t, uint32_t insn, uint32_t pc) {
    int32_t off = (int32_t)(insn << 8) >> 6;            /* sign-extended imm24 << 2 */
    uint32_t h = (insn >> 23) & 2u;                     /* H halfword bit (bit 24 -> +2) */
    uint32_t target = (pc + 8u + (uint32_t)off + h) | 1u;
    emit_const(t, R12, pc + 4u);
    emit_put(t, R12, 14);
    emit_const(t, R12, target);
    emit_str_cpu(t, R12, 60);
    emit_const(t, R0, ((uint32_t)t->idx + 1u) | EXIT_INTERWORK);
    emit_b(t, 0xe, g_epilogue);
    t->flags_live = 0;
    return 1;
}

/* ARMv5TE DSP signed halfword multiply/accumulate (SMLAxy, SMLAWy, SMULWy,
 * SMLALxy, SMULxy) passed through to the Cortex-A7 host, preserving sticky Q. */
static int t_dsp_mul(struct tr *t, uint32_t insn, uint32_t pc) {
    unsigned op = (insn >> 21) & 3u, cond = insn >> 28;
    unsigned rd = (insn >> 16) & 0xf, rn = (insn >> 12) & 0xf;
    unsigned rs = (insn >> 8) & 0xf, rm = insn & 0xf;
    int uses_rn = (op == 0u || op == 2u || (op == 1u && !(insn & 0x20u)));
    int sets_q = (op == 0u || (op == 1u && !(insn & 0x20u)));
    if (rd == 15 || rs == 15 || rm == 15 || (uses_rn && rn == 15)) return -1;
    if (op == 2u && rd == rn) return -1;                /* SMLALxy with RdHi == RdLo is unpredictable */
    emit_get(t, R2, rm, pc, 8);
    emit_get(t, R3, rs, pc, 8);
    if (uses_rn) emit_get(t, R1, rn, pc, 8);
    if (op == 2u || cond != 0xe) emit_get(t, R0, rd, pc, 8);
    if (cond != 0xe || sets_q) emit_flags_in(t);
    emit(t, (insn & 0xfff000f0u) | (R0 << 16) | (uses_rn ? (R1 << 12) : 0u) | (R3 << 8) | R2);
    if (sets_q) emit_flags_out(t);
    if (op == 2u) emit_put(t, R1, rn);
    emit_put(t, R0, rd);
    return 0;
}

/* ARMv5TE saturating add/subtract (QADD, QSUB, QDADD, QDSUB), preserving sticky Q. */
static int t_qadd(struct tr *t, uint32_t insn, uint32_t pc) {
    unsigned cond = insn >> 28, rn = (insn >> 16) & 0xf;
    unsigned rd = (insn >> 12) & 0xf, rm = insn & 0xf;
    if (rd == 15 || rn == 15 || rm == 15) return -1;
    emit_get(t, R1, rn, pc, 8);
    emit_get(t, R2, rm, pc, 8);
    if (cond != 0xe) emit_get(t, R0, rd, pc, 8);
    emit_flags_in(t);
    emit(t, (insn & 0xfff00ff0u) | (R1 << 16) | (R0 << 12) | R2);
    emit_flags_out(t);
    emit_put(t, R0, rd);
    return 0;
}

/* CP15 MCR/MRC when env->coprocessor != NULL. Inlines DCache test-and-clean
 * and harmless cache/drain ops; calls h_cp15 directly for everything else. */
static int t_cp15(struct tr *t, uint32_t insn, uint32_t pc) {
    unsigned cond = insn >> 28;
    unsigned read = (insn >> 20) & 1u;
    unsigned crn = (insn >> 16) & 15u, rt = (insn >> 12) & 15u;
    unsigned op2 = (insn >> 5) & 7u, crm = insn & 15u;
    if (!t->has_cp15 || ((insn >> 8) & 15u) != 15u) return -1;

    /* ARM926EJ-S test-and-clean DCache (MRC p15, 0, pc, c7, c10/14, 3): sets Z=1 */
    if (read && crn == 7u && (crm == 10u || crm == 14u) && op2 == 3u && rt == 15u) {
        struct fixups skip = { { 0 }, 0 };
        if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
        emit_set_slow(t);
        emit(t, 0xe3c9920fu);                           /* bic r9, r9, #0xf0000000 */
        emit(t, 0xe3899101u);                           /* orr r9, r9, #0x40000000 (Z) */
        t->flags_live = 0;
        fix_here(t, &skip);
        return 0;
    }

    /* Harmless CP15 c7 DCache clean/invalidate & drain write buffer (not WFI, not
     * ICache inv, not a line of new program code) */
    if (!read && crn == 7u && !(crm == 0u && op2 == 4u) && crm != 5u && crm != 7u &&
        !arm_publishes_code(g_env->fetch, g_env->ctx, pc, insn)) {
        struct fixups skip = { { 0 }, 0 };
        if (cond != 0xe) { emit_flags_in(t); emit_fwd(t, &skip, cond ^ 1); }
        emit_set_slow(t);
        fix_here(t, &skip);
        return 0;
    }

    emit_set_pc(t, pc);
    emit_mov(t, R0, R11);
    emit_mov(t, R1, R9);
    emit_const(t, R2, (uint32_t)t->idx);
    emit_const(t, R3, insn);
    emit_call(t, (const void *)h_cp15);
    cache_reset(t);
    emit_ldr_cpu(t, R9, 64);
    emit(t, 0xe3500000u);                               /* cmp r0, #0 */
    emit_b(t, 0x1, g_epilogue);                         /* bne */
    return 0;
}

/* one ARM guest instruction: 1 if the block ends after it */
static int translate_one(struct tr *t, uint32_t insn, uint32_t pc) {
    int r = -1;
    if ((insn >> 28) == 0xf) {
        if ((insn & 0xfe000000u) == 0xfa000000u) r = t_blx_imm(t, insn, pc);
        else if ((insn & 0xfd70f000u) == 0xf550f000u && !(insn & 0x02000010u)) r = 0;  /* PLD: hint */
    } else {
        switch ((insn >> 25) & 7) {
        case 0:
            if ((insn & 0x0ffffff0u) == 0x012fff10u || (insn & 0x0ffffff0u) == 0x012fff30u) r = t_bx(t, insn, pc);
            else if ((insn & 0x0fff0ff0u) == 0x016f0f10u) r = t_clz(t, insn, pc);
            else if ((insn & 0x0f900ff0u) == 0x01000050u) r = t_qadd(t, insn, pc);
            else if ((insn & 0x0f900090u) == 0x01000080u) r = t_dsp_mul(t, insn, pc);
            else if ((insn & 0x90u) == 0x90u) {
                if ((insn & 0x0f0000f0u) == 0x00000090u) r = t_multiply(t, insn, pc);
                else if ((insn & 0x0e1000d0u) == 0x000000d0u) r = t_ldrd_strd(t, insn, pc);
                else r = t_single(t, insn, pc, 1);
            } else if ((insn & 0x01900000u) != 0x01000000u) {
                r = t_dp(t, insn, pc);
            } else if ((insn & 0x0fbf0fffu) == 0x010f0000u) {
                r = t_mrs(t, insn, pc, 0);
                if (r < 0) { emit_priv(t, pc, insn); r = 0; }
            } else if ((insn & 0x0fb0fff0u) == 0x0120f000u) {
                r = t_msr(t, insn, pc, 0);
                if (r < 0) { emit_priv(t, pc, insn); r = 0; }
            }
            break;
        case 1:
            if ((insn & 0x01900000u) != 0x01000000u) {
                r = t_dp(t, insn, pc);
            } else if ((insn & 0x0fb0f000u) == 0x0320f000u) {
                r = t_msr(t, insn, pc, 0);
                if (r < 0) { emit_priv(t, pc, insn); r = 0; }
            }
            break;
        case 2: r = t_single(t, insn, pc, 0); break;
        case 3:
            if (!(insn & 0x10)) r = t_single(t, insn, pc, 0);
            else if ((insn & 0xfff000f0u) == 0xe7f000f0u) {     /* a trap word */
                uint32_t orig = priv_decode(insn);
                if (orig && orig != PRIV_SEMIHOST) {
                    if ((orig & 0x0fbf0fffu) == 0x010f0000u) r = t_mrs(t, orig, pc, 1);
                    else if ((orig & 0x0fb0fff0u) == 0x0120f000u || (orig & 0x0fb0f000u) == 0x0320f000u)
                        r = t_msr(t, orig, pc, 1);
                    if (r < 0) { emit_priv(t, pc, orig); r = 0; }
                }
            }
            break;
        case 4:
            if (!(insn & 0x00400000u)) r = t_multi(t, insn, pc);
            else { emit_priv(t, pc, insn); r = 0; }            /* LDM/STM with ^: vcpu.c */
            break;
        case 5: r = t_branch(t, insn, pc); break;
        case 7:
            if ((insn & 0x0f000010u) == 0x0e000010u) r = t_cp15(t, insn, pc);
            break;
        default: break;
        }
    }
    if (r >= 0) return r;
    emit_step(t, pc);                                   /* no template: the interpreter */
    return 0;
}

/* Translate one 16-bit Thumb-1 instruction. Returns 1 if the block ends. */
static int translate_one_thumb(struct tr *t, uint16_t op, uint32_t pc) {
    unsigned rd = op & 7u, rs = (op >> 3) & 7u, rd8 = (op >> 8) & 7u;
    switch (op >> 13) {
    case 0: {
        unsigned type = (op >> 11) & 3u;
        if (type == 3u) {
            unsigned imm_form = (op >> 10) & 1u, sub = (op >> 9) & 1u, rn3 = (op >> 6) & 7u;
            uint32_t arm = 0xe0100000u | (sub ? (2u << 21) : (4u << 21)) |
                           (imm_form ? (1u << 25) : 0u) | (rs << 16) | (rd << 12) | rn3;
            return t_dp(t, arm, pc);
        }
        unsigned imm5 = (op >> 6) & 0x1fu;
        uint32_t arm = 0xe1b00000u | (rd << 12) | (imm5 << 7) | (type << 5) | rs;
        return t_dp(t, arm, pc);
    }
    case 1: {
        unsigned kind = (op >> 11) & 3u, imm8 = op & 0xffu;
        uint32_t arm;
        if (kind == 0u) arm = 0xe3b00000u | (rd8 << 12) | imm8;
        else if (kind == 1u) arm = 0xe3500000u | (rd8 << 16) | imm8;
        else if (kind == 2u) arm = 0xe2900000u | (rd8 << 16) | (rd8 << 12) | imm8;
        else arm = 0xe2500000u | (rd8 << 16) | (rd8 << 12) | imm8;
        return t_dp(t, arm, pc);
    }
    case 2:
        if ((op & 0xfc00u) == 0x4000u) {
            unsigned alu = (op >> 6) & 0xfu;
            static const int8_t dp_op[16] = {
                0x0, 0x1, -1, -1, -1, 0x5, 0x6, -1,
                0x8, -1, 0xa, 0xb, 0xc, -1, 0xe, 0xf
            };
            if (dp_op[alu] >= 0) {
                unsigned aop = (unsigned)dp_op[alu];
                int writes = aop < 0x8u || aop > 0xbu;
                unsigned rn = (aop == 0xfu) ? 0u : rd;
                uint32_t arm = 0xe0100000u | (aop << 21) | (rn << 16) | (writes ? (rd << 12) : 0u) | rs;
                return t_dp(t, arm, pc);
            }
            if (alu == 0x9u) return t_dp(t, 0xe2700000u | (rs << 16) | (rd << 12), pc);       /* RSBS rd, rs, #0 */
            if (alu == 0xdu) return t_multiply(t, 0xe0100090u | (rd << 16) | (rs << 8) | rd, pc); /* MULS rd, rd, rs */
            unsigned stype = (alu == 0x2u) ? 0u : (alu == 0x3u) ? 1u : (alu == 0x4u) ? 2u : 3u;
            return t_dp(t, 0xe1b00010u | (rd << 12) | (rs << 8) | (stype << 5) | rd, pc);
        }
        if ((op & 0xfc00u) == 0x4400u) {
            unsigned kind = (op >> 8) & 3u;
            unsigned rdh = (op & 7u) | ((op >> 4) & 8u);
            unsigned rsh = rs | ((op >> 3) & 8u);
            if (kind == 3u) {
                unsigned rm = (op >> 3) & 0xfu;
                if (rm == 15u) { cache_clobber_host(t, R0); emit_const(t, R0, (pc + 4u) & ~3u); }
                else emit_get(t, R0, rm, pc, 4u);
                if (op & 0x80u) {
                    emit_const(t, R12, (pc + 2u) | 1u);
                    emit_put(t, R12, 14u);
                }
                emit_exit_reg(t, (uint32_t)t->idx + 1u, 1);
                return 1;
            }
            if (kind == 1u) {
                emit_get(t, R1, rdh, pc, 4u);
                emit_get(t, R2, rsh, pc, 4u);
                emit(t, 0xe1510002u);                   /* cmp r1, r2 */
                emit_flags_out(t);
                t->flags_live = 1;
                return 0;
            }
            if (rdh == 15u) {
                if (kind == 0u) {
                    emit_get(t, R1, 15u, pc, 4u);
                    emit_get(t, R2, rsh, pc, 4u);
                    emit(t, 0xe0810002u);               /* add r0, r1, r2 */
                } else {
                    emit_get(t, R0, rsh, pc, 4u);
                }
                emit_exit_reg(t, (uint32_t)t->idx + 1u, 0);
                return 1;
            }
            if (kind == 0u) {
                emit_get(t, R1, rdh, pc, 4u);
                emit_get(t, R2, rsh, pc, 4u);
                emit(t, 0xe0810002u);                   /* add r0, r1, r2 */
            } else {
                emit_get(t, R0, rsh, pc, 4u);
            }
            emit_put(t, R0, rdh);
            return 0;
        }
        if ((op & 0xf800u) == 0x4800u) {
            uint32_t addr = ((pc + 4u) & ~3u) + (uint32_t)(op & 0xffu) * 4u;
            uint32_t host_addr = 0;
            if (addr < PAGE0_END && !mach_page0()) {
                if (g_ctx.page0_alias && g_ctx.direct[(addr + g_ctx.page0_alias) >> 16])
                    host_addr = addr + g_ctx.page0_alias;
            } else if (g_ctx.direct[addr >> 16] &&
                       ((addr & 0xffffu) <= 0x10000u - 4u || g_ctx.direct[(addr + 3u) >> 16])) {
                host_addr = addr;
            }
            if (host_addr) {
                unsigned hr_d = pick_reg(t, 0, 1);
                emit_const(t, R12, host_addr);
                emit(t, 0xe5900000u | R12 << 16 | hr_d << 12);
                emit_put(t, hr_d, rd8);
                return 0;
            }
            /* Fallback for non-direct literal load */
            emit_const(t, R1, addr);
            emit_set_pc(t, pc);
            emit_mov(t, R0, R11);
            emit_const(t, R2, 4u);
            emit_call(t, (const void *)h_read);
            emit_fault_guard(t, pc, (uint32_t)t->idx);
            emit_put(t, R0, rd8);
            return 0;
        }
        if ((op & 0xf000u) == 0x5000u) {
            unsigned sel = (op >> 9) & 7u, rn3 = (op >> 3) & 7u, rm3 = (op >> 6) & 7u;
            static const uint32_t base_op[8] = {
                0xe7800000u, 0xe18000b0u, 0xe7c00000u, 0xe19000d0u,
                0xe7900000u, 0xe19000b0u, 0xe7d00000u, 0xe19000f0u
            };
            int extra = (sel == 1u || sel == 3u || sel == 5u || sel == 7u);
            return t_single(t, base_op[sel] | (rn3 << 16) | (rd << 12) | rm3, pc, extra);
        }
        break;
    default: {
        unsigned top = op >> 12;
        if (top == 6u || top == 7u) {
            int byte = (top == 7u), load = (op >> 11) & 1;
            uint32_t imm = (uint32_t)((op >> 6) & 0x1fu) * (byte ? 1u : 4u);
            uint32_t arm = 0xe5800000u | (byte ? (1u << 22) : 0u) | (load ? (1u << 20) : 0u) |
                           (rs << 16) | (rd << 12) | imm;
            return t_single(t, arm, pc, 0);
        }
        if (top == 8u) {
            int load = (op >> 11) & 1;
            uint32_t imm = (uint32_t)((op >> 6) & 0x1fu) * 2u;
            uint32_t arm = 0xe1c000b0u | (load ? (1u << 20) : 0u) | (rs << 16) | (rd << 12) |
                           ((imm & 0xf0u) << 4) | (imm & 0xfu);
            return t_single(t, arm, pc, 1);
        }
        if (top == 9u) {
            int load = (op >> 11) & 1;
            uint32_t imm = (uint32_t)(op & 0xffu) * 4u;
            uint32_t arm = 0xe58d0000u | (load ? (1u << 20) : 0u) | (rd8 << 12) | imm;
            return t_single(t, arm, pc, 0);
        }
        if (top == 0xau) {
            uint32_t imm = (uint32_t)(op & 0xffu) * 4u;
            if (op & 0x0800u) {
                emit_get(t, R1, 13u, pc, 4u);
                emit_const(t, R12, imm);
                emit(t, 0xe081000cu);                   /* add r0, r1, r12 */
                emit_put(t, R0, rd8);
            } else {
                unsigned hr_d = pick_reg(t, 0, 1);
                emit_const(t, hr_d, ((pc + 4u) & ~3u) + imm);
                emit_put(t, hr_d, rd8);
            }
            return 0;
        }
        if ((op & 0xfe00u) == 0xb400u || (op & 0xfe00u) == 0xbc00u) {
            int load = ((op & 0xfe00u) == 0xbc00u);
            uint32_t list = op & 0xffu;
            if (op & 0x100u) list |= load ? 0x8000u : 0x4000u;
            if (!list) return -1;
            uint32_t arm = (load ? 0xe8bd0000u : 0xe92d0000u) | list;
            return t_multi(t, arm, pc);
        }
        if ((op & 0xff00u) == 0xb000u) {
            uint32_t imm4 = (uint32_t)(op & 0x7fu);      /* imm7 * 4 = ror32(imm7, 30) */
            uint32_t arm = 0xe20dd000u | ((op & 0x80u) ? (2u << 21) : (4u << 21)) | (0xfu << 8) | imm4;
            return t_dp(t, arm, pc);
        }
        if (top == 0xcu) {
            unsigned base = (op >> 8) & 7u, list = op & 0xffu;
            int load = (op >> 11) & 1;
            if (!list) return -1;
            return t_multi(t, (load ? 0xe8b00000u : 0xe8a00000u) | (base << 16) | list, pc);
        }
        if (top == 0xdu) {
            unsigned cond = (op >> 8) & 0xfu;
            if (cond >= 0xeu) return -1;               /* 0xe undef, 0xf SWI -> h_step */
            int32_t off = (int32_t)(int8_t)(op & 0xffu) * 2;
            struct fixups skip = { { 0 }, 0 };
            emit_flags_in(t);
            emit_fwd(t, &skip, cond ^ 1u);
            emit_exit(t, (uint32_t)((int32_t)pc + 4 + off), (uint32_t)t->idx + 1u);
            fix_here(t, &skip);
            emit_exit(t, pc + 2u, (uint32_t)t->idx + 1u);
            return 1;
        }
        if ((op & 0xf800u) == 0xe000u) {
            int32_t off = ((int32_t)((uint32_t)op << 21)) >> 20;
            emit_exit(t, (uint32_t)((int32_t)pc + 4 + off), (uint32_t)t->idx + 1u);
            return 1;
        }
        if ((op & 0xf800u) == 0xf000u) {
            uint32_t lr_val = pc + 4u + (uint32_t)(((int32_t)((uint32_t)op << 21)) >> 9);
            unsigned hr_d = pick_reg(t, 0, 1);
            emit_const(t, hr_d, lr_val);
            emit_put(t, hr_d, 14u);
            return 0;
        }
        if ((op & 0xf800u) == 0xf800u) {
            emit_get(t, R0, 14u, pc, 4u);
            emit_const(t, R12, (uint32_t)((op & 0x7ffu) << 1));
            emit(t, 0xe080000cu);                       /* add r0, r0, r12 */
            emit(t, 0xe3800001u);                       /* orr r0, r0, #1 */
            emit_const(t, R12, (pc + 2u) | 1u);
            emit_put(t, R12, 14u);
            emit_exit_reg(t, (uint32_t)t->idx + 1u, 1);
            return 1;
        }
        if ((op & 0xf800u) == 0xe800u) {
            emit_get(t, R0, 14u, pc, 4u);
            emit_const(t, R12, (uint32_t)((op & 0x7ffu) << 1));
            emit(t, 0xe080000cu);                       /* add r0, r0, r12 */
            emit(t, 0xe3c00003u);                       /* bic r0, r0, #3 */
            emit_const(t, R12, (pc + 2u) | 1u);
            emit_put(t, R12, 14u);
            emit_exit_reg(t, (uint32_t)t->idx + 1u, 1);
            return 1;
        }
        break;
    }
    }
    emit_step(t, pc);
    return 0;
}

/* ---------- blocks ---------- */

static int is_direct(const uint8_t *direct, uint32_t a) {
    /* Page 0 is compiled only when it is mapped (mach_page0): otherwise its
     * code is read through the alias and run by the interpreter. */
    return direct[a >> 16] && (a >= PAGE0_END || mach_page0());
}

/* Where the host reads the code of a block at pc: pc, or for page 0 the
 * same memory at its alias (interp_env.page0_alias). 0 if neither is direct. */
static uint32_t code_base(const uint8_t *direct, uint32_t pc) {
    uint32_t alias = g_env->page0_alias;
    if (is_direct(direct, pc)) return pc;
    if (pc < PAGE0_END && alias && direct[(pc + alias) >> 16]) return pc + alias;
    return 0;
}

static void build_stubs(void) {
    uint32_t *p = g_code;
    g_enter = (uint32_t (*)(struct arm_cpu *, const uint32_t *, struct jit_ctx *))(uintptr_t)p;
    *p++ = 0xe92d4ff8u;                                 /* push {r3-r11, lr} */
    *p++ = 0xe1a0b000u;                                 /* mov r11, r0 */
    *p++ = 0xe1a0a002u;                                 /* mov r10, r2 */
    *p++ = 0xe59b9040u;                                 /* ldr r9, [r11, #64] */
    *p++ = 0xe3a07000u;                                 /* mov r7, #0 */
    *p++ = 0xe59a8008u;                                 /* ldr r8, [r10, #8] */
    *p++ = 0xe12fff11u;                                 /* bx r1 */
    g_epilogue = p;
    *p++ = 0xe0800007u;                                 /* add r0, r0, r7 */
    *p++ = 0xe59bc040u;                                 /* ldr r12, [r11, #64] */
    *p++ = 0xe3ccc4f8u;                                 /* bic r12, r12, #0xf8000000 */
    *p++ = 0xe20914f8u;                                 /* and r1, r9, #0xf8000000 */
    *p++ = 0xe18cc001u;                                 /* orr r12, r12, r1 */
    *p++ = 0xe58bc040u;                                 /* str r12, [r11, #64] */
    *p++ = 0xe8bd8ff8u;                                 /* pop {r3-r11, pc} */
    g_code_free = p;
    __builtin___clear_cache((char *)g_code, (char *)p);
}

static void flush_all(void) {
    jit_n_flushes++;
    memset(g_table, 0, sizeof g_table);
    for (uint32_t i = 0; i < IBC_SIZE; i++) g_ibc[i].pc = 1;   /* empty: ARM pcs are 4-byte aligned, Thumb at 0 never uses IBC */
    g_words_free = g_words;
    build_stubs();
}

int jit_init(void) {
    void *p = mmap(NULL, CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return -1;
    g_code = p;
    g_code_end = g_code + CODE_SIZE / 4;
    hostprof_jit_range((uint32_t)(uintptr_t)g_code, (uint32_t)(uintptr_t)g_code_end);
    g_words = mmap(NULL, WORDS_SIZE * 4, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (g_words == MAP_FAILED) return -1;
    flush_all();
    return 0;
}

static uint32_t hash_pc(uint32_t key) {
    return ((key >> 1) ^ (key >> 16) ^ (key >> 27)) & (TABLE_SIZE - 1);
}

/* the slot of key, or the slot for a new block of key */
static struct block *slot_for(uint32_t key) {
    uint32_t h = hash_pc(key);
    for (int i = 0; i < PROBES; i++) {
        struct block *b = &g_table[(h + (uint32_t)i) & (TABLE_SIZE - 1)];
        if (!b->code || b->pc == key) return b;
    }
    jit_n_collide++;
    return &g_table[h];                                 /* all used by other pcs: replace the first */
}

static struct block *translate(uint32_t key, const uint8_t *direct) {
    struct tr t;
    int is_thumb = (key & 1u) != 0;
    uint32_t pc = key & ~1u;
    uint32_t n = 0, delta = code_base(direct, pc) - pc; /* host address of the code - pc */
    if ((size_t)((uint8_t *)g_code_end - (uint8_t *)g_code_free) < BLOCK_SPACE ||
        g_words_free + JIT_MAX_BLOCK > g_words + WORDS_SIZE)
        flush_all();
    struct block *b = slot_for(key);
    t.p = g_code_free;
    t.flags_live = 0;
    t.is_thumb = is_thumb;
    t.has_cp15 = g_env && g_env->coprocessor != NULL;
    cache_reset(&t);
    uint32_t *code = t.p;
    struct fixups body = { { 0 }, 0 };
    emit(&t, 0);                                        /* the epoch word: not valid yet */
    uint32_t *chain = t.p;
    emit(&t, 0xe59ac004u);                              /* ldr r12, [r10, #4]: the epoch */
    emit(&t, 0xe51f1010u);                              /* ldr r1, [pc, #-16]: the epoch word */
    emit(&t, 0xe15c0001u);                              /* cmp r12, r1 */
    emit_fwd(&t, &body, 0x0);                           /* beq */
    emit_const(&t, R12, pc);                            /* not validated in this epoch: to jit_run() */
    emit_str_cpu(&t, R12, 60);
    emit_const(&t, R0, 0);
    emit_b(&t, 0xe, g_epilogue);
    fix_here(&t, &body);
    uint32_t *entry = t.p;
    for (;;) {
        if (is_thumb) {
            uint32_t ipc = pc + 2u * n;
            if (n == JIT_MAX_BLOCK || !direct[(ipc + delta) >> 16] || !direct[(ipc + delta + 1u) >> 16] ||
                (ipc + delta < PAGE0_END && !mach_page0())) {
                emit_exit(&t, ipc, n);
                break;
            }
            uint16_t insn = *(const uint16_t *)(uintptr_t)(ipc + delta);
            if ((insn & 0xf800u) == 0xf000u && n + 2u <= JIT_MAX_BLOCK &&
                direct[(ipc + 2u + delta) >> 16] && direct[(ipc + 3u + delta) >> 16]) {
                uint16_t insn2 = *(const uint16_t *)(uintptr_t)(ipc + 2u + delta);
                if ((insn2 & 0xf800u) == 0xf800u) {
                    ((uint16_t *)g_words_free)[n] = insn;
                    ((uint16_t *)g_words_free)[n + 1u] = insn2;
                    t.idx = (int)n + 1;
                    n += 2u;
                    uint32_t target = (ipc + 4u + (uint32_t)(((int32_t)((uint32_t)insn << 21)) >> 9) +
                                       (uint32_t)((insn2 & 0x7ffu) << 1)) & ~1u;
                    emit_const(&t, R12, (ipc + 4u) | 1u);
                    emit_put(&t, R12, 14u);
                    emit_exit(&t, target, n);
                    break;
                }
            }
            ((uint16_t *)g_words_free)[n] = insn;
            t.idx = (int)n;
            n++;
            if (translate_one_thumb(&t, insn, ipc)) break;
        } else {
            uint32_t ipc = pc + 4u * n;
            if (n == JIT_MAX_BLOCK || !direct[(ipc + delta) >> 16] ||
                (ipc + delta < PAGE0_END && !mach_page0())) {
                emit_exit(&t, ipc, n);
                break;
            }
            uint32_t insn = *(const uint32_t *)(uintptr_t)(ipc + delta);
            g_words_free[n] = insn;
            t.idx = (int)n;
            n++;
            if (translate_one(&t, insn, ipc)) break;
        }
    }
    __builtin___clear_cache((char *)code, (char *)t.p);
    g_code_free = t.p;
    b->pc = key;
    b->n = n;
    b->words = g_words_free;
    b->code = code;
    b->is_thumb = is_thumb;
    b->is_static = in_static(pc, (is_thumb ? 2u : 4u) * n);
    b->chain = b->is_static ? entry : chain;            /* static: linked jumps skip the epoch check */
    b->entry = entry;
    g_words_free += is_thumb ? (n + 1u) / 2u : n;
    jit_n_translated++;
    return b;
}

static struct block *lookup(uint32_t key, const uint8_t *direct) {
    int is_thumb = (key & 1u) != 0;
    uint32_t pc = key & ~1u;
    uint32_t base = code_base(direct, pc);
    if (!base) return NULL;
    struct block *b = slot_for(key);
    if (b->code && b->pc == key) {
        if (*b->code == g_epoch || b->is_static) return b;
        jit_n_validate++;
        if (!memcmp((const void *)(uintptr_t)base, b->words, (is_thumb ? 2u : 4u) * b->n)) {
            *b->code = g_epoch;
            return b;
        }
        jit_n_stale++;                                  /* the guest changed the code */
    }
    b = translate(key, direct);
    *b->code = g_epoch;
    return b;
}

static void load_pc(struct arm_cpu *c, uint32_t val) {
    if (val & 1) { c->cpsr |= ARM_CPSR_T; c->r[15] = val & ~1u; }
    else { c->cpsr &= ~ARM_CPSR_T; c->r[15] = val & ~3u; }
}

void jit_flush(void) {
    /* The buffers exist only after jit_init(): with NOJIT the runner never
     * calls it, and the guest still invalidates its caches during boot, which
     * the machine answers with a flush. Without this guard that write lands
     * in a null table and the runner dies before the first second. */
    if (!g_code) return;
    flush_all();
}

int jit_run(struct vcpu *v, struct arm_cpu *c, const struct interp_env *env, struct interp_run *run) {
    uint32_t n = 0, idle = run->idle;
    int rc = INTERP_OK;
    g_v = v;
    g_env = env;
    g_ctx.direct = env->direct;
    g_ctx.epoch = g_epoch;
    g_ctx.ibc = g_ibc;
    g_ctx.vcpu = v;
    g_ctx.page0_alias = (env->page0_alias && env->direct[env->page0_alias >> 16]) ? env->page0_alias : 0u;
    run->stop = 0;
    run->last_slow = 0;
    while (n < run->budget) {
        int was_thumb = (c->cpsr & ARM_CPSR_T) != 0;
        /* A trap in ARM code can enter a stretch that crosses into Thumb code
         * (OSOS runs its UI in Thumb). The JIT runs Thumb blocks through the
         * ISA-switch veneers one exit at a time; returning to native code at
         * the first Thumb block is much faster. At least one instruction must
         * run here: n > 0. */
        if (run->native_thumb && was_thumb && n > 0) break;
        uint32_t key = was_thumb ? (c->r[15] | 1u) : c->r[15];
        struct block *b = (was_thumb && c->r[15] == 0u) ? NULL : lookup(key, env->direct);
        if (!b) {                    /* no JIT block here: single-step unmapped/page 0 */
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
        struct ibc_entry *e = &g_ibc[(c->r[15] >> 1) & (IBC_SIZE - 1)];
        e->pc = key;                                    /* for indirect jumps (bit 0 = Thumb) */
        e->chain = b->chain;
        g_ctx.flags = 0;
        g_ctx.budget = run->budget - n;
        if (g_ctx.budget > MAX_ENTRY_BUDGET) g_ctx.budget = MAX_ENTRY_BUDGET;
        uint32_t ret = g_enter(c, b->entry, &g_ctx);
        uint32_t cnt = ret & EXIT_COUNT;
        jit_n_blocks++;
        n += cnt;
        if (ret & EXIT_INTERWORK) load_pc(c, c->r[15]);
        if (ret & EXIT_LINK) {                          /* patch the exit to the next block */
            jit_n_link++;
            /* lookup() can flush the translation cache and reset g_code_free
             * back to g_code; skip patching when a flush invalidated link_site
             * so newly translated code is never overwritten. */
            uint64_t flushes_before = jit_n_flushes;
            uint32_t nkey = (c->cpsr & ARM_CPSR_T) ? (c->r[15] | 1u) : c->r[15];
            struct block *next = lookup(nkey, env->direct);
            if (next && jit_n_flushes == flushes_before &&
                g_ctx.link_site >= g_code && g_ctx.link_site < g_code_free) {
                *g_ctx.link_site = b_insn(0xe, g_ctx.link_site, next->chain);
                __builtin___clear_cache((char *)g_ctx.link_site, (char *)(g_ctx.link_site + 1));
            }
        }
        if (g_ctx.flags & JF_RC) { rc = g_rc; break; }
        if (g_ctx.flags & JF_SLOW) { idle = 0; run->last_slow = 1; }
        else idle += cnt;
        if (g_ctx.flags & JF_STOP) { run->stop = 1; break; }
        if (run->idle_limit && idle >= run->idle_limit) { run->stop = 1; break; }
    }
    run->n = n;
    run->idle = idle;
    return rc;
}
#endif /* defined(__arm__) */
