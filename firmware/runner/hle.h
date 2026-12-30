/* Whole-function hooks: guest functions replaced by native ones.
 *
 * The runner can redirect a guest function's entry into a host page (pv.c
 * does it for the two interrupt-mask functions). A hook here goes one step
 * further: the host page holds a trap that runs a native implementation of
 * the whole function, with the guest's registers, and returns to the guest's
 * lr. That is the only shape of acceleration that pays here — a measurement
 * of the mask pair showed that replacing one instruction inside a hot
 * function costs more than it saves, while removing the body of a function
 * that runs thousands of times a second does not.
 *
 * Nothing is hooked unless HLE names it, and only when the entry's first
 * words are the recorded ones: a wrong hook corrupts guest memory silently,
 * and a default run must be unchanged. See hle.c.
 */
#ifndef HLE_H
#define HLE_H
#include <stddef.h>
#include <stdint.h>
#include "armemu.h"

/* Patch the enabled hooks (HLE=<name>[,<name>...]) into the loaded image and
 * write their traps into the host page. image is the firmware at guest
 * address 0; words is its length in words. Call it after pv_patch(), before
 * the guest runs. Returns how many functions were replaced. */
int hle_patch(uint32_t *image, size_t words);

/* The guest is at pc, which may be a hook trap: run the native function with
 * c's registers and set the return address. Returns 1 when it was a hook, 0
 * when pc is not one (the caller then handles it as before). */
int hle_run(uint32_t pc, struct arm_cpu *c);

/* The trap word of hook slot i (0 for a slot with no hook). The owner of the
 * host page (pv.c) writes them at PV_HLE + 8 * i; keeping the page out of
 * this file lets the dispatcher run in a host test with no page mapped. */
uint32_t hle_trap_word(unsigned i);

/* Sync the Classic output-level hook's cached attenuation after the host
 * restores or resets volume outside Audio_SetOutputLevel. */
void hle_classic_volume_sync(uint32_t cb);

/* Number of slots the page reserves for hooks. */
#define HLE_SLOTS 16
#endif
