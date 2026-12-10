# The full-experience milestones, and what each one waits on

The goal is an iPod Classic in the hand: the firmware's own menus, its slideshow
with the slow pan and zoom, its games, video, Cover Flow, an FM radio remote, a
computer that syncs, and a microSD card that Iridium sets up on first use.

This page is the single list. Each row states what the tree has today with a
file and a function, what blocks the rest, and the check that will prove the
step. A row is a programme, not a promise: a feature with no entry point named
is not started.

## The gate that governs every row

Every visual experience above is guest code. It runs at the speed this layer
executes it, so guest speed is the first row and the others are felt through
it.

**What the player runs** is the native engine with the Classic backend:
`tools/build-poc.sh` builds `runner-y2` from `machine.c cpu.c … s5l8702.c`, and
`machine.c` calls `cpu_run()` when `s5l8702_enabled()` is true. The player's own
log says so: `runner: S5L8702 cold boot at 08000000 (sp 22020000)`, `cpu: JIT
on`. `firmware/runner/classic.c` is the separate interpreter-only CLI the host
runs below use; it is not on the boot path.

An earlier session with the installed runner (`md5 c2bd412d0a3d105f57299c86a6df3b03`,
134 s) read 372,980,402 guest instructions in 134,934 ms with `p0=75,579,467`
(20.3%). The controlled pair of runs below replaces it as the speed record; the
session is kept only for that page-0 share.

The host figures below are for the CLI, not the player:

| What | Number | How |
| --- | --- | --- |
| Host CLI, interpreter, guest RAM on the heap | 427, 452, 426 ms per 20 M instructions | `NOJIT=1 VPOD_NO_DIRECT=1`, three runs |
| Host CLI, interpreter, guest RAM at its own address | **238, 237, 241 ms** per 20 M instructions (**1.8×**) | `NOJIT=1`, `classic_map_dram` in `firmware/runner/classic.c`, three runs |
| With instruction fetch also direct | 246 ms in one run | measured, then reverted: it bypassed the fetch instruments, and the suite reported 0 image pages |

The two paths agree on what the guest does and differ by 0.2% in interrupt
count: 7,427 IRQs and end pc `0x22001d90` on the heap against 7,442 IRQs and end
pc `0x00003088` with the direct map, both at 20 M instructions. The difference
is the slice boundary: a slow write used to end an interpreter slice, and a
direct write does not, so interrupts arrive at a 4096-instruction boundary
instead of almost every instruction. Nothing else in the run moved.

`classic_map_dram()` maps guest DRAM at `0x08000000` so a guest access is a host
access at the same address, and `interp.c` uses that mask for data. A host whose
address is taken falls back to the heap and behaves exactly as before. The
project suite passes with it: `tools/test-vpod-classic.sh` → device self-test
**PASS (99 checks)**, no FAIL line. The player's Classic path gets the same
mask from `s5l8702_update_direct()`, not from `classic_map_dram()`.

## Is the JIT needed? Not for the instruction set: it is a 2.35× win, and the crash without it was a bug

The guest is an ARM926EJ-S and the player's core is a Cortex-A7
(`docs/CLASSIC-6G.md` line 22 for the guest, `/proc/cpuinfo` `CPU part 0xc07`
for the core), so the guest's user-mode code runs on the player as written.
What must be trapped is privileged code (CP15, cache maintenance, exception
entry) and the few encodings a newer core answers differently: a v5 `SWP` under
the multiprocessing extension, and the v5 rotation of an unaligned word load,
which ARMv7 does not rotate. No fault reports that last difference, so a guest
that relies on it is silently wrong rather than trapped.
`cpu.c` already draws that line: SIGSEGV and SIGBUS for a device register,
SIGILL for a privileged instruction the loader replaced with a trap word, and a
1 ms timer for interrupts. The JIT is not a translator for a foreign host
either: `jit.h` line 1 says "ARM host only" and `jit.c` emits ARM words
(`emit()`, `0xe92d4ff8` = `push {r3-r11, lr}`).

Measured on the player 2026-12-10, one binary (`md5 020856c50fd7d64b01e6aa3fdc0969bd`)
in `/tmp`, each run 25 s against a copy of the disk image, both ending `rc=0`:

| Run | Guest instructions | Wall | Rate | `p0=` | Traps | One trap | Presents |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `NOJIT=1` | 91,752,425 | 23,876 ms | 3.84 M/s | – | 27,964 | 5,102 ns | 0 |
| default | 212,446,921 | 23,772 ms | **8.94 M/s** | 1,720,714 (0.81%) | 59,441 | 5,151 ns | 8 |

`p0=` exists only inside the JIT path, so it reads zero with the JIT off; it is
the count of instructions that fell back one at a time. The two runs end in
different phases of the boot (541 ATA commands against 167, 8 frames against
0), which is why the like-for-like figure uses the same instruction count: the
first sample of a 62 s `NOJIT=1` run at or above 212,446,921 instructions reads
`interp=215,693,615` at `gt=56,019 ms`. So the same 212 M instructions cost
23.8 s with the JIT and about 56 s without, **2.35×**. Raw lines:
`docs/evidence/jit-20261210/report.txt`.

**The runner used to need the JIT to start, through a bug fixed in the tree.**
With `NOJIT=1` it died with `sig=11 addr=00000000` in its first second: the guest
invalidates its caches during boot, `s5l8702.c:1163` answers that CP15 write with
`jit_flush()`, and with the JIT disabled `jit_init()` never ran, so
`build_stubs()` emitted its prologue through a null `g_code`. `jit_flush()` now
returns when `g_code` is null. **The fix is in the tree, not on the player: the
installed runner is still `c2bd412d0a3d105f57299c86a6df3b03` and still dies that
way with `NOJIT=1`.**

Page 0 remains the measured translation gate: `s5l8702: page 0 not mappable
(Invalid argument); page 0 runs interpreted`. The kernel returns EINVAL for every
`MAP_FIXED` at `0x0` and `0x1000`, anonymous or file-backed, with
`mmap_min_addr=0` and uid 0, while a mapping at `0x2000` succeeds. Its cost
depends on the phase: 0.81% of instructions in this boot and 20.3% in the
earlier session above. Quote the run.

**Next step here:** translate page-0 blocks from the IRAM alias, which
`code_base()` (`jit.c:703`) already reads at `pc + interp_env.page0_alias`
(`s5l8702_exec_alias()` returns `S5L_IRAM_BASE + pc`), then repeat these runs and
deploy the runner with the fix. The JIT stays until that comparison shows it is
not worth 2.35×.

## The rows

| Experience | In the tree today | What blocks it | Next check |
| --- | --- | --- | --- |
| Retail menus and GUI | the retail body boots to its Language screen in the model; its own drawing reaches the panel (`classic.c` `panel_cmd`/`panel_data`, `docs/CLASSIC-6G.md`) | guest speed; the disk handoff that names the resource volume (`docs/COMPATIBILITY-ROADMAP.md`) | panel capture of the main menu on the player, with the run's counters |
| Photo slideshow with the slow pan and zoom | not started; the firmware's slideshow is guest code that drives its own scaler | the photo library the guest indexes, and guest speed | `VPOD_COUNT_PC` on the slideshow entry pcs while the guest is given a photo folder; the number must be non-zero before any host-side effect is designed |
| Games | `docs/GAMES.md` states the bundle layout (`.ipg`, `Manifest.plist`) and the runtime boundary; no loader | the guest's own game runtime pcs are not named yet | the same counting check as the slideshow, with one bundle on the volume |
| Video | `docs/VIDEO-PIPELINE.md` maps the guest's movie path with file offsets and the host-decode takeover point | the takeover is designed, not built; no movie has played in the model | a movie started in the guest and the panel showing its first decoded frame |
| Cover Flow and 3D | the layer models the LCD port, not the guest's 3D path; the front end has a host GPU presenter for the finished frame (`iridium-gpu.c`, `panel_present_guest`) | Cover Flow is drawn by guest code through its own libraries, so "acceleration" means either a faster guest or a named hook where the guest's draw calls can be served from the host | name the guest's draw entry points from the disassembly before choosing between those two |
| FM radio remote | `docs/FM-RADIO.md`: the layer presents an accessory that declares the RF tuner lingo (0x07), so the firmware's Radio menu appears | the accessory protocol path is written; it has not been exercised on the panel in this pass | the guest's Radio menu on the panel while the accessory is presented |
| USB storage passthrough (guest's own stack) | measured on the 6G: the Rockbox guest claims the core, answers READ CAPACITY, INQUIRY and READ(10), and block 0 read through it matches the image (handoff log, 2026-12-08) | a retailer body does not start its USB stack at all, so it never claims the core; and on the player 2026-12-10 the host enumerated `05ac:1261` with a **0-byte disk** while `runner.log` ended `runner: hibernated`, so a guest that stops leaves a dead mass-storage device on the bus | withdraw the guest's presentation when the runner stops, or keep the runner awake while a host session is open; check is `lsblk` showing the guest's real size |
| USB HID mode | the Rockbox guest enables both storage and HID drivers (`usb_core_enable_driver(1, true)` in the trace) | no HID report has been read from the guest yet | one HID report through the guest's own stack, byte-compared with what the guest composed |
| iTunes/Finder sync | `docs/USB-SYNC.md`, `docs/STATUS.md`: the volume is HFS+ clean, the native database is version 13 with 148 tracks, and a host-side writer works on a disposable copy | no host has performed a Finder sync; that step needs the Mac and the cable | `SYNC_OBSERVED` from `tools/sync-resume` after a Finder sync |
| microSD onboarding | **present**: Iridium's `Storage` page inspects the card and offers the split (`podium-conduit.c`, `storage_page`), `card_onboarding` offers set-up for a new card, and the flow restarts to stage it | not exercised on the panel in this pass | insert a blank card, take the offer, and read the staged layout back from the card |

## The order

1. **Guest speed** (native execution in the Classic machine, not a translation
   cache). Every other row is felt through it.
2. **The disk handoff**, so the retail body can load its resource volume and
   reach its own screens. That is the same work as the retail menu row.
3. **Name the guest's entry points** for slideshow, games and Cover Flow by
   counting execution at candidate pcs. A row without a measured entry point is
   not ready to build.
4. **USB**: repeat the storage walk from a second firmware, then one HID report.
5. **Sync and onboarding**: both need the player and a human at the host.

Nothing in this list is a firmware branch. Each row is a hardware or protocol
contract, or a measurement that names the guest code involved.
