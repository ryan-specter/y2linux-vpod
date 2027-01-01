/* Derived from the native runner of retailos-y1, Copyright (c) spirk0,
 * licensed under the GNU General Public License version 2
 * (licenses/GPL-2.0.txt). Modified for vPod since 2026-12-01; each change
 * and its date are in this repository's history. Third-party notices:
 * licenses/THIRD-PARTY.md. */
/* Guest CPU glue.
 *
 * The guest (ARMv4T/ARMv5 firmware) runs natively in this user-mode process.
 * What the host CPU cannot do for it arrives here as a signal:
 *
 *   SIGILL   a privileged instruction (MRS/MSR, exception return) or a
 *            semihosting call. The loader replaced it with a trap word
 *            (privtrap.h).
 *   SIGSEGV  a data access to a device register or to guest page 0, or an
 *   SIGBUS   instruction fetch in page 0, which the host cannot map (the
 *            code then runs through an alias of the same memory).
 *   SIGALRM  a periodic check of the guest timers, so that an interrupt
 *            arrives while the guest runs code that does not trap.
 *
 */
#define _GNU_SOURCE
#include "machine.h"
#include "runner.h"
#include "dev.h"
#include "interp.h"
#include "jit.h"
#include "privtrap.h"
#include "pv.h"
#include "hostprof.h"
#include "timeconv.h"
#include "frameout.h"
#include "s5l8702.h"
#include "video.h"
#include <signal.h>
#include <poll.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
/* Park the worker for a few hundred microseconds to a few milliseconds. The
 * futex wait blocks the thread without burning CPU; a browser that refuses a
 * non-shared futex falls back to a timed spin. */
EM_JS(void, vpod_web_park, (int wait_us), {
    var ms = wait_us / 1000;
    if (ms > 0.5) {
        try { Atomics.wait(new Int32Array(new ArrayBuffer(4)), 0, 0, Math.ceil(ms)); return; } catch (e) {}
    }
    var until = performance.now() + ms;
    while (performance.now() < until) {}
});
#endif
#include "usb_bridge.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>
#include <sys/mman.h>

#ifdef __APPLE__
#include <sys/event.h>
#include <fcntl.h>
/* Darwin has poll() but not ppoll(). poll() rounds every wait up to a whole
 * millisecond and Darwin stretches it further, so the guest's 1 kHz timer lost
 * ticks. A kqueue timer marked critical ends on time. Serves the two
 * descriptors and the bounded wait of sleep_until_irq(); falls back to poll(). */
static int vpod_ppoll(struct pollfd *fds, nfds_t nfds, const struct timespec *ts,
                      const sigset_t *sigmask) {
    (void)sigmask;
    static int kq = -1;
    long us = ts ? (long)ts->tv_sec * 1000000L + ts->tv_nsec / 1000 : -1;
    if (kq < 0 && (kq = kqueue()) >= 0) fcntl(kq, F_SETFD, FD_CLOEXEC);
    if (kq >= 0 && nfds <= 2 && us > 0) {
        struct kevent ch[3], ev[3];
        for (nfds_t i = 0; i < nfds; i++) {
            fds[i].revents = 0;
            EV_SET(&ch[i], fds[i].fd, EVFILT_READ, EV_ADD | EV_ONESHOT, 0, 0, (void *)(uintptr_t)i);
        }
        EV_SET(&ch[nfds], 1, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_USECONDS | NOTE_CRITICAL, us, NULL);
        int n = kevent(kq, ch, (int)nfds + 1, ev, (int)nfds + 1, NULL);
        if (n < 0) return n;
        int ready = 0, failed = 0;
        for (int i = 0; i < n; i++) {
            if (ev[i].flags & EV_ERROR) failed = 1;
            else if (ev[i].filter == EVFILT_READ) {
                fds[(uintptr_t)ev[i].udata].revents = (ev[i].flags & EV_EOF) ? POLLHUP : POLLIN;
                ready++;
            }
        }
        if (!failed) return ready;
    }
    return poll(fds, nfds, us < 0 ? -1 : (int)((us + 999) / 1000));
}
#define ppoll(fds, nfds, ts, sigmask) vpod_ppoll((fds), (nfds), (ts), (sigmask))
#endif

#define TICK_US             1000u   /* period of the asynchronous timer check */
#define STATUS_PERIOD_US    2000000u
#define HOUSEKEEP_PERIOD_US 8000u   /* Key input and frame output: 8 ms aligns cleanly as 2x of the
                                     * 16 ms (60 Hz) frame compose gate, eliminating 10 ms vs 16 ms
                                     * beat jitter while bounding key latency under 8 ms. */
#define SLEEP_MAX_US        2000u   /* longest wait step of a sleeping core */
#define SLEEP_MIN_US        50u
#define RING_SIZE           64
#define RUNAHEAD_IDLE       1024    /* stop after this many instructions that would run natively */
#define RUNAHEAD_MAX        200000  /* most instructions in one handler */
#define TIMER_CHECK_INSNS   128     /* guest instructions between two checks inside a handler.
                                     * Interrupt delivery cannot wait longer: it is what
                                     * lets a guest's DMA complete. Measured: at 512 and
                                     * 1024 the guest stopped answering and the platform
                                     * rebooted, so this stride stays <= 256. */
/* The stride above is the default; CHECK_INSNS changes it for one run so the
 * cost of a check can be measured against the frame rate without a rebuild.
 * It is a measurement switch, not a tuning knob: a stride the guest's DMA or
 * timer path cannot tolerate shows up as a stall, not as a slower guest. */
static uint32_t g_check_insns = TIMER_CHECK_INSNS;
/* Interrupt delivery still happens every g_check_insns instructions; the
 * expensive part of a check (host clock read, timer tick, COP slice) runs
 * once every this many checks. Measured on the player: a check costs about
 * 2.5 us, which capped interpreted handler code near 20 M instructions/s.
 * TIMER_TICK_EVERY overrides the count for measurement. */
#define TIMER_TICK_EVERY_DEFAULT 8
static uint32_t g_tick_every = TIMER_TICK_EVERY_DEFAULT;
/* Guest time is the host clock minus the parts of it that are not guest time
 * (see credit_at()). A fixed cost per interpreted instruction was wrong: the
 * interpreter runs far slower than 250 M instructions/s, so 4 ns each made the
 * guest clock lag real time by seconds, and a timer deadline set from it
 * landed in the future and parked the firmware in its sleep loop. */
#define CALIBRATE_TRAPS     2000
#define PAGE0_END           0x2000u /* the host cannot map guest page 0 */

static struct vcpu g_vcpu;
static struct arm_cpu g_start;
static uint64_t g_stolen_ns;        /* host time that is not guest time */
static uint64_t g_lag_ref;          /* lag already made up by catch_up() */
static uint64_t g_frozen_at;        /* host time (ns) at handler entry, 0 while the guest runs */
static uint64_t g_credit_ns;        /* host time up to which guest time is accounted */
static uint64_t g_kernel_ns;        /* calibrated: kernel time of one signal round trip */
static uint64_t g_n_trap, g_n_interp, g_n_exec, g_n_irq, g_n_sleep, g_n_stop;
static int g_in_handler;
static uint64_t g_time0;

/* TASKLOG=1 (debug): log each guest task the first time it runs. The
 * retailOS kernel keeps the current task at CURRENT_TASK. */
#define CURRENT_TASK 0x1081db00u
#define MAX_TASKS    128
static int g_tasklog;
static uint32_t g_tasks[MAX_TASKS], g_n_tasks, g_last_task;

static void task_check(void) {
    uint32_t t, w[8];
    if (mach_mem_read(CURRENT_TASK, 4, &t) || t == g_last_task) return;
    g_last_task = t;
    for (uint32_t i = 0; i < g_n_tasks; i++) if (g_tasks[i] == t) return;
    if (g_n_tasks < MAX_TASKS) g_tasks[g_n_tasks++] = t;
    for (int i = 0; i < 8; i++) mach_mem_read(t + 4u * (uint32_t)i, 4, &w[i]);
    fprintf(stderr, "task: #%u %08x first at guest %llu us: %08x %08x %08x %08x %08x %08x %08x %08x\n",
            g_n_tasks, t, (unsigned long long)(cpu_guest_time_us() - g_time0),
            w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
}
static int g_jit_on;
static uint32_t g_idle_limit = RUNAHEAD_IDLE;
/* How many device-touching JIT batches one handler may run before returning
 * to native code. 1 is the measured baseline; a larger value amortises the
 * signal round trip while still checking timers and IRQs every 128 guest
 * instructions inside the loop. */
static uint32_t g_slow_batches = 1;

static struct { uint32_t pc, addr; int sig; } g_ring[RING_SIZE];
static unsigned g_ring_i;

/* PROFILE=1: exact guest pcs at timer signals, traps and JIT checks, each in
 * its own histogram. Trap samples are kept apart from tick samples: during a
 * trap storm the trap samples would hide where the running code spends its
 * time. JIT samples are taken every 16 timer checks (2048 guest instructions)
 * in run_ahead(), because a tick signal does not arrive while the handler runs
 * the JIT (g_in_handler). */
#define PROF_BINS 8192
static uint32_t g_prof_k[PROF_BINS], g_prof_n[PROF_BINS];
static uint32_t g_prof_fault_k[PROF_BINS], g_prof_fault_n[PROF_BINS];
static uint32_t g_prof_jit_k[PROF_BINS], g_prof_jit_n[PROF_BINS];
static uint32_t g_prof_jit_s;
static int g_prof_on;

/* TRAP_PROF=1: exact fault pcs, signals and fault addresses (diagnostic). */
#define TPROF_BINS 8192
static uint32_t g_tprof_pc[TPROF_BINS], g_tprof_pc_n[TPROF_BINS];
static uint32_t g_tprof_addr[TPROF_BINS], g_tprof_addr_n[TPROF_BINS];
static uint32_t g_tprof_lr[TPROF_BINS], g_tprof_lr_n[TPROF_BINS];
static uint32_t g_tprof_oslr[TPROF_BINS], g_tprof_oslr_n[TPROF_BINS];
static uint32_t g_tprof_op[TPROF_BINS], g_tprof_op_n[TPROF_BINS];
static uint32_t g_tprof_arg[TPROF_BINS], g_tprof_arg_n[TPROF_BINS];
static uint64_t g_tprof_sig[3], g_tprof_total;
static int g_trapprof_on;

/* The guest clock and the profiler read this once or more per check, so it
 * must not be a system call: clock_gettime() costs about 580 ns on this
 * kernel, which was the largest single item in a check. The ARM generic
 * timer's 64-bit count register (CNTVCT, 13 MHz here) is a few instructions
 * and monotonic across suspend, so a difference of two readings is the same
 * kind of interval. CNTFRQ_EL0 gives its frequency; the conversion uses a
 * fixed-point reciprocal so the per-call cost stays a multiply and a shift.
 *
 * Reads of CNTVCT from user mode are only legal when the kernel enables
 * EL0 access; if they are not, the register reads back as a constant. That is
 * detected on the first use by sampling the counter twice and falls back to
 * clock_gettime() for the life of the process, so an unusual host kernel
 * cannot make guest time stand still. */
static uint64_t g_cnt_base_ticks;        /* counter value at the first use */
static uint64_t g_cnt_base_ns;           /* wall time at the first use */
static uint32_t g_cnt_mul_us;            /* us = (delta * mul) >> 32 */
static int g_cnt_state;                  /* 0 unset, 1 counter, -1 system call */

static uint64_t cnt_read(void) {
#if defined(__arm__)
    uint32_t lo, hi;
    __asm__ volatile("mrrc p15, 1, %0, %1, c14" : "=r"(lo), "=r"(hi));
    return ((uint64_t)hi << 32) | lo;
#elif defined(__aarch64__)
    uint64_t v;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v));
    return v;
#else
    return 0;                       /* the host build has no ARM virtual counter */
#endif
}

static uint64_t clock_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

unsigned long long g_cnt_checks;         /* status line: counter reads used */

/* One machine cycle's worth of hits on the counter is enough to prove it
 * moves: at 13-24 MHz a pass through this loop spans thousands of ticks. */
static int cnt_usable(void) {
#if !defined(__arm__) && !defined(__aarch64__)
    return 0;                       /* clock_gettime() is the host clock */
#else
    uint64_t freq = 0;
#if defined(__arm__)
    uint32_t f32 = 0;
    __asm__ volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(f32));
    freq = f32;
#else
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
#endif
    if (freq < 1000000u || freq > 1000000000u) return 0;
    uint64_t a = cnt_read();
    for (int i = 0; i < 10000 && cnt_read() == a; i++) { }
    if (cnt_read() == a) return 0;
    /* Microseconds are the finest unit this counter can honestly give (42-77 ns
     * a tick) and the granularity the guest clock works in, so the scale
     * converts to us and stays inside 32 bits: a scale for nanoseconds would
     * not fit there and the split multiply below would overflow. */
    g_cnt_mul_us = (uint32_t)((((uint64_t)1000000u) << 32) / freq);
    g_cnt_base_ns = clock_now_ns();
    g_cnt_base_ticks = cnt_read();
    return 1;
#endif
}

static uint64_t host_now_ns(void) {
    static uint64_t last_ns;
    uint64_t ns;
    if (!g_cnt_state) g_cnt_state = cnt_usable() ? 1 : -1;
    if (g_cnt_state < 0) {
        ns = clock_now_ns();
    } else {
        g_cnt_checks++;
        /* The counter starts at an arbitrary large value, so only the delta from
         * the base is converted, and without a 128-bit type (this target has
         * none) the multiply is split into halves. */
        uint64_t d = cnt_read() - g_cnt_base_ticks;
        uint64_t hi = d >> 32, lo = d & 0xffffffffu;
        uint64_t us = hi * g_cnt_mul_us + ((lo * g_cnt_mul_us) >> 32);
        ns = g_cnt_base_ns + us * 1000u;
    }
    /* Prevent cross-core CNTVCT skew from causing backward time deltas. */
    if (ns < last_ns) ns = last_ns;
    else last_ns = ns;
    return ns;
}

/* After a snapshot load: guest time continues at the time of the snapshot.
 * The devices keep their deadlines as absolute guest times (DMA, IDE,
 * I2S): with a new start value they never came, and the music stopped. */
void cpu_set_guest_time_us(uint64_t us) {
    g_stolen_ns = host_now_ns() - us * 1000u;
    g_credit_ns = 0;                /* the offset moved: no credit spans it */
    g_lag_ref = 0;                  /* a lag of the previous offset means nothing here */
}

uint64_t cpu_guest_time_us(void) {
    return ns_to_us((g_frozen_at ? g_frozen_at : host_now_ns()) - g_stolen_ns);
}

/* This kernel exposes no vDSO, so clock_gettime() is a system call: about
 * 7 us here. Guest time is read on every timer register access and at every
 * batch boundary, so those reads share one value, refreshed before each batch.
 * A batch is at most TIMER_CHECK_INSNS instructions, so the value is never
 * older than that. Timing that needs finer resolution — audio periods, DMA
 * and disk deadlines — keeps calling cpu_guest_time_us(). */
static uint64_t g_now_us;

void cpu_refresh_guest_time(void) {
    g_now_us = cpu_guest_time_us();
}

uint64_t cpu_guest_time_us_cached(void) {
    return g_now_us;
}

/* Handler entry: guest time stops. The kernel's part of the time since the
 * last handler exit is not guest time either. */
static void freeze(void) {
    g_frozen_at = host_now_ns();
    g_credit_ns = g_frozen_at;
    g_stolen_ns += g_kernel_ns;
}

/* Handler exit. The handler time is not guest time; the interpreted
 * instructions in it were credited with credit(). */
static uint64_t g_ns_handler, g_ns_sleep, g_n_handler;    /* for the status line */
static uint64_t g_ns_catchup;                               /* guest time that catch_up() added */
static uint64_t g_ns_cop;                                   /* host time in cop_slice() */

/* TICK_PROF=1: where a SIGALRM tick's host time goes, in ns per status
 * period, with the number of ticks and traps in it. A tick that costs more
 * host time than its period starves the guest: the guest clock is wall
 * clock minus the handler time, so the sections below are the reason a
 * guest runs slower than real time. Off by default (each timed section
 * costs a clock_gettime() call, about 7 us on this kernel). */
enum { PV_ENTER, PV_TIMERS, PV_COP, PV_IRQ, PV_SCHED, PV_HOUSE, PV_EXIT, PV_TOTAL, PV_SECTIONS };
static uint64_t g_pv_ns[PV_SECTIONS];
static uint64_t g_pv_fns[PV_SECTIONS];                /* the same sections of a trap handler */
static uint64_t g_pv_ticks, g_pv_faults;
/* The cost of one timer/IRQ check inside a handler: the guest-clock read, the
 * timer tick, the COP slice and the IRQ delivery, in ns per status period,
 * with the number of checks. This is the unit in which a guest runs, so its
 * cost is the throughput ceiling. */
enum { CHK_CLOCK, CHK_TIMERS, CHK_COP, CHK_IRQ, CHK_PARTS };
static uint64_t g_chk_ns[CHK_PARTS], g_chk_n;
static int tick_prof_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("TICK_PROF") != NULL;
    return on;
}

static void thaw(void) {
    uint64_t d = host_now_ns() - g_frozen_at;
    g_stolen_ns += d;
    g_ns_handler += d;
    g_n_handler++;
    g_frozen_at = 0;
}

static int sleep_trace_on(void) {
    static int on = -1;
    if (on < 0) on = getenv("SLEEP_TRACE") != NULL;
    return on;
}

/* Inside a handler: the host time spent running guest code is guest time.
 *
 * The handler entered with g_stolen_ns increased by its whole duration (the
 * guest clock is frozen); each credit takes back the part that was actually
 * guest execution. Using the host clock rather than a fixed cost per
 * instruction keeps the guest's timers on real time even when the
 * interpreter is slow, which is what the firmware's sleep deadlines need.
 * credit_at() applies the time up to a caller-provided reading, so the common
 * check can credit and refresh from one clock read. */
static void credit_at(uint64_t now) {
    if (g_credit_ns && now > g_credit_ns) {
        g_stolen_ns -= now - g_credit_ns;
        g_credit_ns = now;
    }
}

static void credit(void) {
    credit_at(host_now_ns());
}

/* The common check does two things that each need the host clock: credit the
 * instructions just interpreted and refresh the guest time that device
 * registers read. Doing them separately read the counter twice per check;
 * one read now serves both. */
void cpu_credit_and_refresh(void) {
    uint64_t now = host_now_ns();
    credit_at(now);
    g_now_us = ns_to_us((g_frozen_at ? g_frozen_at : now) - g_stolen_ns);
}

/* Guest time advanced by ns outside a credit: a sleep, or a jump that makes up
 * the guest's lag (catch_up). The credit watermark moves with it. Without
 * that, the next credit_at() counts the same interval again -- sleeping time
 * became guest time twice, so the guest clock ran ahead of real time by every
 * sleep (audio buffers then completed faster than their samples play, and the
 * output was static; menu seconds ticked fast). The two clocks must advance
 * together: guest time is one host clock minus the part that is not guest
 * time, so every guest advance has to move the "accounted through" mark too. */
static void guest_time_advance(uint64_t ns) {
    if (!g_frozen_at) return;               /* outside a handler the host clock already advances */
    uint64_t now = host_now_ns();
    g_stolen_ns -= ns;
    if (!g_credit_ns) return;               /* snapshot restore reset the credit watermark */
    g_credit_ns += ns;
    if (g_credit_ns > now) g_credit_ns = now;
}

static void prof_add(uint32_t *keys, uint32_t *counts, uint32_t pc) {
    uint32_t key = pc ? pc : 1u;
    uint32_t h = (key * 2654435761u) & (PROF_BINS - 1u);
    for (uint32_t i = 0; i < 16; i++) {
        uint32_t j = (h + i) & (PROF_BINS - 1u);
        if (!keys[j]) keys[j] = key;
        if (keys[j] == key) { counts[j]++; return; }
    }
}

static void prof_print_one(const char *name, uint32_t *keys, uint32_t *counts) {
    uint32_t total = 0;
    for (int i = 0; i < PROF_BINS; i++) total += counts[i];
    if (!total) return;
    fprintf(stderr, "%s (%u samples):", name, total);
    for (int k = 0; k < 16; k++) {
        uint32_t best = 0;
        for (int i = 1; i < PROF_BINS; i++) if (counts[i] > counts[best]) best = i;
        if (!counts[best]) break;
        fprintf(stderr, " %08x:%u%%", keys[best], counts[best] * 100 / total);
        counts[best] = 0; keys[best] = 0;
    }
    fprintf(stderr, "\n");
    memset(keys, 0, (size_t)PROF_BINS * sizeof *keys);
    memset(counts, 0, (size_t)PROF_BINS * sizeof *counts);
}

static void prof_print(void) {
    prof_print_one("tickprof", g_prof_k, g_prof_n);
    prof_print_one("faultprof", g_prof_fault_k, g_prof_fault_n);
    prof_print_one("jitprof", g_prof_jit_k, g_prof_jit_n);
}

static void tprof_add(uint32_t *keys, uint32_t *counts, uint32_t key) {
    uint32_t h = (key * 2654435761u) & (TPROF_BINS - 1u);
    for (uint32_t i = 0; i < 16; i++) {
        uint32_t j = (h + i) & (TPROF_BINS - 1u);
        if (!keys[j]) keys[j] = key ? key : 1u;
        if (keys[j] == (key ? key : 1u)) { counts[j]++; return; }
    }
}

static void tprof_print(void) {
    if (!g_tprof_total) return;
    fprintf(stderr, "trapprof (%llu): sigill %llu sigsegv %llu sigbus %llu | pc:",
            (unsigned long long)g_tprof_total, (unsigned long long)g_tprof_sig[0],
            (unsigned long long)g_tprof_sig[1], (unsigned long long)g_tprof_sig[2]);
    for (int k = 0; k < 12; k++) {
        uint32_t best = 0;
        for (uint32_t i = 1; i < TPROF_BINS; i++) if (g_tprof_pc_n[i] > g_tprof_pc_n[best]) best = i;
        if (!g_tprof_pc_n[best]) break;
        fprintf(stderr, " %08x:%u", g_tprof_pc[best], g_tprof_pc_n[best]);
        g_tprof_pc_n[best] = 0; g_tprof_pc[best] = 0;
    }
    fprintf(stderr, " | addr:");
    for (int k = 0; k < 8; k++) {
        uint32_t best = 0;
        for (uint32_t i = 1; i < TPROF_BINS; i++) if (g_tprof_addr_n[i] > g_tprof_addr_n[best]) best = i;
        if (!g_tprof_addr_n[best]) break;
        fprintf(stderr, " %08x:%u", g_tprof_addr[best], g_tprof_addr_n[best]);
        g_tprof_addr_n[best] = 0; g_tprof_addr[best] = 0;
    }
    fprintf(stderr, " | slr:");
    for (int k = 0; k < 8; k++) {
        uint32_t best = 0;
        for (uint32_t i = 1; i < TPROF_BINS; i++) if (g_tprof_lr_n[i] > g_tprof_lr_n[best]) best = i;
        if (!g_tprof_lr_n[best]) break;
        fprintf(stderr, " %08x:%u", g_tprof_lr[best], g_tprof_lr_n[best]);
        g_tprof_lr_n[best] = 0; g_tprof_lr[best] = 0;
    }
    fprintf(stderr, " | sysop:");
    for (int k = 0; k < 8; k++) {
        uint32_t best = 0;
        for (uint32_t i = 1; i < TPROF_BINS; i++) if (g_tprof_op_n[i] > g_tprof_op_n[best]) best = i;
        if (!g_tprof_op_n[best]) break;
        fprintf(stderr, " %08x:%u", g_tprof_op[best], g_tprof_op_n[best]);
        g_tprof_op_n[best] = 0; g_tprof_op[best] = 0;
    }
    fprintf(stderr, " | syslr:");
    for (int k = 0; k < 8; k++) {
        uint32_t best = 0;
        for (uint32_t i = 1; i < TPROF_BINS; i++) if (g_tprof_oslr_n[i] > g_tprof_oslr_n[best]) best = i;
        if (!g_tprof_oslr_n[best]) break;
        fprintf(stderr, " %08x:%u", g_tprof_oslr[best], g_tprof_oslr_n[best]);
        g_tprof_oslr_n[best] = 0; g_tprof_oslr[best] = 0;
    }
    fprintf(stderr, " | sysarg:");
    for (int k = 0; k < 8; k++) {
        uint32_t best = 0;
        for (uint32_t i = 1; i < TPROF_BINS; i++) if (g_tprof_arg_n[i] > g_tprof_arg_n[best]) best = i;
        if (!g_tprof_arg_n[best]) break;
        fprintf(stderr, " %08x:%u", g_tprof_arg[best], g_tprof_arg_n[best]);
        g_tprof_arg_n[best] = 0; g_tprof_arg[best] = 0;
    }
    fputc('\n', stderr);
    memset(g_tprof_oslr, 0, sizeof g_tprof_oslr);
    memset(g_tprof_arg, 0, sizeof g_tprof_arg);
    memset(g_tprof_arg_n, 0, sizeof g_tprof_arg_n);
    memset(g_tprof_oslr_n, 0, sizeof g_tprof_oslr_n);
    memset(g_tprof_op, 0, sizeof g_tprof_op);
    memset(g_tprof_op_n, 0, sizeof g_tprof_op_n);
    memset(g_tprof_pc, 0, sizeof g_tprof_pc);
    memset(g_tprof_pc_n, 0, sizeof g_tprof_pc_n);
    memset(g_tprof_addr, 0, sizeof g_tprof_addr);
    memset(g_tprof_addr_n, 0, sizeof g_tprof_addr_n);
    memset(g_tprof_lr, 0, sizeof g_tprof_lr);
    memset(g_tprof_lr_n, 0, sizeof g_tprof_lr_n);
    g_tprof_sig[0] = g_tprof_sig[1] = g_tprof_sig[2] = 0;
    g_tprof_total = 0;
}

#if defined(__arm__)
static void uc_to_cpu(const ucontext_t *uc, struct arm_cpu *c) {
    const unsigned long *r = &uc->uc_mcontext.arm_r0;   /* r0..r10, fp, ip, sp, lr, pc */
    for (int i = 0; i < 16; i++) c->r[i] = (uint32_t)r[i];
    c->cpsr = (uint32_t)uc->uc_mcontext.arm_cpsr;
}

static void cpu_to_uc(const struct arm_cpu *c, ucontext_t *uc) {
    unsigned long *r = &uc->uc_mcontext.arm_r0;
    for (int i = 0; i < 16; i++) r[i] = c->r[i];
    /* only the flags, GE and T belong to the guest: the host stays in user mode */
    uc->uc_mcontext.arm_cpsr = (uc->uc_mcontext.arm_cpsr & ~(unsigned long)VCPU_HOST_MASK)
                             | (c->cpsr & VCPU_HOST_MASK);
}
#endif

/* ---------- the COP ----------
 * The PP502x has a second core, the COP. The retailOS starts it during the
 * boot (COP_CTL) and runs its audio setup and the audio decoder on it. The
 * runner runs the COP on this host thread. While the CPU is awake, the COP
 * runs through the JIT in slices: at the timer checks of run_ahead() and on
 * the timer signal. While the CPU sleeps, the COP runs natively, as the CPU
 * does (schedule(): the handler parks the CPU's registers and returns into
 * the COP's code), until a CPU line is active or the COP sleeps. In the JIT
 * the decoder took about 450 ms of each 2 s of playback. NATIVE_COP=0 runs
 * the COP through the JIT only, also while the CPU sleeps. After a cold
 * boot, or after a snapshot that has the COP state (cpu_cop_snapshot()); a
 * recorded capture has none. */

#define COP_SLICE_TICK   4096u      /* on the timer signal and in the sleep loop */
#define COP_SLICE_CHECK  64u        /* at each timer check of run_ahead() */
/* Instructions of the COP between its timer and interrupt checks. A slice
 * credits the host time it used, so a check every 1024 instructions advances
 * the machine clock by the few microseconds of that slice, which is what the
 * timer check acts on. */
#define COP_RUN_INSNS    1024u
#define CATCHUP_MAX_NS   1000000000ull  /* lag of guest time that a CPU sleep makes up; older lag stays */

static struct arm_cpu g_cop;
static struct vcpu g_cop_v;
static int g_cop_on, g_cop_live, g_cop_dead;
static uint64_t g_n_cop;
static int g_native_cop_on;         /* the COP may run natively while the CPU sleeps */
static int g_native_cop;            /* 1: the COP runs natively now, the CPU is parked */
static struct arm_cpu g_cpu_parked; /* the CPU's registers while the COP runs natively */
static const struct arm_cpu *g_cop_now;    /* the COP's registers at mach_housekeeping() */
static int g_cop_from_snap;         /* the COP state came from a snapshot */
static uint64_t g_n_native_cop;     /* switches to the native COP */

static int cop_need_stop(void *ctx) { (void)ctx; return proc_cop_sleeping(); }
static int cop_irq_ready(void *ctx) {
    (void)ctx;
    return (intc_cop_fiq() && vcpu_fiq_enabled(&g_cop_v)) || (intc_cop_irq() && vcpu_irq_enabled(&g_cop_v));
}

static void cop_deliver_irq_on(struct arm_cpu *c) {
    if (intc_cop_fiq() && vcpu_fiq_enabled(&g_cop_v)) vcpu_take_fiq(&g_cop_v, c);
    else if (intc_cop_irq() && vcpu_irq_enabled(&g_cop_v)) vcpu_take_irq(&g_cop_v, c);
}

static void cop_deliver_irq(void) { cop_deliver_irq_on(&g_cop); }

/* The COP's part of a snapshot (machine.c): its registers, its virtual CPU
 * and its state. Saved from mach_housekeeping(), where the COP can run
 * natively (then its registers are the native ones). Returns 0 on success. */
int cpu_cop_snapshot(FILE *f, int save) {
    struct arm_cpu c = save && g_cop_now ? *g_cop_now : g_cop;
    int32_t flags[3] = { g_cop_on, g_cop_live, g_cop_dead };
    if (snap_rw(f, &c, sizeof c, save) || snap_rw(f, &g_cop_v, sizeof g_cop_v, save) ||
        snap_rw(f, flags, sizeof flags, save)) return -1;
    if (!save) {
        g_cop = c;
        g_cop_live = flags[1];
        g_cop_dead = flags[2];
        g_cop_from_snap = flags[0];
    }
    return 0;
}

/* out of reset: the same vector as the CPU */
static void cop_init(void) {
    if (g_cop_live) return;
    memset(&g_cop, 0, sizeof g_cop);
    g_cop.r[15] = GUEST_DRAM_BASE;
    vcpu_reset(&g_cop_v, VCPU_SVC | VCPU_I | VCPU_F);
    g_cop_live = 1;
    fprintf(stderr, "cop: out of reset at %08x\n", g_cop.r[15]);
}

/* 1 if the COP has work: started, alive, and awake or woken by its IRQ */
static int cop_runnable(void) {
    if (!g_cop_on || g_cop_dead || !proc_cop_started()) return 0;
    if (proc_cop_sleeping()) {
        if (!intc_cop_irq() && !intc_cop_fiq()) return 0;
        proc_cop_wake();                                /* an active line wakes a sleeping core */
    }
    return 1;
}

static void cop_slice(uint32_t budget);

/* the guest registers that run_ahead() interprets: r15 is the pc of an access */
static const struct arm_cpu *g_cur;

static int bus_read(void *ctx, uint32_t addr, int size, uint32_t *val) {
    (void)ctx;
    dev_set_access_pc(g_cur ? g_cur->r[15] : 0);
    dev_set_access_regs(g_cur ? g_cur->r[14] : 0u, g_cur ? g_cur->r[13] : 0u);
    return mach_mem_read(addr, size, val);
}
static int bus_write(void *ctx, uint32_t addr, int size, uint32_t val) {
    (void)ctx;
    dev_set_access_pc(g_cur ? g_cur->r[15] : 0);
    dev_set_access_regs(g_cur ? g_cur->r[14] : 0u, g_cur ? g_cur->r[13] : 0u);
    return mach_mem_write(addr, size, val);
}
static const struct arm_bus g_bus = { bus_read, bus_write, 0 };

static int env_fetch(void *ctx, uint32_t pc, uint32_t *word) {
    (void)ctx;
    return mach_fetch(pc, word);
}

static struct interp_ram g_ram[24];
static int g_n_ram;
static uint32_t g_ram_gen;

/* ARM semihosting (svc 0x123456). The firmware's C library uses it for its
 * console, and that is where its panic messages go. Console output goes to
 * the log; the file operations give the answers of a console device.
 *
 * Operations from 0x100 up are the vPod's own calls (no semihosting op uses
 * them): code that the loader injects into the iPod software, and Rockbox
 * plugins, ask Linux for work with them. A plugin runs natively and cannot
 * use the svc (that would be a Linux system call), so it uses the trap word
 * the loader would put there, UDF 0xe7f600f5 (privtrap.c: fixed word 5).
 *   0x100  open the radio menu; r1 = the page (0 top, 1 Bluetooth, 2 Wi-Fi).
 *          Returns 0. The menu is a Linux program the front end starts.
 *   0x102  install the games the Game Installer extension requested; r1 is
 *          unused. Returns 0. The front end stops the guest, runs
 *          iridium-install --apply, then starts the guest again. */
#define PV_CALL_RADIO_MENU 0x100u
#define PV_CALL_RADIO_DATA 0x101u
#define PV_CALL_GAME_INSTALL 0x102u
static void env_semihost(void *ctx, struct arm_cpu *c) {
    static char line[200];
    static unsigned n;
    uint32_t op = c->r[0], arg = c->r[1], w[3] = { 0, 0, 0 }, ch = 0, result = 0, len = 0, ptr = 0;
    (void)ctx;
    switch (op) {
    case 0x03: ptr = arg; len = 1; break;                           /* SYS_WRITEC */
    case 0x04:                                                      /* SYS_WRITE0 */
        ptr = arg;
        while (len < 1024 && !mach_mem_read(arg + len, 1, &ch) && ch) len++;
        break;
    case 0x05:                                                      /* SYS_WRITE: handle, pointer, length */
        for (int i = 0; i < 3; i++) mach_mem_read(arg + 4 * (uint32_t)i, 4, &w[i]);
        ptr = w[1];
        len = w[2] > 1024 ? 1024 : w[2];
        break;
    case 0x01: case 0x09: result = 1; break;                        /* SYS_OPEN, SYS_ISTTY */
    case 0x18: fprintf(stderr, "guest: exit through semihosting (reason %08x)\n", arg); break;
    case PV_CALL_RADIO_MENU:
        /* Pages 0..5 are the host menus; page 7 is the Rockbox FM add-on. */
        if (!g_dev_replay) frameout_event(FRAMEOUT_EVENT_RADIO, (arg > 5 && arg != 7) ? 0 : arg);
        result = 0;
        break;
    case PV_CALL_RADIO_DATA:
        result = (!g_dev_replay && s5l8702_enabled()) ? (uint32_t)s5l8702_radio_data(arg) : (uint32_t)-1;
        break;
    case PV_CALL_GAME_INSTALL:
        if (!g_dev_replay) frameout_event(FRAMEOUT_EVENT_GAME, arg);
        result = 0;
        break;
    default: break;
    }
    for (uint32_t i = 0; i < len; i++) {
        mach_mem_read(ptr + i, 1, &ch);
        if (ch != '\n' && n < sizeof line - 1) { line[n++] = (char)ch; continue; }
        line[n] = 0;
        fprintf(stderr, "guest: %s\n", line);
        if (getenv("VPOD_GUEST_FAULT_DUMP") &&
            (strstr(line, "Arithmetic exception") || strstr(line, "Divide By Zero") ||
             strstr(line, "PANIC"))) {
            fprintf(stderr, "guest fault: pc=%08x cpsr=%08x lr=%08x sp=%08x"
                    " r0=%08x r1=%08x r2=%08x r3=%08x r4=%08x r5=%08x r6=%08x r7=%08x"
                    " r8=%08x r9=%08x r10=%08x r11=%08x r12=%08x\n",
                    c->r[15], c->cpsr, c->r[14], c->r[13], c->r[0], c->r[1],
                    c->r[2], c->r[3], c->r[4], c->r[5], c->r[6], c->r[7],
                    c->r[8], c->r[9], c->r[10], c->r[11], c->r[12]);
            for (uint32_t off = 0; off < 512u; off += 4u) {
                uint32_t w;
                if (mach_mem_read(c->r[13] + off, 4, &w) == 0)
                    fprintf(stderr, "guest fault stack %08x: %08x\n", c->r[13] + off, w);
            }
        }
        n = 0;
    }
    c->r[0] = result;
    c->r[15] += 4;
}

/* Machine-neutral helpers dispatching between PP502x Video and S5L8702 Classic. */
static inline int plat_irq_pending(void) {
    return s5l8702_enabled() ? s5l8702_irq_pending() : intc_cpu_irq();
}
static inline int plat_fiq_pending(void) {
    return s5l8702_enabled() ? s5l8702_fiq_pending() : intc_cpu_fiq();
}
static inline int plat_irq_line(void) {
    return s5l8702_enabled() ? s5l8702_irq_line() : intc_cpu_irq_line();
}
static inline void plat_note_line(int line) {
    if (s5l8702_enabled()) s5l8702_note_irq(line);
    else intc_note_line(line);
}
static inline void plat_line_report(void) {
    if (s5l8702_enabled()) s5l8702_irq_report();
    else intc_line_report();
}
static inline int plat_sleeping(void) {
    return s5l8702_enabled() ? s5l8702_sleeping() : proc_cpu_sleeping();
}
static inline void plat_wake(void) {
    if (s5l8702_enabled()) s5l8702_wake();
    else proc_cpu_wake();
}
static inline void plat_timers_tick(uint64_t now_us) {
    if (s5l8702_enabled()) s5l8702_tick(now_us);
    else timers_tick(now_us);
}
static inline void plat_timers_tick_fast(uint64_t now_us) {
    if (s5l8702_enabled()) s5l8702_tick(now_us);
    else timers_tick_fast(now_us);
}
static inline uint64_t plat_timers_next_us(void) {
    return s5l8702_enabled() ? s5l8702_next_deadline_us() : timers_next_deadline_us();
}
static inline int plat_timers_wake(void) {
    return s5l8702_enabled() ? (s5l8702_irq_pending() || s5l8702_fiq_pending()) : timers_wake();
}
static inline void plat_dev_status(char *buf, int len) {
    if (s5l8702_enabled()) s5l8702_status(buf, len);
    else dev_status(buf, len);
}

/* after a device write: the batch stops only if the write stopped the core */
static int env_need_stop(void *ctx) {
    (void)ctx;
    return plat_sleeping();
}

/* page 0 is the same DRAM as its alias at 0x04000000 (machine.c LOW_ALIAS):
 * the direct table marks that block only after the remap */
/* after a privileged instruction: the batch stops only if an IRQ can come in */
static int cpu_int_ready(void) {
    return (plat_fiq_pending() && vcpu_fiq_enabled(&g_vcpu)) ||
           (plat_irq_pending() && vcpu_irq_enabled(&g_vcpu));
}

static int env_irq_ready(void *ctx) {
    (void)ctx;
    return cpu_int_ready();
}

static struct interp_env g_env = {
    .bus = &g_bus,
    .fetch = env_fetch,
    .semihost = env_semihost,
    .coprocessor = NULL,
    .ctx = NULL,
    .direct = mach_direct,
    .ram = NULL,
    .need_stop = env_need_stop,
    .page0_alias = 0x04000000u,
    .irq_ready = env_irq_ready,
};

static struct interp_env g_cop_env = {
    .bus = &g_bus,
    .fetch = env_fetch,
    .semihost = env_semihost,
    .coprocessor = NULL,
    .ctx = NULL,
    .direct = mach_direct,
    .ram = NULL,
    .need_stop = cop_need_stop,
    .page0_alias = 0x04000000u,
    .irq_ready = cop_irq_ready,
};

static void env_ram_init(void) {
    g_n_ram = s5l8702_enabled() ? s5l8702_ram_regions(g_ram, 24) : 0;
    g_ram_gen = s5l8702_enabled() ? s5l8702_ram_gen() : 0u;
    g_env.ram = g_ram;
    g_env.n_ram = g_n_ram;
    g_cop_env.ram = g_ram;
    g_cop_env.n_ram = g_n_ram;
}

static inline void env_ram_refresh(void) {
    if (s5l8702_enabled() && s5l8702_ram_gen() != g_ram_gen)
        env_ram_init();
}

static void print_state(const struct arm_cpu *c) {
    static const char *const name[VCPU_BANKS] = { "usr", "fiq", "irq", "svc", "abt", "und" };
    char dev[384];
    for (int i = 0; i < 16; i++) fprintf(stderr, " r%d=%08x", i, c->r[i]);
    fprintf(stderr, "\n host cpsr=%08x guest cpsr=%08x", c->cpsr, vcpu_cpsr(&g_vcpu, c));
    for (int b = 0; b < VCPU_BANKS; b++)
        fprintf(stderr, " %s:sp=%08x,lr=%08x,spsr=%08x", name[b], g_vcpu.sp[b], g_vcpu.lr[b], g_vcpu.spsr[b]);
    dev_status(dev, sizeof dev);
    fprintf(stderr, "\n traps=%llu interp=%llu exec=%llu irq=%llu | %s\n", (unsigned long long)g_n_trap,
            (unsigned long long)g_n_interp, (unsigned long long)g_n_exec, (unsigned long long)g_n_irq, dev);
}

/* Print the last interpreted addresses, if PCRING asked for them. */
static void print_pc_ring(void) {
    if (!interp_pc_ring_on) return;
    fprintf(stderr, " last interpreted pcs (oldest first, +1: IRQ mode):");
    for (unsigned k = 0; k < INTERP_PC_RING; k++) {
        uint32_t p = interp_pc_ring[(interp_pc_ring_i + k) % INTERP_PC_RING];
        if (p) fprintf(stderr, " %x", p);
    }
    fprintf(stderr, "\n");
}

static void fatal(const char *why, const struct arm_cpu *c, int sig, uint32_t addr) {
    uint32_t word = 0;
    mach_fetch(c->r[15], &word);
    fprintf(stderr, "FATAL: %s (sig=%d addr=%08x pc=%08x insn=%08x)%s\n", why, sig, addr, c->r[15], word,
            g_native_cop ? " on the COP" : "");
    print_state(c);
    print_pc_ring();
    fprintf(stderr, " last traps (oldest first, sig:pc:addr):");
    for (unsigned k = 0; k < RING_SIZE; k++) {
        unsigned j = (g_ring_i + k) % RING_SIZE;
        if (g_ring[j].sig) fprintf(stderr, " %d:%08x:%08x", g_ring[j].sig, g_ring[j].pc, g_ring[j].addr);
    }
    fprintf(stderr, "\n");
    _exit(2);
}

/* Take the FIQ or the IRQ exception if a line is active and the guest lets
 * it in. An FIQ comes first, as on the ARM core. */
static void deliver_irq(struct arm_cpu *c) {
    if (plat_fiq_pending() && vcpu_fiq_enabled(&g_vcpu)) {
        int line = s5l8702_enabled() ? -1 : intc_cpu_fiq_line();
        if (line >= 0) plat_note_line(line);
        vcpu_take_fiq(&g_vcpu, c);
    } else if (plat_irq_pending() && vcpu_irq_enabled(&g_vcpu)) {
        int line = plat_irq_line();
        if (line >= 0) plat_note_line(line);
        vcpu_take_irq(&g_vcpu, c);
    } else {
        return;
    }
    g_n_irq++;
}

/* now_ns: the host time if the caller has it, else 0 */
static void periodic(const struct arm_cpu *native, uint64_t now_ns) {    static uint64_t last_status, last_housekeep;
    const struct arm_cpu *c = g_native_cop ? &g_cpu_parked : native;      /* the CPU */
    const struct arm_cpu *cop = g_native_cop ? native : &g_cop;
    uint64_t now = ns_to_us(now_ns ? now_ns : host_now_ns());
    /* USB events go to the guest at once, not on the 10 ms housekeeping. */
    if (usb_bridge_pending()) usb_bridge_poll();
    if (now - last_housekeep >= HOUSEKEEP_PERIOD_US) {
        last_housekeep = now;
        g_cop_now = cop;
        const int prof = tick_prof_on();
        uint64_t t0 = prof ? host_now_ns() : 0;
        mach_housekeeping(c, &g_vcpu);
        if (s5l8702_enabled()) s5l8702_pmu_tick();   /* cable edges, no guest read */
        if (prof) g_pv_ns[PV_HOUSE] += host_now_ns() - t0;
        g_cop_now = NULL;
    }
    /* A video frame is larger than the pipe the helper writes it to (8 KiB
     * on Darwin), so the pipe is drained every slice, not only on the
     * housekeeping tick, to keep the picture at the helper's 25 fps. The
     * 250 us gate caps it at 32 MB/s and keeps accurate mode's 128-insn
     * slices from paying a read() syscall each. */
    static uint64_t last_video_drain;
    if (now - last_video_drain >= 250) {
        last_video_drain = now;
        video_drain();
    }
    /* The click wheel's step packets are 4 ms apart on the wire, so its poll
     * cannot wait for the housekeeping period. This runs every slice, on host
     * time, which is the clock those 4 ms are measured in. */
    if (s5l8702_enabled()) s5l8702_wheel_poll(now);
    if (now - last_status >= STATUS_PERIOD_US) {
        char dev[384];
        last_status = now;
        plat_dev_status(dev, sizeof dev);
        /* guest is every instruction the core ran; interp is the part the
         * interpreter ran (h_step + Thumb + page 0), jit is the rest. The
         * old st printed g_n_interp as "interp" and block entries as "jit",
         * so it read as 97% interpreter when the share was ~0.1%. */
        uint64_t interp_total = jit_n_step + jit_n_thumb + jit_n_page0;
        uint64_t jit_total = g_n_interp > interp_total ? g_n_interp - interp_total : 0;
        fprintf(stderr, "st pc=%08x cpsr=%08x traps=%llu guest=%llu interp=%llu jit=%llu blocks=%llu/%llu/%llu/%llu/%llu p0=%llu thumb=%llu exec=%llu stop=%llu irq=%llu sleep=%llu"
                " gt=%llums pcwatch=%llu | %s\n",
                c->r[15], vcpu_cpsr(&g_vcpu, c), (unsigned long long)g_n_trap,
                (unsigned long long)g_n_interp, (unsigned long long)interp_total, (unsigned long long)jit_total,
                (unsigned long long)jit_n_blocks, (unsigned long long)jit_n_translated,
                (unsigned long long)jit_n_flushes, (unsigned long long)jit_n_stale,
                (unsigned long long)jit_n_collide, (unsigned long long)jit_n_page0, (unsigned long long)jit_n_thumb,
                (unsigned long long)g_n_exec, (unsigned long long)g_n_stop, (unsigned long long)g_n_irq,
                (unsigned long long)g_n_sleep, (unsigned long long)((cpu_guest_time_us() - g_time0) / 1000),
                (unsigned long long)interp_pc_hit_count(), dev);
        fprintf(stderr, "time: handlers %llu (%llu ms, of it asleep %llu ms, COP %llu ms, caught up %llu ms) jit: step %llu"
                " read %llu write %llu link %llu validate %llu priv %llu stepcls %llu/%llu/%llu/%llu cop %llu at %08x%s native %llu presents %llu\n",
                (unsigned long long)g_n_handler, (unsigned long long)(g_ns_handler / 1000000u),
                (unsigned long long)(g_ns_sleep / 1000000u), (unsigned long long)(g_ns_cop / 1000000u),
                (unsigned long long)(g_ns_catchup / 1000000u),
                (unsigned long long)jit_n_step, (unsigned long long)jit_n_read, (unsigned long long)jit_n_write,
                (unsigned long long)jit_n_link, (unsigned long long)jit_n_validate,
                (unsigned long long)jit_n_priv,
                (unsigned long long)jit_n_step_run[0], (unsigned long long)jit_n_step_run[1],
                (unsigned long long)jit_n_step_run[2], (unsigned long long)jit_n_step_run[3],
                (unsigned long long)g_n_cop, cop->r[15],
                proc_cop_sleeping() ? " (asleep)" : "", (unsigned long long)g_n_native_cop,
                (unsigned long long)(s5l8702_enabled() ? s5l8702_presents() : bcm_presents()));
        jit_read_prof_print();
        if (tick_prof_on()) {
            fprintf(stderr, "prof: ticks %llu faults %llu | enter %llu us timers %llu cop %llu irq %llu sched %llu house %llu exit %llu other %llu"
                    " | per tick %llu us | guest %llu ms of %llu ms wall\n",
                    (unsigned long long)g_pv_ticks, (unsigned long long)g_pv_faults,
                    (unsigned long long)(g_pv_ns[PV_ENTER] / 1000u), (unsigned long long)(g_pv_ns[PV_TIMERS] / 1000u),
                    (unsigned long long)(g_pv_ns[PV_COP] / 1000u), (unsigned long long)(g_pv_ns[PV_IRQ] / 1000u),
                    (unsigned long long)(g_pv_ns[PV_SCHED] / 1000u), (unsigned long long)(g_pv_ns[PV_HOUSE] / 1000u),
                    (unsigned long long)(g_pv_ns[PV_EXIT] / 1000u),
                    (unsigned long long)((g_pv_ns[PV_TOTAL] - g_pv_ns[PV_ENTER] - g_pv_ns[PV_TIMERS] - g_pv_ns[PV_COP] -
                        g_pv_ns[PV_IRQ] - g_pv_ns[PV_SCHED] - g_pv_ns[PV_HOUSE] - g_pv_ns[PV_EXIT]) / 1000u),
                    (unsigned long long)(g_pv_ticks ? g_pv_ns[PV_TOTAL] / g_pv_ticks / 1000u : 0),
                    (unsigned long long)(g_ns_handler / 1000000u), (unsigned long long)STATUS_PERIOD_US / 1000u);
            memset(g_pv_ns, 0, sizeof g_pv_ns);
        }
        if (tick_prof_on()) {
            fprintf(stderr, "chk: %llu | clock %llu us timers %llu cop %llu irq %llu | per check %llu ns | clock source %s, %llu reads\n",
                    (unsigned long long)g_chk_n, (unsigned long long)(g_chk_ns[CHK_CLOCK] / 1000u),
                    (unsigned long long)(g_chk_ns[CHK_TIMERS] / 1000u), (unsigned long long)(g_chk_ns[CHK_COP] / 1000u),
                    (unsigned long long)(g_chk_ns[CHK_IRQ] / 1000u),
                    (unsigned long long)(g_chk_n ? (g_chk_ns[CHK_CLOCK] + g_chk_ns[CHK_TIMERS] + g_chk_ns[CHK_COP] +
                        g_chk_ns[CHK_IRQ]) / g_chk_n : 0),
                    g_cnt_state > 0 ? "generic timer" : "clock_gettime", g_cnt_checks);
            memset(g_chk_ns, 0, sizeof g_chk_ns);
            g_chk_n = 0;
            g_cnt_checks = 0;
            fprintf(stderr, "fprof: faults %llu | enter %llu us run %llu sched %llu rest %llu exit %llu | per fault %llu us\n",
                    (unsigned long long)g_pv_faults,
                    (unsigned long long)(g_pv_fns[PV_ENTER] / 1000u), (unsigned long long)(g_pv_fns[PV_IRQ] / 1000u),
                    (unsigned long long)(g_pv_fns[PV_SCHED] / 1000u), (unsigned long long)(g_pv_fns[PV_HOUSE] / 1000u),
                    (unsigned long long)(g_pv_fns[PV_EXIT] / 1000u),
                    (unsigned long long)(g_pv_faults ? g_pv_fns[PV_TOTAL] / g_pv_faults / 1000u : 0));
            memset(g_pv_fns, 0, sizeof g_pv_fns);
            g_pv_ticks = g_pv_faults = 0;
        }
        g_ns_handler = g_ns_sleep = g_n_handler = g_ns_catchup = g_ns_cop = 0;
        if (g_cop_live) {                               /* debug: where the COP is */
            uint32_t w[12];
            for (int i = 0; i < 12; i++) mach_mem_read(cop->r[13] + 4u * (uint32_t)i, 4, &w[i]);
            fprintf(stderr, "cop: pc %08x lr %08x sp %08x cpsr %08x stack %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x\n",
                    cop->r[15], cop->r[14], cop->r[13], vcpu_cpsr(&g_cop_v, cop),
                    w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11]);
        }
        if (g_prof_on) prof_print();
        if (g_trapprof_on) tprof_print();
        hostprof_print();
        /* One extra line per status period names an interrupt storm by line;
         * it is silent when nothing was delivered. */
        plat_line_report();
    }
}


/* Guest time lags real time by the emulation cost that it does not count
 * (the handlers, the COP). In a CPU sleep the lag is made up: guest time
 * jumps forward instead of a host sleep, so guest time keeps pace with real
 * time while the guest has idle time. Audio needs that: during playback the
 * COP decodes, and without the catch-up guest time ran at 64% of real time.
 * Only the lag of the last CATCHUP_MAX_NS is made up: after the boot, guest
 * time does not race through seconds of timer interrupts.
 * Returns the jump, at most want_ns. */
static uint64_t catch_up(uint64_t want_ns) {
    if (!g_frozen_at) return 0;            /* no handler overhead to recover on interpreted hosts */
    /* Real time minus guest time, as a signed value: after a snapshot restore
     * the guest time of an earlier session can be ahead of this host's uptime,
     * and g_stolen_ns is then negative. Unsigned, that lag wrapped to ~2^64 ns
     * and every check jumped the guest clock forward by CATCHUP_MAX_NS. */
    int64_t lag = (int64_t)g_stolen_ns + (int64_t)(host_now_ns() - g_frozen_at);
    if (lag <= 0) return 0;
    if ((uint64_t)lag > g_lag_ref + CATCHUP_MAX_NS) g_lag_ref = (uint64_t)lag - CATCHUP_MAX_NS;
    if ((uint64_t)lag <= g_lag_ref) return 0;
    uint64_t jump = (uint64_t)lag - g_lag_ref < want_ns ? (uint64_t)lag - g_lag_ref : want_ns;
    guest_time_advance(jump);
    g_ns_catchup += jump;
    return jump;
}

/* A read of the microsecond clock (dev_soc.c). Two reads in a handler
 * within CLOCK_POLL_NS of host time are a wait loop: the firmware waits
 * until the clock passes a value (the function at 0x2840b8). Each read is a
 * device access, so the loop runs in the handler, where guest time advances
 * with the host time that the credit gives it: the wait of 80 ms at 0x266090
 * during wheel input takes its real time (a fixed per-instruction credit once
 * made it take about 2 s, and a game slowed down while the wheel turned). On
 * the device the clock also runs while the core waits, so where the loop
 * spins faster than the credit follows, guest time makes up its lag, as in a
 * sleep; that jump ends at the next deadline, never past it (a jump past the
 * end of an audio buffer lost 6% of the play time). CLOCK_POLL=0 turns this
 * off. */
#define CLOCK_POLL_NS 100000u

void cpu_clock_poll(void) {
    static uint64_t last;
    static int on = -1;
    if (on < 0) on = !(getenv("CLOCK_POLL") && !atoi(getenv("CLOCK_POLL")));
    if (!on || !g_frozen_at) return;                    /* off, or not in a handler */
    if (backlight_dim_active()) return;                 /* a backlight step is being timed */
    uint64_t now = host_now_ns();
    if (last && now - last < CLOCK_POLL_NS) {
        /* at most to the next deadline: a jump past the end of an audio
         * buffer restarted the stream late and lost 6% of the play time */
        uint64_t next = plat_timers_next_us(), g = cpu_guest_time_us();
        if (!next) catch_up(~0ull);
        else if (next > g) catch_up((next - g) * 1000u);
        g_now_us = cpu_guest_time_us();         /* the read that led here sees the jump */
    }
    last = now;
}

/* The guest stopped its core until the next interrupt: wait for a line.
 * Guest time runs during the wait. Returns 1 when a line is active, 0 when
 * the COP has work and may run natively: the caller parks the CPU. */
/* Arm or stop the 1 kHz SIGALRM tick. While the core is in WFI, on_tick
 * ignores the signal (g_in_handler is set), and sleep_until_irq checks the
 * timers on every wake; the timer only burned host CPU during sleep. */
static void tick_alarm(int on) {
#if defined(__arm__)
    struct itimerval it;
    memset(&it, 0, sizeof it);
    if (on) {
        it.it_interval.tv_usec = TICK_US;
        it.it_value.tv_usec = TICK_US;
    }
    setitimer(ITIMER_REAL, &it, NULL);
#else
    (void)on;
#endif
}

/* Poll cadence for a park that nothing will ever wake (see sleep_until_irq). */
#define PARK_POLL_NS 20000000ull
#ifndef ARM_CPSR_I
#define ARM_CPSR_I (1u << 7)
#define ARM_CPSR_F (1u << 6)
#endif
static uint64_t g_park_poll_ns;
#ifdef __EMSCRIPTEN__
/* Set by sleep_until_irq on the web so the cooperative slice returns to the
 * worker event loop instead of parking the thread. */
static int g_web_yield;
#endif

/* 1 when something the runner drives on its own will raise a line: the real
 * audio DSP keeps decoding and its DMA keeps completing while the core
 * sleeps, but the emulated DSP only works when the core submits a job, so a
 * park whose audio chain has drained and that armed no timer would sleep
 * forever. */
static int park_can_wake(void) {
    if (s5l8702_enabled()) return s5l8702_park_can_wake();
    return dma_next_deadline_us() != 0;
}

static int sleep_until_irq(const struct arm_cpu *c) {
    g_n_sleep++;
    tick_alarm(0);
    for (;;) {
        uint64_t now = cpu_guest_time_us();
        plat_timers_tick_fast(now);
        /* A key packet and an expired hardware timer both wake the core even
         * when their interrupt lines are masked: the PP502x wake logic runs
         * before the interrupt controller. Menus depend on this; without it a
         * submenu that sleeps with the timer IRQ off never sees the next key. */
        int key_wake = mach_key_wake();
        int timer_wake = plat_timers_wake();
        if (sleep_trace_on()) {
            static uint64_t traced;
            if (!traced || now - traced >= 1000000u) {
                traced = now;
                uint64_t hnow = host_now_ns();
                fprintf(stderr, "sleep: pc=%08x cpsr=%08x irq=%d fiq=%d key=%d timer=%d next=%llu host=%llu stolen=%llu frozen=%llu guest=%llu\n",
                        c->r[15], vcpu_cpsr(&g_vcpu, c), plat_irq_pending(), plat_fiq_pending(),
                        key_wake, timer_wake, (unsigned long long)plat_timers_next_us(),
                        (unsigned long long)hnow, (unsigned long long)g_stolen_ns,
                        (unsigned long long)g_frozen_at, (unsigned long long)cpu_guest_time_us());
                if (!s5l8702_enabled()) timers_debug("sleep", now);
            }
        }
        if (plat_irq_pending() || plat_fiq_pending() || key_wake || timer_wake) {
            /* The S5L8702 deep-sleep park masks IRQ and FIQ at the CPU and
             * hands the park to the chip's wake controller, which delivers a
             * user event as a fresh exception (an exception entry drops the
             * CPU masks). The model has no such entry: the wheel line the
             * wake path raises is pending, but the core returns from wfi
             * still masked and re-parks, so every key is swallowed and the
             * app freezes (reproduced on scratch and in the live session,
             * pc 0x22002e74, sctlr=0001). Deliver a user wake like that
             * exception: with a line pending and the park masked, drop the
             * masks so the core takes the interrupt it was parked for. */
            if (key_wake && s5l8702_enabled() && s5l8702_irq_pending() &&
                (vcpu_cpsr(&g_vcpu, c) & (ARM_CPSR_I | ARM_CPSR_F)) == (ARM_CPSR_I | ARM_CPSR_F)) {
                struct arm_cpu *m = (struct arm_cpu *)c;
                m->cpsr &= ~(ARM_CPSR_I | ARM_CPSR_F);
            }
            break;
        }
#ifdef __EMSCRIPTEN__
        /* Cooperative web loop: never block the worker thread while the guest
         * sleeps; return to the worker event loop so input messages arrive. */
        if (!cop_runnable()) {
            g_web_yield = 1;
            return 0;
        }
#endif
        /* A park with no armed wake source never ends on its own (the real
         * DSP and DMA would keep raising lines; the emulated ones only act
         * when this core submits work). Anchor on the first dead iteration,
         * then hand the core a slice every PARK_POLL_NS so its idle logic
         * re-evaluates instead of freezing the screen and the keys. */
        if (plat_timers_next_us() || park_can_wake()) {
            g_park_poll_ns = 0;
        } else {
            uint64_t hn = host_now_ns();
            if (!g_park_poll_ns) g_park_poll_ns = hn;
            else if (hn - g_park_poll_ns >= PARK_POLL_NS) {
                g_park_poll_ns = hn;
                break;
            }
        }
        if (cop_runnable()) {                           /* the COP has work: no sleep */
            if (g_native_cop_on) { tick_alarm(1); return 0; }
            cop_slice(COP_SLICE_TICK);
            periodic(c, 0);
            continue;
        }
        uint64_t next = plat_timers_next_us();
        uint64_t wait = (next > now) ? next - now : SLEEP_MIN_US;
        if (!next || wait > SLEEP_MAX_US) wait = SLEEP_MAX_US;
        if (wait < SLEEP_MIN_US) wait = SLEEP_MIN_US;
        /* a jump to the deadline: check the timers again. A smaller jump made
         * up all the lag: sleep the rest. (A loop on small jumps made up only
         * its own cost each time, and never slept.) */
        uint64_t jump = catch_up((uint64_t)wait * 1000u);
        if (jump >= (uint64_t)wait * 1000u) continue;
        wait -= jump / 1000u;
        if (wait < SLEEP_MIN_US) wait = SLEEP_MIN_US;     /* guest time jumped: check the timers again */
        struct timespec ts = { 0, (long)wait * 1000 };
        uint64_t t0 = host_now_ns();
#ifdef __EMSCRIPTEN__
        /* Web: no ppoll; the worker parks on a futex with a timeout (or a
         * timed spin when the browser refuses one), so guest time stays near
         * wall time and the interpreter stops racing ahead of it. */
        vpod_web_park((int)wait);
        uint64_t t1 = host_now_ns();
#else
        /* Wait on stdin (the front end's key stream) and the USB bridge's
         * eventfd so a key or computer command reaches the guest at once
         * instead of after this sleep timeout. */
        struct pollfd pfd[2];
        int nfds = 0, stdin_i = -1, usb_i = -1;
        pfd[nfds].fd = 0;
        pfd[nfds].events = POLLIN;
        pfd[nfds].revents = 0;
        stdin_i = nfds++;
        int wfd = usb_bridge_wake_fd();
        if (wfd >= 0 && wfd != 0) {
            pfd[nfds].fd = wfd;
            pfd[nfds].events = POLLIN;
            pfd[nfds].revents = 0;
            usb_i = nfds++;
        }
        if (ppoll(pfd, (nfds_t)nfds, &ts, NULL) > 0) {
            if (usb_i >= 0 && (pfd[usb_i].revents & POLLIN)) {
                uint64_t v;
                ssize_t r = read(wfd, &v, sizeof v);
                (void)r;
            }
            if (stdin_i >= 0 && (pfd[stdin_i].revents & (POLLIN | POLLHUP)))
                mach_housekeeping(c, &g_vcpu);
        }
        uint64_t t1 = host_now_ns();
#endif
        uint64_t slept = t1 - t0;
        guest_time_advance(slept);              /* the wait is guest time */
        g_ns_sleep += slept;
        periodic(c, t1);
    }
    plat_wake();
    tick_alarm(1);
    return 1;
}

/* Run the COP for up to budget instructions. */
static void cop_slice(uint32_t budget) {
    const struct arm_cpu *saved = g_cur;
    uint32_t n = 0;
    if (!cop_runnable()) return;
    uint64_t t0 = host_now_ns();
    cop_init();
    g_cur = &g_cop;
    dev_set_core(1);
    while (n < budget && !proc_cop_sleeping()) {
        struct interp_run run;
        memset(&run, 0, sizeof run);
        run.budget = budget - n < COP_RUN_INSNS ? budget - n : COP_RUN_INSNS;
        cop_deliver_irq();
        int rc = g_jit_on ? jit_run(&g_cop_v, &g_cop, &g_cop_env, &run)
                          : interp_run(&g_cop_v, &g_cop, &g_cop_env, &run);
        n += run.n;
        if (rc == INTERP_STOP && pv_emulate(&g_cop_v, &g_cop, &g_bus)) {   /* a stub entry (pv.c) */
            n++;
            continue;
        }
        if (rc != INTERP_OK) {
            uint32_t w = 0;
            mach_fetch(g_cop.r[15], &w);
            fprintf(stderr, "cop: cannot run %08x at pc %08x (%s): the COP stops\n", w, g_cop.r[15],
                    (g_cop.cpsr & ARM_CPSR_T) ? "Thumb" : rc == INTERP_STOP ? "no emulation" : "undefined");
            g_cop_dead = 1;
            break;
        }
        timers_tick_fast(cpu_guest_time_us());
    }
    dev_set_core(0);
    g_cur = saved;
    g_n_cop += n;
    credit();
    g_ns_cop += host_now_ns() - t0;
}

/* 1 if the parked CPU must run: a line is active, or the COP woke it */
static int cpu_wants_back(void) {
    return intc_cpu_irq() || intc_cpu_fiq() || !proc_cpu_sleeping();
}

/* the virtual CPU of the core that runs natively */
static struct vcpu *native_vcpu(void) { return g_native_cop ? &g_cop_v : &g_vcpu; }

/* Before the return to native code: the shadow state of the stubs (pv.c),
 * and the lines of the native core that a stub must not enable silently */
static void pv_out(void) {
    uint32_t pending = g_native_cop ? (intc_cop_irq() ? VCPU_I : 0) | (intc_cop_fiq() ? VCPU_F : 0)
                                    : (plat_irq_pending() ? VCPU_I : 0) | (plat_fiq_pending() ? VCPU_F : 0);
    pv_sync_out(native_vcpu(), pending);
}

/* 1 if pc is inside a stub of pv.c: only native code can continue there.
 * The stub entries themselves are where native code has to start again, so
 * they are not mid-stub: a scheduler that refused to resume there would send
 * the interpreter to a page it cannot fetch from, and the guest would trap
 * on every entry instead of running the stub. */
static int mid_stub(uint32_t pc) {
    return pv_in_page(pc) && !pv_is_entry(pc);
}

/* 1 if the CPU sleeps and the COP should run natively */
static int cop_wants_native(void) {
    return g_native_cop_on && cop_runnable() && !intc_cpu_irq() && !intc_cpu_fiq();
}

/* Interpret the code of a core (0: CPU, 1: COP) from c->r[15] while
 * trap-worthy instructions keep coming. The first instruction must execute
 * (it trapped, or it is an exception vector). Returns the number of
 * interpreted instructions. It also returns when the core sleeps and the
 * other core should run natively: schedule() switches. */
static uint64_t run_ahead(struct arm_cpu *c, int core, int sig, uint32_t addr) {
    struct vcpu *v = core ? &g_cop_v : &g_vcpu;
    const struct interp_env *env = core ? &g_cop_env : &g_env;
    uint64_t n = 0;
    uint32_t since_check = 0, slow_streak = 0, tick_skip = g_tick_every;
    struct interp_run run;
    memset(&run, 0, sizeof run);
    run.idle_limit = g_idle_limit;
    /* Thumb code is slower in the JIT than on the host: measured on the player
     * 2026-12-11, Thumb was single-stepped far slower than native, while the
     * same instructions execute natively at hardware speed and cost one trap
     * only where they touch a device or a privileged register (one in about
     * 90). The stretch exists to reach RUNAHEAD_IDLE fast instructions, but a
     * Thumb guest whose loop polls a device register marks every iteration
     * slow, so idle never reaches the limit and each trap paid the whole
     * RUNAHEAD_MAX budget of interpreted work - tens of milliseconds per trap,
     * which is the multi-second frame the owner reports. For Thumb the handler
     * therefore hands control back to native code as soon as the trap that
     * brought it here is serviced, and also when an ARM stretch crosses into
     * Thumb code (OSOS runs its UI in Thumb). THUMB_NATIVE=0 restores the old
     * stretch without a rebuild. */
    static int thumb_native = -1;
    if (thumb_native < 0) {
        const char *e = getenv("THUMB_NATIVE");
        thumb_native = (e && *e && atoi(e) == 0) ? 0 : 1;
    }
    run.native_thumb = core == 0 && thumb_native;
    g_cur = c;
    dev_set_core(core);
    /* Do not bump the JIT validation epoch here. Bumping it after every native
     * stretch made each interrupt force every chained block to revalidate:
     * 3.8 M block validations per 2 s (64 % of the JIT steps), measured on the
     * player while a menu pane redrew. Guest code that changes must follow the
     * ARM contract and invalidate the caches; the machine answers that with
     * jit_flush(), which discards the blocks, so the epoch adds no safety. */
    /* Never return to native code in page 0 unless it is mapped: then its code
     * compiles like any other and no interpreted stretch is needed. */
    while (n < RUNAHEAD_MAX || (c->r[15] < PAGE0_END && !mach_page0())) {
        run.budget = g_check_insns - since_check;
        if (core == 0 && g_prof_on && ((g_prof_jit_s++ & 15u) == 0u))
            prof_add(g_prof_jit_k, g_prof_jit_n, c->r[15]);
        int rc = g_jit_on ? jit_run(v, c, env, &run) : interp_run(v, c, env, &run);
        n += run.n;
        since_check += run.n;
        if (rc == INTERP_STOP && pv_in_page(c->r[15])) {
            if (!pv_emulate(v, c, &g_bus)) break;       /* inside a stub: native code continues */
            n++;
            since_check++;
            if (core) cop_deliver_irq_on(c);            /* a restore can let an interrupt in */
            else deliver_irq(c);
            continue;
        }
        if (g_tasklog) task_check();
        if (rc == INTERP_ERROR && mach_probe_hit(c->r[15], c->r[14])) {
            if (g_jit_on) jit_flush();                  /* the probe changed static code */
            continue;
        }
        if (rc == INTERP_ERROR) {
            /* A guest access the machine refused is the guest's own data abort,
             * not the end of the runner: the firmware's abort vector handles it
             * the way it would on the device. Measured 2026-12-11: a display
             * write to 0x39300280 after 271 s of guest time ended the runner
             * here instead, which is a frozen screen with a dead process. */
            if (s5l8702_enabled() && s5l8702_pending_abort_pc() == c->r[15]) {
                s5l8702_clear_pending_abort();
                vcpu_take_data_abort(v, c, c->r[15] + 8u);
                run.idle = 0;
                continue;
            }
            fatal("instruction cannot execute", c, sig, addr);
        }
        if (rc == INTERP_STOP) {
            if (n == 0 && sig != SIGALRM) fatal("trapped instruction cannot be interpreted", c, sig, addr);
            g_n_stop++;
            break;
        }
        if (core) {                                     /* the native COP's code */
            if (proc_cop_sleeping()) break;             /* schedule() goes back to the CPU */
            if (since_check >= g_check_insns) {
                cpu_credit_and_refresh();               /* the tick needs the new time */
                timers_tick_fast(cpu_guest_time_us_cached());
                if (cpu_wants_back()) break;            /* schedule() goes back to the CPU */
                cop_deliver_irq_on(c);
                since_check = 0;
            } else if (run.stop) {
                cop_deliver_irq_on(c);
            }
        } else if (plat_sleeping()) {
            credit();
            if (cop_wants_native() || !sleep_until_irq(c)) break;  /* schedule() parks the CPU */
            deliver_irq(c);
            run.idle = 0;
            since_check = 0;
        } else if (since_check >= g_check_insns) {
            if (++tick_skip >= g_tick_every) {
                tick_skip = 0;
                const int cprof = tick_prof_on();
                uint64_t cnow = cprof ? host_now_ns() : 0;
                cpu_credit_and_refresh();
                if (cprof) { uint64_t x = host_now_ns(); g_chk_ns[CHK_CLOCK] += x - cnow; cnow = x; }
                plat_timers_tick_fast(cpu_guest_time_us_cached());
                if (cprof) { uint64_t x = host_now_ns(); g_chk_ns[CHK_TIMERS] += x - cnow; cnow = x; }
                cop_slice(COP_SLICE_CHECK);
                if (cprof) { uint64_t x = host_now_ns(); g_chk_ns[CHK_COP] += x - cnow; cnow = x; }
            }
            if (tick_prof_on()) {
                uint64_t t0 = host_now_ns();
                deliver_irq(c);
                g_chk_ns[CHK_IRQ] += host_now_ns() - t0;
                g_chk_n++;
            } else {
                deliver_irq(c);
            }
            since_check = 0;
        } else if (run.stop) {
            /* An MSR or a device write can let an IRQ in. The guest's idle
             * loop unmasks IRQs for a few instructions only: a check at a
             * fixed interval can miss that window every time. */
            deliver_irq(c);
        }
        if (run.idle >= g_idle_limit && (c->r[15] >= PAGE0_END || mach_page0())) break;
        /* A slow access resets the idle count, so a guest that polls a device
         * never reaches the idle limit and used to interpret the whole
         * RUNAHEAD_MAX budget on every trap. The live ARM guest did this while
         * a menu redrew: about 2 s of every 2 s was spent in handlers. Once a
         * block has touched a device, native code is faster than another
         * interpreted block, so return to it after this block. Fast blocks
         * still accumulate idle and keep the trap amortized. */
        if (run.last_slow && n > 0 && (c->r[15] >= PAGE0_END || mach_page0())) {
            /* A stop (WFI, unmask window, host stop) must leave the handler
             * at once; only plain device-touching blocks are batched. */
            if (run.stop || ++slow_streak >= g_slow_batches) break;
        } else {
            slow_streak = 0;
        }
        /* At least one instruction must have run, or the trap that brought us
         * here would fire again unchanged and the handler would loop. Leave
         * for native code whenever the guest is in Thumb state, also when the
         * stretch started in ARM and crossed into Thumb (OSOS UI code), not
         * only when the trap itself came from Thumb. */
        if (n > 0 && core == 0 && thumb_native && (c->cpsr & ARM_CPSR_T) != 0 &&
            (c->r[15] >= PAGE0_END || mach_page0())) break;
    }
    g_cur = NULL;
    dev_set_core(0);
    credit();
    return n;
}

/* At the end of a handler: c is the state of the core that runs natively
 * next. While the CPU sleeps and the COP has work, the COP runs natively
 * and the CPU's registers wait in g_cpu_parked. The CPU comes back when one
 * of its lines is active, or when the COP sleeps. */
static void schedule(struct arm_cpu *c) {
    for (;;) {
        if (!g_native_cop) {
            if (!plat_sleeping()) {                     /* the CPU runs */
                deliver_irq(c);
                return;
            }
            if (cop_wants_native()) {                   /* park the CPU */
                cop_init();
                g_cpu_parked = *c;
                *c = g_cop;
                g_native_cop = 1;
                g_n_native_cop++;
                continue;
            }
            if (!sleep_until_irq(c)) continue;          /* the COP has work */
            deliver_irq(c);
            g_n_interp += run_ahead(c, 0, SIGALRM, 0);  /* the vector is in page 0 */
            continue;
        }
        if ((cpu_wants_back() || !cop_runnable()) && !mid_stub(c->r[15])) {
            g_cop = *c;                                 /* back to the CPU: it wakes, or it sleeps on */
            *c = g_cpu_parked;
            g_native_cop = 0;
            continue;
        }
        if (cop_irq_ready(NULL)) {
            cop_deliver_irq_on(c);
            g_n_cop += run_ahead(c, 1, SIGALRM, 0);
            continue;
        }
        return;                                         /* the COP runs */
    }
}

/* the host cannot execute in page 0: continue at the alias of the same code */
static void fix_native_pc(struct arm_cpu *c) {
    if (mach_page0()) return;               /* page 0 executes where it is */
    uint32_t alias = mach_exec_alias(c->r[15]);
    if (alias) c->r[15] = alias;
}

/* ---------- write watch (diagnostic) ----------
 * WATCH_WRITE=start-end (hex DRAM offsets, 0-based): log the guest
 * instructions that store into that part of DRAM, with the value stored.
 * The range is write-protected at every address the DRAM is mapped at; a
 * store faults, is logged once per distinct pc and value (at most
 * WW_MAX_PCS lines), and its
 * page is opened so the store completes when the instruction is retried.
 * on_tick() protects opened pages again, so later stores are seen too.
 * It costs a fault per watched page per tick: diagnostics only. Off unless
 * the variable is set. WATCH_MODE=access protects the range completely, so
 * loads are logged too (the "value" is then whatever the destination
 * register held): used to prove that bytes are never read. */
#define WW_MAX_PCS   64
#define WW_MAX_OPEN  64
#define WW_PAGE      4096u
static const uint32_t ww_bases[] = { 0x0u, 0x04000000u, 0x10000000u, 0x14000000u, 0x90000000u };
static const uint32_t ww_s5l_bases[] = { 0x08000000u, 0x48000000u, 0x88000000u };
static uint32_t g_ww_lo, g_ww_hi;               /* DRAM offsets; hi exclusive; 0/0: off */
static uint32_t g_ww_pc[WW_MAX_PCS], g_ww_val[WW_MAX_PCS];
static int g_ww_npc;
static uintptr_t g_ww_open[WW_MAX_OPEN];
static int g_ww_nopen;
static int g_ww_prot = PROT_READ | PROT_EXEC;  /* the protection of a watched page */

/* Protect (on) or open (off) the watched range at every DRAM alias. */
static void ww_protect_all(int on) {
    const uint32_t *bases = s5l8702_enabled() ? ww_s5l_bases : ww_bases;
    size_t nb = s5l8702_enabled() ? (sizeof ww_s5l_bases / sizeof ww_s5l_bases[0])
                                  : (sizeof ww_bases / sizeof ww_bases[0]);
    for (size_t i = 0; i < nb; i++)
        mprotect((void *)(uintptr_t)(bases[i] + g_ww_lo), g_ww_hi - g_ww_lo,
                 on ? g_ww_prot : PROT_READ | PROT_WRITE | PROT_EXEC);
}

/* Read WATCH_WRITE and protect its range. */
static void ww_init(void) {
    const char *e = getenv("WATCH_WRITE");
    unsigned long lo, hi;
    /* The Classic's DRAM is not a fixed 64 MB: VPOD_CLASSIC_RAM_MB sets it, up
     * to 96 MB. Taking the size from the machine keeps a watch over the extra
     * region, and a range that is still outside says so, because a silent
     * refusal reads as "nothing wrote there". */
    uint32_t dram_max = s5l8702_enabled() ? s5l8702_dram_bytes() : GUEST_DRAM_SIZE;
    if (!e) return;
    if (sscanf(e, "%lx-%lx", &lo, &hi) != 2 || hi <= lo || hi > dram_max) {
        fprintf(stderr, "watch: WATCH_WRITE %s is not inside DRAM (0..%08x); not watching\n", e, dram_max);
        return;
    }
    if (getenv("WATCH_MODE") && !strcmp(getenv("WATCH_MODE"), "access")) g_ww_prot = PROT_NONE;
    g_ww_lo = (uint32_t)lo & ~(WW_PAGE - 1);
    g_ww_hi = ((uint32_t)hi + WW_PAGE - 1) & ~(WW_PAGE - 1);
    ww_protect_all(1);
    fprintf(stderr, "watch: stores into DRAM %08x-%08x\n", g_ww_lo, g_ww_hi);
}

/* If addr is a store into the watched range, log it, open its page and
 * return 1 (the caller returns and the store is retried); else 0. */
#if defined(__arm__)
static int ww_fault(int sig, uint32_t addr, ucontext_t *uc) {
    if (sig != SIGSEGV || g_ww_hi == 0) return 0;
    const uint32_t *bases = s5l8702_enabled() ? ww_s5l_bases : ww_bases;
    size_t nb = s5l8702_enabled() ? (sizeof ww_s5l_bases / sizeof ww_s5l_bases[0])
                                  : (sizeof ww_bases / sizeof ww_bases[0]);
    for (size_t i = 0; i < nb; i++) {
        uint32_t off = addr - bases[i];
        if (addr < bases[i] || off < g_ww_lo || off >= g_ww_hi) continue;
        uint32_t pc = (uint32_t)uc->uc_mcontext.arm_pc;
        const unsigned long *r = &uc->uc_mcontext.arm_r0;
        uint32_t insn = *(const uint32_t *)(uintptr_t)pc;
        uint32_t val = (uint32_t)r[(insn >> 12) & 15];
        int known = 0;
        for (int k = 0; k < g_ww_npc; k++) known |= g_ww_pc[k] == pc && g_ww_val[k] == val;
        if (!known && g_ww_npc < WW_MAX_PCS) {
            g_ww_pc[g_ww_npc] = pc;
            g_ww_val[g_ww_npc++] = val;
            fprintf(stderr, "watch: pc %08x insn %08x stores to dram+%07x value r%u=%08x lr %08x\n", pc, insn, off,
                    (insn >> 12) & 15, (uint32_t)r[(insn >> 12) & 15], (uint32_t)uc->uc_mcontext.arm_lr);
            /* A store made by the runtime's interpreter on the guest's behalf:
             * name the guest instruction too (needs PCRING=1). */
            if (pc >= 0x30000000u && pc < 0x32000000u && interp_pc_ring_on)
                fprintf(stderr, "watch:   interpreted guest pc %08x\n",
                        interp_pc_ring[(interp_pc_ring_i + INTERP_PC_RING - 1) % INTERP_PC_RING] & ~1u);
        }
        uintptr_t page = (uintptr_t)addr & ~(uintptr_t)(WW_PAGE - 1);
        mprotect((void *)page, WW_PAGE, PROT_READ | PROT_WRITE | PROT_EXEC);
        if (g_ww_nopen < WW_MAX_OPEN) g_ww_open[g_ww_nopen++] = page;
        else { ww_protect_all(1); g_ww_nopen = 0; }
        return 1;
    }
    return 0;
}
#endif

/* Protect the pages ww_fault() opened (from on_tick). */
static void ww_rearm(void) {
    for (int k = 0; k < g_ww_nopen; k++) mprotect((void *)g_ww_open[k], WW_PAGE, g_ww_prot);
    g_ww_nopen = 0;
}

#if defined(__arm__)
/* Privileged instructions that trap in native code but need no handler round
 * trip once they are rewritten in guest memory.
 *
 *  - RepriseOS plants one-instruction CP15 DCache-clean helpers
 *    (mcr c7,c10/c14/c6,1 followed by bx lr) and the CFW runs its own
 *    DCache-clean loops. This memory model has no guest cache, so each of
 *    those MCRs is a no-op. Rewriting it to a conditional mov r0,r0 removes
 *    the trap for every later call too.
 *  - The CFW has leaf `msr cpsr_c, r0; bx lr` restore helpers. Their trap
 *    word becomes the PV_CL_RESTORE stub, which applies the control byte on
 *    the shadow word and returns; the current call starts in the stub.
 *
 * Replacing a guest word keeps the instruction semantics (the old JIT block,
 * if any, still does the same thing), so no JIT flush is needed. */
/* NATIVE_TRAP=1: after a trap word (SIGILL) for a privileged instruction,
 * emulate that one instruction and return to native code at once instead of
 * entering the JIT for a stretch. Native ARM is far faster than the JIT; the
 * cost is one signal (~5 us) per trap word. Leave the option off unless the
 * measurement on the player says the native path is faster. */
static int native_trap_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("NATIVE_TRAP");
        on = e && *e && atoi(e) != 0;
    }
    return on;
}

/* Run the one instruction a trap word stands for. 1 when it ran and the
 * native core can continue at the pc in c; 0 when the caller must use the
 * JIT stretch (not a trap word, Thumb, or an instruction the emulator
 * refused). */
static int emu_trap_word(struct arm_cpu *c) {
    uint32_t pc = c->r[15], insn = 0;
    if (c->cpsr & ARM_CPSR_T) return 0;
    if (!mach_fetch(pc, &insn)) return 0;
    uint32_t orig = priv_decode(insn);
    if (!orig) return 0;
    if (orig == PRIV_SEMIHOST) {
        env_semihost(NULL, c);
        return 1;
    }
    g_cur = c;
    dev_set_core(g_native_cop ? 1 : 0);
    int rc = vcpu_emu_priv(native_vcpu(), c, orig, &g_bus);
    dev_set_core(0);
    g_cur = NULL;
    if (rc != ARM_EMU_OK) {
        c->r[15] = pc;
        return 0;
    }
    return 1;
}

static int fast_guest_fix(struct arm_cpu *c) {
    uint32_t pc = c->r[15], insn = 0, next = 0;
    if (c->cpsr & ARM_CPSR_T) return 0;
    if (!mach_fetch(pc, &insn)) return 0;
    if (!mach_fetch(pc + 4u, &next)) return 0;

    /* RepriseOS Classic syscall entry: the hot trap pair at 0x0802dca8 is
     * mrs r2, CPSR; msr CPSR_c, #0x93, and 0x0802dcd0 is msr CPSR_c, #0x13
     * followed by bl 0x0802cf08. It runs about 5,000 times per second during
     * a menu scroll, and each trap costs a signal and a JIT stretch. Replace
     * the pair and the interrupt-enable trap with native stubs in the PV page,
     * then emulate this first pair in place. Only the exact words of that
     * build are patched, and only while the guest runs in SVC mode. */
    if (pc == 0x0802dca8u && pv_active() && insn == 0xe7f200f2u && next == 0xe7f819f3u &&
        (native_vcpu()->mode & VCPU_MODE_MASK) == VCPU_SVC) {
        uint32_t w28 = 0, w2c = 0;
        if (mach_fetch(pc + 0x28u, &w28) && mach_fetch(pc + 0x2cu, &w2c) &&
            w28 == 0xe7f811f3u && w2c == 0xebfffc8bu) {
            mach_mem_write(pc, 4, 0xe51ff004u);
            mach_mem_write(pc + 4u, 4, PV_SYS_ENTER);
            mach_mem_write(pc + 0x28u, 4, 0xe51ff004u);
            mach_mem_write(pc + 0x2cu, 4, PV_SYS_ENABLE);
            __builtin___clear_cache((char *)(uintptr_t)pc, (char *)(uintptr_t)(pc + 8u));
            __builtin___clear_cache((char *)(uintptr_t)(pc + 0x28u), (char *)(uintptr_t)(pc + 0x30u));
            c->r[2] = vcpu_cpsr(native_vcpu(), c);
            c->r[15] = pc + 4u;
            if (vcpu_emu_priv(native_vcpu(), c, 0xe321f093u, &g_bus) != ARM_EMU_OK) {
                c->r[15] = pc;
                return 0;
            }
            return 1;
        }
    }

    /* Harmless CP15 c7 MCR (DCache clean/invalidate, drain write buffer).
     * Not WFI (crm 0, op2 4) and not ICache invalidation (crm 5 or 7), which
     * must stay with the handler so WFI sleeps and code changes flush JIT, and
     * not the clean of new program code, whose address the handler collects. */
    if ((insn & 0x0f100010u) == 0x0e000010u && ((insn >> 8) & 15u) == 15u &&
        ((insn >> 20) & 1u) == 0 && ((insn >> 16) & 15u) == 7u) {
        unsigned op2 = (insn >> 5) & 7u, crm = insn & 15u;
        if (!(crm == 0u && op2 == 4u) && crm != 5u && crm != 7u &&
            !arm_publishes_code(env_fetch, NULL, pc, insn)) {
            uint32_t nop = (insn & 0xf0000000u) | 0x01a00000u;   /* mov r0, r0 */
            mach_mem_write(pc, 4, nop);
            __builtin___clear_cache((char *)(uintptr_t)pc, (char *)(uintptr_t)(pc + 4));
            c->r[15] = pc + 4;
            return 1;
        }
    }

    /* Leaf msr cpsr_c, r0; bx lr (trap word or raw instruction) -> native
     * Classic restore stub. Only the exact two-instruction leaf. */
    if (pv_active() && mach_fetch(pc + 4, &next) &&
        (next == 0xe12fff1eu || next == 0xe1a0f00eu)) {
        uint32_t orig = priv_decode(insn);
        if (!orig && (insn & 0xfffffff0u) == 0xe121f000u) orig = insn;
        if (orig == 0xe121f000u) {                    /* msr cpsr_c, r0 */
            mach_mem_write(pc, 4, 0xe51ff004u);       /* ldr pc, [pc, #-4] */
            mach_mem_write(pc + 4, 4, PV_CL_RESTORE);
            __builtin___clear_cache((char *)(uintptr_t)pc, (char *)(uintptr_t)(pc + 8));
            c->r[15] = PV_CL_RESTORE;
            return 1;
        }
    }
    return 0;
}

static void on_fault(int sig, siginfo_t *si, void *vctx) {
    ucontext_t *uc = vctx;
    struct arm_cpu c;
    uint32_t addr = (uint32_t)(uintptr_t)si->si_addr;
    if (ww_fault(sig, addr, uc)) return;
    uc_to_cpu(uc, &c);
    if (g_in_handler) {
        fprintf(stderr, "FATAL: fault inside the runner (sig=%d addr=%08x host pc=%08x)\n", sig, addr, c.r[15]);
        _exit(3);
    }
    g_in_handler = 1;
    g_pv_faults++;
    const int fprof = tick_prof_on();
    uint64_t ft0 = fprof ? host_now_ns() : 0, ft = ft0;
    freeze();
    pv_sync_in(native_vcpu());
    g_n_trap++;
    g_ring[g_ring_i].pc = c.r[15];
    g_ring[g_ring_i].addr = addr;
    g_ring[g_ring_i].sig = sig;
    g_ring_i = (g_ring_i + 1) % RING_SIZE;
    if (g_prof_on) prof_add(g_prof_fault_k, g_prof_fault_n, c.r[15]);
    if (g_trapprof_on) {
        int si = sig == SIGILL ? 0 : sig == SIGSEGV ? 1 : sig == SIGBUS ? 2 : 0;
        g_tprof_sig[si]++; g_tprof_total++;
        tprof_add(g_tprof_pc, g_tprof_pc_n, c.r[15]);
        if (sig == SIGSEGV || sig == SIGBUS) tprof_add(g_tprof_addr, g_tprof_addr_n, addr);
        if (sig == SIGILL && c.r[15] == 0x0802dca8u) {
            tprof_add(g_tprof_lr, g_tprof_lr_n, c.r[14]);
            uint32_t op = 0, arg0 = 0, slr = 0;
            if (!mach_mem_read(c.r[0], 4, &op)) tprof_add(g_tprof_op, g_tprof_op_n, op);
            if (!mach_mem_read(c.r[0] + 8u, 4, &arg0)) tprof_add(g_tprof_arg, g_tprof_arg_n, arg0);
            /* the IRAM trampoline's push {lr} sits at sp + 36 */
            if (!mach_mem_read(c.r[13] + 36u, 4, &slr)) tprof_add(g_tprof_oslr, g_tprof_oslr_n, slr);
        }
    }
    if (fprof) { uint64_t n = host_now_ns(); g_pv_fns[PV_ENTER] += n - ft; ft = n; }

    if (sig == SIGILL && (pv_trap(native_vcpu(), &c, &g_bus) || fast_guest_fix(&c) ||
                          (native_trap_on() && emu_trap_word(&c)))) {
        /* a stub of pv.c, or a trap word emulated in place: another mode, or
         * an interrupt that it enabled; native code continues */
        if (fprof) { uint64_t n = host_now_ns(); g_pv_fns[PV_IRQ] += n - ft; ft = n; }
        plat_timers_tick_fast(cpu_guest_time_us());
        schedule(&c);
        if (fprof) { uint64_t n = host_now_ns(); g_pv_fns[PV_SCHED] += n - ft; ft = n; }
        fix_native_pc(&c);
        periodic(&c, 0);
        if (fprof) { uint64_t n = host_now_ns(); g_pv_fns[PV_HOUSE] += n - ft; ft = n; }
    } else if (sig != SIGILL && addr == c.r[15] && !(c.r[15] < PAGE0_END && (s5l8702_enabled() || dev_remapped()))) {
        /* an instruction fetch fault outside page 0: a pc outside guest
         * memory, or low code before the remap (it runs at the DRAM base) */
        if (!mach_exec_alias(c.r[15])) fatal("bad guest pc", &c, sig, addr);
        g_n_exec++;
        c.r[15] = mach_exec_alias(c.r[15]);
    } else {
        /* A trap, or a fetch in page 0: the handler runs page 0 code. At
         * the alias address (0x04000000 + pc) the guest would see a wrong
         * pc, and pc-relative addresses (an IRAM function, for example)
         * would get bit 26. */
        if (sig != SIGILL && addr == c.r[15]) g_n_exec++;
        if (g_native_cop) g_n_cop += run_ahead(&c, 1, sig, addr);
        else g_n_interp += run_ahead(&c, 0, sig, addr);
        if (fprof) { uint64_t n = host_now_ns(); g_pv_fns[PV_IRQ] += n - ft; ft = n; }
        plat_timers_tick_fast(cpu_guest_time_us());
        schedule(&c);
        if (fprof) { uint64_t n = host_now_ns(); g_pv_fns[PV_SCHED] += n - ft; ft = n; }
        fix_native_pc(&c);
        periodic(&c, 0);
        if (fprof) { uint64_t n = host_now_ns(); g_pv_fns[PV_HOUSE] += n - ft; ft = n; }
    }
    pv_out();
    cpu_to_uc(&c, uc);
    thaw();
    if (fprof) {
        uint64_t n = host_now_ns();
        g_pv_fns[PV_EXIT] += n - ft;
        g_pv_fns[PV_TOTAL] += n - ft0;
    }
    g_in_handler = 0;
}

static void on_tick(int sig, siginfo_t *si, void *vctx) {
    ucontext_t *uc = vctx;
    struct arm_cpu c;
    (void)si;
    if (g_ww_nopen) ww_rearm();
    if (g_in_handler) return;
    const int prof = tick_prof_on();
    uint64_t t0 = prof ? host_now_ns() : 0, t = t0;
    g_in_handler = 1;
    g_pv_ticks++;
    freeze();
    cpu_refresh_guest_time();       /* a read here sees this tick's clock, not a stale one */
    pv_sync_in(native_vcpu());
    uc_to_cpu(uc, &c);
    if (g_prof_on) prof_add(g_prof_k, g_prof_n, c.r[15]);
    if (prof) { uint64_t n = host_now_ns(); g_pv_ns[PV_ENTER] += n - t; t = n; }
    plat_timers_tick(cpu_guest_time_us());
    if (prof) { uint64_t n = host_now_ns(); g_pv_ns[PV_TIMERS] += n - t; t = n; }
    uint64_t tick_now = g_frozen_at;
    if (g_native_cop) {                                 /* a CPU line, the COP's sleep or its interrupt */
        schedule(&c);
        if (prof) { uint64_t n = host_now_ns(); g_pv_ns[PV_SCHED] += n - t; t = n; }
        fix_native_pc(&c);
        cpu_to_uc(&c, uc);
        tick_now = 0;
    } else {
        cop_slice(COP_SLICE_TICK);
        if (prof) { uint64_t n = host_now_ns(); g_pv_ns[PV_COP] += n - t; t = n; }
        if (cpu_int_ready()) {
            /* the guest leaves its native code: interpret the IRQ entry */
            deliver_irq(&c);
            g_n_interp += run_ahead(&c, 0, sig, 0);
            plat_timers_tick_fast(cpu_guest_time_us());
            if (prof) { uint64_t n = host_now_ns(); g_pv_ns[PV_IRQ] += n - t; t = n; }
            schedule(&c);
            fix_native_pc(&c);
            cpu_to_uc(&c, uc);
            if (prof) { uint64_t n = host_now_ns(); g_pv_ns[PV_SCHED] += n - t; t = n; }
            tick_now = 0;
        }
    }
    periodic(&c, tick_now);
    if (prof) { uint64_t n = host_now_ns(); g_pv_ns[PV_EXIT] += n - t; t = n; }
    pv_out();
    thaw();
    if (prof) {
        uint64_t n = host_now_ns();
        g_pv_ns[PV_EXIT] += n - t;
        g_pv_ns[PV_TOTAL] += n - t0;
    }
    g_in_handler = 0;
}
#endif

/* ---- calibration: the kernel's cost of one trap ---- */

#if defined(__arm__)
static void on_calibrate(int sig, siginfo_t *si, void *vctx) {
    ucontext_t *uc = vctx;
    (void)sig; (void)si;
    uc->uc_mcontext.arm_pc += 4;
}

static void calibrate(void) {
    struct sigaction sa, old;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_calibrate;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGILL, &sa, &old);
    uint64_t t0 = host_now_ns();
    for (int i = 0; i < CALIBRATE_TRAPS; i++) __asm__ volatile(".word 0xe7f456f8" ::: "memory");
    g_kernel_ns = (host_now_ns() - t0) / CALIBRATE_TRAPS;
    sigaction(SIGILL, &old, NULL);
    fprintf(stderr, "cpu: one trap costs %llu ns\n", (unsigned long long)g_kernel_ns);
}

/* The first entry into the guest is a signal return: the kernel loads all
 * registers and the signal mask in one step. */
static void on_enter(int sig, siginfo_t *si, void *vctx) {
    ucontext_t *uc = vctx;
    struct arm_cpu c = g_start;
    (void)sig; (void)si;
    fix_native_pc(&c);
    pv_sync_out(&g_vcpu, 0);
    cpu_to_uc(&c, uc);
    sigemptyset(&uc->uc_sigmask);
    struct itimerval it = { { 0, TICK_US }, { 0, TICK_US } };
    setitimer(ITIMER_REAL, &it, NULL);
}

void cpu_run(const struct arm_cpu *start, const struct vcpu *v) {
    static uint8_t altstack[64 * 1024];
    stack_t ss = { .ss_sp = altstack, .ss_size = sizeof altstack, .ss_flags = 0 };
    struct sigaction sa;

    g_start = *start;
    g_vcpu = *v;
    if (s5l8702_enabled()) {
        g_env.coprocessor = s5l8702_cp15_op;
        g_env.page0_alias = S5L_IRAM_BASE;
    }
    env_ram_init();
    g_prof_on = getenv("PROFILE") != NULL;
    g_trapprof_on = getenv("TRAP_PROF") != NULL;
    if (getenv("HOSTPROF")) hostprof_start();
    /* A watched pc needs every instruction to pass through the interpreter,
     * or the count is only what the JIT happened to hand it. */
    g_jit_on = !getenv("NOJIT") && !getenv("VPOD_NO_JIT") && !getenv("VPOD_PC_HIT") && jit_init() == 0;
    interp_pc_ring_on = getenv("PCRING") != NULL;
    g_tasklog = getenv("TASKLOG") != NULL;
    g_cop_on = (mach_cold_boot() || g_cop_from_snap) && !getenv("NOCOP");
    g_native_cop_on = g_cop_on && !(getenv("NATIVE_COP") && !atoi(getenv("NATIVE_COP")));
    fprintf(stderr, "cpu: COP %s%s\n", g_cop_on ? "on" : "off", g_native_cop_on ? ", native while the CPU sleeps" : "");
    fprintf(stderr, "cpu: %s\n", g_jit_on ? "JIT on" : "JIT off");
    if (getenv("RUNAHEAD_IDLE")) g_idle_limit = (uint32_t)atoi(getenv("RUNAHEAD_IDLE"));
    if (getenv("RUNAHEAD_SLOW")) {
        int v = atoi(getenv("RUNAHEAD_SLOW"));
        if (v > 0) g_slow_batches = (uint32_t)v;
    }
    /* The measurement switch for the check stride (see g_check_insns). A value
     * below 8 would make the check itself the workload, so it is refused, and
     * the stride that ran is logged so a run can be attributed afterwards. */
    if (getenv("CHECK_INSNS")) {
        uint32_t stride = (uint32_t)atoi(getenv("CHECK_INSNS"));
        if (stride >= 8) g_check_insns = stride;
        fprintf(stderr, "cpu: check stride %u instructions\n", g_check_insns);
    }
    if (getenv("TIMER_TICK_EVERY")) {
        int every = atoi(getenv("TIMER_TICK_EVERY"));
        if (every >= 1 && every <= 64) g_tick_every = (uint32_t)every;
        fprintf(stderr, "cpu: timer tick every %u checks\n", g_tick_every);
    }
    sigaltstack(&ss, NULL);
    calibrate();
    g_time0 = cpu_guest_time_us();

    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER;   /* NODEFER: report a fault in the runner */
    sigemptyset(&sa.sa_mask);
    sigaddset(&sa.sa_mask, SIGALRM);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    ww_init();

    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_tick;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGALRM, &sa, NULL);

    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_enter;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigfillset(&sa.sa_mask);
    sigaction(SIGUSR1, &sa, NULL);

    fprintf(stderr, "cpu: enter guest pc=%08x cpsr=%08x sp=%08x\n",
            start->r[15], vcpu_cpsr(v, start), start->r[13]);
    kill(getpid(), SIGUSR1);
    for (;;) pause();
}
#else /* host: dynamic JIT when available (e.g. AArch64), else portable interpreter */
/* Run the guest on a non-ARM32 host (macOS Apple Silicon, ARM64/x86-64 Linux,
 * Windows, Android). Uses the host JIT whenever available and permitted by
 * W^X, with interp.c as an exact fallback.
 *
 * VPOD_EMU_MODE selects the emulation profile:
 *   performance (default): JIT on, large block-chaining budgets (32768),
 *                          amortised timer/housekeeping checks.
 *   accurate:              strict per-slice timer checks (128 insns), no
 *                          aggressive check coalescing; NOJIT=1 may also be
 *                          combined to force pure interpreter execution.
 */
struct cpu_loop_ctx {
    struct arm_cpu *c;
    uint64_t insns, max_insns;
    uint32_t slice_budget, house_stride, house_skip;
    int failed;
};

/* One cooperative slice step. Returns 1 to continue, 0 to stop, and 2 on
 * the web when the guest is parked so the worker loop can service input. */
static int cpu_step_once(struct cpu_loop_ctx *ctx) {
    struct arm_cpu *c = ctx->c;
    for (;;) {
        struct interp_run run;
        int rc;

        env_ram_refresh();
        cpu_refresh_guest_time();
        plat_timers_tick_fast(cpu_guest_time_us_cached());
        if (cpu_int_ready()) deliver_irq(c);
        if (plat_sleeping()) {
            int woke = sleep_until_irq(c);
#ifdef __EMSCRIPTEN__
            if (g_web_yield) {
                g_web_yield = 0;
                return 2;
            }
#endif
            if (!woke) continue;
            deliver_irq(c);
            continue;
        }
        memset(&run, 0, sizeof run);
        run.budget = ctx->slice_budget;
        rc = g_jit_on ? jit_run(&g_vcpu, c, &g_env, &run)
                      : interp_run(&g_vcpu, c, &g_env, &run);
        ctx->insns += run.n;
        g_n_interp += run.n;
        if (rc == INTERP_STOP && pv_emulate(&g_vcpu, c, &g_bus)) continue;
        if (rc == INTERP_STOP) {
            /* Name the word that stopped the run: printing a constant here
             * once read as "the code is zero" and sent a search the wrong way. */
            uint32_t word = 0;
            char text[12] = "unreadable";
            if (mach_fetch(c->r[15], &word)) snprintf(text, sizeof text, "%08x", word);
            fprintf(stderr, "cpu: cannot interpret %s at pc %08x (%s)\n",
                    text, c->r[15], (c->cpsr & ARM_CPSR_T) ? "Thumb" : "no model");
            print_state(c);
            print_pc_ring();
            ctx->failed = 1;
            return 0;
        }
        if (rc == INTERP_ERROR) {
            if (mach_probe_hit(c->r[15], c->r[14])) {
                if (g_jit_on) jit_flush();
                continue;
            }
            if (s5l8702_enabled() && s5l8702_pending_abort_pc() == c->r[15]) {
                s5l8702_clear_pending_abort();
                vcpu_take_data_abort(&g_vcpu, c, c->r[15] + 8u);
                continue;
            }
            fatal("instruction cannot execute", c, 0, c->r[15]);
        }
        if (++ctx->house_skip >= ctx->house_stride || run.stop) {
            ctx->house_skip = 0;
            cpu_credit_and_refresh();
            periodic(c, 0);
        }
        /* The headless gate stops at the first present: the frame is already
         * in the pipe, and the guest would otherwise idle at its WFI forever. */
        static int exit_after_frame = -1;
        if (exit_after_frame < 0) exit_after_frame = getenv("VPOD_EXIT_AFTER_FRAME") != NULL;
        if (exit_after_frame && g_frame_presented) {
            frameout_drain(2000);
            fprintf(stderr, "stop: first frame presented, VPOD_EXIT_AFTER_FRAME at %llu instructions\n",
                    (unsigned long long)ctx->insns);
            return 0;
        }
        if (ctx->max_insns && ctx->insns >= ctx->max_insns) {
            /* The periodic status line is the only other place this counter is
             * printed, so a hit late in the run was invisible: the last status
             * tick can be 150 M instructions before the limit. */
            fprintf(stderr, "stop: instruction limit %llu reached, pcwatch=%llu\n",
                    (unsigned long long)ctx->insns, (unsigned long long)interp_pc_hit_count());
            return 0;
        }
        return 1;
    }
}

#ifdef __EMSCRIPTEN__
static struct arm_cpu g_web_cpu;
static struct cpu_loop_ctx g_web_ctx;
static int g_web_active;

int cpu_web_active(void) { return g_web_active; }

/* Called by the worker pump between event-loop turns. 1 means keep running;
 * 0 means the guest is parked asleep and the next call can wait longer. */
int cpu_web_step(void) {
    if (!g_web_active) return 0;
    int rc = cpu_step_once(&g_web_ctx);
    if (rc == 0) {
        g_web_active = 0;
        mach_disk_sync();
        exit(g_web_ctx.failed);
    }
    return rc == 1 ? 1 : 0;
}
#endif

void cpu_run(const struct arm_cpu *start, const struct vcpu *v) {
    struct arm_cpu c = *start;
    uint64_t insns = 0, max_insns = 0;
    int failed = 0;
    const char *limit = getenv("VPOD_MAX_INSNS");
    const char *mode_env = getenv("VPOD_EMU_MODE");
    int accurate = mode_env && !strcmp(mode_env, "accurate");
    int trace_watches = getenv("VPOD_PC_HIT") || getenv("ITDB_TRACE") ||
                        getenv("ITDB_WATCH") || getenv("SW_WATCH") ||
                        getenv("PCRING");

    g_start = *start;
    g_vcpu = *v;
    if (s5l8702_enabled()) {
        g_env.coprocessor = s5l8702_cp15_op;
        g_env.page0_alias = S5L_IRAM_BASE;
    }
    env_ram_init();
    g_prof_on = getenv("PROFILE") != NULL;
    g_jit_on = !getenv("NOJIT") && !getenv("VPOD_NO_JIT") && !trace_watches && jit_init() == 0;
    interp_pc_ring_on = getenv("PCRING") != NULL;
    g_tasklog = getenv("TASKLOG") != NULL;
    g_cop_on = g_native_cop_on = 0;     /* the COP runs as one core here */
    if (limit) max_insns = strtoull(limit, NULL, 0);
    g_time0 = cpu_guest_time_us();

    uint32_t slice_budget = accurate ? 128u : (g_jit_on ? 4096u : 4096u);
    uint32_t house_stride = accurate ? 1u : (g_jit_on ? 16u : 8u);
    uint32_t house_skip = house_stride;

    fprintf(stderr, "cpu: host %s (%s mode, budget=%u), pc=%08x cpsr=%08x sp=%08x\n",
            g_jit_on ? "ARM64 JIT" : "interpreter",
            accurate ? "accurate" : "performance",
            slice_budget, c.r[15], vcpu_cpsr(v, &c), c.r[13]);
    dev_set_core(0);
#ifdef __EMSCRIPTEN__
    /* The worker pump calls cpu_web_step between event-loop turns, so page
     * input messages reach poll_input() while the guest runs or sleeps. */
    g_web_cpu = c;
    memset(&g_web_ctx, 0, sizeof g_web_ctx);
    g_web_ctx.c = &g_web_cpu;
    g_web_ctx.insns = insns;
    g_web_ctx.max_insns = max_insns;
    g_web_ctx.slice_budget = slice_budget;
    g_web_ctx.house_stride = house_stride;
    g_web_ctx.house_skip = house_skip;
    g_web_ctx.failed = failed;
    g_cur = &g_web_cpu;
    g_web_active = 1;
    return;
#else
    g_cur = &c;
    struct cpu_loop_ctx ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.c = &c;
    ctx.insns = insns;
    ctx.max_insns = max_insns;
    ctx.slice_budget = slice_budget;
    ctx.house_stride = house_stride;
    ctx.house_skip = house_skip;
    ctx.failed = failed;
    while (cpu_step_once(&ctx)) {}
    insns = ctx.insns;
    failed = ctx.failed;
    mach_disk_sync();
    exit(failed);
#endif
}
#endif
