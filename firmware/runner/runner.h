/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* native-runner: run the iPod 5G (PP502x) firmware natively on an ARMv7 host.
 *
 * The host CPU executes the guest's ARM code directly, in a user-mode
 * process. Guest RAM is mapped at the guest's own addresses. Everything the
 * host CPU cannot do for the guest arrives as a signal: cpu.c handles it,
 * with the machine in machine.c (memory map, loader) and the device models
 * in dev_*.c.
 */
#ifndef RUNNER_H
#define RUNNER_H

#include <stdint.h>
#include <stdio.h>
#include <stddef.h>

/* Guest physical map (PP5022) */
#define GUEST_DRAM_BASE   0x10000000u
#define GUEST_DRAM_SIZE   0x04000000u   /* 64 MB */
#define GUEST_IRAM_BASE   0x40000000u
#define GUEST_IRAM_SIZE   0x00020000u   /* 128 KB */

/* Exit status of a runner that was asked for a Rockbox build whose own
 * /.rockbox-<id> folder is not on the disk. The front end shows it as a
 * message; the build is never started on the stock /.rockbox. */
#define RUNNER_EXIT_FORK_ROOT 78

struct runner;

struct runner *runner_create(void);
int  runner_load_osos(struct runner *r, const char *path);
int  runner_load_disk(struct runner *r, const char *path);
/* VDISK=<folder>: the disk from a folder (see machine.c). Returns 0 on success. */
int  runner_open_vdisk(struct runner *r);
void runner_run(struct runner *r);          /* never returns until exit */
void runner_destroy(struct runner *r);

#endif
