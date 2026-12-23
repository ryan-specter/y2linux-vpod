/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* Paravirtual interrupt masking: the firmware's interrupt mask functions run
 * natively without a trap. See pv.c. */
#ifndef PV_H
#define PV_H
#include <stddef.h>
#include <stdint.h>
#include "armemu.h"
#include "vcpu.h"

#define PV_BASE             0x21000000u /* host page: shadow state and stubs (between NOR and IRAM) */
#define PV_DISABLE          (PV_BASE + 0x100u)
#define PV_RESTORE          (PV_BASE + 0x140u)
#define PV_MASK_SAVE        (PV_BASE + 0x180u)  /* the run-on-system-stack mask pair */
#define PV_HLE              (PV_BASE + 0x200u)  /* whole-function hooks (hle.c) */
#define PV_HLE_COUNT        64                  /* traps of 8 bytes each */
#define PV_IF_DISABLE       (PV_BASE + 0x400u)  /* mrs r1,cpsr; and r0,r1,#0xc0; orr r1,#0xc0; msr; bx lr */
#define PV_IF_RESTORE       (PV_BASE + 0x480u)  /* mrs r1,cpsr; bic #0xc0; orr r0,r1,r0; msr; bx lr */
#define PV_IRQ_ENABLED      (PV_BASE + 0x500u)  /* mrs r0,cpsr; mov r1,#1; bic r0,r1,r0,lsr #7; bx lr */
#define PV_IN_INT           (PV_BASE + 0x580u)  /* mode==FIQ||IRQ helper returning mode or 0 */
#define PV_IF_DISABLE_PTR   (PV_BASE + 0x600u)  /* disable I+F, store old I|F to *r0 */
#define PV_IF_DISABLE_FULL  (PV_BASE + 0x680u)  /* mrs r0,cpsr; orr r1,r0,#0xc0; msr cpsr_c,r1; bx lr */
#define PV_RB_IRQ_SAVE      (PV_BASE + 0x700u)  /* mrs r0,cpsr; orr r3,r0,#0x80; msr cpsr_c,r3; bx lr */
#define PV_RB_IRQ_OFF       (PV_BASE + 0x780u)  /* mrs r3,cpsr; orr r3,r3,#0x80; msr cpsr_c,r3; bx lr */
#define PV_RB_IRQ_ON        (PV_BASE + 0x800u)  /* mrs r3,cpsr; bic r3,r3,#0x80; msr cpsr_c,r3; bx lr */
#define PV_CL_RESTORE       (PV_BASE + 0x880u)  /* msr cpsr_c,r0; mov pc,lr */
#define PV_CL_DISABLE       (PV_BASE + 0x900u)  /* mrs r0,cpsr; msr cpsr_c,#0x93; mov pc,lr */
#define PV_SYS_ENTER        (PV_BASE + 0x980u)  /* mrs r2,cpsr; msr cpsr_c,#0x93 (RepriseOS Classic syscall entry) */
#define PV_SYS_ENABLE       (PV_BASE + 0x9a0u)  /* msr cpsr_c,#0x13; bl dispatcher (RepriseOS Classic) */

/* Map the page and write the stubs. Returns 0 on success. */
int pv_init(void);

/* Write the whole-function hook traps (hle.c) into the page. Called by
 * hle_patch() once the enabled hooks are known. */
void pv_hle_install(void);

/* 1 after pv_init() succeeded */
int pv_active(void);

/* Redirect the firmware's interrupt mask functions in image (the firmware
 * at guest address 0) to the stubs, if their words are the expected ones.
 * Call it before priv_patch(). Returns the number of functions redirected. */
int pv_patch(uint32_t *image, size_t words);

/* Scan image[0..words) for standard ARM leaf CPSR interrupt-mask helpers and
 * redirect each exact opcode match to its native shadow-state stub. Call before
 * priv_patch(). Returns the number of functions redirected. */
int pv_patch_scan(uint32_t *image, size_t words);

/* 1 if pc is a paravirtual stub entry point */
int pv_is_entry(uint32_t pc);

/* 1 if pc is in the page */
int pv_in_page(uint32_t pc);

/* Handler side (JIT, interpreter): c->r[15] is in the page. If it is a stub
 * entry, emulate the original function on the virtual CPU and return to lr:
 * returns 1. Inside a stub, only native code can continue: returns 0. */
int pv_emulate(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus);

/* A trap of a stub in native code (c->r[15] is the trap word): finish the
 * function on the virtual CPU and return to lr. Returns 1 if pc was one.
 * After it, an enabled pending interrupt is due. */
int pv_trap(struct vcpu *v, struct arm_cpu *c, const struct arm_bus *bus);

/* Handler entry: the I, F and A bits that the stubs changed in native code
 * go into the virtual CPU of the core that ran natively. */
void pv_sync_in(struct vcpu *v);

/* Handler exit: v is the virtual CPU of the core that runs natively next.
 * pending: the CPSR mask bits of its active lines (0x80 IRQ, 0x40 FIQ): a
 * stub that enables one of them traps, so that the handler delivers it. */
void pv_sync_out(const struct vcpu *v, uint32_t pending);

#endif
