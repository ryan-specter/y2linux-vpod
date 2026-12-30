#!/bin/sh
# test-interp-dsp: the host interpreter executes the ARMv5TE saturating add
# and subtract (QADD, QSUB, QDADD, QDSUB) and the signed halfword multiplies
# (SMULxy, SMULWy, SMLAxy, SMLAWy, SMLALxy) the way an ARM926EJ-S does.
#
# Each case puts one instruction in front of interp_run() through the fetch
# callback (no direct RAM), runs a budget of one, and checks the destination,
# the sticky Q flag (CPSR bit 27: set on saturation, never cleared by these
# instructions) and the next pc. A click-wheel game executes QADD r8, r12, r0
# at 0x18049384; before the interpreter knew these forms, the run stopped
# there. SMULWB was once run as SMLAWB with r0, and SMULTB as a W form: every
# blended pixel of Spore Origins had the wrong colour. Needs a Linux host (the runner's build target); runs on any CPU.
set -eu
# 32-bit ARMv7 hosts (the Y1/Y2): build with the product runner's Cortex-A7
# NEON/VFPv4 flags; tests also use 64-bit file offsets like the product build.
arm_flags=""
case $(uname -m) in
    armv7*|armv8l) arm_flags="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm" ;;
esac
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$ROOT/firmware/runner"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
[ "$(uname -s)" = Linux ] || { echo "test-interp-dsp: SKIP - needs Linux"; exit 0; }

cat > "$tmp/t.c" <<'EOF'
#include "interp.h"
#include <stdio.h>
#include <string.h>

static uint32_t g_word;                          /* the one instruction under test */
static uint32_t g_r1 = 1000;                     /* the third operand of the accumulates */
static int fetch(void *ctx, uint32_t pc, uint32_t *w) { (void)ctx; (void)pc; *w = g_word; return 1; }

/* Run one instruction with r12 = m, r0 = n and the Q flag as given; check
 * r8, Q and pc. Returns 1 on a pass. */
static int one(const char *name, uint32_t insn, int32_t m, int32_t n,
               int q_in, int32_t want, int q_want) {
    static struct vcpu v;
    struct arm_cpu c;
    struct interp_env env;
    struct interp_run run;
    int rc;

    memset(&c, 0, sizeof c);
    memset(&env, 0, sizeof env);
    memset(&run, 0, sizeof run);
    c.cpsr = 0x13u | (q_in ? ARM_CPSR_Q : 0u);   /* SVC, ARM state */
    c.r[15] = 0x08000000u;
    c.r[12] = (uint32_t)m;
    c.r[0] = (uint32_t)n;
    c.r[1] = g_r1;
    env.fetch = fetch;
    run.budget = 1;
    g_word = insn;
    rc = interp_run(&v, &c, &env, &run);
    int q = (c.cpsr & ARM_CPSR_Q) != 0;
    if (rc != INTERP_OK || run.n != 1 || (int32_t)c.r[8] != want || q != q_want ||
        c.r[15] != 0x08000004u) {
        printf("FAIL %s: rc %d n %u r8 %08x (want %08x) Q %d (want %d) pc %08x\n",
               name, rc, run.n, c.r[8], (uint32_t)want, q, q_want, c.r[15]);
        return 0;
    }
    return 1;
}

int main(void) {
    int ok = 1;
    /* QADD r8, r12, r0 (the game's word): r8 = r12 + r0 */
    ok &= one("qadd", 0xe100805cu, 5, 7, 0, 12, 0);
    ok &= one("qadd sat+", 0xe100805cu, 0x7fffffff, 1, 0, 0x7fffffff, 1);
    ok &= one("qadd sat-", 0xe100805cu, (int32_t)0x80000000, -1, 0, (int32_t)0x80000000, 1);
    ok &= one("qadd keeps Q", 0xe100805cu, 1, 1, 1, 2, 1);
    /* QSUB r8, r12, r0: r8 = r12 - r0 */
    ok &= one("qsub", 0xe120805cu, 10, 3, 0, 7, 0);
    ok &= one("qsub sat-", 0xe120805cu, (int32_t)0x80000000, 1, 0, (int32_t)0x80000000, 1);
    /* QDADD r8, r12, r0: r8 = r12 + sat(2 * r0) */
    ok &= one("qdadd", 0xe140805cu, 1, 3, 0, 7, 0);
    ok &= one("qdadd double sat", 0xe140805cu, 0, 0x40000000, 0, 0x7fffffff, 1);
    /* QDSUB r8, r12, r0: r8 = r12 - sat(2 * r0) */
    ok &= one("qdsub", 0xe160805cu, 10, 2, 0, 6, 0);
    ok &= one("qdsub sat", 0xe160805cu, -2, 0x40000000, 0, (int32_t)0x80000000, 1);
    /* halves: r12 = -2 : 3, r0 = 5 : -7 (top : bottom) */
    const int32_t m = (int32_t)0xfffe0003, n = 0x0005fff9;
    ok &= one("smulbb", 0xe168008cu, m, n, 0, 3 * -7, 0);
    ok &= one("smultb", 0xe16800acu, m, n, 0, -2 * -7, 0);
    ok &= one("smulbt", 0xe16800ccu, m, n, 0, 3 * 5, 0);
    ok &= one("smultt", 0xe16800ecu, m, n, 0, -2 * 5, 0);
    ok &= one("smlabb", 0xe108108cu, m, n, 0, 1000 + 3 * -7, 0);
    ok &= one("smlatb", 0xe10810acu, m, n, 0, 1000 + -2 * -7, 0);
    ok &= one("smlabt", 0xe10810ccu, m, n, 1, 1000 + 3 * 5, 1);
    ok &= one("smlatt", 0xe10810ecu, m, n, 0, 1000 + -2 * 5, 0);
    /* W: (r12 * half of r0) >> 16; r12 = 0x00f80000 is a red channel in Spore's blend */
    ok &= one("smulwb", 0xe12800acu, 0x00f80000, 0x7fff0100, 0, 0xf800, 0);
    ok &= one("smulwt", 0xe12800ecu, 0x00f80000, 0x0100ffff, 0, 0xf800, 0);
    ok &= one("smulwb negative", 0xe12800acu, -65536, 7, 0, -7, 0);
    ok &= one("smlawb", 0xe128108cu, 0x00f80000, 0x7fff0100, 0, 0xf800 + 1000, 0);
    ok &= one("smlawt", 0xe12810ccu, 0x00f80000, 0x0100ffff, 0, 0xf800 + 1000, 0);
    ok &= one("smlalbb", 0xe148108cu, 3, 7, 0, 0, 0);     /* r8:r1 = 1000 + 21, the high half stays 0 */
    g_r1 = 0x7fffffff;
    ok &= one("smlabb overflow", 0xe108108cu, 1, 1, 0, (int32_t)0x80000000, 1);
    ok &= one("smlawb overflow", 0xe128108cu, 65536, 1, 0, (int32_t)0x80000000, 1);
    puts(ok ? "test-interp-dsp: PASS - saturating adds, halfword multiplies and Q"
            : "test-interp-dsp: FAIL");
    return ok ? 0 : 1;
}
EOF
# The interpreter links against the machine: the production runner's files
# (as test-pc-watch builds them) without its entry point, so the test owns main().
srcs="acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c dev_dwc2.c
      dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c disk_extent.c dock.c
      dram_backing.c frameout.c hle.c hostprof.c image_patch.c interp.c jit.c jobs.c machine.c media.c
      privtrap.c pv.c rb_root.c s5l8702.c uartc.c usb_bridge.c usb_bridge_dwc2.c usb_classic.c
      usb_role.c vcpu.c vdisk.c video.c"
cc $arm_flags -O1 -std=gnu99 -D_FILE_OFFSET_BITS=64 -I. -o "$tmp/t" "$tmp/t.c" $srcs faad/*.o -lpthread -lm \
    >"$tmp/build.log" 2>&1 || { tail -8 "$tmp/build.log"; echo "test-interp-dsp: FAIL - build"; exit 1; }
"$tmp/t"
