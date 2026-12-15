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
#include "frameout.h"
#include <math.h>
#include "pv.h"
#include "s5l8702.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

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
    /* A two-instruction patch rather than a whole function. The handler does
     * the replaced work and then continues at `next` (a guest address). */
    int instr;
    uint32_t next;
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

/* The Classic's ATA controller block, from the literal the two task-file
 * leaves load into r3 (`ldr r3, [pc, #...]` -> 0x38700000). The prologue guard
 * below pins the exact build, so the constant cannot drift away from the code
 * that uses it. */
#define S5L_ATA_BASE    0x38700000u
#define ATA_PIO_READY   0x78u       /* bit 1: ready to accept; bit 0: answer ready */
#define ATA_PIO_RDATA   0x7cu       /* the latched answer, consumed by reading it */
#define ATA_SPIN_MAX    4096u       /* a model bug must not hang the runner */

/* Wait for a bit of the controller's readiness register, natively.
 *
 * The guest spins on this register, and in native guest code every iteration
 * is a trap of about 24 us (pv.c). Here the same wait is a call into our own
 * model, so the poll costs nothing. The wait is kept rather than skipped
 * because it is the contract the drivers rely on: the answer port is only
 * valid once the controller says so. Returns 1 when the bit came up, 0 on the
 * bound, which is a model fault and is reported once by the caller. */
static int ata_wait(uint32_t bit) {
    for (uint32_t i = 0; i < ATA_SPIN_MAX; i++) {
        uint32_t v = 0;
        mach_mem_read(S5L_ATA_BASE + ATA_PIO_READY, 4, &v);
        if (v & bit) return 1;
    }
    return 0;
}

static void ata_spin_fault(const char *which) {
    static int said;
    if (!said) {
        said = 1;
        fprintf(stderr, "hooks: ata-%s: the controller never became ready in "
                "%u polls; the hook proceeded and the model needs looking at\n",
                which, ATA_SPIN_MAX);
    }
}

/* One task-file register write: the address in r0, the byte in r1, r0 left 0.
 *
 * The guest leaf is `ldr r3,[pc]; ldr r2,[r3,#0x78]; tst r2,#2; beq -1;
 * strb r1,[r0]; mov r0,#0; bx lr`. ata_write_taskfile calls it twelve times
 * per command (the LBA48 double-write order), so one disk command costs at
 * least twenty-four traps before any spin iteration is counted. */
static void hle_ata_write(struct arm_cpu *c) {
    if (!ata_wait(2)) ata_spin_fault("write");
    mach_mem_write(c->r[0], 1, c->r[1] & 0xffu);
    g_calls++;
    c->r[0] = 0;
    c->r[15] = c->r[14];
}

/* One task-file register read: the address in r0, a halfword destination in
 * r1, r0 left 0.
 *
 * The accesses are performed in the guest's own order, including the first
 * store of the cycle-starting read, because the answer port at +0x7c is
 * consumed by reading it and the model's state depends on that order. */
static void hle_ata_read(struct arm_cpu *c) {
    uint32_t started = 0, answer = 0;
    if (!ata_wait(2)) ata_spin_fault("read");
    mach_mem_read(c->r[0], 2, &started);           /* starts the bus cycle */
    mach_mem_write(c->r[1], 2, started);
    if (!ata_wait(1)) ata_spin_fault("read");
    mach_mem_read(S5L_ATA_BASE + ATA_PIO_RDATA, 2, &answer);
    mach_mem_write(c->r[1], 2, answer);
    g_calls++;
    c->r[0] = 0;
    c->r[15] = c->r[14];
}

/* The OS's scroll step: object in r0, wheel delta in r1 (position counts),
 * speed in r2; returns in r0 the number of items to move.
 *
 * Every scrolling screen of the Classic OS reaches this one function through
 * one wrapper (0x081b0e4c, 23 callers: the lists, Cover Flow, the volume and
 * scrub bars), each with an object of its own. The OS's version (0x081b0d4c)
 * multiplies the delta by an acceleration factor [+12], which doubles every
 * [+48] ms while events keep arriving within 400 ms of each other. It then
 * divides by the screen's own counts per item [+24], 2 to 24 depending on the
 * screen. That suits a ring the finger slides over. The Y2's wheel has
 * detents, and the model sends one fixed packet per detent. So the same
 * detent moved one row in a list, two or three covers in Cover Flow and more
 * than one volume step, and a quick turn moved several items per detent once
 * the factor had doubled.
 *
 * This keeps the OS's arithmetic and the state it carries: the remainder at
 * +20 and the last delta at +16. It divides by the model's counts per detent,
 * so a slow turn is exactly one item on every screen. A fast turn adds a
 * curve here: the OS's own factor doubled on a fixed 48 ms cadence, which
 * moved one Cover Flow album by two or three on a quick detent and made the
 * volume jump in large steps. The interval between completed detents is the
 * speed, measured on the host clock, so it does not depend on the guest's
 * clock stopping in wfi. Reversal and a pause reset the curve. The two
 * deadlines at +4 and +8 are read only by the OS's version, so they are left
 * as they are. Does not play the click: the callers do that with the count
 * returned here. */

/* Host milliseconds, only for the wheel curve. Monotonic: the guest clock
 * advances in bursts and would make a slow turn look fast. */
static uint64_t hle_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}
/* Audio_SetOutputLevel(level, channel): the OSOS mixer's applied output stages.
 * The volume object (SetVolume at 0x08155d00) calls it twice per change:
 * channel 0 with the user level after the volume limit (0..256), then
 * channel 1, the play/pause fade stage, with 256 or a ramp (0x08155c44 steps
 * it by 5 per tick). Only channel 0 is the listener's volume: it goes to the
 * host, which sets speaker, jack and Bluetooth, and the guest's own channel-0
 * stage is held at full scale so the samples are not attenuated twice. The
 * fade channel stays in the guest, where its ramp belongs. Forwarding both
 * channels left the host at channel 1's 256 after every change, so the wheel
 * never changed what the listener heard. */
static void hle_classic_output(struct arm_cpu *c) {
    uint32_t level = c->r[0];
    uint32_t channel = c->r[1];
    uint32_t cb = 0;
    static uint32_t last = 0xffffffffu;

    c->r[5] = level;                    /* the replaced mov r5,r0 */
    if (channel == 0u && level <= 256u) {
        if (!level) cb = VOLUME_MUTE;
        else if (level < 256u) {
            double db = 20.0 * log10((double)level / 256.0);
            cb = db <= -57.0 ? VOLUME_MUTE : (uint32_t)(-db * 100.0 + 0.5);
        }
        if (cb != last) {
            last = cb;
            fprintf(stderr, "classic: output level %u/256 -> host %u cB\n", level, cb);
            mach_volume(cb, cb);
            s5l8702_volume_hooked();    /* the snapshot poll must not override this */
        }
        c->r[5] = 256u;
    }
    c->r[4] = channel;                  /* the replaced mov r4,r1 */
    c->r[15] = 0x81a66ccu;              /* continue at the bl that fetches the mixer */
    g_calls++;
}

/* Preferences_GetClickerRoute: ldr r0,[r0,#0xf00]; ldr r0,[r0,#0xb00];
 * bx lr (0x080465fc). The value is the listener's clicker preference, one of
 * Clicker_Off/Speaker/Headphones/Both (0x608e/0x6090/0x608f/0x608d). The
 * firmware's click engine reads it for every click; publishing it here lets
 * the host put the tick on the same output and stay silent when it is Off. */
static void hle_clicker_route(struct arm_cpu *c) {
    uint32_t prefs = 0, route = 0;
    mach_mem_read(c->r[0] + 0xf00u, 4, &prefs);
    if (prefs) mach_mem_read(prefs + 0xb00u, 4, &route);
    mach_clicker_route(route);
    c->r[0] = route;
    c->r[15] = c->r[14];
}

static void hle_wheel_detent(struct arm_cpu *c) {
    static int trace = -1, shown;
    static uint64_t last_move_ms;
    static uint32_t last_obj;
    static int32_t last_sign, streak, pending;
    uint32_t obj = c->r[0], rem = 0, step = 0;
    int32_t delta = (int32_t)c->r[1];
    int32_t per = (int32_t)s5l8702_wheel_detent_counts();
    if (per <= 0) per = 1;                         /* WHEEL_UNITS=0 must not divide by zero */
    if (obj != last_obj) {
        streak = 0;
        pending = 0;
        last_sign = 0;
        last_move_ms = 0;
        last_obj = obj;
    }
    mach_mem_read(obj + 20, 4, &rem);
    int32_t total = (int32_t)rem + delta;
    int32_t base = total / per;                    /* truncates toward zero, as the OS's divide does */
    int32_t sign = delta > 0 ? 1 : delta < 0 ? -1 : 0;
    int32_t moves = 0;
    int mult = 1;
    /* The OS's scroll step takes a positive move count as a downward move.
     * The raw ring position rises on a clockwise turn. The sign that reaches
     * this hook is the converted delta; returning sign made a clockwise turn
     * move the selection down on the player (runner 8b46), while -sign moved
     * it up. This is separate from the pad's absolute orientation: the pad map
     * is already clockwise, and a game reads its touch position unchanged. */

    if (sign && last_sign && sign != last_sign) {
        pending = 0;                               /* a reversal drops the tail */
        streak = 0;
    }
    if (base) {
        uint64_t now = hle_now_ms();
        uint64_t gap = last_move_ms && now >= last_move_ms ? now - last_move_ms : 1000u;
        /* 150 ms between detents is a slow turn: one item. Under 80 ms the
         * turn is a spin. The first two detents of a spin still move one
         * item each, so a quick two-notch flick is exactly two covers; then
         * the rate rises 2, 3, 4 and stays at four. This is the useful part
         * of the OS's acceleration without its unbounded doubling. */
        if (gap >= 150u) {
            streak = 0;
            pending = 0;                           /* a pause drops the tail */
        } else if (gap < 80u && streak < 8) {
            streak++;
        } else if (gap >= 80u) {
            streak = 0;
        }
        if (streak > 2)
            mult = streak - 1 > 4 ? 4 : streak - 1;
        if (sign) last_sign = sign;
        last_move_ms = now;
        /* The screen consumes at most one item per call: a 16-count delta
         * returned as 2 moved nothing in Cover Flow and the menu (measured).
         * Give it one, and keep the rest as pending items for the delta-0
         * calls each packet already makes, so no detent is lost and a spin
         * still drains at the accelerated rate. */
        int32_t want = base * mult;
        moves = sign;                              /* clockwise turns move down */
        pending += want - sign;                    /* the tail stays in input counts */
        if (pending > 6) pending = 6;
        if (pending < -6) pending = -6;
    } else if (!delta && pending) {
        moves = pending > 0 ? 1 : -1;              /* drain one per guest call */
        pending -= pending > 0 ? 1 : -1;
    }
    mach_mem_write(obj + 12, 4, 1);                /* factor 1: this hook did the curve */
    mach_mem_write(obj + 16, 4, (uint32_t)delta);  /* last delta: the OS's reversal test */
    mach_mem_write(obj + 20, 4, (uint32_t)(total - base * per));
    if (trace < 0)
        trace = getenv("WHEEL_TRACE") != NULL ||
                access("/run/podium/wheel-trace", F_OK) == 0;
    if (trace && shown < 200) {
        shown++;
        mach_mem_read(obj + 24, 4, &step);
        fprintf(stderr, "hooks: wheel-detent obj %08x delta %d (screen step %u, per detent %d) -> %d pending %d x%d\n",
                obj, delta, step, per, moves, pending, mult);
    }
    g_calls++;
    c->r[0] = (uint32_t)moves;
    c->r[15] = c->r[14];
}

static const struct hook HOOKS[] = {
    /* memcpy: cmp r2, #3 / bls <byte tail> / ands ip, r0, #3 — the forward
     * copy the firmware calls from its busiest paths. */
    { "memcpy", 0x07cae0u, { 0xe3520003u, 0x9afe0d94u, 0xe210c003u }, hle_copy, 0, 0 },
    /* memmove: subs r3, r0, r1 / cmpcs r2, r3 / bls <forward copy> — the
     * overlap decision every memmove starts with. */
    { "memmove", 0x07cb94u, { 0xe0503001u, 0x21520003u, 0x9affffcfu }, hle_copy, 0, 0 },
    /* The Classic's two task-file leaves. The offsets are file offsets into
     * reprise.body, read back from the shipped image; the guest moves its
     * image down by 0xaf98 during boot, so these words execute at 0x080b9d74
     * and 0x080b9d3c and the planted jump travels with them. Both are opt-in
     * (HLE=ata-write,ata-read). No hook is installed unless HLE names it, so
     * a run that does not name them is byte-for-byte the old behaviour. */
    { "ata-write", 0x0c4d0cu, { 0xe59f3014u, 0xe5932078u, 0xe3120002u }, hle_ata_write, 0, 0 },
    { "ata-read", 0x0c4cd4u, { 0xe59f302cu, 0xe5932078u, 0xe3120002u }, hle_ata_read, 0, 0 },
    /* The Classic OS's scroll step (hle_wheel_detent): file offset 0x1bbce4,
     * which executes at 0x081b0d4c once the image has moved down by 0xaf98.
     * It sits at the same offset in the retail 2.0.5 OS and in RepriseOS.
     * On the Classic it is on by default: the OS's fixed cadence does not fit
     * the Y2's discrete detents. HLE=none turns it off. */
    { "wheel-detent", 0x1bbce4u, { 0xe92d41f0u, 0xe1a06002u, 0xe1a05001u }, hle_wheel_detent, 0, 0 },
    /* Audio_SetOutputLevel: mov r5,r0; mov r4,r1; bl ... at 0x081A66C4. */
    { "classic-output", 0x1b165cu, { 0xe1a05000u, 0xe1a04001u, 0xebfa1aadu },
      hle_classic_output, 1, 0x81a66ccu },
    /* Preferences_GetClickerRoute at 0x080465fc; file offset 0x51594. */
    { "clicker-route", 0x51594u, { 0xe5900f00u, 0xe5900b00u, 0xe12fff1eu },
      hle_clicker_route, 0, 0 },
};

uint32_t hle_trap_word(unsigned i) {
    return i < HLE_SLOTS && g_active[i] ? UDF_BASE | i : 0;
}

int hle_patch(uint32_t *image, size_t words) {
    const char *e = getenv("HLE");
    int n = 0, classic = s5l8702_enabled();
    /* Hooks are opt-in, except the Classic mixer gain: without it the guest's
     * own volume never reaches the host after the firmware moved to PCM
     * scaling. The signature check still leaves a different build untouched. */
    if (e && (!*e || !strcmp(e, "0") || !strcmp(e, "none"))) return 0;
    if (!e) e = "";
    for (unsigned i = 0; i < sizeof HOOKS / sizeof HOOKS[0] && i < HLE_SLOTS; i++) {
        const struct hook *h = &HOOKS[i];
        size_t w = h->addr / 4;
        int wanted = strstr(e, h->name) != NULL ||
                     (classic && (!strncmp(h->name, "classic-", 8) ||
                                  !strncmp(h->name, "clicker-", 8) ||
                                  !strcmp(h->name, "wheel-detent")));
        if (!wanted) continue;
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
        fprintf(stderr, "hooks: %s at %08x %s\n", h->name, h->addr,
                h->instr ? "reports the guest volume" : "runs natively");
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
