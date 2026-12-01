// SPDX-License-Identifier: GPL-2.0
/*
 * y2_udebug: set the kernel's user_debug level at run time.
 *
 * The Y2 boot image passes user_debug=31 on the kernel command line, so the
 * kernel writes a full report (registers, page tables, code) for every
 * signal a user program takes from a fault or an undefined instruction.
 * The iPod runtime takes such signals as its normal way of entering the
 * runtime from guest code, thousands of times a second, and each report
 * costs about 150 us. This module lowers the level without rebuilding or
 * reflashing the boot image. The change lasts until the next boot.
 *
 * user_debug is not exported, so its address is found in the code that
 * reads it: the caller passes the addresses of two kernel functions that
 * test user_debug (fn_a, fn_b, from /proc/kallsyms). The addresses each
 * function's first 128 instructions refer to (literal loads and movw/movt
 * pairs) are searched for a kernel address whose word holds the current
 * level (expect, default 31). The address is used only when both
 * functions reference it, so a coincidental literal is never written.
 *
 * Parameters: fn_a, fn_b (hex addresses), expect (current level), level
 * (new level, default 0), apply (0: report only; 1: write).
 * The module always returns -ECANCELED from init, so it never stays loaded
 * (this kernel cannot unload modules); the result is in the kernel log.
 */
#include <linux/module.h>
#include <linux/kernel.h>

static unsigned long fn_a, fn_b;
static unsigned int expect = 31, level, apply;
module_param(fn_a, ulong, 0);
module_param(fn_b, ulong, 0);
module_param(expect, uint, 0);
module_param(level, uint, 0);
module_param(apply, uint, 0);

#define SCAN_INSNS 128

/* Collect up to max addresses referenced by fn whose word equals want.
 * Addresses are taken from pc-relative literal loads ("ldr rN, [pc, #imm]")
 * and from movw/movt pairs into the same register (an ARMv7 kernel builds
 * most addresses that way). */
static int scan(unsigned long fn, unsigned int want, unsigned long *out, int max)
{
	const u32 *insn = (const u32 *)fn;
	u32 lo[16] = { 0 };
	int n = 0, i;

	for (i = 0; i < SCAN_INSNS && n < max; i++) {
		u32 w = insn[i];
		unsigned int rd = (w >> 12) & 15;
		unsigned long target;

		if ((w & 0x0f7f0000) == 0x051f0000) {		/* ldr rN, [pc, #+/-imm12] */
			unsigned long lit = fn + i * 4 + 8;

			lit = (w & (1u << 23)) ? lit + (w & 0xfff) : lit - (w & 0xfff);
			target = *(const unsigned long *)lit;
		} else if ((w & 0x0ff00000) == 0x03000000) {	/* movw rd, #imm16 */
			lo[rd] = ((w >> 4) & 0xf000) | (w & 0xfff);
			continue;
		} else if ((w & 0x0ff00000) == 0x03400000) {	/* movt rd, #imm16 */
			target = (((w >> 4) & 0xf000) | (w & 0xfff)) << 16 | lo[rd];
		} else {
			continue;
		}
		if (target < PAGE_OFFSET || (target & 3))
			continue;
		if (*(const unsigned int *)target == want)
			out[n++] = target;
	}
	return n;
}

static int __init y2_udebug_init(void)
{
	unsigned long a[8], b[8], found = 0;
	int na, nb, i, j, matches = 0;

	if (fn_a < PAGE_OFFSET || fn_b < PAGE_OFFSET) {
		pr_err("y2_udebug: fn_a and fn_b must be kernel addresses\n");
		return -EINVAL;
	}
	na = scan(fn_a, expect, a, 8);
	nb = scan(fn_b, expect, b, 8);
	for (i = 0; i < na; i++)
		for (j = 0; j < nb; j++)
			if (a[i] == b[j] && a[i] != found) {
				found = a[i];
				matches++;
			}
	if (matches != 1) {
		pr_err("y2_udebug: %d common candidates (%d/%d); nothing written\n", matches, na, nb);
		return -ECANCELED;
	}
	pr_info("y2_udebug: user_debug at %px = %u\n", (void *)found, *(unsigned int *)found);
	if (apply) {
		WRITE_ONCE(*(unsigned int *)found, level);
		pr_info("y2_udebug: user_debug set to %u until the next boot\n", level);
	}
	return -ECANCELED;
}
module_init(y2_udebug_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lower the kernel's user_debug level at run time");
