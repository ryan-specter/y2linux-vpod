/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
#define _GNU_SOURCE
/* CLI entry of the native runner.
 *
 *     runner <osos.bin> <disk.img>
 *
 * Environment: see README.md (RUNNER_TMP, QBOOT_*, MMIO_TRACE, NO_SNAPSHOT,
 * RUNNER_NICE).
 */
#include "runner.h"
#include "prio.h"
#include "s5l8702.h"
#include "video.h"
#include <signal.h>
#include <stdio.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <pthread/qos.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/resource.h>
#include <sched.h>

#define MAX_RELAUNCH 30

/* Guest address ranges that the runner maps at fixed addresses. */
static const struct { unsigned long start, end; } guest_ranges[] = {
    { 0x00000000ul, 0x08000000ul },   /* low window and its bit-26 alias */
    { 0x10000000ul, 0x18000000ul },   /* DRAM and its bit-26 alias */
    { 0x40000000ul, 0x40020000ul },   /* IRAM */
    { 0x90000000ul, 0x94000000ul },   /* DRAM, uncached alias */
};

/* 1 if no host mapping (program, libraries, heap) is in a guest range */
static int guest_ranges_free(void) {
    FILE *f = fopen("/proc/self/maps", "r");
    char line[256];
    int ok = 1;
    const uint32_t *s_starts = NULL, *s_ends = NULL;
    size_t s_cnt = 0;
    if (s5l8702_enabled()) s5l8702_guest_ranges(&s_starts, &s_ends, &s_cnt);
    if (!f) return 1;
    while (fgets(line, sizeof line, f)) {
        unsigned long a, b;
        if (sscanf(line, "%lx-%lx", &a, &b) != 2) continue;
        if (s5l8702_enabled()) {
            for (size_t i = 0; i < s_cnt; i++)
                if (a < s_ends[i] && b > s_starts[i]) ok = 0;
        } else {
            for (unsigned i = 0; i < sizeof guest_ranges / sizeof guest_ranges[0]; i++)
                if (a < guest_ranges[i].end && b > guest_ranges[i].start) ok = 0;
        }
    }
    fclose(f);
    return ok;
}

/* The firmware's exception vectors live in guest page 0. Mapping them at
 * address 0 needs vm.mmap_min_addr=0; the runner is root on this appliance,
 * so it asks for the setting itself. When the write fails, the mapping fails
 * too and page 0 keeps running interpreted (machine.c says so at boot). */
static void allow_page0(void) {
#ifdef __linux__
    FILE *f = fopen("/proc/sys/vm/mmap_min_addr", "w");
    if (!f) return;
    fputs("0\n", f);
    fclose(f);
#endif
}

#include "media.h"

/* VPOD_PEEK=addr[,addr...] prints the word at each guest address when the run
 * stops, whatever stops it. The machine maps guest DRAM at 0x08000000 in this
 * process, so the firmware's own globals can be read at the end of a boot
 * without a debugger: it is how a run states what a registry holds instead of
 * implying it from the picture on the panel. */
static void peek_guest(void) {
    const char *env = getenv("VPOD_PEEK");
    char *copy, *tok;

    if (!env) return;
    copy = strdup(env);
    for (tok = strtok(copy, ","); tok; tok = strtok(NULL, ",")) {
        uint32_t addr = (uint32_t)strtoul(tok, NULL, 0);
        uint8_t *p = s5l8702_ram_ptr(addr, 4);
        if (!p) { fprintf(stderr, "peek 0x%08x: outside modelled memory\n", addr); continue; }
        fprintf(stderr, "peek 0x%08x = 0x%08x\n", addr, *(uint32_t *)(void *)p);
    }
    free(copy);
}

/* Web: the page hands its settings over as --env=K=V arguments, applied
 * after the C environment exists (the JS ENV object only seeds environ,
 * and a putenv from JS is lost to that seed). */
static void apply_web_env(int argc, char **argv) {
#ifdef __EMSCRIPTEN__
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strncmp(a, "--env=", 6)) continue;
        char *pair = strdup(a + 6);
        char *eq = strchr(pair, '=');
        if (eq) {
            *eq = 0;
            setenv(pair, eq + 1, 1);
        }
        free(pair);
    }
#endif
}

int main(int argc, char **argv) {
    setbuf(stderr, NULL);
    apply_web_env(argc, argv);
    media_init();       /* the movie identity's owner: see media.h */
    /* The guest writes its DAC output to stdout when the front end supplies an
     * audio sink. If that sink is closed or replaced (aplay exits, a route is
     * switched), the pipe write raises SIGPIPE; the default action would kill
     * the runner and look like the guest crashed at the first track. The sink
     * is best-effort by design, so ignore it here as frameout already does for
     * its frame pipe; dev_i2s treats EPIPE/EAGAIN as dropped samples. */
    signal(SIGPIPE, SIG_IGN);
    /* The host clock reads the ARM virtual counter. Its offset is per core,
     * and the guest firmware programs a large one: a thread that migrated to
     * another core saw the counter jump by years, so guest timer deadlines
     * landed in the far future and the firmware slept through its menus.
     * One core for the whole run keeps the virtual counter continuous.
     *
     * Which core: the lowest one the front end allows above CPU 0. CPU 0 is
     * where the handheld delivers the Wi-Fi, Bluetooth, storage and system
     * timer interrupts, so a guest pinned there loses its audio deadline to
     * interrupt work whenever anything else on the handheld is busy. The
     * front end already narrows the mask to CPUs 1 and up (podium-emulator
     * guest_schedule()); a runner started alone keeps the whole mask and the
     * same rule picks core 1. RUNNER_CPU names a core for a measurement. */
    int core = 0;
#ifdef __linux__
    cpu_set_t set;
    if (sched_getaffinity(0, sizeof set, &set) == 0) {
        int fallback = -1;
        for (int i = 0; i < CPU_SETSIZE; i++) {
            if (!CPU_ISSET(i, &set))
                continue;
            if (fallback < 0)
                fallback = i;
            if (i > 0) {
                core = i;
                break;
            }
        }
        if (core == 0 && fallback > 0)
            core = fallback;
    }
    if (getenv("RUNNER_CPU"))
        core = atoi(getenv("RUNNER_CPU"));
    CPU_ZERO(&set);
    CPU_SET(core, &set);
    if (sched_setaffinity(0, sizeof set, &set)) perror("runner: sched_setaffinity");
#endif
    fprintf(stderr, "runner: core %d\n", core);
    allow_page0();
    if (argc < 2) {
        fprintf(stderr, "usage: %s <osos.bin> [disk.img]\n", argv[0]);
        return 2;
    }
    s5l8702_detect_at_startup(argv[1]);
    /* The host loader puts the program and its libraries at random addresses.
     * If one of them is in a guest range (including 0x38000000..0x40000000),
     * start again for a new layout before reserving the peripheral window.
     * Web: no /proc/self/maps and no exec to relaunch with; linear memory is
     * private to this instance, so there is nothing to collide with. */
#ifndef __EMSCRIPTEN__
    if (!guest_ranges_free()) {
        const char *e = getenv("RUNNER_RELAUNCH");
        int n = e ? atoi(e) : 0;
        char num[16];
        if (n >= MAX_RELAUNCH) {
            fprintf(stderr, "runner: a host mapping uses a guest address range after %d starts\n", n);
            return 1;
        }
        snprintf(num, sizeof num, "%d", n + 1);
        setenv("RUNNER_RELAUNCH", num, 1);
#ifdef __APPLE__
        char exe[4096];
        uint32_t exe_sz = sizeof exe;
        if (_NSGetExecutablePath(exe, &exe_sz) == 0) execv(exe, argv);
#else
        execv("/proc/self/exe", argv);
#endif
        perror("runner: execv");
        return 1;
    }
#endif
    fprintf(stderr, "main: s5l8702=%d machine=%s\n", s5l8702_enabled(), getenv("VPOD_MACHINE") ? getenv("VPOD_MACHINE") : "(unset)");
    if (s5l8702_enabled()) {
        video_set_sink(s5l8702_video_write_rgb565);
        video_set_yuv_sink(s5l8702_video_write_yuv);
        video_set_host_hook(s5l8702_video_set_decoder_active);
        /* Reserve the device window before any large allocation can grow the
         * heap into it; a guest MMIO access must trap, never hit host memory. */
        if (s5l8702_reserve_peripherals() != 0) return 1;
    }
    /* The platform's service limit (RLIMIT_NICE 0) clamps every negative nice
     * to zero without an error, so prio.h's -10 had never applied on this
     * handheld and the guest shared its core at the weight of an SSH command.
     * Root may raise the limit; a runner started by the front end inherits it
     * from podium-emulator's guest_schedule(). */
    int nice = runner_nice_value(getenv("RUNNER_NICE"));
#ifdef RLIMIT_NICE
    struct rlimit nl = { 20, 20 };
    if (setrlimit(RLIMIT_NICE, &nl)) perror("runner: setrlimit RLIMIT_NICE");
#endif
#ifdef __APPLE__
    /* Darwin refuses a negative nice to an ordinary user. The interactive
     * class keeps the guest on the fast cores and shortens its timer slack. */
    if (nice < 0) pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#else
    if (setpriority(PRIO_PROCESS, 0, nice)) perror("runner: setpriority");
#endif
    fprintf(stderr, "runner: nice %d\n", nice);
    struct runner *r = runner_create();
    /* the disk first: a snapshot fits only its layout */
    int disk = 0;
    if (getenv("VDISK"))
        disk = runner_open_vdisk(r);
    else if (argc > 2)
        disk = runner_load_disk(r, argv[2]);
    if (disk == RUNNER_EXIT_FORK_ROOT) {
        fprintf(stderr, "runner: this Rockbox build has no /%s folder on the vPod drive; "
                        "not starting it on the stock /.rockbox\n",
                getenv("ROCKBOX_ROOT") ? getenv("ROCKBOX_ROOT") : ".rockbox-<id>");
        return RUNNER_EXIT_FORK_ROOT;
    }
    if (disk != 0) {
        if (getenv("VDISK")) fprintf(stderr, "runner: cannot build the disk from %s\n", getenv("VDISK"));
        else perror("runner: open disk");
        return 1;
    }
    fprintf(stderr, "main: disk=%d argc=%d argv1=%s\n", disk, argc, argv[1] ? argv[1] : "(none)");
    if (runner_load_osos(r, argv[1]) != 0) { perror("runner: load osos"); return 1; }
    atexit(peek_guest);
    runner_run(r);
    return 0;
}
