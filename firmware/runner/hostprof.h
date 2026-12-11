/* Copyright (c) spirk0.
 * Derived from native-runner in retailos-y1 (GPL-2.0):
 *   https://github.com/spirk0/retailos-y1
 * This file remains GPL-2.0. See the repository LICENSE and
 * licenses/THIRD-PARTY.md. */
/* Sampling profile of the runner's own code (HOSTPROF=1). See hostprof.c. */
#ifndef HOSTPROF_H
#define HOSTPROF_H
#include <stdint.h>

void hostprof_start(void);
void hostprof_print(void);
void hostprof_jit_range(uint32_t lo, uint32_t hi);   /* the JIT code buffer: its own bucket */

#endif
