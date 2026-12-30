/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* ARM interpreter for the guest (ARMv5TE, ARM and Thumb state). See interp.h.
 *
 * Speed matters here: the runner interprets every IRQ handler and every
 * copy loop to a device. So the common instructions (data processing,
 * LDR/STR, LDRH/STRH, LDM/STM, branches) have inline paths, and a guest RAM
 * access is a host access at the same address when env->direct permits it.
 * Rare instructions use armemu.c and vcpu.c.
 */
#include "interp.h"
#include "privtrap.h"
#include "dev.h"
#include "s5l8702.h"
#include <inttypes.h>
#include <string.h>
#include <stdlib.h>

#define PAGE0_END   0x2000u         /* the host never maps guest page 0 */
#define UDF_MASK    0xfff000f0u
#define UDF_BASE    0xe7f000f0u

enum { SLOW_PRIV = 1, SLOW_MEM = 2, SLOW_WRITE = 4 };

static const uint8_t g_no_direct[1u << 16];

uint32_t interp_pc_ring[INTERP_PC_RING];
unsigned interp_pc_ring_i;
int interp_pc_ring_on;

/* bit f of g_cond[cond] is 1 if the condition passes for flags NZCV = f */
static uint16_t g_cond[16];

static void cond_init(void) {
    for (unsigned f = 0; f < 16; f++) {
        int n = (f >> 3) & 1, z = (f >> 2) & 1, c = (f >> 1) & 1, v = f & 1;
        int pass[16] = { z, !z, c, !c, n, !n, v, !v, c && !z, !c || z, n == v, n != v,
                         !z && n == v, z || n != v, 1, 1 };
        for (unsigned k = 0; k < 16; k++) g_cond[k] |= (uint16_t)(pass[k] << f);
    }
}

static inline int cond_pass(uint32_t insn, uint32_t cpsr) {
    return (g_cond[insn >> 28] >> (cpsr >> 28)) & 1;
}

/* The state of one interp_run() call. Its arm_bus goes to armemu.c and
 * vcpu.c, so that their accesses also use the direct path. */
struct ictx {
    struct arm_bus bus;
    const struct interp_env *env;
    const uint8_t *direct;
    struct arm_cpu *c;
    uint32_t pc;                    /* the instruction that executes */
    int slow;
    int trace;                      /* one of the optional watch modes is on */
};

/* 1 if the host can access [a, a + size) at the same address */
static inline int is_direct(const uint8_t *direct, uint32_t a, uint32_t size) {
    if (!direct[a >> 16] || (a < PAGE0_END && !mach_page0())) return 0;
    return (a & 0xffffu) <= 0x10000u - size || direct[(a + size - 1) >> 16];
}

static inline uint32_t ptr_read(const uint8_t *p, int size) {
    if (size == 1) return *p;
    if (size == 2) { uint16_t h; memcpy(&h, p, 2); return h; }
    uint32_t w;
    memcpy(&w, p, 4);
    return w;
}

static inline void ptr_write(uint8_t *p, int size, uint32_t v) {
    if (size == 1) *p = (uint8_t)v;
    else if (size == 2) { uint16_t h = (uint16_t)v; memcpy(p, &h, 2); }
    else memcpy(p, &v, 4);
}

/* One host pointer per 64 KiB guest page. This replaces the linear scan of
 * the backing-store windows on every fetch, load and store. Direct pages
 * point at the guest address itself; backing-store pages point into the
 * movable host allocation. A hole or a partial page stays zero and takes
 * the bus slow path, exactly as the old per-access bounds test did. */
static uintptr_t g_ram_lut[1u << 16];
static const uint8_t *g_lut_direct;
static const struct interp_ram *g_lut_ram;
static int g_lut_nram;
static uint32_t g_lut_gen;
static int g_lut_ready;

static void ram_lut_rebuild(const struct interp_env *env) {
    memset(g_ram_lut, 0, sizeof g_ram_lut);
    if (env->direct) {
        for (uint32_t p = 0; p < (1u << 16); p++)
            if (env->direct[p] && (p != 0 || mach_page0()))
                g_ram_lut[p] = (uintptr_t)p << 16;
    }
    if (env->ram) {
        for (int i = 0; i < env->n_ram; i++) {
            const struct interp_ram *r = &env->ram[i];
            uint64_t start = r->addr, end = start + r->size;
            for (uint64_t a = (start + 0xffffull) & ~0xffffull;
                 a + 0x10000ull <= end; a += 0x10000ull) {
                uint32_t p = (uint32_t)(a >> 16);
                if (!g_ram_lut[p])
                    g_ram_lut[p] = (uintptr_t)(r->host + (a - start));
            }
        }
    }
    g_lut_direct = env->direct;
    g_lut_ram = env->ram;
    g_lut_nram = env->n_ram;
    g_lut_gen = s5l8702_enabled() ? s5l8702_ram_gen() : 0u;
    g_lut_ready = 1;
}

static inline void ram_lut_ensure(const struct interp_env *env) {
    uint32_t gen = s5l8702_enabled() ? s5l8702_ram_gen() : 0u;
    if (__builtin_expect(g_lut_ready && env->direct == g_lut_direct &&
                         env->ram == g_lut_ram && env->n_ram == g_lut_nram &&
                         gen == g_lut_gen, 1))
        return;
    ram_lut_rebuild(env);
}

static inline uint8_t *lut_ptr(uint32_t a, uint32_t size) {
    uintptr_t base = g_ram_lut[a >> 16];
    uint32_t off = a & 0xffffu;
    if (__builtin_expect(!base || off + size > 0x10000u, 0)) return NULL;
    return (uint8_t *)base + off;
}

/* A contiguous guest range (LDM/STM) starts only when every page it touches
 * has a consecutive host page in the LUT. */
static inline uint8_t *fast_ram_range(uint32_t a, uint32_t len) {
    if (!len) return NULL;
    uint32_t off = a & 0xffffu;
    if (off + len <= 0x10000u) return lut_ptr(a, len);
    uint64_t end = (uint64_t)a + len;
    if (end > 0x100000000ull) return NULL;
    uint32_t first = a >> 16, last = (uint32_t)((end - 1u) >> 16);
    uintptr_t base = g_ram_lut[first];
    if (!base) return NULL;
    uintptr_t p = base;
    for (uint32_t pg = first; pg <= last; pg++, p += 0x10000u)
        if (g_ram_lut[pg] != p) return NULL;
    return (uint8_t *)base + off;
}

/* The host pointer for an access, or NULL when it is a device or page 0. */
static inline uint8_t *fast_ram(struct ictx *x, uint32_t a, int size) {
    (void)x;
    return lut_ptr(a, (uint32_t)size);
}

/* A device, page 0 or another address that the host does not map. The
 * bus of the runner reads c->r[15] as the pc of the access. */
static int slow_read(struct ictx *x, uint32_t a, int size, uint32_t *val) {
    uint32_t save = x->c->r[15];
    x->slow |= SLOW_MEM;
    x->c->r[15] = x->pc;
    int rc = x->env->bus->read(x->env->bus->ctx, a, size, val);
    x->c->r[15] = save;
    return rc;
}

static int slow_write(struct ictx *x, uint32_t a, int size, uint32_t val) {
    uint32_t save = x->c->r[15];
    x->slow |= SLOW_MEM | SLOW_WRITE;
    x->c->r[15] = x->pc;
    int rc = x->env->bus->write(x->env->bus->ctx, a, size, val);
    x->c->r[15] = save;
    return rc;
}

/*
 * ITDB_TRACE=1: name the guest's own iTunesDB tag loads.
 *
 * The Classic firmware reads the database into a heap buffer and walks it
 * with ordinary 4-byte loads, so a load whose value is one of the record tags
 * is the parser itself, not the disk read (that one is DMA). Print the first
 * hits with the address and the raw word, then the 16 instructions that led
 * there and the 24 that follow with r0-r3, lr and CPSR: the compare, the
 * constant and the branch outcome are then read off the guest, not guessed
 * from the file. Empty by default and bounded, like the store watch.
 */
static int itdb_on = -1;
static int itdb_lines, itdb_dumps;
static uint32_t itdb_last_lr;
static uint32_t itdb_base, itdb_have_base;
static struct { uint32_t pc, insn; } itdb_ring[16];
static int itdb_ring_n, itdb_ring_i, itdb_dump;

static uint32_t itdb_tag(uint32_t v)
{
    switch (v) {
    case 0x6462686du: case 0x6d686264u: return 1; /* mhbd */
    case 0x6473686du: case 0x6d687364u: return 2; /* mhsd */
    case 0x746c686du: case 0x6d686c74u: return 3; /* mhlt */
    case 0x7469686du: case 0x6d686974u: return 4; /* mhit */
    case 0x616c686du: case 0x6d686c61u: return 5; /* mhla */
    case 0x706c686du: case 0x6d686c70u: return 6; /* mhlp */
    case 0x646f686du: case 0x6d686f64u: return 7; /* mhod */
    case 0x7079686du: case 0x6d687970u: return 8; /* mhyp */
    case 0x7069686du: case 0x6d686970u: return 9; /* mhip */
    default: return 0;
    }
}

static const char *itdb_name(uint32_t t)
{
    static const char *const n[] = { "?", "mhbd", "mhsd", "mhlt", "mhit",
                                     "mhla", "mhlp", "mhod", "mhyp", "mhip" };
    return n[t];
}

static struct { uint32_t pc; uint8_t tag; } itdb_seen[256];
static int itdb_seen_n;

static void itdb_load_trace(uint32_t pc, uint32_t a, uint32_t val)
{
    if (!itdb_on) return;
    uint32_t tag = itdb_tag(val);
    if (!tag) return;
    /* One line per (tag, pc): the parser walks 108 records and 57 mhod loads
     * are one loop, not 57 findings. mhbd/mhlt/mhit are the three tags that
     * decide whether a list is even looked at, so they print past the cap. */
    int seen = 0;

    for (int i = 0; i < itdb_seen_n; i++)
        if (itdb_seen[i].pc == pc && itdb_seen[i].tag == tag) seen = 1;
    if (seen) return;
    if (itdb_seen_n < 256) { itdb_seen[itdb_seen_n].pc = pc; itdb_seen[itdb_seen_n].tag = (uint8_t)tag; itdb_seen_n++; }
    if (itdb_lines >= 400 && tag != 1 && tag != 3 && tag != 4) return;
    if (tag == 1 && !itdb_have_base) { itdb_base = a; itdb_have_base = 1; }
    itdb_lines++;
    fprintf(stderr, "itdb: tag=%s pc=%08x addr=%08x off=%08x val=%08x lr=%08x\n",
            itdb_name(tag), pc, a, a - itdb_base, val, itdb_last_lr);
    if (itdb_dumps < 6) {
        itdb_dumps++;
        fprintf(stderr, "itdb: context (%d before, %d after)\n", itdb_ring_n, 24);
        for (int i = 0; i < itdb_ring_n; i++) {
            int k = (itdb_ring_i - itdb_ring_n + i + 16) % 16;
            fprintf(stderr, "itdb: pre pc=%08x insn=%08x\n", itdb_ring[k].pc, itdb_ring[k].insn);
        }
        itdb_dump = 24;
    }
}

static inline __attribute__((always_inline)) void itdb_load(uint32_t pc, uint32_t a, uint32_t val)
{
    if (__builtin_expect(itdb_on <= 0, 1)) {
        if (itdb_on == 0) return;
        itdb_on = getenv("ITDB_TRACE") != NULL;
        if (!itdb_on) return;
    }
    itdb_load_trace(pc, a, val);
}

/*
 * ITDB_WATCH=lo:hi: prove whether the guest's own parser touches the bytes
 * the disk read put in [lo,hi), and find where a copy of them lands.
 *
 * The parser of the last run took no 4-byte tag load at all: the guest hashed
 * 4 KiB at a time out of the staging buffer and then moved on, so either it
 * parses that buffer in place, compares tags a byte at a time, or copies the
 * database somewhere first. Loads in the range print once per pc, stores once
 * per destination page, and a store whose value is the last word loaded from
 * the range prints its destination: the copy is the one instruction whose
 * target is the buffer the parse actually reads. Bounded and empty by default.
 */
static struct {
    uint32_t lo, hi, last;
    int on, loads, stores, copies, last_ok;
    uint32_t lpc[24]; int n_lpc;
    uint32_t spage[12]; int n_sp;
} iw;

static int iw_init;

static void itdb_watch_load_env(void)
{
    const char *e = getenv("ITDB_WATCH");
    char *q = NULL;

    iw_init = 1;
    if (!e || *e == 0) return;
    iw.lo = (uint32_t)strtoul(e, &q, 0);
    if (!q || *q != ':') return;
    iw.hi = (uint32_t)strtoul(q + 1, NULL, 0);
    if (iw.hi <= iw.lo) return;
    iw.on = 1;
    fprintf(stderr, "itdb: watch %08x..%08x\n", iw.lo, iw.hi);
}

static int itdb_watch_trace(uint32_t pc, uint32_t a, int size, uint32_t val, int store);

static inline __attribute__((always_inline)) int itdb_watch(uint32_t pc, uint32_t a, int size, uint32_t val, int store)
{
    if (__builtin_expect(iw_init && !iw.on, 1)) return 0;
    if (!iw_init) itdb_watch_load_env();
    if (!iw.on) return 0;
    return itdb_watch_trace(pc, a, size, val, store);
}

static int itdb_watch_trace(uint32_t pc, uint32_t a, int size, uint32_t val, int store)
{
    if (a < iw.lo || a >= iw.hi) {
        if (store && iw.last_ok && val == iw.last && iw.copies < 8) {
            uint32_t page = a >> 12;
            int seen = 0;

            for (int i = 0; i < iw.n_sp; i++) if (iw.spage[i] == page) seen = 1;
            if (!seen && iw.n_sp < 12) {
                iw.spage[iw.n_sp++] = page;
                iw.copies++;
                fprintf(stderr, "itdb: copy dst=%08x pc=%08x val=%08x\n", a, pc, val);
            }
        }
        return 0;
    }
    iw.last_ok = 0;
    if (!store) {
        int seen = 0;

        for (int i = 0; i < iw.n_lpc; i++) if (iw.lpc[i] == pc) seen = 1;
        if (!seen && iw.n_lpc < 24 && iw.loads < 40) {
            iw.lpc[iw.n_lpc++] = pc;
            iw.loads++;
            fprintf(stderr, "itdb: load pc=%08x addr=%08x size=%d val=%08x\n",
                    pc, a, size, val);
        }
        if (size == 4) { iw.last = val; iw.last_ok = 1; }
    } else {
        uint32_t page = a >> 12;
        int seen = 0;

        for (int i = 0; i < iw.n_sp; i++) if (iw.spage[i] == page) seen = 1;
        if (!seen && iw.n_sp < 12 && iw.stores < 12) {
            iw.spage[iw.n_sp++] = page;
            iw.stores++;
            fprintf(stderr, "itdb: store pc=%08x addr=%08x size=%d val=%08x\n",
                    pc, a, size, val);
        }
    }
    return 0;
}

static inline __attribute__((always_inline)) int mem_read(struct ictx *x, uint32_t a, int size, uint32_t *val) {
    int rc;
    uint8_t *p = fast_ram(x, a, size);
    if (__builtin_expect(p != NULL, 1)) { *val = ptr_read(p, size); rc = 0; }
    else rc = slow_read(x, a, size, val);
    if (__builtin_expect(!rc && x->pc && x->trace, 0)) {
        if (size == 4) itdb_load(x->pc, a, *val);
        else if (itdb_on) {
            uint8_t *q = fast_ram(x, a, 4);
            if (q) itdb_load(x->pc, a, ptr_read(q, 4));
        }
        itdb_watch(x->pc, a, size, *val, 0);
    }
    return rc;
}

/*
 * VPOD_STORE_WATCH=addr[,addr...]: print the pc, size and value of any store
 * whose bytes cover a watched address. The equivalent watch lives in the
 * standalone model, which is not compiled into this runner, so the production
 * build needs its own to answer "who writes this byte". Empty by default, and
 * a sampled write costs one comparison per watched address.
 */
static struct { uint32_t a[8]; int n; } sw_watch;

static void sw_watch_load(void) {
    const char *s = getenv("VPOD_STORE_WATCH");
    if (!s) return;
    while (*s && sw_watch.n < 8) {
        while (*s == ',' || *s == ' ') s++;
        if (!*s) break;
        sw_watch.a[sw_watch.n++] = (uint32_t)strtoul(s, (char **)&s, 0);
    }
}

static inline void sw_watch_check(uint32_t pc, uint32_t a, int size, uint32_t val) {
    if (sw_watch.n == 0) return;
    for (int i = 0; i < sw_watch.n; i++)
        if (sw_watch.a[i] >= a && sw_watch.a[i] < a + (uint32_t)size)
            fprintf(stderr, "store pc %08x addr %08x size %d val %08x\n",
                    pc, a, size, val);
}

static inline __attribute__((always_inline)) int mem_write(struct ictx *x, uint32_t a, int size, uint32_t val) {
    if (__builtin_expect(x->trace, 0)) {
        if (sw_watch.n) sw_watch_check(x->pc, a, size, val);
        if (iw.on) itdb_watch(x->pc, a, size, val, 1);
    }
    uint8_t *p = fast_ram(x, a, size);
    if (__builtin_expect(p != NULL, 1)) { ptr_write(p, size, val); return 0; }
    return slow_write(x, a, size, val);
}

static int ibus_read(void *ctx, uint32_t a, int size, uint32_t *val) { return mem_read(ctx, a, size, val); }
static int ibus_write(void *ctx, uint32_t a, int size, uint32_t val) { return mem_write(ctx, a, size, val); }

static inline uint32_t ror32(uint32_t v, unsigned n) {
    n &= 31;
    return n ? (v >> n) | (v << (32 - n)) : v;
}

/* register rn, where r15 reads as the instruction address + 8 */
#define RD_REG(c, n, pc) ((n) == 15 ? (pc) + 8 : (c)->r[n])

/* operand 2 of a data-processing instruction, with the shifter carry-out */
static inline uint32_t shifter(const struct arm_cpu *c, uint32_t insn, uint32_t pc, uint32_t *carry) {
    uint32_t cin = (c->cpsr >> 29) & 1;
    if (insn & 0x02000000u) {                               /* rotated immediate */
        unsigned rot = ((insn >> 8) & 0xf) * 2;
        uint32_t v = ror32(insn & 0xff, rot);
        *carry = rot ? v >> 31 : cin;
        return v;
    }
    unsigned m = insn & 0xf, type = (insn >> 5) & 3, amount;
    uint32_t rm = RD_REG(c, m, pc);
    if (!(insn & 0x10)) {                                   /* shift by immediate */
        amount = (insn >> 7) & 0x1f;
        switch (type) {
        case 0:
            if (!amount) { *carry = cin; return rm; }
            *carry = (rm >> (32 - amount)) & 1;
            return rm << amount;
        case 1:                                             /* lsr #0 means #32 */
            if (!amount) { *carry = rm >> 31; return 0; }
            *carry = (rm >> (amount - 1)) & 1;
            return rm >> amount;
        case 2:                                             /* asr #0 means #32 */
            if (!amount) { *carry = rm >> 31; return (uint32_t)((int32_t)rm >> 31); }
            *carry = (rm >> (amount - 1)) & 1;
            return (uint32_t)((int32_t)rm >> amount);
        default:
            if (!amount) { *carry = rm & 1; return (rm >> 1) | (cin << 31); }   /* rrx */
            *carry = (rm >> (amount - 1)) & 1;
            return ror32(rm, amount);
        }
    }
    if (m == 15) rm += 4;                                   /* shift by register: pc reads +12 */
    amount = c->r[(insn >> 8) & 0xf] & 0xff;
    if (amount == 0) { *carry = cin; return rm; }
    switch (type) {
    case 0:
        if (amount < 32) { *carry = (rm >> (32 - amount)) & 1; return rm << amount; }
        *carry = amount == 32 ? rm & 1 : 0;
        return 0;
    case 1:
        if (amount < 32) { *carry = (rm >> (amount - 1)) & 1; return rm >> amount; }
        *carry = amount == 32 ? rm >> 31 : 0;
        return 0;
    case 2:
        if (amount < 32) { *carry = (rm >> (amount - 1)) & 1; return (uint32_t)((int32_t)rm >> amount); }
        *carry = rm >> 31;
        return (uint32_t)((int32_t)rm >> 31);
    default:
        amount &= 31;
        if (amount == 0) { *carry = rm >> 31; return rm; }
        *carry = (rm >> (amount - 1)) & 1;
        return ror32(rm, amount);
    }
}

/* register offset of LDR/STR: shifted by an immediate, no carry-out */
static inline uint32_t shift_imm(const struct arm_cpu *c, uint32_t insn, uint32_t pc) {
    uint32_t rm = RD_REG(c, insn & 0xf, pc);
    unsigned amount = (insn >> 7) & 0x1f;
    switch ((insn >> 5) & 3) {
    case 0: return rm << amount;
    case 1: return amount ? rm >> amount : 0;
    case 2: return (uint32_t)((int32_t)rm >> (amount ? amount : 31));
    default: return amount ? ror32(rm, amount) : (rm >> 1) | (((c->cpsr >> 29) & 1) << 31);
    }
}

/* a value loaded into pc: bit 0 selects Thumb state (ARMv5T) */
static inline void load_pc(struct arm_cpu *c, uint32_t val) {
    if (val & 1) { c->cpsr |= ARM_CPSR_T; c->r[15] = val & ~1u; }
    else { c->cpsr &= ~ARM_CPSR_T; c->r[15] = val & ~3u; }
}

static inline void set_nz(struct arm_cpu *c, uint32_t res) {
    c->cpsr = (c->cpsr & 0x3fffffffu) | (res & ARM_CPSR_N) | (res ? 0 : ARM_CPSR_Z);
}

static inline void set_nzcv(struct arm_cpu *c, uint32_t res, uint32_t carry, uint32_t overflow) {
    c->cpsr = (c->cpsr & 0x0fffffffu) | (res & ARM_CPSR_N) | (res ? 0 : ARM_CPSR_Z) |
              (carry << 29) | (overflow << 28);
}

/* a + b + cin, with the flags if s */
static inline uint32_t adc_flags(struct arm_cpu *c, uint32_t a, uint32_t b, uint32_t cin, int s) {
    uint64_t wide = (uint64_t)a + b + cin;
    uint32_t res = (uint32_t)wide;
    if (s) set_nzcv(c, res, (uint32_t)(wide >> 32), ((~(a ^ b) & (a ^ res)) >> 31) & 1);
    return res;
}

static int priv(struct ictx *x, struct vcpu *v, uint32_t insn) {
    x->slow |= SLOW_PRIV;
    return vcpu_emu_priv(v, x->c, insn, &x->bus) == ARM_EMU_OK ? INTERP_OK : INTERP_ERROR;
}

static int via_armemu(struct ictx *x, uint32_t insn) {
    int rc = arm_emu_loadstore(x->c, insn, &x->bus);
    return rc == ARM_EMU_OK ? INTERP_OK : rc == ARM_EMU_UNDEF ? INTERP_STOP : INTERP_ERROR;
}

static int exec_dp(struct ictx *x, struct vcpu *v, uint32_t insn) {
    struct arm_cpu *c = x->c;
    uint32_t pc = x->pc;
    unsigned op = (insn >> 21) & 0xf, rd = (insn >> 12) & 0xf, rn = (insn >> 16) & 0xf;
    int s = (insn >> 20) & 1;
    uint32_t carry, res;
    if (s && rd == 15) return priv(x, v, insn);             /* exception return */
    uint32_t a = RD_REG(c, rn, pc);
    if (rn == 15 && (insn & 0x02000010u) == 0x10) a += 4;   /* shift by register: pc reads +12 */
    uint32_t b = shifter(c, insn, pc, &carry);
    switch (op) {
    case 0x0: case 0x8: res = a & b; break;                 /* AND, TST */
    case 0x1: case 0x9: res = a ^ b; break;                 /* EOR, TEQ */
    case 0x2: case 0xa: res = adc_flags(c, a, ~b, 1, s); goto arith;    /* SUB, CMP */
    case 0x3: res = adc_flags(c, b, ~a, 1, s); goto arith;             /* RSB */
    case 0x4: case 0xb: res = adc_flags(c, a, b, 0, s); goto arith;     /* ADD, CMN */
    case 0x5: res = adc_flags(c, a, b, (c->cpsr >> 29) & 1, s); goto arith;   /* ADC */
    case 0x6: res = adc_flags(c, a, ~b, (c->cpsr >> 29) & 1, s); goto arith;  /* SBC */
    case 0x7: res = adc_flags(c, b, ~a, (c->cpsr >> 29) & 1, s); goto arith;  /* RSC */
    case 0xc: res = a | b; break;
    case 0xd: res = b; break;
    case 0xe: res = a & ~b; break;
    default:  res = ~b; break;
    }
    if (s) c->cpsr = (c->cpsr & 0x1fffffffu) | (res & ARM_CPSR_N) | (res ? 0 : ARM_CPSR_Z) | (carry << 29);
arith:
    if (op >= 0x8 && op <= 0xb) { c->r[15] = pc + 4; return INTERP_OK; }   /* tests write no register */
    if (rd == 15) { c->r[15] = res & ~3u; return INTERP_OK; }             /* ARMv5: no interworking here */
    c->r[rd] = res;
    c->r[15] = pc + 4;
    return INTERP_OK;
}

static int exec_multiply(struct arm_cpu *c, uint32_t insn, uint32_t pc) {
    unsigned rd = (insn >> 16) & 0xf, rn = (insn >> 12) & 0xf, rs = (insn >> 8) & 0xf, rm = insn & 0xf;
    int s = (insn >> 20) & 1;
    if ((insn & 0x0f800000u) == 0x00000000u) {              /* MUL, MLA */
        uint32_t res = c->r[rm] * c->r[rs] + ((insn & 0x00200000u) ? c->r[rn] : 0);
        c->r[rd] = res;
        if (s) set_nz(c, res);
    } else {                                                /* UMULL, UMLAL, SMULL, SMLAL */
        uint64_t res;
        if (insn & 0x00400000u) res = (uint64_t)((int64_t)(int32_t)c->r[rm] * (int32_t)c->r[rs]);
        else res = (uint64_t)c->r[rm] * c->r[rs];
        if (insn & 0x00200000u) res += ((uint64_t)c->r[rd] << 32) | c->r[rn];
        c->r[rn] = (uint32_t)res;                           /* RdLo */
        c->r[rd] = (uint32_t)(res >> 32);                   /* RdHi */
        if (s) c->cpsr = (c->cpsr & ~(ARM_CPSR_N | ARM_CPSR_Z)) | ((uint32_t)(res >> 32) & ARM_CPSR_N) |
                         (res ? 0 : ARM_CPSR_Z);
    }
    c->r[15] = pc + 4;
    return INTERP_OK;
}

/* LDRH/STRH/LDRSB/LDRSH. LDRD, STRD and SWP go to armemu.c. */
static int exec_extra(struct ictx *x, uint32_t insn) {
    struct arm_cpu *c = x->c;
    uint32_t pc = x->pc;
    unsigned rn = (insn >> 16) & 0xf, rd = (insn >> 12) & 0xf, sh = (insn >> 5) & 3;
    int load = (insn >> 20) & 1;
    if (sh == 0 || (!load && sh != 1)) return via_armemu(x, insn);
    uint32_t off = (insn & 0x00400000u) ? (((insn >> 8) & 0xf) << 4) | (insn & 0xf) : RD_REG(c, insn & 0xf, pc);
    uint32_t base = RD_REG(c, rn, pc);
    uint32_t idx = (insn & 0x00800000u) ? base + off : base - off;
    uint32_t addr = (insn & 0x01000000u) ? idx : base;
    int wback = !(insn & 0x01000000u) || (insn & 0x00200000u);
    uint32_t val;
    if (load) {
        int size = sh == 2 ? 1 : 2;
        if (mem_read(x, addr, size, &val)) return INTERP_ERROR;
        if (sh == 2) val = (uint32_t)(int32_t)(int8_t)val;
        else if (sh == 3) val = (uint32_t)(int32_t)(int16_t)val;
        if (wback && rn != 15) c->r[rn] = idx;
        c->r[15] = pc + 4;
        if (rd != 15) c->r[rd] = val;
        return INTERP_OK;
    }
    if (mem_write(x, addr, 2, RD_REG(c, rd, pc) & 0xffff)) return INTERP_ERROR;
    if (wback && rn != 15) c->r[rn] = idx;
    c->r[15] = pc + 4;
    return INTERP_OK;
}

/* LDR/STR/LDRB/STRB */
static int exec_single(struct ictx *x, uint32_t insn) {
    struct arm_cpu *c = x->c;
    uint32_t pc = x->pc;
    unsigned rn = (insn >> 16) & 0xf, rd = (insn >> 12) & 0xf;
    /* interp.h promises that while a bus access runs, r15 is the address of
     * the instruction making it. Set it before the access: a machine that
     * reports which pc reached a register otherwise names the instruction
     * before it, which is why the device map used to cite a mov. */
    c->r[15] = pc;
    int byte = (insn >> 22) & 1, size = byte ? 1 : 4;
    uint32_t off = (insn & 0x02000000u) ? shift_imm(c, insn, pc) : insn & 0xfff;
    uint32_t base = RD_REG(c, rn, pc);
    uint32_t idx = (insn & 0x00800000u) ? base + off : base - off;
    uint32_t addr = (insn & 0x01000000u) ? idx : base;
    int wback = !(insn & 0x01000000u) || (insn & 0x00200000u);
    uint32_t val;
    if (insn & 0x00100000u) {
        if (mem_read(x, addr, size, &val)) return INTERP_ERROR;
        if (wback && rn != 15) c->r[rn] = idx;
        c->r[15] = pc + 4;
        if (rd == 15) load_pc(c, val);
        else c->r[rd] = val;                                /* wins over a write-back of the same register */
        return INTERP_OK;
    }
    val = rd == 15 ? pc + 12 : c->r[rd];
    if (mem_write(x, addr, size, byte ? val & 0xff : val)) return INTERP_ERROR;
    if (wback && rn != 15) c->r[rn] = idx;
    c->r[15] = pc + 4;
    return INTERP_OK;
}

/* LDM/STM without ^, when the whole range is direct. Else armemu.c. */
static int exec_multi(struct ictx *x, uint32_t insn) {
    struct arm_cpu *c = x->c;
    uint32_t pc = x->pc;
    unsigned rn = (insn >> 16) & 0xf, list = insn & 0xffff;
    if (rn == 15 || !list) return via_armemu(x, insn);
    uint32_t n = list - ((list >> 1) & 0x5555u);        /* bit count, without a library call */
    n = (n & 0x3333u) + ((n >> 2) & 0x3333u);
    n = (n + (n >> 4)) & 0x0f0fu;
    n = (n + (n >> 8)) & 0x1fu;
    uint32_t base = c->r[rn], start, final;
    int pre = (insn >> 24) & 1;
    if (insn & 0x00800000u) { start = base + (pre ? 4 : 0); final = base + 4 * n; }
    else { start = base - 4 * n + (pre ? 0 : 4); final = base - 4 * n; }
    uint8_t *p = fast_ram_range(start, 4u * n);
    if (!p) return via_armemu(x, insn);
    int wback = (insn >> 21) & 1;
    if (insn & 0x00100000u) {
        uint32_t newpc = 0;
        unsigned k = 0;
        if (wback) c->r[rn] = final;                        /* a loaded base wins over write-back */
        for (unsigned i = 0; i < 15; i++)
            if ((list >> i) & 1) c->r[i] = ptr_read(p + 4 * k++, 4);
        if (list & 0x8000) newpc = ptr_read(p + 4 * k, 4);
        c->r[15] = pc + 4;
        if (__builtin_expect(itdb_on || iw.on, 0)) {
            for (unsigned i = 0, j = 0; i < 15; i++) {
                if (!((list >> i) & 1)) continue;
                uint32_t a = start + 4 * j++, w = ptr_read(p + 4 * (j - 1), 4);
                itdb_load(pc, a, w);
                itdb_watch(pc, a, 4, w, 0);
            }
        }
        if (list & 0x8000) load_pc(c, newpc);
        return INTERP_OK;
    }
    unsigned k = 0;
    for (unsigned i = 0; i < 15; i++)
        if ((list >> i) & 1) ptr_write(p + 4 * k++, 4, c->r[i]);
    if (list & 0x8000) ptr_write(p + 4 * k, 4, pc + 12);
    if (wback) c->r[rn] = final;
    c->r[15] = pc + 4;
    return INTERP_OK;
}

static void branch_exchange(struct arm_cpu *c, uint32_t target) {
    if (target & 1) { c->cpsr |= ARM_CPSR_T; c->r[15] = target & ~1u; }
    else { c->cpsr &= ~ARM_CPSR_T; c->r[15] = target & ~3u; }
}

/* a + b as the DSP accumulates do it: the sum wraps, and Q records the overflow */
static uint32_t add_sticky(struct arm_cpu *c, uint32_t a, uint32_t b) {
    uint32_t sum = a + b;
    if ((~(a ^ b) & (a ^ sum)) >> 31) c->cpsr |= ARM_CPSR_Q;
    return sum;
}

/* BX, BLX, CLZ, MRS/MSR, DSP extensions */
static int exec_misc(struct ictx *x, struct vcpu *v, uint32_t insn) {
    struct arm_cpu *c = x->c;
    uint32_t pc = x->pc;
    if ((insn & 0x0ffffff0u) == 0x012fff10u) { branch_exchange(c, c->r[insn & 0xf]); return INTERP_OK; }
    if ((insn & 0x0ffffff0u) == 0x012fff30u) {              /* BLX register */
        uint32_t t = c->r[insn & 0xf];
        c->r[14] = pc + 4;
        branch_exchange(c, t);
        return INTERP_OK;
    }
    /* SMULBB / SMULBT / SMULTB / SMULTT: the ARMv5TE signed halfword
     * multiply. Bits 6 and 5 pick the half of the first and second operand.
     * The modelled core is an ARM926EJ-S, so the DSP multiply exists on it and
     * the firmware's integer paths use it (first hit at 0x08056060); leaving
     * it unimplemented stops a run that is otherwise healthy. Rd = pc is
     * unpredictable in the architecture, so it stays a stop. */
    if ((insn & 0x0ff00090u) == 0x01600080u) {
        unsigned rd = (insn >> 16) & 0xf, rs = (insn >> 8) & 0xf, rm = insn & 0xf;
        uint32_t a = c->r[rm], b = c->r[rs];
        int32_t x = (insn & 0x20) ? (int32_t)(int16_t)(a >> 16) : (int32_t)(int16_t)a;
        int32_t y = (insn & 0x40) ? (int32_t)(int16_t)(b >> 16) : (int32_t)(int16_t)b;

        if (rd == 15) return INTERP_STOP;
        c->r[rd] = (uint32_t)(x * y);
        c->r[15] = pc + 4;
        return INTERP_OK;
    }
    /* SMLAxy / SMLALxy / SMLAWy / SMULWy: the rest of the ARMv5TE signed DSP
     * multiply family. The core is an ARM926EJ-S, whose "E" is exactly this
     * set, and the firmware's fixed-point and byte-swap helpers are built out
     * of it: a run that stops on SMLAW<T> is a healthy boot stopped by one
     * missing instruction, not by the device. Bits 6 and 5 pick the halfword
     * of the second and first operand; the "W" forms multiply the full 32-bit
     * first operand by one halfword and keep bits 47:16 of the product, and
     * there bit 5 tells SMULW (1, no third operand) from SMLAW (0). An
     * accumulate that overflows wraps and sets the sticky Q flag. */
    if ((insn & 0x0ff00090u) == 0x01000080u) {              /* SMLAxy */
        unsigned rd = (insn >> 16) & 0xf, rn = (insn >> 12) & 0xf;
        unsigned rs = (insn >> 8) & 0xf, rm = insn & 0xf;
        int32_t a = (int32_t)c->r[rm], b = (int32_t)c->r[rs];
        int32_t x = (insn & 0x20) ? (int32_t)(int16_t)(a >> 16) : (int32_t)(int16_t)a;
        int32_t y = (insn & 0x40) ? (int32_t)(int16_t)(b >> 16) : (int32_t)(int16_t)b;

        if (rd == 15) return INTERP_STOP;
        c->r[rd] = add_sticky(c, (uint32_t)(x * y), c->r[rn]);
        c->r[15] = pc + 4;
        return INTERP_OK;
    }
    if ((insn & 0x0ff00090u) == 0x01400080u) {              /* SMLALxy */
        unsigned hi = (insn >> 16) & 0xf, lo = (insn >> 12) & 0xf;
        unsigned rs = (insn >> 8) & 0xf, rm = insn & 0xf;
        int32_t a = (int32_t)c->r[rm], b = (int32_t)c->r[rs];
        int32_t x = (insn & 0x20) ? (int32_t)(int16_t)(a >> 16) : (int32_t)(int16_t)a;
        int32_t y = (insn & 0x40) ? (int32_t)(int16_t)(b >> 16) : (int32_t)(int16_t)b;
        uint64_t acc;

        if (hi == 15 || lo == 15) return INTERP_STOP;
        acc = ((uint64_t)c->r[hi] << 32) | c->r[lo];
        acc += (uint64_t)(int64_t)(x * y);
        c->r[lo] = (uint32_t)acc;
        c->r[hi] = (uint32_t)(acc >> 32);
        c->r[15] = pc + 4;
        return INTERP_OK;
    }
    if ((insn & 0x0ff00090u) == 0x01200080u) {              /* SMLAWy, SMULWy */
        unsigned rd = (insn >> 16) & 0xf, rn = (insn >> 12) & 0xf;
        unsigned rs = (insn >> 8) & 0xf, rm = insn & 0xf;
        int32_t b = (int32_t)c->r[rs];
        int32_t y = (insn & 0x40) ? (int32_t)(int16_t)(b >> 16) : (int32_t)(int16_t)b;
        int64_t p = (int64_t)(int32_t)c->r[rm] * (int64_t)y;

        if (rd == 15) return INTERP_STOP;
        c->r[rd] = (insn & 0x20) ? (uint32_t)(p >> 16)
                                 : add_sticky(c, (uint32_t)(p >> 16), c->r[rn]);
        c->r[15] = pc + 4;
        return INTERP_OK;
    }
    /* QADD / QSUB / QDADD / QDSUB: the ARMv5TE saturating add and subtract,
     * the last of the core's "E" set. Bits 22:21 pick the form (00 QADD,
     * 01 QSUB, 10 QDADD, 11 QDSUB): Rd = Rm op Rn, where the D forms first
     * double Rn with saturation. Any saturation sets the sticky Q flag (CPSR
     * bit 27), which only MSR clears. A click-wheel game's code uses it
     * (QADD r8, r12, r0 at 0x18049384); without it the run stops there.
     * A pc operand is unpredictable in the architecture, so it stays a stop. */
    if ((insn & 0x0f9000f0u) == 0x01000050u) {
        unsigned op = (insn >> 21) & 3u, rn = (insn >> 16) & 0xf;
        unsigned rd = (insn >> 12) & 0xf, rm = insn & 0xf;
        int64_t a, b, r;
        int sat = 0;

        if (rd == 15 || rn == 15 || rm == 15) return INTERP_STOP;
        a = (int32_t)c->r[rm];
        b = (int32_t)c->r[rn];
        if (op & 2u) {
            b *= 2;
            if (b > INT32_MAX) { b = INT32_MAX; sat = 1; }
            else if (b < INT32_MIN) { b = INT32_MIN; sat = 1; }
        }
        r = (op & 1u) ? a - b : a + b;
        if (r > INT32_MAX) { r = INT32_MAX; sat = 1; }
        else if (r < INT32_MIN) { r = INT32_MIN; sat = 1; }
        c->r[rd] = (uint32_t)(int32_t)r;
        if (sat) c->cpsr |= ARM_CPSR_Q;
        c->r[15] = pc + 4;
        return INTERP_OK;
    }
    if ((insn & 0x0fff0ff0u) == 0x016f0f10u) {              /* CLZ */
        uint32_t m = c->r[insn & 0xf];
        c->r[(insn >> 12) & 0xf] = m ? (uint32_t)__builtin_clz(m) : 32;
        c->r[15] = pc + 4;
        return INTERP_OK;
    }
    if ((insn & 0x0fb000f0u) == 0x01000000u || (insn & 0x0fb000f0u) == 0x01200000u)
        return priv(x, v, insn);                            /* an MRS/MSR that the loader did not patch */
    return INTERP_STOP;
}

static int exec(struct ictx *x, struct vcpu *v, uint32_t insn) {
    struct arm_cpu *c = x->c;
    uint32_t pc = x->pc;
    uint32_t cond = insn >> 28;
    if (cond == 0xf) {
        if ((insn & 0xfe000000u) == 0xfa000000u) {          /* BLX immediate: to Thumb */
            int32_t off = (int32_t)(insn << 8) >> 6;
            c->r[14] = pc + 4;
            c->r[15] = pc + 8 + (uint32_t)off + ((insn >> 23) & 2);
            c->cpsr |= ARM_CPSR_T;
            return INTERP_OK;
        }
        return INTERP_STOP;                                 /* PLD and others: let the host do it */
    }
    if (cond != 0xe && !cond_pass(insn, c->cpsr)) {
        c->r[15] = pc + 4;
        return INTERP_OK;
    }

    switch ((insn >> 25) & 7) {
    case 0:
        if ((insn & 0x90) == 0x90) {
            if ((insn & 0x0f0000f0u) == 0x00000090u) return exec_multiply(c, insn, pc);
            return exec_extra(x, insn);
        }
        if ((insn & 0x01900000u) == 0x01000000u) return exec_misc(x, v, insn);
        return exec_dp(x, v, insn);
    case 1:
        if ((insn & 0x01900000u) == 0x01000000u) {
            if (insn & 0x00200000u) return priv(x, v, insn);    /* MSR immediate */
            return INTERP_STOP;                             /* undefined space */
        }
        return exec_dp(x, v, insn);
    case 2:
        return exec_single(x, insn);
    case 3:
        if (insn & 0x10) {
            uint32_t orig = (insn & UDF_MASK) == UDF_BASE ? priv_decode(insn) : 0;
            if (!orig) return INTERP_ERROR;                 /* undefined instruction */
            x->slow |= SLOW_PRIV;
            if (!cond_pass(orig, c->cpsr)) { c->r[15] = pc + 4; return INTERP_OK; }
            if (orig == PRIV_SEMIHOST) { x->env->semihost(x->env->ctx, c); return INTERP_OK; }
            return priv(x, v, orig);
        }
        return exec_single(x, insn);
    case 4:
        if (insn & 0x00400000u) return priv(x, v, insn);   /* LDM/STM with ^ */
        return exec_multi(x, insn);
    case 5: {                                               /* B, BL */
        int32_t off = (int32_t)(insn << 8) >> 6;
        if (insn & 0x01000000u) c->r[14] = pc + 4;
        c->r[15] = pc + 8 + (uint32_t)off;
        return INTERP_OK;
    }
    case 6:
        return INTERP_STOP;                                 /* coprocessor load/store */
    default:
        /* MCR/MRC (bits 27-24 = 1110, bit 4 = 1): the machine's coprocessor
         * model runs it if it has one. A CP15 read is a real value the guest
         * branches on, so handing it back to the host is not an option off
         * the target. */
        if ((insn & 0x0f000010u) == 0x0e000010u) {
            if (x->env->coprocessor && x->env->coprocessor(x->env->ctx, c, insn)) {
                x->slow |= SLOW_PRIV;
                c->r[15] = pc + 4;
                return INTERP_OK;
            }
            return INTERP_STOP;
        }
        /* MCRR/MRRC (bits 27-24 = 1100, bit 4 = 1): two host registers. */
        if ((insn & 0x0fe00000u) == 0x0c400000u) {
            if (x->env->coprocessor && x->env->coprocessor(x->env->ctx, c, insn)) {
                x->slow |= SLOW_PRIV;
                c->r[15] = pc + 4;
                return INTERP_OK;
            }
            return INTERP_STOP;
        }
        if ((insn & 0x0f000000u) == 0x0f000000u) {          /* SWI */
            x->slow |= SLOW_PRIV;
            vcpu_take_swi(v, c);
            return INTERP_OK;
        }
        return INTERP_STOP;                                 /* coprocessor load/store */
    }
}

/* --- Thumb state --------------------------------------------------------
 * The core is an ARM926EJ-S, so it runs Thumb, and the firmware uses it: the
 * CFW payload's internal functions are Thumb and its ARM entry points reach
 * them with BLX, so a machine that stops on the T bit stops the run as soon as
 * the payload does real work. All 19 forms of the ARMv5T 16-bit table are
 * decoded below; a form this model has no answer for stops, it is never run as
 * something else.
 *
 * pc reads inside an instruction are address + 4, as in ARM state; the
 * pc-relative forms (LDR literal, ADR) word-align that base. */

/* next pc for a non-branching Thumb instruction */
#define T_NEXT (pc + 2)

/* a Thumb register operand, where r15 reads as the address of the
 * instruction + 4 */
#define T_R(n) ((n) == 15 ? pc + 4 : c->r[n])

/* LSL/LSR/ASR/ROR of val by amount, with the carry-out; a shift of 32 or more
 * is the whole register, and amount is already masked to 0..255 */
static inline uint32_t thumb_shift(unsigned type, uint32_t val, unsigned amount, uint32_t *carry) {
    if (type == 0) {
        if (!amount) return val;
        if (amount < 32) { *carry = (val >> (32 - amount)) & 1; return val << amount; }
        *carry = amount == 32 ? val & 1 : 0;
        return 0;
    }
    if (type == 1) {
        if (!amount) return val;
        if (amount < 32) { *carry = (val >> (amount - 1)) & 1; return val >> amount; }
        *carry = amount == 32 ? val >> 31 : 0;
        return 0;
    }
    if (type == 2) {
        if (!amount) return val;
        if (amount < 32) { *carry = (val >> (amount - 1)) & 1; return (uint32_t)((int32_t)val >> amount); }
        *carry = val >> 31;
        return (uint32_t)((int32_t)val >> 31);
    }
    if (!amount) return val;
    amount &= 31;
    if (!amount) { *carry = val >> 31; return val; }
    *carry = (val >> (amount - 1)) & 1;
    return ror32(val, amount);
}

/* N and Z from a result, C from carry, V untouched: the Thumb logical forms */
static inline void set_nzc(struct arm_cpu *c, uint32_t res, uint32_t carry) {
    c->cpsr = (c->cpsr & 0x1fffffffu) | (res & ARM_CPSR_N) | (res ? 0 : ARM_CPSR_Z) |
              (carry << 29);
}

/* One 16-bit Thumb instruction. c->r[15] is left at the next instruction (or
 * the branch target), and the flags are updated by the forms that set them. */
static int exec_thumb16(struct ictx *x, struct vcpu *v, uint16_t op) {
    struct arm_cpu *c = x->c;
    uint32_t pc = x->pc;
    unsigned rd = op & 7, rs = (op >> 3) & 7;
    /* forms 3, 6, 11 and 12 take their register from bits 10-8, not 2-0 */
    unsigned rd8 = (op >> 8) & 7;
    uint32_t val, carry;

    switch (op >> 13) {
    case 0: {                                              /* forms 1 and 2 */
        unsigned type = (op >> 11) & 3;

        if (type == 3) {                                   /* 2: ADD/SUB */
            unsigned imm_form = (op >> 10) & 1, sub = (op >> 9) & 1;
            uint32_t a = c->r[rs];
            uint32_t b = imm_form ? (uint32_t)((op >> 6) & 7) : c->r[(op >> 6) & 7];

            c->r[rd] = sub ? adc_flags(c, a, ~b, 1, 1) : adc_flags(c, a, b, 0, 1);
            c->r[15] = T_NEXT;
            return INTERP_OK;
        }
        {
            unsigned imm5 = (op >> 6) & 0x1f;
            carry = (c->cpsr >> 29) & 1;                   /* 1: shifts */
            if (type != 0 && imm5 == 0) imm5 = 32;         /* LSR/ASR #0 encodes #32 */
            val = thumb_shift(type, c->r[rs], imm5, &carry);
        }
        c->r[rd] = val;
        set_nzc(c, val, carry);
        c->r[15] = T_NEXT;
        return INTERP_OK;
    }
    case 1: {                                              /* 3: MOV/CMP/ADD/SUB #imm */
        unsigned kind = (op >> 11) & 3;
        uint32_t imm = op & 0xff, a = c->r[rd8];

        if (kind == 0) {
            c->r[rd8] = imm;
            set_nzc(c, imm, (c->cpsr >> 29) & 1);          /* MOV leaves C alone */
        } else if (kind == 1) {
            adc_flags(c, a, ~imm, 1, 1);
        } else if (kind == 2) {
            c->r[rd8] = adc_flags(c, a, imm, 0, 1);
        } else {
            c->r[rd8] = adc_flags(c, a, ~imm, 1, 1);
        }
        c->r[15] = T_NEXT;
        return INTERP_OK;
    }
    case 2:
        if ((op & 0xfc00) == 0x4000) {                     /* 4: ALU, all set NZ */
            unsigned alu = (op >> 6) & 0xf;
            uint32_t a = c->r[rd], b = c->r[rs];

            carry = (c->cpsr >> 29) & 1;
            switch (alu) {
            case 0x0: val = a & b; set_nzc(c, val, carry); break;
            case 0x1: val = a ^ b; set_nzc(c, val, carry); break;
            case 0x2: case 0x3: case 0x4: case 0x7:        /* LSL, LSR, ASR, ROR */
                val = thumb_shift(alu == 0x2 ? 0 : alu == 0x3 ? 1 : alu == 0x4 ? 2 : 3,
                                  a, b & 0xff, &carry);
                set_nzc(c, val, carry);
                break;
            case 0x5: val = adc_flags(c, a, b, carry, 1); break;    /* ADC */
            case 0x6: val = adc_flags(c, a, ~b, carry, 1); break;   /* SBC */
            case 0x8: val = a & b; set_nzc(c, val, carry); break;                 /* TST */
            case 0x9: val = adc_flags(c, 0, ~b, 1, 1); break;      /* NEG */
            case 0xa: val = 0; adc_flags(c, a, ~b, 1, 1); break;   /* CMP */
            case 0xb: val = 0; adc_flags(c, a, b, 0, 1); break;    /* CMN */
            case 0xc: val = a | b; set_nzc(c, val, carry); break;
            case 0xd: val = a * b; set_nzc(c, val, carry); break;  /* MUL */
            case 0xe: val = a & ~b; set_nzc(c, val, carry); break;
            default:  val = ~b; set_nzc(c, val, carry); break;
            }
            if (alu != 0x8 && alu != 0xa && alu != 0xb) c->r[rd] = val;
            c->r[15] = T_NEXT;
            return INTERP_OK;
        }
        if ((op & 0xfc00) == 0x4400) {                     /* 5: hi registers, BX */
            unsigned kind = (op >> 8) & 3;
            unsigned rdh = (op & 7) | ((op >> 4) & 8);      /* H1 is bit 7 */
            unsigned rsh = rs | ((op >> 3) & 8);            /* H2 is bit 6 */

            if (kind == 3) {                                /* BX / BLX */
                unsigned rm = (op >> 3) & 0xf;
                uint32_t t = T_R(rm);

                if (rm == 15) t &= ~3u;                     /* BX pc branches to word-aligned ARM */
                if (op & 0x80) c->r[14] = (pc + 2) | 1;     /* BLX Rm */
                branch_exchange(c, t);
                return INTERP_OK;
            }
            if (kind == 1) {
                adc_flags(c, T_R(rdh), ~T_R(rsh), 1, 1);     /* CMP, sets flags */
            } else if (kind == 0) {
                uint32_t res = T_R(rdh) + T_R(rsh);         /* ADD, no flags */
                if (rdh == 15) { c->r[15] = res & ~1u; return INTERP_OK; }
                c->r[rdh] = res;
            } else {
                uint32_t res = T_R(rsh);                    /* MOV, no flags */
                if (rdh == 15) { c->r[15] = res & ~1u; return INTERP_OK; }
                c->r[rdh] = res;
            }
            c->r[15] = T_NEXT;
            return INTERP_OK;
        }
        if ((op & 0xf800) == 0x4800) {                     /* 6: LDR Rd,[pc,#imm] */
            uint32_t addr = ((pc + 4) & ~3u) + (uint32_t)(op & 0xff) * 4;

            c->r[15] = pc;
            if (mem_read(x, addr, 4, &val)) return INTERP_ERROR;
            c->r[15] = T_NEXT;
            if (rd8 == 15) load_pc(c, val);
            else c->r[rd8] = val;
            return INTERP_OK;
        }
        /* Format 9/10 (0x5000..0x5FFF): STR/STRH/STRB/LDRSB/LDR/LDRH/LDRB/
         * LDRSH with a register offset, addressed as rn + rm. These live in
         * the same op>>13 case as the 0x4000 ALU group, so a handler under
         * the 0x6000 label left every Thumb register-offset byte load
         * unemulated - the first Thumb code this machine runs is the
         * patched-firmware payload above the OS image, and it opened with
         * `ldrb r2,[r1,r3]` (0x5CCA) at 0x08B3CF3C. */
        if ((op & 0xf000) == 0x5000) {
            unsigned sel = (op >> 9) & 7;                   /* 5000..5fff */
            int size = (sel == 0 || sel == 4) ? 4 : (sel == 1 || sel == 5) ? 2 : 1;
            uint32_t addr;
            int load = sel >= 3, signed_load = sel == 3 || sel == 7;

            if (sel == 3 || sel == 7) size = 1;             /* LDRSB, LDRSH read a byte/word below */
            if (sel == 7) size = 2;
            addr = c->r[(op >> 3) & 7] + c->r[(op >> 6) & 7];
            c->r[15] = pc;
            if (load) {
                if (mem_read(x, addr, size, &val)) return INTERP_ERROR;
                c->r[15] = T_NEXT;
                if (signed_load) val = size == 1 ? (uint32_t)(int32_t)(int8_t)val
                                                : (uint32_t)(int32_t)(int16_t)val;
                if (rd == 15) load_pc(c, val);
                else c->r[rd] = val;
                return INTERP_OK;
            }
            if (mem_write(x, addr, size, c->r[rd])) return INTERP_ERROR;
            c->r[15] = T_NEXT;
            return INTERP_OK;
        }
        return INTERP_STOP;
    case 3:
        /* Formats 11/12 (0x6000..0x7FFF) are LDR/STR with an immediate
         * offset; they are decoded in the default label below. Falling
         * through keeps one owner for them. */
    default: {
        unsigned top = op >> 12;

        if (top == 6 || top == 7) {                         /* 8/10: LDR(B)/STR(B) #imm */
            int byte = top == 7, load = (op >> 11) & 1;
            uint32_t addr = c->r[(op >> 3) & 7] + (uint32_t)((op >> 6) & 0x1f) * (byte ? 1 : 4);

            c->r[15] = pc;
            if (load) {
                if (mem_read(x, addr, byte ? 1 : 4, &val)) return INTERP_ERROR;
                c->r[15] = T_NEXT;
                if (rd == 15) load_pc(c, val);
                else c->r[rd] = val;
                return INTERP_OK;
            }
            if (mem_write(x, addr, byte ? 1 : 4, c->r[rd])) return INTERP_ERROR;
            c->r[15] = T_NEXT;
            return INTERP_OK;
        }
        if (top == 8) {                                     /* 9: LDRH/STRH #imm */
            int load = (op >> 11) & 1;
            uint32_t addr = c->r[(op >> 3) & 7] + (uint32_t)((op >> 6) & 0x1f) * 2;

            c->r[15] = pc;
            if (load) {
                if (mem_read(x, addr, 2, &val)) return INTERP_ERROR;
                c->r[15] = T_NEXT;
                if (rd == 15) load_pc(c, val);
                else c->r[rd] = val;
                return INTERP_OK;
            }
            if (mem_write(x, addr, 2, c->r[rd])) return INTERP_ERROR;
            c->r[15] = T_NEXT;
            return INTERP_OK;
        }
        if (top == 9) {                                     /* 11: LDR/STR [sp,#imm] */
            int load = (op >> 11) & 1;
            uint32_t addr = c->r[13] + (uint32_t)(op & 0xff) * 4;

            c->r[15] = pc;
            if (load) {
                if (mem_read(x, addr, 4, &val)) return INTERP_ERROR;
                c->r[15] = T_NEXT;
                if (rd8 == 15) load_pc(c, val);
                else c->r[rd8] = val;
                return INTERP_OK;
            }
            if (mem_write(x, addr, 4, c->r[rd8])) return INTERP_ERROR;
            c->r[15] = T_NEXT;
            return INTERP_OK;
        }
        if (top == 0xa) {                                   /* 12: ADD Rd,pc/sp,#imm */
            uint32_t base = (op & 0x0800u) ? c->r[13] : ((pc + 4u) & ~3u);
            c->r[rd8] = base + (uint32_t)(op & 0xffu) * 4u;
            c->r[15] = T_NEXT;
            return INTERP_OK;
        }
        if ((op & 0xfe00) == 0xb400 || (op & 0xfe00) == 0xbc00) {
            /* 14: PUSH/POP, bit 8 of the 9-bit register list selecting LR or
             * pc. They share 0xbxxx with the sp adjust below, so they are
             * decided first: reading push as an sp adjust walks the stack
             * into the frame it was about to save. */
            int load = (op & 0xfe00) == 0xbc00;
            unsigned list = op & 0xff;
            uint32_t addr = c->r[13], newpc = 0;
            int wrote_pc = 0;

            c->r[15] = pc;
            if (load) {
                for (unsigned i = 0; i < 8; i++) {
                    if (!((list >> i) & 1)) continue;
                    if (mem_read(x, addr, 4, &val)) return INTERP_ERROR;
                    c->r[i] = val;
                    addr += 4;
                }
                if (op & 0x100) {
                    if (mem_read(x, addr, 4, &newpc)) return INTERP_ERROR;
                    addr += 4;
                    wrote_pc = 1;
                }
                c->r[13] = addr;
            } else {
                unsigned n = 0;

                for (unsigned i = 0; i < 8; i++) n += (list >> i) & 1;
                n += (op >> 8) & 1;
                addr -= 4 * n;
                c->r[13] = addr;
                for (unsigned i = 0; i < 8; i++) {
                    if (!((list >> i) & 1)) continue;
                    if (mem_write(x, addr, 4, c->r[i])) return INTERP_ERROR;
                    addr += 4;
                }
                if (op & 0x100) {
                    /* PUSH stores LR itself. A caller that entered through a
                     * veneer (ldr r12,[pc]; bx r12) hands the callee a return
                     * address that is not this instruction's successor, and a
                     * computed (pc+2) would send every such return into the
                     * push. */
                    if (mem_write(x, addr, 4, c->r[14])) return INTERP_ERROR;
                }
            }
            c->r[15] = T_NEXT;
            if (wrote_pc) load_pc(c, newpc);
            return INTERP_OK;
        }
        if ((op & 0xff00) == 0xb000) {                      /* 13: ADD/SUB sp,#imm */
            uint32_t imm = (uint32_t)(op & 0x7f) * 4;

            c->r[13] = (op & 0x80) ? c->r[13] - imm : c->r[13] + imm;
            c->r[15] = T_NEXT;
            return INTERP_OK;
        }
        if (top == 0xc) {                                   /* 14: LDMIA/STMIA */
            unsigned base = (op >> 8) & 7, list = op & 0xff;
            int load = (op >> 11) & 1;
            uint32_t addr = c->r[base];

            for (unsigned i = 0; i < 8; i++) {
                if (!((list >> i) & 1)) continue;
                c->r[15] = pc;
                if (load) {
                    if (mem_read(x, addr, 4, &val)) return INTERP_ERROR;
                    c->r[i] = val;
                } else if (mem_write(x, addr, 4, c->r[i])) {
                    return INTERP_ERROR;
                }
                addr += 4;
            }
            if (!load || !((list >> base) & 1)) c->r[base] = addr; /* write-back, unless LDM loads base */
            c->r[15] = T_NEXT;
            return INTERP_OK;
        }
        if (top == 0xd) {                                   /* 15/16: cond branch, SWI */
            unsigned cond = (op >> 8) & 0xf;
            int32_t off = (int32_t)(int8_t)(op & 0xff) * 2;

            if (cond == 0xf) {                              /* SWI */
                x->slow |= SLOW_PRIV;
                vcpu_take_swi(v, c);
                return INTERP_OK;
            }
            if (cond == 0xe) return INTERP_STOP;            /* undefined in ARMv5T */
            c->r[15] = (cond_pass((cond << 28) | 0x0a000000u, c->cpsr))
                       ? (uint32_t)((int32_t)pc + 4 + off) : T_NEXT;
            return INTERP_OK;
        }
        if ((op & 0xf800) == 0xe000) {                      /* 18: B */
            int32_t off = ((int32_t)(op << 21)) >> 20;      /* sign-extended 11-bit, in halfwords */
            c->r[15] = (uint32_t)((int32_t)pc + 4 + off);
            return INTERP_OK;
        }
        /* 19: BL / BLX, two halfwords. The first puts the high offset in LR; the
         * second takes LR back, adds the low offset and leaves the return
         * address (bit 0 set, still Thumb) in LR. BLX switches to ARM. */
        if ((op & 0xf800) == 0xf000) {
            c->r[14] = pc + 4 + ((uint32_t)((int32_t)(op << 21) >> 9));
            c->r[15] = T_NEXT;
            return INTERP_OK;
        }
        if ((op & 0xf800) == 0xe800) {
            uint32_t target = (c->r[14] + (uint32_t)((op & 0x7ff) << 1)) & ~3u;

            c->r[14] = (pc + 2) | 1;
            c->cpsr &= ~ARM_CPSR_T;
            c->r[15] = target;
            return INTERP_OK;
        }
        if ((op & 0xf800) == 0xf800) {
            uint32_t target = c->r[14] + (uint32_t)((op & 0x7ff) << 1);

            c->r[14] = (pc + 2) | 1;
            c->r[15] = target & ~1u;
            return INTERP_OK;
        }
        return INTERP_STOP;
    }
    }
}

/* VPOD_THUMB_TRACE=n prints the first n Thumb instructions with the registers
 * a decode mistake shows up in first. A Thumb run that walks into data is not
 * readable from a pc ring alone: the ring says where, not which field was
 * read wrong. */
static int interp_thumb_trace = -1;

/* VPOD_ARG=<pc>[,<pc>...] prints r0-r3 the first few times each named
 * instruction executes. A guest that stops has almost always been decided by
 * one call's return value, and a pc ring shows where it stopped but not what
 * the decision was; this prints the value that decided it. Diagnostic only, off
 * unless the variable is set, and bounded so a hot pc cannot flood a log. */
static uint32_t arg_pcs[8];
static int arg_n = -1, arg_hits[8];

static void arg_prepare(void)
{
    if (arg_n >= 0) return;
    const char *e = getenv("VPOD_ARG");

    arg_n = 0;
    if (e) {
        const char *p = e;
        while (*p && arg_n < 8) {
            char *end = NULL;
            unsigned long a = strtoul(p, &end, 0);

            if (end == p) break;
            arg_pcs[arg_n++] = (uint32_t)a;
            p = (*end == ',') ? end + 1 : end;
        }
    }
}

static void arg_probe(const struct arm_cpu *c, uint32_t pc)
{
    for (int i = 0; i < arg_n; i++) {
        if (arg_pcs[i] == pc && arg_hits[i] < 8) {
            arg_hits[i]++;
            fprintf(stderr, "vpod: arg pc 0x%08" PRIx32 " r0 0x%08" PRIx32
                    " r1 0x%08" PRIx32 " r2 0x%08" PRIx32
                    " r3 0x%08" PRIx32 "\n",
                    pc, c->r[0], c->r[1], c->r[2], c->r[3]);
        }
    }
}

/* VPOD_PC_HIT=0xADDR reports the first fetch of one address with the guest's
 * registers, then the address it fetched next, so "this run passed that pc" is
 * a measurement. The window is one address, not an instruction log, and unset
 * means the probe is a single predictable branch per instruction. */
static uint32_t pc_hit_want;
static int pc_hit_on = -1, pc_hit_state;
static uint64_t pc_hit_count;
/* VPOD_PC_HIT=0xA,0xB,...: addresses after the first are watched too, each
 * reporting its first eight entries with r0-r3 and lr, so one run of a slow
 * guest answers "which of these ran, from where, with what". The first
 * address keeps the full report above. */
#define PC_HIT_MORE 8
static uint32_t pc_hit_more[PC_HIT_MORE];
static uint64_t pc_hit_more_n[PC_HIT_MORE];
static unsigned pc_hit_nmore;

/* Entries counted at the watched pc (VPOD_PC_HIT). The loop calls pc_hit only
 * while the watch is on: pc_hit_on is resolved on the first instruction and is
 * 0 afterwards, so a run without the watch pays one branch once, not per
 * instruction. The total goes out with the status line in cpu.c. */
uint64_t interp_pc_hit_count(void) { return pc_hit_count; }

static void pc_hit_prepare(void)
{
    if (pc_hit_on >= 0) return;
    const char *e = getenv("VPOD_PC_HIT");

    char *end = NULL;

    pc_hit_want = e ? (uint32_t)strtoul(e, &end, 0) : 0;
    while (end && *end == ',' && pc_hit_nmore < PC_HIT_MORE)
        pc_hit_more[pc_hit_nmore++] = (uint32_t)strtoul(end + 1, &end, 0);
    pc_hit_on = pc_hit_want != 0;
    sw_watch_load();
}

static void pc_hit(const struct arm_cpu *c, uint32_t pc, uint32_t insn)
{
    if (!pc_hit_on) return;
    for (unsigned i = 0; i < pc_hit_nmore; i++) {
        if (pc != pc_hit_more[i] || ++pc_hit_more_n[i] > 8) continue;
        fprintf(stderr, "pc hit: %08x entry %llu r0=%08x r1=%08x r2=%08x r3=%08x lr=%08x\n",
                pc, (unsigned long long)pc_hit_more_n[i], c->r[0], c->r[1], c->r[2],
                c->r[3], c->r[14]);
    }
    if (pc == pc_hit_want) {
        /* A shared helper is entered from many callers: an entry whose return
         * address is new is reported too (up to 32 callers), so one run names
         * every caller instead of only the first eight entries. */
        static uint32_t lrs[32];
        static unsigned nlr;
        int new_lr = 0;
        unsigned k;
        for (k = 0; k < nlr && lrs[k] != c->r[14]; k++) {}
        if (k == nlr && nlr < 32) { lrs[nlr++] = c->r[14]; new_lr = 1; }
        pc_hit_count++;
        /* The first entries carry the registers and the USB endpoint state: a
         * count alone cannot say which transfer was in flight when it ran. */
        if (pc_hit_count <= 8 || new_lr) {
            /* r5/r8/r11 and the record the loop is on: the USB poll keeps its
             * four 24-byte records at [r8 + r5*24] and the interrupt stamps the
             * same array, so the identity of the record is the measurement. */
            /* The store at 0x08076adc is strbne r7,[lr,r1] and the store at
             * 0x08076a98 is strb r7,[r11,r4]: print each site's own base and
             * index so a stamp cannot be read against the wrong register. */
            fprintf(stderr, "pc hit: %08x entry %llu r0=%08x r1=%08x r2=%08x r3=%08x lr=%08x"
                    " r4=%08x r5=%08x r8=%08x r11=%08x rec=%08x",
                    pc, (unsigned long long)pc_hit_count, c->r[0], c->r[1], c->r[2],
                    c->r[3], c->r[14], c->r[4], c->r[5], c->r[8], c->r[11],
                    c->r[8] + c->r[5] * 24u);
            if (pc == 0x08076adcu)
                fprintf(stderr, " storebase=%08x storeidx=%08x", c->r[14], c->r[1]);
            else if (pc == 0x08076a98u)
                fprintf(stderr, " storebase=%08x storeidx=%08x", c->r[11], c->r[4]);
            fputc('\n', stderr);
            s5l8702_usb_watch_dump();
        }
    }
    if (pc_hit_state == 0 && pc == pc_hit_want) {
        fprintf(stderr, "pc hit: %08x fetched insn=%08x, r0=%08x r1=%08x r2=%08x r3=%08x lr=%08x sp=%08x\n",
                pc, insn, c->r[0], c->r[1], c->r[2], c->r[3], c->r[14], c->r[13]);
        /* At the panic site the observation is also a contract: the load must
         * still be that load and its slot a mapped pointer, or the run is one
         * step from the photographed abort and must fail here, not there. */
        if (pc == S5L_PANIC_SITE_PC) {
            const char *why = s5l8702_panic_site_check(insn, c->r[1]);

            if (why) {
                fprintf(stderr, "pc hit: GUARD FAILED at %08x: %s (slot value %08x)\n",
                        pc, why, c->r[1]);
                exit(1);
            }
            fprintf(stderr, "pc hit: guard passed (site word %08x, slot %08x)\n", insn, c->r[1]);
        }
        pc_hit_state = 1;
    } else if (pc_hit_state >= 1 && pc_hit_state <= 3 && pc != pc_hit_want) {
        /* The two fetches after the watched address show whether its load and
         * the call it guards executed, and where the call went. */
        fprintf(stderr, "pc hit: %s at %08x\n",
                pc_hit_state == 1 ? "continued" : "then", pc);
        pc_hit_state++;
    }
}

int interp_run(struct vcpu *v, struct arm_cpu *c, const struct interp_env *env, struct interp_run *run) {
    struct ictx x = { { ibus_read, ibus_write, 0 }, env, env->direct ? env->direct : g_no_direct,
                      c, 0, 0, 0 };
    if (itdb_on < 0) itdb_on = getenv("ITDB_TRACE") != NULL;
    if (!iw_init) itdb_watch_load_env();
    if (arg_n < 0) arg_prepare();
    if (pc_hit_on < 0) pc_hit_prepare();

    if (interp_thumb_trace < 0) {
        const char *e = getenv("VPOD_THUMB_TRACE");

        interp_thumb_trace = e ? atoi(e) : 0;
    }
    ram_lut_ensure(env);
    x.trace = itdb_on || iw.on || sw_watch.n;
    const int tracing = itdb_on || arg_n || pc_hit_on || interp_pc_ring_on ||
                        interp_thumb_trace > 0 || itdb_dump > 0;
    const uint32_t idle_limit = run->idle_limit;
    uint32_t n = 0, idle = run->idle;
    int rc = INTERP_OK;
    x.bus.ctx = &x;
    if (!g_cond[0xe]) cond_init();
    run->stop = 0;
    while (n < run->budget) {
        uint32_t pc = c->r[15], insn = 0;
        int thumb = (c->cpsr & ARM_CPSR_T) != 0;

        x.pc = pc;
        /* Instruction fetch stays on the machine's own range check: page 0
         * and packed ROM are not in the LUT and use the machine's fetch
         * callback below. */
        if (thumb) {
            uint8_t *fp = fast_ram(&x, pc, 2);
            if (__builtin_expect(fp != NULL, 1)) insn = ptr_read(fp, 2);
            else if (mem_read(&x, pc, 2, &insn)) { rc = INTERP_STOP; break; }
        } else {
            uint8_t *fp = fast_ram(&x, pc, 4);
            if (__builtin_expect(fp != NULL, 1)) insn = ptr_read(fp, 4);
            else if (!env->fetch(env->ctx, pc, &insn)) { rc = INTERP_STOP; break; }
        }
        if (__builtin_expect(tracing, 0)) {
            if (itdb_on) {
                itdb_last_lr = c->r[14];
                itdb_ring[itdb_ring_i].pc = pc;
                itdb_ring[itdb_ring_i].insn = insn;
                itdb_ring_i = (itdb_ring_i + 1) % 16;
                if (itdb_ring_n < 16) itdb_ring_n++;
            }
            if (arg_n != 0) arg_probe(c, pc);
            if (pc_hit_on != 0) pc_hit(c, pc, insn);
            if (interp_pc_ring_on) interp_pc_ring[interp_pc_ring_i++ % INTERP_PC_RING] = pc | (v->mode == VCPU_IRQ);
            if (thumb && interp_thumb_trace && interp_thumb_trace-- > 0) {
                fprintf(stderr, "  thumb %08" PRIx32 ": %04x r0=%08" PRIx32
                        " r4=%08" PRIx32 " sp=%08" PRIx32 "\n", pc, insn & 0xffff,
                        c->r[0], c->r[4], c->r[13]);
            }
        }
        x.slow = 0;
        rc = thumb ? exec_thumb16(&x, v, (uint16_t)insn) : exec(&x, v, insn);
        if (rc != INTERP_OK) { c->r[15] = pc; break; }
        if (__builtin_expect(tracing && itdb_dump > 0, 0)) {
            itdb_dump--;
            fprintf(stderr, "itdb: step pc=%08x insn=%08x r0=%08x r1=%08x r2=%08x r3=%08x lr=%08x cpsr=%08x next=%08x\n",
                    pc, insn, c->r[0], c->r[1], c->r[2], c->r[3], c->r[14],
                    c->cpsr, c->r[15]);
        }
        n++;
        if (__builtin_expect(x.slow != 0, 0)) {
            idle = 0;
            /* A device write or WFI can stop the core; an MSR can unmask an IRQ. */
            if (((x.slow & SLOW_PRIV) && (!env->irq_ready || env->irq_ready(env->ctx) ||
                                          (env->need_stop && env->need_stop(env->ctx)))) ||
                ((x.slow & SLOW_WRITE) && (!env->need_stop || env->need_stop(env->ctx)))) {
                run->stop = 1;
                break;
            }
        } else if (idle_limit && ++idle >= idle_limit) {
            run->stop = 1;
            break;
        }
    }
    run->n = n;
    run->idle = idle;
    run->last_slow = x.slow;
    return rc;
}

int interp_step(struct vcpu *v, struct arm_cpu *c, const struct interp_env *env, int *slow) {
    struct interp_run run = { 1, 0, 0, 0, 0, 0 };
    int rc = interp_run(v, c, env, &run);
    *slow = (run.last_slow & SLOW_PRIV) ? 1 : 0;
    return rc;
}
