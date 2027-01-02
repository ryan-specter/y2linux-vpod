/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* Paravirtual interrupt masking.
 *
 * The retailOS masks interrupts through two small functions, thousands of
 * times per second (the drawing code and the kernel's locks):
 *   irq_disable at 0x289ec0: mrs r0, cpsr; orr r1, r0, #0x80; msr cpsr, r1;
 *                            mov pc, lr   (returns the old CPSR)
 *   irq_restore at 0x289eb8: msr cpsr, r0; mov pc, lr
 * In native code each MRS and MSR is a trap of about 24 us. The traps also
 * kept the CPU's drawing code in the handler, at JIT speed.
 *
 * The loader redirects both functions (ldr pc, [pc, #-4] and the address)
 * to stubs in a host page at PV_BASE, which is no guest address. The stubs
 * work on a shadow word V (mode, A, I, F of the core that runs natively):
 * the runner writes V at each handler exit and reads it back at each entry
 * (pv_sync_out, pv_sync_in). Two cases still trap in the stub, and the
 * handler finishes them (pv_trap): a restore to another mode (the banked
 * registers), and a restore that enables a pending interrupt (the word P,
 * also written at handler exit), so that the interrupt comes at once.
 *
 * The JIT and the interpreter cannot fetch from the page (no guest memory):
 * at a stub entry they stop, and the handler emulates the function on the
 * virtual CPU (pv_emulate). The stubs use r0, r1, r12 and the flags as the
 * firmware's functions may (AAPCS scratch registers).
 */
#define _GNU_SOURCE
#include "pv.h"
#include "hle.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define PV_SIZE         0x1000u
#define PV_V            0u              /* word index: the shadow mode and mask bits */
#define PV_P            1u              /* word index: the pending lines, as CPSR mask bits */
#define IRQ_RESTORE     0x289eb8u
#define IRQ_DISABLE     0x289ec0u
#define MASK_SAVE       0x084644u          /* mrs r2, CPSR in the stack helper */
#define TRAP_MODE       0xe7fdeef0u     /* UDF: the restore needs another mode */
#define TRAP_DELIVER    0xe7fdeef1u     /* UDF: the restore enabled a pending interrupt */
#define TRAP_IF_MODE    0xe7fdeef2u     /* UDF: PV_IF_RESTORE needs another mode */
#define TRAP_IF_DELIVER 0xe7fdeef3u     /* UDF: PV_IF_RESTORE enabled a pending interrupt */
#define TRAP_RB_DELIVER 0xe7fdeef4u     /* UDF: PV_RB_IRQ_ON enabled a pending interrupt */
#define TRAP_CL_MODE    0xe7fdeef5u     /* UDF: PV_CL_DISABLE must change mode to SVC */
#define TRAP_CL_DELIVER 0xe7fdeef6u     /* UDF: PV_CL_DISABLE unmasked a pending interrupt */
#define TRAP_CLR_MODE   0xe7fdeef7u     /* UDF: PV_CL_RESTORE needs another mode */
#define TRAP_CLR_DELIVER 0xe7fdeef8u    /* UDF: PV_CL_RESTORE enabled a pending interrupt */
#define MSR_CPSR_R0     0xe12ff000u     /* msr CPSR_fsxc, r0 */
#define MSR_CPSR_C_R0   0xe121f000u     /* msr CPSR_c, r0 */
#define MSR_CPSR_C_93   0xe321f093u     /* msr CPSR_c, #0x93: SVC mode, I set, F clear */
#define MSR_CPSR_C_13   0xe321f013u     /* msr CPSR_c, #0x13: SVC mode, I and F clear */
#define MRS_R0_CPSR     0xe10f0000u     /* mrs r0, CPSR */
#define MOV_PC_LR       0xe1a0f00eu     /* mov pc, lr */
#define LDR_PC_NEXT     0xe51ff004u     /* ldr pc, [pc, #-4] */
#define CPSR_FLAGS      0xf8000000u

static const uint32_t stub_disable[] = {
    0xe3a0c421u,                        /* mov r12, #PV_BASE */
    0xe59c0000u,                        /* ldr r0, [r12]: V */
    0xe10f1000u,                        /* mrs r1, cpsr: the flags (user mode may read them) */
    0xe20114f8u,                        /* and r1, r1, #0xf8000000 */
    0xe1800001u,                        /* orr r0, r0, r1: the old CPSR */
    0xe3801080u,                        /* orr r1, r0, #0x80 */
    0xe7e81051u,                        /* ubfx r1, r1, #0, #9: mode, A, I, F */
    0xe58c1000u,                        /* str r1, [r12] */
    0xe12fff1eu,                        /* bx lr */
};

static const uint32_t stub_restore[] = {
    0xe3a0c421u,                        /*  0 mov r12, #PV_BASE */
    0xe59c1000u,                        /*  1 ldr r1, [r12]: V */
    0xe0211000u,                        /*  2 eor r1, r1, r0 */
    0xe311001fu,                        /*  3 tst r1, #0x1f */
    0x1a000006u,                        /*  4 bne 12: another mode */
    0xe7e81050u,                        /*  5 ubfx r1, r0, #0, #9 */
    0xe58c1000u,                        /*  6 str r1, [r12]: V */
    0xe59c1004u,                        /*  7 ldr r1, [r12, #4]: P */
    0xe1d11000u,                        /*  8 bics r1, r1, r0: pending and now enabled? */
    0x1a000002u,                        /*  9 bne 13 */
    0xe128f000u,                        /* 10 msr APSR_nzcvq, r0: the flags (user mode may write them) */
    0xe12fff1eu,                        /* 11 bx lr */
    TRAP_MODE,                          /* 12 */
    TRAP_DELIVER,                       /* 13 */
};

/* The run-on-system-stack helper at 0x084640 is the hottest guest code in the
 * menus: the profiler puts 45-48% of its samples there. Its first two
 * instructions take the CPU out of interrupts:
 *
 *   084640  mrs  r2, CPSR          (trap: reading a banked register)
 *   084644  orr  r3, r2, #0x80     (set I: no IRQ)
 *   084648  msr  CPSR_fsxc, r3     (trap: writing CPSR)
 *   08464c  stmfd sp!, {lr}        the body starts here
 *
 * The pair is replaced by one native stub: it builds the same r2 (the CPSR
 * as the guest sees it), the same r3 (that CPSR with I set) and the same
 * shadow mask word V, then returns to 0x084650. Two traps per call become
 * none. The two-word patch is an indirect jump, because the stub page is
 * 243 MB from the image and a direct branch cannot reach it.
 *
 * The stub saves r12 and lr because the guest function promises to preserve
 * every register but r2 and r3 here, and lr is used as the page address. */
static const uint32_t stub_mask_save[] = {
    0xe92d5000u,                        /* push {r12, lr} */
    0xe10fc000u,                        /* mrs r12, cpsr: the flags */
    0xe20cc0f8u,                        /* and r12, r12, #0xf8000000 */
    0xe3a0e421u,                        /* mov lr, #PV_BASE */
    0xe59e3000u,                        /* ldr r3, [lr]: V */
    0xe18c2003u,                        /* orr r2, r12, r3: the old CPSR */
    0xe3823080u,                        /* orr r3, r2, #0x80: with I */
    0xe7e83053u,                        /* ubfx r3, r3, #0, #9: mode, A, I, F */
    0xe58e3000u,                        /* str r3, [lr]: V */
    0xe3823080u,                        /* orr r3, r2, #0x80: as the guest leaves it */
    0xe8bd5000u,                        /* pop {r12, lr} */
    0xe51ff004u,                        /* ldr pc, [pc, #-4] */
    0x00084650u,                        /* back to the instruction after the pair */
};

/*
 * Standard ARM leaf CPSR interrupt-mask helpers scanned cleanly across
 * unknown images by opcode pattern (pv_patch_scan). Every stub except
 * stub_in_int preserves guest APSR flags and only writes registers that the
 * original instruction sequence modified.
 */

/* Disable IRQ+FIQ, returning old (I|F) in r0 without altering APSR flags. */
static const uint32_t stub_if_disable[] = {
    0xe3a0c421u,                        /* mov r12, #PV_BASE */
    0xe59c1000u,                        /* ldr r1, [r12] */
    0xe20100c0u,                        /* and r0, r1, #0xc0 */
    0xe38110c0u,                        /* orr r1, r1, #0xc0 */
    0xe58c1000u,                        /* str r1, [r12] */
    0xe12fff1eu,                        /* bx lr */
};

/* Restore IRQ+FIQ from r0 (preserving mode & APSR); trap on mode change or
 * newly unmasked pending interrupt. */
static const uint32_t stub_if_restore[] = {
    0xe92d1004u,                        /*  0 push {r2, r12} */
    0xe10fc000u,                        /*  1 mrs r12, apsr */
    0xe3a02421u,                        /*  2 mov r2, #PV_BASE */
    0xe5921000u,                        /*  3 ldr r1, [r2] */
    0xe3c110c0u,                        /*  4 bic r1, r1, #0xc0 */
    0xe1810000u,                        /*  5 orr r0, r1, r0 */
    0xe0211000u,                        /*  6 eor r1, r1, r0 */
    0xe311001fu,                        /*  7 tst r1, #0x1f */
    0x1a000007u,                        /*  8 bne 17: mode change trap */
    0xe7e81050u,                        /*  9 ubfx r1, r0, #0, #9 */
    0xe5821000u,                        /* 10 str r1, [r2] */
    0xe5921004u,                        /* 11 ldr r1, [r2, #4] */
    0xe1d11000u,                        /* 12 bics r1, r1, r0 */
    0x1a000005u,                        /* 13 bne 20: deliver pending IRQ/FIQ */
    0xe128f00cu,                        /* 14 msr apsr_nzcvq, r12 */
    0xe8bd1004u,                        /* 15 pop {r2, r12} */
    0xe12fff1eu,                        /* 16 bx lr */
    0xe128f00cu,                        /* 17 msr apsr_nzcvq, r12 */
    0xe8bd1004u,                        /* 18 pop {r2, r12} */
    TRAP_IF_MODE,                       /* 19 */
    0xe128f00cu,                        /* 20 msr apsr_nzcvq, r12 */
    0xe8bd1004u,                        /* 21 pop {r2, r12} */
    TRAP_IF_DELIVER,                    /* 22 */
};

/* Return 1 if IRQs are unmasked (I == 0), else 0; preserves APSR flags. */
static const uint32_t stub_irq_enabled[] = {
    0xe3a0c421u,                        /* mov r12, #PV_BASE */
    0xe59c0000u,                        /* ldr r0, [r12] */
    0xe3a01001u,                        /* mov r1, #1 */
    0xe1c103a0u,                        /* bic r0, r1, r0, lsr #7 */
    0xe12fff1eu,                        /* bx lr */
};

/* Return FIQ (0x11) or IRQ (0x12) mode if in interrupt mode, else 0. */
static const uint32_t stub_in_int[] = {
    0xe3a0c421u,                        /* mov r12, #PV_BASE */
    0xe59c0000u,                        /* ldr r0, [r12] */
    0xe200101fu,                        /* and r1, r0, #0x1f */
    0xe3510011u,                        /* cmp r1, #0x11 */
    0x13510012u,                        /* cmpne r1, #0x12 */
    0xe3a00000u,                        /* mov r0, #0 */
    0x01a00001u,                        /* moveq r0, r1 */
    0xe12fff1eu,                        /* bx lr */
};

/* Store old (I|F) to *r0 and disable I+F, preserving r0 and APSR flags. */
static const uint32_t stub_if_disable_ptr[] = {
    0xe3a0c421u,                        /* mov r12, #PV_BASE */
    0xe59c1000u,                        /* ldr r1, [r12] */
    0xe20120c0u,                        /* and r2, r1, #0xc0 */
    0xe38110c0u,                        /* orr r1, r1, #0xc0 */
    0xe5802000u,                        /* str r2, [r0] */
    0xe58c1000u,                        /* str r1, [r12] */
    0xe12fff1eu,                        /* bx lr */
};

/* Return full old CPSR in r0 and disable I+F, preserving APSR flags. */
static const uint32_t stub_if_disable_full[] = {
    0xe3a0c421u,                        /* mov r12, #PV_BASE */
    0xe59c0000u,                        /* ldr r0, [r12] */
    0xe38010c0u,                        /* orr r1, r0, #0xc0 */
    0xe58c1000u,                        /* str r1, [r12] */
    0xe10f1000u,                        /* mrs r1, apsr */
    0xe20114f8u,                        /* and r1, r1, #0xf8000000 */
    0xe1800001u,                        /* orr r0, r0, r1 */
    0xe38010c0u,                        /* orr r1, r0, #0xc0 */
    0xe12fff1eu,                        /* bx lr */
};

/* Return full old CPSR in r0 and mask IRQ (I only), preserving APSR flags. */
static const uint32_t stub_rb_irq_save[] = {
    0xe3a0c421u,                        /* mov r12, #PV_BASE */
    0xe59c0000u,                        /* ldr r0, [r12] */
    0xe3803080u,                        /* orr r3, r0, #0x80 */
    0xe58c3000u,                        /* str r3, [r12] */
    0xe10f3000u,                        /* mrs r3, apsr */
    0xe20334f8u,                        /* and r3, r3, #0xf8000000 */
    0xe1800003u,                        /* orr r0, r0, r3 */
    0xe3803080u,                        /* orr r3, r0, #0x80 */
    0xe12fff1eu,                        /* bx lr */
};

/* Mask IRQ (I only) using r3 scratch, preserving r0..r2 and APSR flags. */
static const uint32_t stub_rb_irq_off[] = {
    0xe3a0c421u,                        /* mov r12, #PV_BASE */
    0xe59c3000u,                        /* ldr r3, [r12] */
    0xe3833080u,                        /* orr r3, r3, #0x80 */
    0xe58c3000u,                        /* str r3, [r12] */
    0xe12fff1eu,                        /* bx lr */
};

/* Unmask IRQ (I only) using r3 scratch, preserving r0..r2 and APSR flags. */
static const uint32_t stub_rb_irq_on[] = {
    0xe92d1006u,                        /*  0 push {r1, r2, r12} */
    0xe10fc000u,                        /*  1 mrs r12, apsr */
    0xe3a02421u,                        /*  2 mov r2, #PV_BASE */
    0xe5923000u,                        /*  3 ldr r3, [r2] */
    0xe3c33080u,                        /*  4 bic r3, r3, #0x80 */
    0xe5823000u,                        /*  5 str r3, [r2] */
    0xe5921004u,                        /*  6 ldr r1, [r2, #4] */
    0xe1d11003u,                        /*  7 bics r1, r1, r3 */
    0x1a000002u,                        /*  8 bne 12 */
    0xe128f00cu,                        /*  9 msr apsr_nzcvq, r12 */
    0xe8bd1006u,                        /* 10 pop {r1, r2, r12} */
    0xe12fff1eu,                        /* 11 bx lr */
    0xe128f00cu,                        /* 12 msr apsr_nzcvq, r12 */
    0xe8bd1006u,                        /* 13 pop {r1, r2, r12} */
    TRAP_RB_DELIVER,                    /* 14 */
};

/*
 * The Classic bodies' mask pair. Two adjacent leaf functions, five words:
 *
 *   irq_restore:  msr CPSR_c, r0        ; the caller's saved CPSR back
 *                 mov pc, lr
 *   irq_disable:  mrs r0, CPSR          ; return the old CPSR
 *                 msr CPSR_c, #0x93     ; SVC mode | I, F clear
 *                 mov pc, lr
 *
 * Three differences from the Video pair above decide these two stubs:
 *
 *  - They write CPSR_c only (bits 7:0: mode, T, F, I), so they leave the
 *    condition flags and A alone. Both stubs therefore save the caller's
 *    APSR and put it back on every exit, and carry A across from the shadow
 *    word V rather than from the value being written.
 *  - irq_disable writes a constant instead of OR-ing the old value, so it
 *    forces SVC. From SVC that is just "set I"; from any other mode it is a
 *    banked-register change, which a stub cannot do, so it traps. Clearing F
 *    can also unmask a pending FIQ, which is why the disable checks P as well
 *    as the restore does.
 *  - irq_disable does not touch r1, and irq_restore does not touch r0. The
 *    callers may be hand-written assembly that relies on that, so both stubs
 *    push every register they use beyond the one the original writes.
 */

/* msr CPSR_c, r0; mov pc, lr. Preserves r0 and the caller's flags. */
static const uint32_t stub_cl_restore[] = {
    0xe92d100eu,                        /*  0 push {r1, r2, r3, r12} */
    0xe10fc000u,                        /*  1 mrs r12, apsr: the caller's flags */
    0xe3a02421u,                        /*  2 mov r2, #PV_BASE */
    0xe5921000u,                        /*  3 ldr r1, [r2]: V */
    0xe0213000u,                        /*  4 eor r3, r1, r0 */
    0xe313001fu,                        /*  5 tst r3, #0x1f: another mode? */
    0x1a000009u,                        /*  6 bne 17: 17 - 6 - 2 = 9 */
    0xe2011c01u,                        /*  7 and r1, r1, #0x100: A stays as V has it */
    0xe20030dfu,                        /*  8 and r3, r0, #0xdf: mode, F, I (CPSR_c without T) */
    0xe1811003u,                        /*  9 orr r1, r1, r3: the new V */
    0xe5821000u,                        /* 10 str r1, [r2] */
    0xe5923004u,                        /* 11 ldr r3, [r2, #4]: P */
    0xe1d33001u,                        /* 12 bics r3, r3, r1: pending and now enabled? */
    0x1a000005u,                        /* 13 bne 20: 20 - 13 - 2 = 5 */
    0xe128f00cu,                        /* 14 msr apsr_nzcvq, r12 */
    0xe8bd100eu,                        /* 15 pop {r1, r2, r3, r12} */
    0xe12fff1eu,                        /* 16 bx lr */
    0xe128f00cu,                        /* 17 msr apsr_nzcvq, r12 */
    0xe8bd100eu,                        /* 18 pop {r1, r2, r3, r12} */
    TRAP_CLR_MODE,                      /* 19 */
    0xe128f00cu,                        /* 20 msr apsr_nzcvq, r12 */
    0xe8bd100eu,                        /* 21 pop {r1, r2, r3, r12} */
    TRAP_CLR_DELIVER,                   /* 22 */
};

/* mrs r0, CPSR; msr CPSR_c, #0x93; mov pc, lr. Writes r0 only, and the
 * caller's flags come back unchanged. */
static const uint32_t stub_cl_disable[] = {
    0xe92d1006u,                        /*  0 push {r1, r2, r12} */
    0xe10fc000u,                        /*  1 mrs r12, apsr: the caller's flags, and the host's */
    0xe3a02421u,                        /*  2 mov r2, #PV_BASE */
    0xe5920000u,                        /*  3 ldr r0, [r2]: V */
    0xe20c14f8u,                        /*  4 and r1, r12, #0xf8000000 */
    0xe1800001u,                        /*  5 orr r0, r0, r1: the old CPSR as the guest sees it */
    0xe200101fu,                        /*  6 and r1, r0, #0x1f: the mode */
    0xe3510013u,                        /*  7 cmp r1, #0x13: already SVC? */
    0x1a000008u,                        /*  8 bne 18: 18 - 8 - 2 = 8 */
    0xe2001c01u,                        /*  9 and r1, r0, #0x100: A is not in CPSR_c */
    0xe3811093u,                        /* 10 orr r1, r1, #0x93: SVC | I, F clear */
    0xe5821000u,                        /* 11 str r1, [r2]: V */
    0xe5921004u,                        /* 12 ldr r1, [r2, #4]: P */
    0xe3d11093u,                        /* 13 bics r1, r1, #0x93: clearing F can unmask an FIQ */
    0x1a000005u,                        /* 14 bne 21: 21 - 14 - 2 = 5 */
    0xe128f00cu,                        /* 15 msr apsr_nzcvq, r12 */
    0xe8bd1006u,                        /* 16 pop {r1, r2, r12} */
    0xe12fff1eu,                        /* 17 bx lr */
    0xe128f00cu,                        /* 18 msr apsr_nzcvq, r12 */
    0xe8bd1006u,                        /* 19 pop {r1, r2, r12} */
    TRAP_CL_MODE,                       /* 20 */
    0xe128f00cu,                        /* 21 msr apsr_nzcvq, r12 */
    0xe8bd1006u,                        /* 22 pop {r1, r2, r12} */
    TRAP_CL_DELIVER,                    /* 23 */
};

/* RepriseOS Classic syscall entry, the hottest guest path during a scroll:
 * the trap pair at 0x0802dca8 is `mrs r2, CPSR; msr CPSR_c, #0x93`, and
 * 0x0802dcd0 is `msr CPSR_c, #0x13; bl 0x0802cf08`. The guest runs these in
 * SVC mode, so the mode does not change and the shadow V is enough. These
 * stubs use only r2 and r12 (scratch) and preserve the flags. */
static const uint32_t stub_sys_enter[] = {
    0xe51f2988u,                        /* ldr r2, [pc, #-0x988]: V */
    0xe10fc000u,                        /* mrs r12, apsr */
    0xe182200cu,                        /* orr r2, r2, r12: old CPSR */
    0xe202cc01u,                        /* and r12, r2, #0x100: keep A */
    0xe38cc093u,                        /* orr r12, r12, #0x93: SVC, I set, F clear */
    0xe50fc99cu,                        /* str r12, [pc, #-0x99c]: V */
    0xe51ff004u,                        /* ldr pc, [pc, #-4] */
    0x0802dcb0u,                        /* back after the pair */
};

static const uint32_t stub_sys_enable[] = {
    0xe51fc9a8u,                        /* ldr r12, [pc, #-0x9a8]: V */
    0xe3ccc0ffu,                        /* bic r12, r12, #0xff */
    0xe38cc013u,                        /* orr r12, r12, #0x13: SVC, I and F clear */
    0xe50fc9b4u,                        /* str r12, [pc, #-0x9b4]: V */
    0xe59fe000u,                        /* ldr lr, [pc]: 0x0802dcd8 */
    0xe59ff000u,                        /* ldr pc, [pc]: 0x0802cf08 */
    0x0802dcd8u,                        /* return address of the bl */
    0x0802cf08u,                        /* dispatcher veneer */
};

static volatile uint32_t *g_page;

int pv_init(void) {
#ifdef __EMSCRIPTEN__
    /* Web: the interpreter never executes the stubs — it stops at the page
     * and emulates the function in the handler — so the page is only the
     * shadow words. A plain allocation plays it; the guest address stays
     * virtual and the stub layout stays byte-identical. */
    /* A/B switch while the web boot is being tuned: VPOD_WEB_PV=0 runs the
     * unpatched image (as a native build without the pv page does). */
    const char *e = getenv("VPOD_WEB_PV");
    if (e && !atoi(e)) return -1;
    g_page = calloc(1, PV_SIZE);
    if (!g_page) return -1;
#else
    /* The page prefers to live at the guest's own PV_BASE (Linux honours the
     * hint, and stub code sits executable there), but the CPU model never
     * requires it: the guest calls the stubs at the guest VA PV_BASE and the
     * model enters them through pv_emulate(), with the shadow words reached
     * through g_page. On Apple Silicon the low 4 GB of the address space is
     * reserved for the process: a hint there is ignored, MAP_FIXED is
     * refused, and a writable+executable page needs MAP_JIT, which always
     * picks its own address (probed 2027-01-01: hint ignored, MAP_FIXED
     * EINVAL/ENOMEM, W+X without MAP_JIT EPERM). So take the preferred page
     * when the kernel grants it and fall back to a kernel-chosen one,
     * executable where the platform allows it and plain writable otherwise. */
    void *p = mmap((void *)(uintptr_t)PV_BASE, PV_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED || (uintptr_t)p != PV_BASE) {   /* hint refused or moved */
        if (p != MAP_FAILED) munmap(p, PV_SIZE);
        /* A writable page is enough on the fallback path: the stubs are
         * entered through pv_emulate() and nothing jumps into the page. A
         * MAP_JIT page would additionally need the pthread W^X toggle around
         * every write (measured SIGBUS without it), so it is not used. */
        p = mmap(NULL, PV_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return -1;
    }
    g_page = p;
#endif
    memcpy((uint8_t *)g_page + (PV_DISABLE - PV_BASE), stub_disable, sizeof stub_disable);
    memcpy((uint8_t *)g_page + (PV_RESTORE - PV_BASE), stub_restore, sizeof stub_restore);
    memcpy((uint8_t *)g_page + (PV_MASK_SAVE - PV_BASE), stub_mask_save, sizeof stub_mask_save);
    memcpy((uint8_t *)g_page + (PV_IF_DISABLE - PV_BASE), stub_if_disable, sizeof stub_if_disable);
    memcpy((uint8_t *)g_page + (PV_IF_RESTORE - PV_BASE), stub_if_restore, sizeof stub_if_restore);
    memcpy((uint8_t *)g_page + (PV_IRQ_ENABLED - PV_BASE), stub_irq_enabled, sizeof stub_irq_enabled);
    memcpy((uint8_t *)g_page + (PV_IN_INT - PV_BASE), stub_in_int, sizeof stub_in_int);
    memcpy((uint8_t *)g_page + (PV_IF_DISABLE_PTR - PV_BASE), stub_if_disable_ptr, sizeof stub_if_disable_ptr);
    memcpy((uint8_t *)g_page + (PV_IF_DISABLE_FULL - PV_BASE), stub_if_disable_full, sizeof stub_if_disable_full);
    memcpy((uint8_t *)g_page + (PV_RB_IRQ_SAVE - PV_BASE), stub_rb_irq_save, sizeof stub_rb_irq_save);
    memcpy((uint8_t *)g_page + (PV_RB_IRQ_OFF - PV_BASE), stub_rb_irq_off, sizeof stub_rb_irq_off);
    memcpy((uint8_t *)g_page + (PV_RB_IRQ_ON - PV_BASE), stub_rb_irq_on, sizeof stub_rb_irq_on);
    memcpy((uint8_t *)g_page + (PV_CL_RESTORE - PV_BASE), stub_cl_restore, sizeof stub_cl_restore);
    memcpy((uint8_t *)g_page + (PV_CL_DISABLE - PV_BASE), stub_cl_disable, sizeof stub_cl_disable);
    memcpy((uint8_t *)g_page + (PV_SYS_ENTER - PV_BASE), stub_sys_enter, sizeof stub_sys_enter);
    memcpy((uint8_t *)g_page + (PV_SYS_ENABLE - PV_BASE), stub_sys_enable, sizeof stub_sys_enable);
    __builtin___clear_cache((char *)g_page, (char *)g_page + PV_SIZE);
    return 0;
}

int pv_active(void) { return g_page != NULL; }

void pv_hle_install(void) {
    if (!g_page) return;
    for (unsigned i = 0; i < PV_HLE_COUNT; i++)
        g_page[(PV_HLE - PV_BASE) / 4 + 2 * i] = hle_trap_word(i);
    __builtin___clear_cache((char *)g_page, (char *)g_page + PV_SIZE);
}

int pv_patch(uint32_t *image, size_t words) {
    static const uint32_t fw[6] = { 0xe12ff000u, 0xe1a0f00eu, 0xe10f0000u, 0xe3801080u, 0xe12ff001u, 0xe1a0f00eu };
    static const uint32_t pair[3] = { 0xe10f2000u, 0xe3823080u, 0xe12ff003u };  /* mrs r2,cpsr; orr r3,r2,#0x80; msr */
    int n = 0;
    if (words < IRQ_DISABLE / 4 + 4 || memcmp(&image[IRQ_RESTORE / 4], fw, sizeof fw)) return 0;
    image[IRQ_RESTORE / 4] = LDR_PC_NEXT;
    image[IRQ_RESTORE / 4 + 1] = PV_RESTORE;
    image[IRQ_DISABLE / 4] = LDR_PC_NEXT;
    image[IRQ_DISABLE / 4 + 1] = PV_DISABLE;
    n = 2;
    /* The mask pair at 0x084644 (see stub_mask_save). Only when the words are
     * the expected ones: a different firmware build keeps the traps. */
    /* Opt-in: an A/B run of this stub measured 3,545 traps against 586 for
     * the same scroll workload with the pair left to trap. Entering the stub
     * page costs the runtime a JIT stop and a native round trip, which is
     * more than the two traps it removes, so the patch stays behind
     * PODIUM_PV_MASK until the entry path is cheaper. */
    if (getenv("PODIUM_PV_MASK") &&
        words >= MASK_SAVE / 4 + 3 && !memcmp(&image[MASK_SAVE / 4], pair, sizeof pair) &&
        (image[MASK_SAVE / 4 + 2] & 0x0fff0000u) == 0x012f0000u) {
        image[MASK_SAVE / 4] = LDR_PC_NEXT;
        image[MASK_SAVE / 4 + 1] = PV_MASK_SAVE;
        image[MASK_SAVE / 4 + 2] = 0xe1a00000u;     /* mov r0, r0: the third word is not run */
        n += 2;
    }
    return n;
}

int pv_patch_scan(uint32_t *image, size_t words) {
    static const uint32_t pat_if_disable[] = {
        0xe10f1000u, 0xe20100c0u, 0xe38110c0u, 0xe121f001u, 0xe12fff1eu
    };
    static const uint32_t pat_if_restore[] = {
        0xe10f1000u, 0xe3c110c0u, 0xe1810000u, 0xe121f000u, 0xe12fff1eu
    };
    static const uint32_t pat_irq_enabled[] = {
        0xe10f0000u, 0xe3a01001u, 0xe1c103a0u, 0xe12fff1eu
    };
    static const uint32_t pat_in_int[] = {
        0xe10f0000u, 0xe200101fu, 0xe3510011u, 0x13510012u,
        0xe3a00000u, 0x01a00001u, 0xe12fff1eu
    };
    static const uint32_t pat_if_disable_ptr[] = {
        0xe10f1000u, 0xe20120c0u, 0xe38110c0u, 0xe5802000u, 0xe121f001u, 0xe12fff1eu
    };
    static const uint32_t pat_if_disable_full[] = {
        0xe10f0000u, 0xe38010c0u, 0xe121f001u, 0xe12fff1eu
    };
    static const uint32_t pat_rb_irq_save[] = {
        0xe10f0000u, 0xe3803080u, 0xe121f003u, 0xe12fff1eu
    };
    static const uint32_t pat_rb_irq_off[] = {
        0xe10f3000u, 0xe3833080u, 0xe121f003u, 0xe12fff1eu
    };
    static const uint32_t pat_rb_irq_on[] = {
        0xe10f3000u, 0xe3c33080u, 0xe121f003u, 0xe12fff1eu
    };
    static const struct {
        const uint32_t *pat;
        size_t len;
        uint32_t stub;
    } pats[] = {
        { pat_if_disable,      sizeof pat_if_disable / 4u,      PV_IF_DISABLE },
        { pat_if_restore,      sizeof pat_if_restore / 4u,      PV_IF_RESTORE },
        { pat_irq_enabled,     sizeof pat_irq_enabled / 4u,     PV_IRQ_ENABLED },
        { pat_in_int,          sizeof pat_in_int / 4u,          PV_IN_INT },
        { pat_if_disable_ptr,  sizeof pat_if_disable_ptr / 4u,  PV_IF_DISABLE_PTR },
        { pat_if_disable_full, sizeof pat_if_disable_full / 4u, PV_IF_DISABLE_FULL },
        { pat_rb_irq_save,     sizeof pat_rb_irq_save / 4u,     PV_RB_IRQ_SAVE },
        { pat_rb_irq_off,      sizeof pat_rb_irq_off / 4u,      PV_RB_IRQ_OFF },
        { pat_rb_irq_on,       sizeof pat_rb_irq_on / 4u,       PV_RB_IRQ_ON },
    };
    int count = 0;

    if (!image || words < 4u) return 0;
    for (size_t i = 0; i < words; i++) {
        uint32_t w = image[i];
        /* Quick filter: all leaf CPSR helpers begin with `mrs r0..r3, cpsr`. */
        if ((w & 0xffff0fffu) != 0xe10f0000u) continue;
        /* The adjacent restore/disable pair (see stub_cl_restore). The restore
         * is two words and does not begin with `mrs`, so it cannot be a row in
         * pats[] and must not be matched on its own either: `msr CPSR_c, r0;
         * mov pc, lr` is also the tail of any longer function that restores
         * CPSR before returning, and redirecting a tail would jump out of the
         * middle of a function. Anchor on the disable's `mrs`, which passes the
         * filter above, and look back two words: all five must match. */
        if (i >= 2u && i + 2u < words && w == MRS_R0_CPSR &&
            image[i - 2u] == MSR_CPSR_C_R0 && image[i - 1u] == MOV_PC_LR &&
            image[i + 1u] == MSR_CPSR_C_93 && image[i + 2u] == MOV_PC_LR) {
            image[i - 2u] = LDR_PC_NEXT;
            image[i - 1u] = PV_CL_RESTORE;
            image[i] = LDR_PC_NEXT;
            image[i + 1u] = PV_CL_DISABLE;
            /* image[i + 2] is the disable's own `mov pc, lr`, now unreachable:
             * it is left as it was so the original tail is still readable. */
            count += 2;
            i += 2u;
            continue;
        }
        for (size_t k = 0; k < sizeof pats / sizeof pats[0]; k++) {
            size_t len = pats[k].len;
            if (i + len > words) continue;
            if (memcmp(&image[i], pats[k].pat, len * sizeof(uint32_t)) == 0) {
                image[i] = LDR_PC_NEXT;
                image[i + 1] = pats[k].stub;
                count++;
                i += len - 1u;
                break;
            }
        }
    }
    return count;
}

int pv_is_entry(uint32_t pc) {
    switch (pc) {
    case PV_DISABLE:
    case PV_RESTORE:
    case PV_MASK_SAVE:
    case PV_IF_DISABLE:
    case PV_IF_RESTORE:
    case PV_IRQ_ENABLED:
    case PV_IN_INT:
    case PV_IF_DISABLE_PTR:
    case PV_IF_DISABLE_FULL:
    case PV_RB_IRQ_SAVE:
    case PV_RB_IRQ_OFF:
    case PV_RB_IRQ_ON:
    case PV_CL_RESTORE:
    case PV_CL_DISABLE:
    case PV_SYS_ENTER:
    case PV_SYS_ENABLE:
        return 1;
    default:
        return 0;
    }
}

int pv_in_page(uint32_t pc) {
    return pc - PV_BASE < PV_SIZE;
}

/* Update NZCV flags in c->cpsr to match `cmp a, b`. */
static void set_cmp_flags(struct arm_cpu *c, uint32_t a, uint32_t b) {
    uint32_t res = a - b;
    uint32_t f = 0;
    if (res & 0x80000000u) f |= ARM_CPSR_N;
    if (res == 0u) f |= ARM_CPSR_Z;
    if (a >= b) f |= ARM_CPSR_C;
    if (((a ^ b) & (a ^ res)) & 0x80000000u) f |= ARM_CPSR_V;
    c->cpsr = (c->cpsr & ~0xf0000000u) | f;
}

/* msr CPSR_fsxc, r0, then return to lr (of the new mode, as the firmware's mov pc, lr) */
static void restore(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    vcpu_emu_priv(v, c, MSR_CPSR_R0, bus);
    c->r[15] = c->r[14];
}

/* Emulate `bx lr`: switch between ARM and Thumb according to bit 0 of lr. */
static void bx_lr(struct arm_cpu *c) {
    uint32_t lr = c->r[14];
    if (lr & 1u) {
        c->cpsr |= ARM_CPSR_T;
        c->r[15] = lr & ~1u;
    } else {
        c->cpsr &= ~ARM_CPSR_T;
        c->r[15] = lr & ~3u;
    }
}

int pv_emulate(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    if (hle_run(c->r[15], c)) return 1;                 /* a whole-function hook (hle.c) */
    switch (c->r[15]) {
    case PV_DISABLE: {
        uint32_t old = vcpu_cpsr(v, c);
        c->r[0] = old;
        c->r[1] = old | VCPU_I;
        v->ctl |= VCPU_I;
        c->r[15] = c->r[14];
        return 1;
    }
    case PV_RESTORE:
        restore(v, c, bus);
        return 1;
    case PV_IF_DISABLE: {
        uint32_t old = vcpu_cpsr(v, c);
        c->r[0] = old & (VCPU_I | VCPU_F);
        c->r[1] = old | (VCPU_I | VCPU_F);
        v->ctl |= (VCPU_I | VCPU_F);
        bx_lr(c);
        return 1;
    }
    case PV_IF_RESTORE: {
        uint32_t old = vcpu_cpsr(v, c);
        c->r[1] = old & ~(VCPU_I | VCPU_F);
        c->r[0] = c->r[1] | c->r[0];
        vcpu_emu_priv(v, c, MSR_CPSR_C_R0, bus);
        bx_lr(c);
        return 1;
    }
    case PV_IRQ_ENABLED:
        c->r[0] = vcpu_irq_enabled(v) ? 1u : 0u;
        c->r[1] = 1u;
        bx_lr(c);
        return 1;
    case PV_IN_INT: {
        uint32_t mode = v->mode & VCPU_MODE_MASK;
        c->r[1] = mode;
        set_cmp_flags(c, mode, mode == VCPU_FIQ ? VCPU_FIQ : VCPU_IRQ);
        c->r[0] = (mode == VCPU_FIQ || mode == VCPU_IRQ) ? mode : 0u;
        bx_lr(c);
        return 1;
    }
    case PV_IF_DISABLE_PTR: {
        uint32_t old = vcpu_cpsr(v, c);
        uint32_t saved = old & (VCPU_I | VCPU_F);
        if (bus->write(bus->ctx, c->r[0], 4, saved)) return 0;
        c->r[2] = saved;
        c->r[1] = old | (VCPU_I | VCPU_F);
        v->ctl |= (VCPU_I | VCPU_F);
        bx_lr(c);
        return 1;
    }
    case PV_IF_DISABLE_FULL: {
        uint32_t old = vcpu_cpsr(v, c);
        c->r[0] = old;
        c->r[1] = old | (VCPU_I | VCPU_F);
        v->ctl |= (VCPU_I | VCPU_F);
        bx_lr(c);
        return 1;
    }
    case PV_RB_IRQ_SAVE: {
        uint32_t old = vcpu_cpsr(v, c);
        c->r[0] = old;
        c->r[3] = old | VCPU_I;
        v->ctl |= VCPU_I;
        bx_lr(c);
        return 1;
    }
    case PV_RB_IRQ_OFF: {
        uint32_t old = vcpu_cpsr(v, c);
        c->r[3] = old | VCPU_I;
        v->ctl |= VCPU_I;
        bx_lr(c);
        return 1;
    }
    case PV_RB_IRQ_ON: {
        uint32_t old = vcpu_cpsr(v, c);
        c->r[3] = old & ~VCPU_I;
        v->ctl &= ~VCPU_I;
        bx_lr(c);
        return 1;
    }
    case PV_CL_RESTORE:
        /* The control-byte-only semantics come from the one place that
         * implements them, so the stub and this path cannot drift. */
        vcpu_emu_priv(v, c, MSR_CPSR_C_R0, bus);
        bx_lr(c);
        return 1;
    case PV_CL_DISABLE:
        c->r[0] = vcpu_cpsr(v, c);                      /* mrs r0, CPSR */
        vcpu_emu_priv(v, c, MSR_CPSR_C_93, bus);        /* mode, I and F together */
        bx_lr(c);
        return 1;
    case PV_SYS_ENTER:
        c->r[2] = vcpu_cpsr(v, c);                      /* mrs r2, CPSR */
        if (vcpu_emu_priv(v, c, MSR_CPSR_C_93, bus) != ARM_EMU_OK) return 0;
        c->r[15] = 0x0802dcb0u;
        return 1;
    case PV_SYS_ENABLE:
        if (vcpu_emu_priv(v, c, MSR_CPSR_C_13, bus) != ARM_EMU_OK) return 0;
        c->r[14] = 0x0802dcd8u;
        c->r[15] = 0x0802cf08u;
        return 1;
    default:
        return 0;
    }
}

int pv_trap(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus) {
    if (hle_run(c->r[15], c)) return 1;                 /* a whole-function hook (hle.c) */
    uint32_t pc = c->r[15];
    if (pc >= PV_RESTORE && pc < PV_RESTORE + sizeof stub_restore) {
        uint32_t w = stub_restore[(pc - PV_RESTORE) / 4u];
        if (w == TRAP_MODE) {                           /* V is unchanged */
            restore(v, c, bus);
            return 1;
        }
        if (w == TRAP_DELIVER) {                        /* V is in v (pv_sync_in): flags remain */
            c->cpsr = (c->cpsr & ~CPSR_FLAGS) | (c->r[0] & CPSR_FLAGS);
            c->r[15] = c->r[14];
            return 1;
        }
    }
    if (pc == PV_IF_RESTORE + 19u * 4u) {
        vcpu_emu_priv(v, c, MSR_CPSR_C_R0, bus);
        bx_lr(c);
        return 1;
    }
    if (pc == PV_IF_RESTORE + 22u * 4u || pc == PV_RB_IRQ_ON + 14u * 4u) {
        bx_lr(c);
        return 1;
    }
    /* The Classic pair. Each stub traps with its own flags and registers
     * already put back, so the arms only have to finish the CPSR write.
     * V is unchanged at a mode arm, and already written at a deliver arm,
     * where pv_sync_in has carried it into v. */
    if (pc == PV_CL_RESTORE + 19u * 4u) {               /* TRAP_CLR_MODE */
        vcpu_emu_priv(v, c, MSR_CPSR_C_R0, bus);
        bx_lr(c);
        return 1;
    }
    if (pc == PV_CL_DISABLE + 20u * 4u) {               /* TRAP_CL_MODE */
        vcpu_emu_priv(v, c, MSR_CPSR_C_93, bus);        /* r0 already holds the old CPSR */
        bx_lr(c);
        return 1;
    }
    if (pc == PV_CL_RESTORE + 22u * 4u || pc == PV_CL_DISABLE + 23u * 4u) {
        bx_lr(c);
        return 1;
    }
    return 0;
}

void pv_sync_in(struct vcpu *v) {
    if (!g_page) return;
    v->ctl = (v->ctl & ~VCPU_CTL_MASK) | (g_page[PV_V] & VCPU_CTL_MASK);
}

void pv_sync_out(const struct vcpu *v, uint32_t pending) {
    if (!g_page) return;
    g_page[PV_V] = v->mode | v->ctl;
    g_page[PV_P] = pending;
}
