/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* Sampling profile of the runner's own code (HOSTPROF=1). See hostprof.c. */
#ifndef HOSTPROF_H
#define HOSTPROF_H
#include <stdint.h>

void hostprof_start(void);
void hostprof_print(void);
void hostprof_jit_range(uint32_t lo, uint32_t hi);   /* the JIT code buffer: its own bucket */

#endif
