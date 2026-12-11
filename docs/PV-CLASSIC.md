# Paravirtualising the Classic bodies' interrupt mask

Status, 2026-12-11: nothing in this pass touches the interrupt-mask work below —
no code, no build, no device run. The pass changed the Classic guest's extension
update path only; its evidence is in `docs/CLASSIC-REPRISE.md`. The text below
still holds the 2026-12-10 state.

Status, 2026-12-11 (third pass). **The device A/B has now run, on the player,
and the change works: it removes 36% of the guest's traps.** The measurement and
its limits are in "What the device measured" below. The earlier status is kept
for the record:

> Status, 2026-12-10 (second pass). The change below is **applied and statically
> verified; it has never run.** `pv.h` carries the two addresses, `pv.c` carries
> both stubs, the five-word anchored match, the `pv_is_entry`/`pv_emulate` cases
> and the four trap arms, and `firmware/poc/tests/test-pv-scan.sh` passes. What
> is still missing is the only thing that decides the change: **a device A/B.**
> The host cannot stand in for it, because this change removes traps from
> *natively executing ARM code* and the host build runs the interpreter on
> x86-64, where there are no traps to remove.

## What the device measured

Run on the player over Wi-Fi SSH, 2026-12-11, runner `runner-y2` md5
`91afdd75e223e56383451c1bceaa3146`, guest `reprise.bin`, disk
`/media/sd/.vpod/classic-disk.img`. `PODIUM_NO_PV=1` is the A/B switch: it skips
`pv_init()`, so `pv_active()` is false and `pv_patch_scan()` never runs. The
runner was driven directly rather than through the front end, and the disk was
left read-only (`DISK_WRITE` unset) so a throwaway run could not touch the
owner's media. Window: the `st` status line at ~32.6 s of guest time.

| | PV on | PV on (repeat) | PV off |
| --- | --- | --- | --- |
| mask functions paravirtual | 8 | 8 | — (none) |
| trap words left by `priv_patch` | 224 | 224 | 233 |
| **traps** | **7,714** | **7,726** | **12,026** |
| IRQs | 5,111 | 5,144 | 8,082 |
| JIT blocks translated | 588,115 | 591,480 | 1,235,662 |
| guest time | 32,576 ms | 32,668 ms | 32,547 ms |

**Traps fall 36%** (7,714/7,726 against 12,026), IRQs 37%, and JIT translation
less than half, over the same guest-time window. The two PV-on runs are 0.2%
apart, so the figure is reproducible rather than a single sample.

**What this does not say, and it matters.** Both sides end parked at the same
pc, `0x08b3d750` in the CFW payload, with `cpsr=0x400000f3` — SVC mode, I and F
set. So this is a 36% trap reduction *measured in a park*, not in drawing or
navigation. The same A/B on Rockbox 6G
(`/data/podium/rb/ipod6g/rockbox.bin`) is a flat no-change — traps 127 with PV
against 126 without, `interp` 3.09 M either way — because that guest spends the
window asleep (`sleep=2,789`, `irq=2,808`, ~110 K instructions/s at
pc `0x08083844`), so there are almost no mask calls to remove.

**The conclusion to carry forward: the Classic guests are not slow here, they
are parked.** A guest executing 110 K instructions/s while sleeping 100 times a
second is not paying a trap tax; it is waiting. Trap cost is a real and now
measured second-order win, but the first-order problem is whatever each body is
waiting for. Driving the runner standalone may itself be part of the park — the
front end supplies the panel handshake and the key path — so the next A/B worth
running is through `podium-emulator` with injected input, where a navigating
guest can show whether 36% fewer traps is visible as frames.

Two claims in the draft below are now settled and are kept only to show the
reasoning:

- **The anchor is unambiguous in the real bodies.** The five words occur
  **exactly once** in every shipped image: file offset `0x39d470` in the
  `0xAF98`-based bodies (`0x39dc70` in the `0x800`-headered containers), which
  is guest `0x083924D8`, matching the disassembly below. The same offset holds
  in the retail and the CFW body, so the pair is stock OS code and one patch
  covers both. Measured by byte search over eight shipped artifacts.
- **The restore stub does not clobber `r0`.** The draft worried about this (see
  "the one semantic wrinkle" below); the applied array avoids it by pushing
  `{r1, r2, r3, r12}` and using `r3` as the compare temp, so `r0` is read and
  never written. The mandatory unpatched comparison run stands for every other
  reason, but not for this one.

One further measured note on the anchoring argument: the bare two-word tail
`msr CPSR_c, r0; mov pc, lr` occurs **once** in the whole 10 MB body, and that
occurrence is the pair itself. The five-word anchor is therefore correct and
cheap, but in these bodies it is not load-bearing — it prevents a collision
that does not exist here, and would matter for a different image.

## Why this is the performance change

`pv.c` is what makes native execution pay. Its own header states the cost it
removes: the firmware masks interrupts through two small leaf functions
"thousands of times per second (the drawing code and the kernel's locks)", and
"in native code each MRS and MSR is a trap of about 24 us. The traps also kept
the CPU's drawing code in the handler, at JIT speed."

Its three hardcoded sites are the **iPod Video's**: `IRQ_RESTORE 0x289eb8`,
`IRQ_DISABLE 0x289ec0`, `MASK_SAVE 0x084644`. `pv_patch_scan()` adds nine
opcode-matched patterns on top, but every one of them is anchored on
`mrs r0..r3, cpsr` followed by an `orr`/`bic` of `#0x80`/`#0xc0` — the shapes
Rockbox and the Video retailOS use.

**Corrected 2026-12-11 by measurement — the draft's premise here was wrong.**
It claimed "a Classic body matches none of them, so no Classic firmware is
accelerated". A pattern-by-pattern scan of the shipped bodies, driven by the
arrays read out of `pv.c` itself so the count cannot drift from the code, says
otherwise:

| image | leaf sites matched (pattern, guest address) |
| --- | --- |
| retail 2.0.5 body | `if_disable_ptr` `0x081A5CA4`, the Classic pair `0x083924D8`, plus four in the loader prefix (file `0x1e70`..`0x1ea8`, below the `0xAF98` load base) |
| RepriseOS body | the same, plus `if_disable_full` `0x08A1AC48` |
| Rockbox 6G | `rb_irq_save`, `rb_irq_off`, `rb_irq_on` — 3 sites, no Classic pair |
| Video retail 5.5G | `if_disable_full`, `if_disable_ptr` — 2 sites |

So the Classic bodies match *more* existing patterns than the Video body does,
and the Video's own advantage was never pattern coverage. The device agrees with
the scan exactly: a reprise boot logs `s5l8702: 8 interrupt mask functions
paravirtual` — six single-pattern sites plus the Classic pair, which the scan
counts twice because it installs two stubs.

The draft's conclusion survives its premise: the Classic pair is still the
valuable site, because it is the pair the kernel locks and drawing code call.
But "the Classic path is not wired into the acceleration" was not the
explanation for slow Classic navigation, and the next section records what the
device actually measured.

## The two functions, from the disassembly

Two adjacent leaf functions in `firmware/.cache/classic/dis.txt` (guest
addresses, post-relocation), present in `reprise.body`:

```
83924d8: e121f000   msr CPSR_c, r0        ; irq_restore(old_cpsr)
83924dc: e1a0f00e   mov pc, lr
83924e0: e10f0000   mrs r0, CPSR          ; irq_disable() -> old CPSR in r0
83924e4: e321f093   msr CPSR_c, #0x93     ; SVC mode (0x13) | I (0x80), F clear
83924e8: e1a0f00e   mov pc, lr
```

Three facts decide the design:

- **They write `CPSR_c` only** — bits 7:0, so mode, I, F and T. They do **not**
  write the flags (bits 31:27) and do **not** write A (bit 8), which the Video's
  `msr cpsr, r0` (fsxc) does. A stub must therefore preserve the caller's flags
  and the shadow word's A bit, which `pv.c`'s shadow word V already holds.
- **`irq_disable` stores a constant**, `0x93`, rather than OR-ing the old value.
  So it forces SVC mode. When the guest is already in SVC that is just "set I";
  when it is not, it is a mode change, and a stub cannot swap banked registers —
  it must trap, exactly as `stub_restore` traps on a mode change today.
- **Both exits are `mov pc, lr`**, so the existing two-word redirect
  (`ldr pc, [pc, #-4]` plus the stub address) fits without disturbing anything
  after them.

Two further restore-shaped leaves sit at `0x8a1ac50` (`msr CPSR_c, r1; bx lr`)
and `0x8a1ac58` (`msr CPSR_c, r0; bx lr`). Both are past the OS image's end
(`0x08a182c0`), so they belong to the CFW payload rather than the shared OS.
Leave them until the pair above is measured.

## Anchoring: why the restore cannot be matched on its own

`irq_restore` is two words and does not begin with `mrs`, so it fails
`pv_patch_scan()`'s quick filter — and adding a bare two-word pattern for
`msr CPSR_c, r0; mov pc, lr` would be **unsafe**: that pair is also the *tail*
of any longer function that restores CPSR before returning, and patching a tail
would redirect out of the middle of a function, skipping its epilogue.

Anchor on the five-word run instead. Detect at the `mrs` of `irq_disable`
(which passes the existing filter) and look **backwards** two words for the
restore pair. Patch both only when all five words match:

```
    [i-2] e121f000   [i-1] e1a0f00e        <- irq_restore
    [i  ] e10f0000   [i+1] e321f093   [i+2] e1a0f00e   <- irq_disable
```

That is specific enough to be safe, is pure byte matching, and names no
firmware — so a body carrying the run is accelerated, a body without it runs
unpatched, and nothing tests for "reprise" or "classic". This is the same rule
`image_patch.c` applies when it verifies an ORIGINAL before replacing it.

## The stubs, encoded

Addresses to add to `pv.h`, continuing the existing spacing:

```c
#define PV_CL_RESTORE   (PV_BASE + 0x880u)  /* msr CPSR_c, r0; mov pc, lr */
#define PV_CL_DISABLE   (PV_BASE + 0x900u)  /* mrs r0,CPSR; msr CPSR_c,#0x93 */
```

### `stub_cl_disable`

Returns the old CPSR in r0 and sets V to `(V & 0x100) | 0x93`, keeping A. Traps
when the guest is not already in SVC, because that is a banked-register change.

```c
static const uint32_t stub_cl_disable[] = {
    0xe3a0c40fu,    /*  0 mov r12, #PV_BASE */
    0xe59c0000u,    /*  1 ldr r0, [r12]          ; V */
    0xe10f1000u,    /*  2 mrs r1, cpsr           ; host flags */
    0xe20114f8u,    /*  3 and r1, r1, #0xf8000000 */
    0xe1800001u,    /*  4 orr r0, r0, r1         ; old CPSR as the guest sees it */
    0xe200101fu,    /*  5 and r1, r0, #0x1f      ; current mode */
    0xe3510013u,    /*  6 cmp r1, #0x13          ; already SVC? */
    0x1a000003u,    /*  7 bne 11                 ; no: the handler does the mode change */
    0xe2001c01u,    /*  8 and r1, r0, #0x100     ; keep A */
    0xe3811093u,    /*  9 orr r1, r1, #0x93      ; SVC | I, F clear */
    0xe58c1000u,    /* 10 str r1, [r12]          ; V */
    0xe12fff1eu,    /* 11 bx lr */
    TRAP_MODE,      /* 12 */
};
```

Note the `bne` at index 7 targets index 11 only if the branch offset is right:
`11 - 7 - 2 = 2`, so the word must be `0x1a000002`, **not** `0x1a000003`, and the
trap must then sit at index 12 with `bx lr` at 11. Re-derive this offset when
applying rather than trusting the comment: it is the one place a transcription
error is silent. The listing above is deliberately left with the arithmetic
shown so it is checked.

### `stub_cl_restore`

Takes r0 = the value the guest passed to `msr CPSR_c, r0`. It normalises r0 into
a full CPSR word that has the same effect — current flags, V's A bit, r0's low
byte — so the **existing** `TRAP_MODE` and `TRAP_DELIVER` handlers can finish it
unchanged, since they expect a full CPSR in r0. It preserves the caller's flags
because `msr CPSR_c` does not write them.

```c
static const uint32_t stub_cl_restore[] = {
    0xe92d000cu,    /*  0 push {r2, r3} */
    0xe10fc000u,    /*  1 mrs r12, apsr          ; caller's flags */
    0xe3a0240fu,    /*  2 mov r2, #PV_BASE */
    0xe5923000u,    /*  3 ldr r3, [r2]           ; V */
    0xe20010ffu,    /*  4 and r0, r0, #0xff      ; CPSR_c is bits 7:0 only */
    0xe2033c01u,    /*  5 and r3, r3, #0x100     ; keep A from V */
    0xe1800003u,    /*  6 orr r0, r0, r3 */
    0xe18c0000u,    /*  7 orr r0, r12, r0        ; r0 = equivalent full CPSR */
    0xe5923000u,    /*  8 ldr r3, [r2]           ; V again, for the mode compare */
    0xe0231000u,    /*  9 eor r1, r3, r0 */
    0xe311001fu,    /* 10 tst r1, #0x1f          ; mode change? */
    /* bne -> the TRAP_MODE arm */
    0xe7e81050u,    /*    ubfx r1, r0, #0, #9 */
    0xe5821000u,    /*    str r1, [r2]           ; V */
    0xe5921004u,    /*    ldr r1, [r2, #4]       ; P: pending lines */
    0xe1d11000u,    /*    bics r1, r1, r0        ; pending and now enabled? */
    /* bne -> the TRAP_DELIVER arm */
    0xe128f00cu,    /*    msr apsr_nzcvq, r12    ; restore the caller's flags */
    0xe8bd000cu,    /*    pop {r2, r3} */
    0xe12fff1eu,    /*    bx lr */
    /* TRAP_MODE arm:     msr apsr_nzcvq, r12; pop {r2, r3}; TRAP_MODE */
    /* TRAP_DELIVER arm:  msr apsr_nzcvq, r12; pop {r2, r3}; TRAP_DELIVER */
};
```

The two branch offsets and the two trap arms are left to be filled when the
array is laid out, for the same reason as above — `stub_if_restore` is the model
to copy, and it uses `0x1a000007` and `0x1a000005` for exactly this shape.

**The one semantic wrinkle to settle with a test, not by reasoning:** this stub
clobbers r0. The original `msr CPSR_c, r0; mov pc, lr` preserves it. r0 is AAPCS
scratch and the function is reached by `bl`, and `pv.c`'s header already states
its stubs "use r0, r1, r12 and the flags as the firmware's functions may", so
this should be safe — but it is the first stub in the file to rewrite its own
argument, so the first run should be compared against an unpatched run.

## Integration points

1. `pv.h` — the two `#define`s above.
2. `pv.c` — the two arrays, beside the existing stubs.
3. `pv.c` `pv_install()` — two `memcpy` lines in the block at lines 253-264.
4. `pv.c` `pv_patch_scan()` — the five-word backward-anchored match described
   above; it does not fit the `pats[]` table, so it goes in the loop body as a
   separate case before the table walk.
5. `pv.c` `pv_is_entry()` — two cases.
6. `pv.c` `pv_emulate()` — two cases, because the JIT and interpreter cannot
   fetch from the stub page. `PV_CL_DISABLE` mirrors `PV_RB_IRQ_SAVE`
   (`c->r[0] = vcpu_cpsr(v, c)`, then set mode SVC and `v->ctl |= VCPU_I`);
   `PV_CL_RESTORE` mirrors `PV_IF_RESTORE`, calling
   `vcpu_emu_priv(v, c, MSR_CPSR_C_R0, bus)` so the control-byte-only semantics
   come from the one place that already implements them.
7. Nothing in `pv_trap()` needs a new kind, because both arms reuse `TRAP_MODE`
   and `TRAP_DELIVER` — but those are dispatched by **pc** (see the check at
   `pv.c:534`), so the two new trap pcs must be added wherever the existing
   restore arms are recognised.

## The check that decides it

Build the device runner and run the Classic guest twice, once with the scan
reaching the new sites and once with them disabled, and compare:

```sh
tools/build-poc.sh
# then on the player, per guest:
TICK_PROF=1    # read the prof: line, g_n_trap and g_n_interp
```

Pass conditions, in order of importance:

1. **The guest still boots and draws.** A paravirt bug shows up as a hang or a
   wrong mode, so an unpatched comparison run is mandatory, not optional.
2. `g_n_trap` falls materially and `g_n_interp` falls with it, because fewer
   traps means fewer handler stretches.
3. `tools/test-vpod-classic.sh` and `tools/test-all --device off` stay green, so
   the Video path and Rockbox are unregressed — `pv_patch_scan()` is shared, and
   a new pattern that accidentally matched a Rockbox or Video leaf would show up
   there.
4. Frames per second on the panel, which is the only number the owner feels.

**Not done:** no code was applied, nothing was compiled, no stub has executed,
and the fps win is unquantified. The addresses and the five-word anchor are
static evidence from the disassembly; everything about what they are worth is
unmeasured.
