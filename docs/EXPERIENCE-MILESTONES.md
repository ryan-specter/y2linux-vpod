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
executes it, so the interpreter is the first row and the others are felt
through it. Measured 2026-12-10:

| What | Number | How |
| --- | --- | --- |
| Player, reprise body | 520,949,486 guest instructions in 183,409 ms (2.84 M per second), 42 presents | `/data/podium/run/runner.log`, `interp=` and `gt=` fields |
| Player CPU | Cortex-A7, ARMv7-A rev 3, Thumb-2, VFPv4, NEON | `/proc/cpuinfo` on the player, `CPU part 0xc07` |
| Player, the JIT | **on** (`cpu: JIT on`): 12,511 translated blocks, 5,854,193 block entries and 53.2 M memory operations inside translated code in that session; one trap costs 5,949 ns | `/data/podium/run/runner.log`, the `jit=` and `jit: step/read/write` fields |
| Host, interpreter, guest RAM on the heap | 427, 452, 426 ms per 20 M instructions | `NOJIT=1 VPOD_NO_DIRECT=1`, three runs |
| Host, interpreter, guest RAM at its own address | **238, 237, 241 ms** per 20 M instructions (**1.8×**) | `NOJIT=1`, `classic_map_dram` in `firmware/runner/classic.c`, three runs |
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
**PASS (99 checks)**, no FAIL line.

## No JIT is needed

The guest is an ARM926EJ-S and the player's core is a Cortex-A7
(`docs/CLASSIC-6G.md` line 22 for the guest, `/proc/cpuinfo` `CPU part 0xc07`
for the core), so the guest's user-mode code runs on the player as written. The
exceptions are narrow and known: privileged code (CP15, cache maintenance,
exception entry) must always be trapped, and a trap layer also has to answer for
anything the newer core refuses, such as a v5 `SWP` under the multiprocessing
extension. A JIT is therefore not the road to speed. The road is the one the
Video machine already takes: `firmware/runner/cpu.c` runs guest code **natively
in this process** and traps
only what the host cannot do: a device-register access (SIGSEGV, SIGBUS), a
privileged instruction or semihosting call (SIGILL, the loader having replaced
each with a trap word), and a 1 ms timer tick for interrupts.

The JIT in `firmware/runner/jit.c` exists because the runner may interpret
instead, and it is not an x86-64 translator: `jit.h` line 1 says "ARM host
only" and `jit.c` emits ARM words (`emit()`, `0xe92d4ff8` = `push {r3-r11,
lr}`). On the player it is on and busy. What it cannot do is remove the
translation step, and the counters show that speed has not come from it: the
interpreter still advances 2.84 M guest instructions per second in the same
session the JIT ran.

**Next step here:** move the Classic machine onto `cpu.c`'s execution model
instead of writing an ARM translation cache. `classic_map_dram()` above is
already the memory half: guest data at the address the guest uses, so a guest
access is a host access. The missing half is the trap: leave the device windows
out of guest DRAM, decode the faulting access, and hand it to the same `dev_*`
handlers. `cpu.c` is the worked example, and the measured 5,949 ns trap cost
bounds how many device accesses per second the player can take. Gate it with a
differential run against the interpreter: same image, same instruction budget,
digest of guest DRAM.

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
