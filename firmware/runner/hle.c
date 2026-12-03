/* Whole-function hooks: guest functions replaced by native ones. See hle.h.
 *
 * How a hook is installed. The loader writes at the guest entry the same
 * two-word indirect jump the mask stubs use (`ldr pc, [pc, #-4]` and the
 * address), aimed at one trap word in the host page at PV_HLE + 8 * index.
 * The trap is a UDF with the index in its low 12 bits. Both ways a trap can
 * arrive are covered by hle_run(): the handler entry (the JIT cannot fetch
 * from the host page, so it stops on the address) and SIGILL from native code
 * that executed the word.
 *
 * What a hook must reproduce. The native function gets the guest's registers
 * (c->r[]), works on guest memory through the bus, writes the result
 * registers and sets c->r[15] = c->r[14] (the caller's return address). It
 * may clobber what the guest function may clobber and nothing else.
 *
 * Statistics: HOOK_STATS=1 prints the call and byte counts at exit, so a run
 * shows whether a hook is on the path at all before any timing comparison.
 */
#define _GNU_SOURCE
#include "hle.h"
#include "dev.h"
#include "machine.h"
#include "pv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LDR_PC_NEXT 0xe51ff004u         /* ldr pc, [pc, #-4] */
#define UDF_BASE    0xe7f000f0u         /* udf #imm12 */
#define HLE_ADDR    PV_HLE              /* the traps live here, in the host page */

/* One replaceable function: its name for HLE=, its entry, the words the
 * firmware has there (a different build must not be patched), and the native
 * implementation. */
struct hook {
    const char *name;
    uint32_t addr;
    uint32_t prologue[3];
    void (*fn)(struct arm_cpu *c);
};

static unsigned g_calls, g_bytes;
static int g_stats = -1;
static int g_active[HLE_SLOTS];

static void stats(void) {
    if (g_stats < 0) g_stats = getenv("HOOK_STATS") != NULL;
    if (!g_stats || !g_calls) return;
    fprintf(stderr, "hooks: %u calls, %u KB moved natively\n", g_calls, g_bytes / 1024);
}

/* A guest copy: dst in r0, src in r1, count in r2, r0 left advanced (callers
 * cannot depend on a return value). Two entries share this body: the
 * overlap-safe copy at 0x07cb94 (21 call sites) and the faster forward copy
 * at 0x07cae0, which the firmware calls from 571 places — the hot one. The
 * native version moves the bytes in one host memmove when both ends are
 * guest RAM, correct even where the guest's memcpy would not be, and falls
 * back to the bus a byte at a time when a range is not RAM (a device page or
 * a range across a boundary). */
static void hle_copy(struct arm_cpu *c) {
    uint32_t dst = c->r[0], src = c->r[1], n = c->r[2];
    if (n) {
        uint8_t *d = mach_ram_ptr(dst, n), *s = mach_ram_ptr(src, n);
        if (d && s) {
            memmove(d, s, n);
        } else {
            for (uint32_t i = 0; i < n; i++) {
                uint32_t v = 0;
                mach_mem_read(src + i, 1, &v);
                mach_mem_write(dst + i, 1, v);
            }
        }
        g_bytes += n;
    }
    g_calls++;
    c->r[0] = dst;
    c->r[15] = c->r[14];
}

static const struct hook HOOKS[] = {
    /* memcpy: cmp r2, #3 / bls <byte tail> / ands ip, r0, #3 — the forward
     * copy the firmware calls from its busiest paths. */
    { "memcpy", 0x07cae0u, { 0xe3520003u, 0x9afe0d94u, 0xe210c003u }, hle_copy },
    /* memmove: subs r3, r0, r1 / cmpcs r2, r3 / bls <forward copy> — the
     * overlap decision every memmove starts with. */
    { "memmove", 0x07cb94u, { 0xe0503001u, 0x21520003u, 0x9affffcfu }, hle_copy },
};

uint32_t hle_trap_word(unsigned i) {
    return i < HLE_SLOTS && g_active[i] ? UDF_BASE | i : 0;
}

int hle_patch(uint32_t *image, size_t words) {
    const char *e = getenv("HLE");
    int n = 0;
    /* Enable native memcpy/memmove HLE hooks by default unless explicitly disabled;
     * each slot checks exact guest prologue opcodes so non-matching images stay untouched. */
    if (!e || !*e) e = "memcpy,memmove";
    if (!strcmp(e, "0") || !strcmp(e, "none")) return 0;
    for (unsigned i = 0; i < sizeof HOOKS / sizeof HOOKS[0] && i < HLE_SLOTS; i++) {
        const struct hook *h = &HOOKS[i];
        size_t w = h->addr / 4;
        if (!strstr(e, h->name)) continue;
        if (w + 3 > words) continue;
        if (memcmp(&image[w], h->prologue, sizeof h->prologue)) {
            fprintf(stderr, "hooks: %s: the words at %08x are not the expected ones, left alone\n",
                    h->name, h->addr);
            continue;
        }
        uint32_t trap = HLE_ADDR + 8u * i;
        image[w] = LDR_PC_NEXT;
        image[w + 1] = trap;
        g_active[i] = 1;
        fprintf(stderr, "hooks: %s at %08x runs natively\n", h->name, h->addr);
        n++;
    }
    if (n) {
        pv_hle_install();          /* the page holds the traps now */
        atexit(stats);
    }
    return n;
}

int hle_run(uint32_t pc, struct arm_cpu *c) {
    if (pc < HLE_ADDR || pc >= HLE_ADDR + 8u * HLE_SLOTS) return 0;
    unsigned i = (pc - HLE_ADDR) / 8;
    if (!g_active[i]) return 0;
    HOOKS[i].fn(c);
    return 1;
}
