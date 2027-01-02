# iPod emulators: the full mental model and the gap-fill plan for vPod

Status: 2027-01-01. Owner-authorised internal planning page (names reference
projects, like `06-reference-implementations.md`; names stay in `docs/plan/`).

Sources: the Emulation General Wiki page
`https://emulation.gametechwiki.com/index.php/IPod_emulators` (fetched
2027-01-01), plus each project's own README and GitHub metadata read the same
day. Nothing in this page was executed on this Mac; every "boots / works" claim
is quoted from the project's own documentation or measured map, and is marked
with who measured it. Where vPod has measured something itself, the vPod truth
ledger (`00-mental-model.md` §10) wins.

Companion pages: `00-mental-model.md` (what vPod is and its gaps),
`06-reference-implementations.md` (the subsystem-by-subsystem oracle survey),
`fliwheel-analysis.md` (the Fliwheel deep-dive and the plan delta) and
`../VPOD-PLAY-PLAN.md` (the vPod Play plan, written against fliwheel 1.2).

---

## 0. What this page is for

vPod is not one more desktop emulator. It is a **native runner**: the guest's
ARM code executes on the Y2's ARMv7 core with traps and hooks at the device
boundary, and Linux supplies the panel, audio route, disk and USB. Every project
below instead emulates the guest on a desktop CPU (interpreter, TCG JIT, or
Unicorn) or high-level-emulates a game runtime.

So the value of an emulator to vPod is never "drop it in". It is one of three
things:

1. **An oracle** — a second implementation that proves what the silicon does
   for a contract vPod is guessing at (S5L8702 devices, PP502x devices, the
   display compositor, audio, boot).
2. **A generation model** — code, data or measured behaviour for a family vPod
   does not carry (PP5020 4G/mini, PP5002 1G/2G, nano 1G/3G/6G/7G).
3. **An idea that maps** — a feature or harness vPod lacks (boot from the reset
   vector with a synthesised identity, service diagnostics, save states,
   wheel-touch input, FireWire/SBP-2 disk mode, snapshot boot, a benchmark
   protocol).

This page answers, for every emulator on the wiki list plus the three the wiki
links in prose (NanoEmu, Fliwheel, nano1g-unicorn-c, Anachronano):

- repo/link, status, licence,
- which iPod generations/SoCs it covers,
- emulation approach (LLE / HLE / Unicorn),
- what it does better than vPod,
- the gap in vPod it points at, and the gap-fill plan.

---

## 1. At a glance

| Project | Link | Status (last push, 2027-01-01) | Licence | Generations (SoC) | Approach | Best at |
|---|---|---|---|---|---|---|
| ipod-emulator | github.com/siggifly/ipod-emulator | active (2026-12-08; created 2026-08-14; 62★) | GPL-3.0-or-later (+ CC BY-SA research) | 5G/5.5G Video (PP5022) | Full-system LLE, from scratch (Rust) | Boot from reset vector, synthesised boot ROM, firmware download/build, diagnostics |
| clicky | github.com/daniel5151/clicky | active-ish (2026-11-28; created 2019; 277★) | **none in repo** | PP5020/PP5021: mini 1G/2G, 4G B/W, Photo, Color, 5G, nano 1G (partial) | Full-system LLE, from scratch (Rust, custom ARM7TDMI) | Old-generation PP502x device semantics, per-model status matrix, diagnostics |
| qemu-ipod-classic | github.com/davidmonterocrespo24/qemu-ipod-classic | active (2026-09-04; 57★) | GPL-2.0 (QEMU fork) | Classic 6G (S5L8702), Video 5G (PP5022C) | Full-system LLE on QEMU (TCG) | S5L8702 device oracle; retailOS music through guest I2S; compositor order/alpha rule |
| freemyipod QEMU | github.com/freemyipod/qemu | active (2026-09-04; 13★) | GPL-2.0 (QEMU fork) | Classic 6G (S5L8702) + nano 3G machine; nano 5G branch WIP | Full-system LLE on QEMU (TCG) | Independent S5L8702 boot study: CLCD controller, USB cable, wheel; freemyipod community data |
| lemonjesus qemu-ipod-nano | github.com/lemonjesus/qemu-ipod-nano | **inactive** (last commit 2024-04-03, authored 2023-09) | GPL-2.0 (QEMU fork) | nano 3G (S5L8702 family) | Full-system LLE on QEMU (TCG) | Only QEMU bring-up of nano 3G; SPI NOR, NAND FTL, HW JPEG, LCD |
| lemonjesus iPod-n3g-emulator | github.com/lemonjesus/iPod-n3g-emulator | **inactive** (2022-12-24) | GPL-3.0 | nano 3G | Unicorn (Capstone) + paravirtual helpers | Lesson: interpreter bring-up is too slow for full firmware |
| emupod | emupod.com · github.com/davidbarnhart/emupod.com | active (2026-10-27; created 2026-10-21; 6★) | MIT | 1G/2G (PP5002, 2×ARM7TDMI) | Full-system LLE, from scratch (Rust; WASM build) | Oldest generation; FireWire SBP-2 disk mode → NBD/iSCSI; in-browser demo; card library |
| NanoEmu | github.com/tenspav/NanoEmu | active (2026-11-27; created 2026-10-13; 13★) | **none in repo** (QEMU GPL-2.0; bundled NanoSync GPL-3.0) | nano 7G (S5L8747) | Full-system LLE on QEMU 9.1.2 + snapshot boot | nano 7G retailOS (Pixo); snapshot-resume boot; PowerVR MBX Lite GPU (NanoGL); emulator tools |
| nano1g-unicorn-c | github.com/Hackin7/nano1g-unicorn-c | active-ish (pushed 2026-12-26; last commit 2026-08-13; 0★) | GPL-2.0-or-later | nano 1G (PP502x) | Unicorn 2.x LLE + paravirtual hooks | Minimal C/Unicorn harness for Rockbox nano 1G; benchmark methodology |
| Anachronano | github.com/surfine/Anachronano | active (created 2026-12-30, pushed 2026-12-31; 28★) | MIT (QEMU parts GPL-2.0-or-later) | nano 7G (Pixo OS 1.1.2), nano 6G (Pixo OS 1.2) | Full-system LLE on QEMU, saved-state boot | Original nano 6G/7G firmware on macOS and iOS; iOS data sync with write-back; measured performance |
| Fliwheel | github.com/xXJSONDeruloXx/fliwheel | active (2026-12-24 = v1.4.0; created 2026-08-25; 32★) | GPL-3.0 | click-wheel games (5G + nano) via HLE; **also 5.5G firmware** (vendored ipod-emulator) and **nano 3G firmware** (own S5L8702) | HLE game runtime on an ARMv4T/ARMv5TE interpreter + two full machines | Game coverage (63 5G + 49 nano), wheel touch, save states/rewind/FF, iPod-style menu, USB/IP sync, desktop+Android+iOS |

Reading the wiki table with corrected cells (the wiki grid only lists the first
four projects, and is stale in both directions):

| Family → model | clicky | ipod-emulator | qemu-ipod-classic | emupod | others |
|---|---|---|---|---|---|
| 1G/2G | ✗ (declined) | ✗ | ✗ | ✓ | — |
| 3G | ✗ | ✗ | ✗ | ✗ | — (no emulator) |
| 4G B/W, 4G Photo, Color, mini 1G/2G | ✓ (5G rows untested, mini 2G untested) | ✗ | ✗ | ✗ | — |
| 5G / 5.5G | ~ (rows exist, untested; README says PP5020 focus) | ✓ | ✓ (menus, Rockbox) | ✗ | Fliwheel (games; firmware via vendored ipod-emulator from v1.3/1.4) |
| Classic 6G (7G same SoC) | ✗ (declined: different SoC) | ✗ | ✓ | ✗ | freemyipod QEMU ~ (boot-to-draw, no fs) |
| nano 1G | ~ (diagnostics + Rockbox yes, RetailOS no) | ✗ | ✗ | ✗ | nano1g-unicorn-c (Rockbox) |
| nano 3G | ✗ | ✗ | ✗ | ✗ | qemu-ipod-nano ~, n3g-emulator ~ (EFI only); Fliwheel ✓ (v1.3+, own S5L8702, no sound) |
| nano 6G / 7G | ✗ | ✗ | ✗ | ✗ | NanoEmu ✓ 7G, Anachronano ✓ 6G/7G |
| Shuffle | declined | ✗ | ✗ | ✗ | none (all say not emulatable / not suited) |
| iPod touch (iOS) | out of scope | out of scope | out of scope | out of scope | out of scope everywhere |

**Accessories.** The wiki's accessory table is a wall of ✗: iPod Remote, Camera
Connector, Universal Dock 1/2/3, iDog, iPod Hi-Fi, Radio Remote, Nike+iPod,
Zeppelin, AV cable — **no emulator emulates any of them** (the only exception is
emupod, which plays the *computer* on the far end of the FireWire cable as a
host and answers SBP-2 so the iPod's own disk-mode program runs). That is a
blank field: vPod can lead here, and its iAP contract in `00-mental-model.md`
§5.10 has no competitor to copy from.

---

## 2. Per-emulator detail and the gap each one points at

### 2.1 ipod-emulator — the cold-boot and identity oracle

- **Repo:** github.com/siggifly/ipod-emulator (GPL-3.0-or-later; `research/`
  CC BY-SA 4.0). Active (2026-12-08). Sibling arms: `siggifly/ipod-games`
  (.ipg/EAPP formats), `siggifly/ipod-drm-private` (FairPlay/keybag),
  `siggifly/ipod-usb` / `ipod-usb-private` (virtual iPod to iTunes),
  `siggifly/opod`.
- **Approach:** full-system LLE written from scratch in Rust, 5G/5.5G only.
  Boots **from the reset vector** — not from a hand-seeded memory image.
- **What it proves (project's own README, 2026-12-08):**
  - A **synthesised boot ROM** built from a 197-row libgpod table gives the
    machine a real model number, serial and GUID from a seed: same iPod every
    launch, no dump required.
  - Apple's firmware is downloaded from Apple's own servers (**66 of 71
    releases still served**, each verified against a recorded size and
    SHA-256) and turned into a FAT32 drive the emulator builds itself.
  - Apple's bootloader comes up from the reset vector, brings up SDRAM, talks
    to the PCF50605 PMU over I²C, uploads firmware to the video co-processor,
    DMAs 7.5 MB of RetailOS, checksums it and jumps.
  - RetailOS starts its RTXC kernel and 61 tasks, **formats its own FAT32
    volume**, draws menus, plays Brick; Rockbox 4.0 boots too; a real 1 MB NOR
    dump additionally runs Apple's own **service diagnostics** (SELECT+REW), and
    `ipodloader2`/iPodLinux are installed and boot to a stall in ZeroLauncher.
  - Power-off/restart drops and re-enters at the reset vector; closing the
    window parks the machine so the next launch resumes in ~3 s.
  - **Limits it reports itself:** no sound (WM8758 unmodelled), no USB (so no
    target disk mode, no restore over USB), ~1/4 real time headless (18.8 M
    instr/s, 2026-08-20), idles as expensively as it runs.
- **Better than vPod:** the from-nothing start. vPod seeds a known machine
  state (the boot state the loader left) and boots the guest OS; this proves a
  *factory-fresh* device with an identity generated from a seed reaches the
  main menu, that the firmware's own formatter can build the volume, and that
  the OS's own service diagnostics run when the ROM carries them. Its
  `research/04-bypass-ledger.md` (every fake with a retirement condition) and
  `research/17` boot matrix are a discipline vPod should copy.
- **Gap in vPod it points at:**
  1. **Cold boot / factory-fresh path.** Does vPod reach the menu with no
     pre-seeded state and a synthesised identity (model, serial, GUID), and
     does a restore end at a device that boots by itself?
  2. **Service diagnostics** (Apple's SELECT+REW program) — vPod's lab never
     runs it; a universal oracle for wheel, key, battery A2D, Chgr current.
  3. **The by-pass ledger** — "what is faked, with a retirement condition" —
     for the runner's device models.
- **Gap-fill plan:** (a) add a factory-identity generator + a reset-vector
  cold-boot regression that ends at the main menu from a blank/restored volume
  (acceptance: no seeded RAM, identity from a seed, menu drawn); (b) add a
  `podium-conduit` path that boots the diagnostics ROM entry and maps wheel/key
  into it (acceptance: KEY test and WHEEL test respond); (c) port the format of
  the bypass ledger into `firmware/runner/` headers and cite it from
  `11-hal-contract.md`.

### 2.2 clicky — the older-generation coverage matrix and the games HLE ancestor

- **Repo:** github.com/daniel5151/clicky (no licence file at 2027-01-01;
  GitHub reports none). Active but one maintainer; last push 2026-11-28.
- **Approach:** full-system LLE from scratch in Rust, with a custom ARM7TDMI
  core (`armv4t_emu`, dual CPU) and a device set for PP5020/PP5021/PP5022. Its
  `clickwheel-games` branch is the ancestor of Fliwheel (EAPP HLE in the same
  code base).
- **Generations:** PP5020 4G B/W, 4G Photo, Color, mini 1G; PP5021 mini 2G /
  5G / 5.5G / nano 1G rows exist but are marked untested or lack audio/wheel;
  explicitly **will not** emulate S5L chips or shuffles.
- **What it proves (STATUS.md):** boots diagnostics, RetailOS and Rockbox on
  4G (0x00050014) and Photo (0x00060000), diagnostics+Rockbox on mini 1G and
  nano 1G; LCD models HD66753, LR38825, HD66789; audio on mini 1G/4G; RTC;
  APB-DMA partial; clickwheel. Not done: USB, AHB-DMA, FireWire (declined).
- **Better than vPod:** the 4G-era device set (LCD controller variants, mini
  audio, OPTO wheel differences) and a per-model status matrix that reads like
  a ready-made regression grid; an in-tree corpus of test software and docs.
- **Gap in vPod it points at:** **PP5020 and pre-Video models** (mini 1G, 4G
  B/W, Photo, Color) — a second PortalPlayer machine behind the PP5022 vPod
  already carries; and the per-model device deltas (display controller, codec,
  FireWire).
- **Gap-fill plan:** no code may be taken (no licence). Use the STATUS matrix to
  spec a PP5020 workstream: list the deltas from PP5022 (LCD HD66753 vs BCM2722,
  audio on mini, OPTO wheel, no FireWire on vPod anyway). Keep it behind its
  own machine contract — per `02-firmware-matrix.md` a fix for one machine
  must not change the other's contract. Priority: after the 5G/6G path is
  trustworthy (the owner's Y2 is a Classic; 4G is preservation breadth, not a
  mission).

### 2.3 qemu-ipod-classic — the S5L8702 device oracle (already in the survey)

- **Repo:** github.com/davidmonterocrespo24/qemu-ipod-classic (GPL-2.0, QEMU
  fork via devos50/qemu-ios). Active (2026-09-04).
- **Approach:** full-system LLE on QEMU TCG. Two machines, `iPod-Classic`
  (S5L8702) and `iPod-Video` (PP5022C). Does not emulate the boot ROM: loads a
  decrypted `osos` raw at `0x08000000` and reproduces by hand what the ROM left
  in memory.
- **What it proves:** retail 2.0.5 boots to the menu and **plays music through
  the guest's own render pump, DMA and I2S** (77–80 % non-silent I2S capture);
  the compositor is **front-to-back with source-over alpha**; the SM1 audio
  engine is an IRAM state machine that publishes its buffer geometry; the PMU
  charger-present bit was the missing battery piece. Limits it states: no USB,
  no NAND, no CE-ATA, no RTC; pause does not resume; all fixes sit behind flags.
- **Better than vPod:** nothing in product coverage, but it is the closest
  independent S5L8702 device contract to vPod's own, and its Spanish `wiki/`
  records which constants are `ASSUMED`/`INFERRED`.
- **Gap-fill plan:** cross-oracle the runner's `s5l8702.c` against its model
  for DISP layer order/alpha and SM1 slot geometry (already the plan in
  `06-reference-implementations.md` §1); reuse its WAV-capture-from-I2S harness
  idea for vPod's audio lab.

### 2.4 freemyipod QEMU — the second S5L8702 boot study

- **Repo:** github.com/freemyipod/qemu (GPL-2.0; forked from
  lemonjesus/qemu-ipod-nano ← devos50/qemu-ios). Active: last push 2026-09-04
  on branch `s5l8702-dev`; other branches `n5g-wip`, `ipod-nano-3g`, `android`.
- **Approach:** full-system LLE on QEMU TCG; machines
  `hw/arm/ipod-classic.c` (S5L8702) and `hw/arm/ipod-nano3g.c`.
- **Recent work its commit log shows:** model the **CLCD display controller**
  so RetailOS reaches the panel; model the **USB cable** (unplugged by
  default); turn the host scroll wheel into clickwheel rotation; fix OSOS
  drawing; latest commit — "osos still doesn't recognize fs".
- **Better than vPod:** a second, independent attempt at booting the Classic
  OSOS in a TCG machine, from the freemyipod community that also produced
  wInd3x and the device knowledge vPod already relies on; an open record of the
  *first* device a fresh OSOS reads (display, cable state, wheel) before it
  ever mounts a disk.
- **Gap in vPod it points at:** the **cable-present state at boot** (vPod's
  PMU/USB must answer "cable unplugged" the way the OS expects, or boot
  decisions differ), and boot-to-first-frame ordering. Also the "OSOS does not
  recognise the filesystem" failure mode is exactly the `05-sync-and-library.md`
  disk-identity gate in another implementation.
- **Gap-fill plan:** compare the CLCD register read order and the USB cable
  read at boot against vPod's `09-device-map.md`; add a boot regression that
  asserts "cable detached → OS boot continues, no accessory attached" (the
  §5.8 accessory-ID rule).

### 2.5 lemonjesus qemu-ipod-nano — the nano 3G (S5L8702-family) bring-up

- **Repo:** github.com/lemonjesus/qemu-ipod-nano (GPL-2.0, QEMU fork;
  branch `ipod-nano-3g`). **Inactive** since 2024-04 (authored 2023-09); 38★.
- **Approach:** full-system LLE on QEMU TCG, target nano 3G (the SoC family
  sibling of the Classic's S5L8702).
- **What its README claims works:** CPU with system timers and interrupts, SPI
  NOR flash, I²C (dummy PMU), LCD, hardware JPEG decoding (approx), basic
  clickwheel buttons, NAND partially — it gets through the FMISS VM
  instruction set. It boots part-way through EFI; the BDS module then tries to
  load Disk Mode instead of the OS.
- **Better than vPod:** the only public QEMU bring-up that has touched the
  nano 3G's **NAND/FTL** path, and its hardware JPEG block. (vPod has no NAND
  driver — `02-firmware-matrix.md` says the Nano track is parked.)
- **Gap in vPod it points at:** the **nano 3G** as the cheapest next S5L8702
  guest (same core and peripheral family as the Classic: SPI NOR, LCD, PMU,
  I²C, clickwheel via SPT/I²C, plus NAND instead of ATA).
- **Gap-fill plan:** park it as the nano 3G workstream's reference: NAND FMI
  + FTL geometry from this repo's device code and from its "remember the
  nano 3G is the same S5L8702 family" description; the JPEG block is a later
  oracle for photo display. No code is needed now; the gap stays listed in
  `02-firmware-matrix.md`.

### 2.6 lemonjesus iPod-n3g-emulator — the Unicorn lesson

- **Repo:** github.com/lemonjesus/iPod-n3g-emulator (GPL-3.0). **Inactive**
  (2022-12-24); 5★.
- **Approach:** Unicorn (Capstone) single-core interpreter, a "Flexible
  Peripheral and Paravirtualization Interface" (it noticed whole-memory reads
  and `memzero` loops and answered them by fiat; also skipped verification
  steps), SPI NOR and SHA-1 stubbed, most peripherals barely acknowledged.
- **What its README admits:** gets past the bootrom into EFI, then cannot get
  past the first EFI driver (DXEMain) because decompression "takes forever";
  thinks its NOR dump is missing the sysconfig partition.
- **Better than vPod:** nothing directly — the repository is a negative result.
- **Gap in vPod it points at:** **why vPod's architecture (native execution on
  ARMv7) is right**; the only real idea to take is paravirtualising slow
  firmware self-tests (`memzero` and large memory routines) with measured
  guards, which vPod already does with hooks.
- **Gap-fill plan:** record as a rejected approach in the reference survey
  (`06-reference-implementations.md`) so no lane proposes a Unicorn runner.

### 2.7 emupod — the 1G/2G generation and FireWire/SBP-2 disk mode

- **Repo:** emupod.com; github.com/davidbarnhart/emupod.com (MIT). Active
  (created 2026-10-21; last push 2026-10-27; 6★). Card management is
  `davidbarnhart/flashpod` (MIT), firmware downloaded through it.
- **Approach:** full-system LLE written from scratch in Rust for an emulated
  **PP5002** (two ARM7TDMI cores): `armcore`, `pp5002` (memory, timers,
  interrupts, disk, LCD, audio); a WASM build for the browser; a Rust server
  ("emupod") that serves an iPod page to a phone and hosts cards.
- **What it proves:** 1st/2nd-gen Apple software runs unmodified (screen,
  click wheel, music in the browser or on the host). Its **FireWire disk
  mode** is the standout: the page's "FireWire" switch reboots the iPod into
  its own disk-mode program and emupod plays the computer on the other end of
  the cable — SBP-2 login, then every read/write goes through the iPod's own
  disk-mode program as SCSI READ(10)/WRITE(10) up to 256 sectors, exported as
  NBD (`127.0.0.1:10809`) and as an iSCSI target (`iqn.2026-10.com.emupod:ipod`),
  so a host eject reaches the iPod itself ("OK to disconnect").
- **Better than vPod:** the **only coverage of the PP5002 1G/2G**; an
  attachment model in which the *host side of the cable* is emulated and the
  guest's own disk-mode software is what serves the disk; a zero-install
  in-browser demo (a preservation/onboarding asset).
- **Gap in vPod it points at:** (a) the **1G/2G generation** (PP5002 — different
  peripheral map, external FireWire controller); (b) **FireWire** as a storage
  path — vPod only carries the USB bridge, and the 1G–3G iPods used FireWire;
  (c) the **card store** idea (multi-volume images managed by the front end);
  (d) the browser demo (vPod's web target).
- **Gap-fill plan:** record PP5002 as a separate future machine (needs a new
  SoC model; not on the Y2 critical path). Take the *idea* of emulating the
  host end of the cable so the guest's own disk-mode program is exercised —
  vPod's `podium-usb` can complement the guest-bridge path this way (the
  §5.7 "authentic path"), and the "eject reaches the iPod" behaviour is the
  acceptance test for the USB bridge's eject semantics. Add a card-management
  view to the library service only if the owner asks.

### 2.8 NanoEmu — the nano 7G, its GPU and emulator tooling

- **Repo:** github.com/tenspav/NanoEmu. **No licence file** on the repo root
  (the QEMU it builds on is GPL-2.0, and the bundled NanoSync app is GPL-3.0;
  treat NanoEmu's own code as source-available, knowledge only). Active
  (created 2026-10-13; last push 2026-11-27; 13★).
- **Approach:** full-system LLE on **QEMU 9.1.2** (a `nano7` machine,
  S5L8747) with a **snapshot boot**: you capture RAM/IRAM/overlay/torn-map
  from your own nano 7G with the `probe/` apps, drop them in a data folder, and
  the app resumes the device's own RetailOS (Pixo OS) at the home screen.
- **What its README says works:** home screen, Music, Settings and Bluetooth
  with touch and all physical buttons; MP3 playback; music import (drops MP3s
  on the window, adds them to the emulated library — needs `ipod-disk.dd`);
  homebrew apps from the disk image (incl. a GBA emulator); **PowerVR MBX Lite
  reimplemented as NanoGL**; Bluetooth HID gamepad pairing/input; save states,
  reset, pause, fast-forward, rotation, screenshots, clock profiles, live
  status panel. In progress: H.264 decode; boot without a device capture;
  Windows build.
- **Better than vPod:** everything nano 7G — a Pixo OS guest, the MBX Lite GPU
  model, the touch screen, Bluetooth HID, and a *device-capture resume* boot
  that reaches the home screen without a full boot. Its emulator tools (save
  states, fast-forward, clock profiles) are what an owner expects from a
  modern player.
- **Gap in vPod it points at:** (a) **Pixo OS generations** (nano 6G/7G) —
  nothing in vPod's machine portfolio; (b) **GPU** modelling (vPod's Classic
  has a 2D compositor; vPod's Play/games graphics run in software; MBX is a
  third GPU family); (c) **save states + fast-forward** as product features;
  (d) snapshot-resume as the fast-boot target; (e) Bluetooth HID peripherals
  (vPod's BlueZ path is an edge service; this shows an emulated HID peer).
- **Gap-fill plan:** keep as the nano 7G oracle; lift the *ideas* — save/restore
  the runner's state (`podium-emulator` already knows how to park; formalise
  save states + fast-forward for Play), and adopt the "resume in 0.4–3 s"
  target from a saved state.

### 2.9 nano1g-unicorn-c — the nano 1G harness and benchmark protocol

- **Repo:** github.com/Hackin7/nano1g-unicorn-c (GPL-2.0-or-later; Unicorn is
  GPL-2.0). Active-ish (created 2026-07-31; pushed 2026-12-26; last commit
  2026-08-13). Deliberately detached from clicky (which it uses only as a
  reference/oracle).
- **Approach:** standalone C + **Unicorn 2.x** LLE for the nano 1G / PP502x
  target, with paravirtual hooks; runs both Rockbox `.ipod` and Apple firmware
  profiles. Its `docs/unicorn_emulator.md` shows: boots Rockbox far enough to
  drive the LCD, use a FAT content disk, browse menus, inject click-wheel
  input and launch native Rockbox plugins from `.rockbox/rocks/`; web-control
  endpoints; `tools/benchmark_emulator.py` (one warm-up + seven measured
  processes) with retained/rejected optimisation results documented.
- **Better than vPod:** a nano 1G target; a disciplined **benchmark protocol**
  (warm-up + N runs + saved baseline JSON) and a written record of rejected
  optimisations; GPL-2.0-or-later (compatible with vPod's GPL-2.0 runner if
  code were ever wanted).
- **Gap in vPod it points at:** (a) **nano 1G** (PP5021 — the cheap sibling of
  the 5G machine, minus FireWire, with the HD66789 LCD); (b) measurement
  discipline for performance work — the `fps-gate` lanes could reuse the
  warm-up/7-run protocol verbatim.
- **Gap-fill plan:** borrow the benchmark protocol wording for the performance
  lanes; list nano 1G as a PP5021 variant of the existing Video machine if the
  owner ever wants nano coverage; no code port now.

### 2.10 Anachronano — the iOS-hosted nano 6G/7G, and analog for vPod iOS

- **Repo:** github.com/surfine/Anachronano (MIT; QEMU parts GPL-2.0-or-later).
  Active: created 2026-12-30, last push 2026-12-31; 28★ — the newest project
  on the list.
- **Approach:** full-system LLE on QEMU built as `NanoQEMU` (nano 7G, Pixo OS
  1.1.2) and `NanoQEMU6` (nano 6G, Pixo OS 1.2); boots from a **saved state**.
  Firmware is decrypted once with wInd3x in DFU mode by `./anachronano setup`
  on the owner's own nano. Runs on macOS (Apple Silicon), iPhone (iOS 26+ and
  SE iOS 15–27 packages), and iPod touch 4 (iOS 5.1).
- **What it claims, with numbers:** iPhone SE boot from saved state to home
  screen in ~0.4 s with JIT; iPhone 18 Pro iOS 27.3: idle 21–25 % of one core,
  boot 6.4–7.0 s, pages/lists 52–60 fps, music 38–42 fps; iPod touch 4: 40–60
  fps; iOS 27 Simulator JIT: 4.5 s boot, 7–8 % idle.
- **Features:** share iOS data with Pixo OS — music, playlists, videos,
  photos, voice memos, Nike+iPod workouts, contacts, calendar, reminders,
  notes, clock, selected settings — with **optional write-back** sync of
  changes made in Pixo OS; a Files page for the virtual iPod disk; a Sync page.
- **Better than vPod:** the only iOS-hosted runner on the list (matching
  vPod's iOS parity rule, but for a nano); the data-share + write-back model
  maps closely to what vPod's iOS target wants from iTunes/Finder sync; a
  measured performance table per host (a model for vPod's parity claims).
- **Gap in vPod it points at:** **Pixo OS guest family (nano 6G/7G)** and
  **iOS-side library sync UX** (selective Media types, write-back of
  changes, Nike+iPod workouts). It also validates the save-state boot path on
  iOS hosts (vPod's iOS target must not need a simulator — per CREW.md).
- **Gap-fill plan:** no code (different OS family); cite its sync option list
  as the floor for vPod iOS's library-sync screen, and its per-host numbers as
  a template for vPod's own iOS performance claims. For the nano 6/7 target
  see NanoEmu.

### 2.11 Fliwheel — the HLE game runtime that now also boots firmware (deep-dive in `fliwheel-analysis.md`)

- **Repo:** github.com/xXJSONDeruloXx/fliwheel (GPL-3.0). Active (created
  2026-08-25; last push 2026-12-24 = **v1.4.0 `eac1f01`**; 32★; local checkout
  `4533865` is v1.2-era and one release behind).
- **Approach: three machines in one app.**
  1. **HLE games**: one decrypted eApp executable on a **vendored ARMv4T/
     ARMv5TE interpreter** (`armv4t_emu`) with a synthetic 64 MiB RAM/heap bus
     and HLE traps for `EAPPLib`/OpenGLES/audio/files/wheel/input (rasteriser +
     GL paths `retail_gl`, `live_gl`, `nano_gl`); folder/`Games_RO`/`.ipg`
     loading; FairPlay in memory with the user's own keys.
  2. **iPod Firmware (5.5G)**: Apple's RetailOS 1.3 on `ipod-emulator`'s
     PP5022 machine, **vendored** in `vendor/ipod-emulator`; synthesised boot
     ROM, firmware downloaded from Apple and SHA-256-checked, sparse 8 GiB
     drive, parking/resume; guest GL and music-player gaps are answered on the
     host (`runtime/src/title_host.rs`).
  3. **iPod nano Firmware (3G)**: RetailOS 1.1.3 on fliwheel's **own S5L8702
     machine** (`n3g/`, ~3 200 lines: VIC, timers, I2C, LCD/DISP, DMA, wheel,
     SHA-1, AES, SM1; disk served from the FTL's logical sectors); needs the
     user's own decrypted `osos-1.1.3.bin`; first boot ~20 s; **no sound yet**.
- **Plus**: USB/IP server exporting either firmware iPod (Apple ids,
  SysInfoExtended, FireWire GUID, block size) so iOpenPod can sync encrypted
  games — the guest's own FairPlay decrypts them, and a played title is kept
  decrypted for the shelf; an **iPod-style menu interface** (nano look, wheel
  driven: Games with artwork and play counts, Recently Played, Shuffle,
  settings); save states (quick slot + 8 with thumbnails), hold-rewind,
  fast-forward; housings (white/black, every nano colour); phone page over
  LAN; self-update; `eapp --control` + `fliwheel-ctl` agent socket.
- **Coverage it reports:** 63/63 5G and 49/49 nano game builds reach gameplay
  (its own 2026-12-10 tour); `runtime/games.toml` has 63 entries.
- **Limits it states or shows:** no Classic 6G/7G, RepriseOS, Rockbox, media,
  photos, video, radio, extensions, accessories; no real boot ROM; guest audio
  in both firmware modes is not working (nano: none; 5.5G: host-side transport
  only); library metadata is thin (title, id, model chips, locked, source,
  artwork — **no developer/publisher/description/version**); no catalog or
  installer; no bundled firmware, games or keys; per-title HLE work.
- **Better than vPod:** the breadth of click-wheel game titles, wheel-touch
  position mode, save states/rewind/fast-forward with thumbnails, the
  iPod-style game menu, USB/IP sync with guest-side FairPlay, and the
  cross-platform packaging (desktop + Android + unsigned iOS `.ipa`). It now
  also runs two real firmwares — but not the Classic.
- **The gap it points at for vPod:** the Play shelf and guided experience;
  decrypted-game path; `.ipg` ingestion; wheel touch; save states + FF;
  iPod-style Play menu inside the guest; per-host parity; metadata richness
  (the one place fliwheel is clearly thin and vPod can win).
- **Plan:** full analysis and the plan delta (D1–D10) in
  `fliwheel-analysis.md`; the existing `docs/VPOD-PLAY-PLAN.md` directives
  stand and need re-baselining at v1.4.0. What this page adds: measure vPod's
  coverage against Fliwheel's denominator (63 5G + 49 nano builds); add a
  wheel-touch mode to the input contract; keep the decryption boundary (vPod
  never ships keys or games); and treat the 1.3/1.4 firmware modes as the new
  bar for the Play shelf (full vPod is one tap away from the games).

---

## 3. What no emulator gives us (vPod's own frontier)

| Area | Status across all listed projects | What vPod must build itself |
|---|---|---|
| Accessory emulation (30-pin iAP, remote, dock, Nike+, Hi-Fi) | **none** (all ✗ on the wiki; only PodEmu, an Android iAP emulator, is a wire reference) | The iAP contract in §5.10 and the accessory-ID PMU channel |
| Restore / DFU over USB | clicky/ipod-emulator: no USB; qemu-ipod-classic: no USB; NanoEmu/Anachronano: DFU only to decrypt for the owner | vPod's own conduit + restore path (already designed) |
| Boot ROM emulation | qemu-ipod-classic, freemyipod, nano-QEMUs: none — seed state by hand; ipod-emulator: synthesised ROM | vPod's seed-state path is fine; add the synthesised-identity + diagnostics variants |
| Battery / charging / thermal management | only qemu-ipod-classic touches charger-present | Already vPod's (§5.8) — no oracle |
| Wi-Fi / Bluetooth services on the guest UI | none (NanoEmu emulates a BT HID peer) | vPod's RVX extension + host service |
| Sync with iTunes/Finder over the guest's USB stack | ipod-emulator's sibling `ipod-usb` arms, not these emulators; NanoEmu/Anachronano use their own file sync | vPod's `podium-usb` + guest-session broker |
| nano 6G/7G (Pixo) and 7G GPU | NanoEmu, Anachronano — but hosted implementations, not on-device | Would be a new guest family (out of vPod's current Classic mission) |
| 3G iPod (PP5002 dock) | no emulator | Not planned |

---

## 4. Licence boundary for taking anything

| Tier | Projects | What may be taken |
|---|---|---|
| GPL-2.0 compatible with vPod's GPL-2.0 runner | qemu-ipod-classic, freemyipod qemu, lemonjesus qemu-ipod-nano, nano1g-unicorn-c (2.0-or-later) | Code may be ported with headers and attribution; knowledge regardless |
| GPL-3.0 | ipod-emulator, iPod-n3g-emulator, Fliwheel | Separate tool / knowledge only (cannot be linked into a GPL-2.0-only work without relicensing) |
| MIT | emupod (and its flashpod), Anachronano (its own parts) | Code may be reused with attribution; QEMU parts remain GPL-2.0-or-later |
| No licence file (all rights reserved) | clicky, NanoEmu (its own code) | **Knowledge only** — no code, tables or comments copied |
| Apple firmware, ROM dumps, games, keys | none ship them | Never enter vPod; downloaded/decrypted only on the owner's device |

A hardware fact is not copyrightable; a register sequence, packet layout or
measured timing can be restated. Code, comments and tables cannot be copied
without the licence.

---

## 5. The gap-fill plan, prioritised

Order follows the owner's objective (the Mac app and the Y2/Y1 targets first,
then preservation breadth).

1. **vPod cold boot and factory identity** *(from ipod-emulator)* — a reset-vector
   boot with a synthesised model/serial/GUID and no seeded RAM, ending at the
   main menu on a volume the guest formatted. Acceptance: cold boot to menu on a
   blank volume; identity stable per seed; repeatable in the regression matrix.
2. **Service diagnostics** *(from ipod-emulator)* — add a conduit path that boots
   Apple's diagnostics from a real ROM dump; wheel/KEY/battery rows become cheap
   device oracles for the lab.
3. **Boot-time cable/accessory state** *(from freemyipod QEMU)* — assert that with
   no cable the OS proceeds, with a cable the OS enters its USB service; keep the
   PMU channel-7 "nothing attached" rule from §5.8 in the same test.
4. **Cross-oracle the S5L8702 display and audio contracts** *(qemu-ipod-classic)*
   — compositor front-to-back + alpha, SM1 slot geometry: check vPod's
   `s5l8702.c` against it; reuse the I2S→WAV capture idea in the audio lab.
5. **Games: Play shelf, decrypted path, coverage denominator** *(Fliwheel)* —
   executed by the Play plan; this page adds the 63+49 build denominator and the
   wheel-touch input mode.
6. **Save states, fast-forward, resume target** *(NanoEmu, Anachronano, Fliwheel)*
   — formalise the runner's park as a save state; set a resume-from-state target
   (0.4 s on a phone-class host; ≤3 s on the Y2) and fast-forward for games.
7. **Benchmark protocol and performance claims** *(nano1g-unicorn-c, Anachronano)*
   — adopt warm-up + N-run + baseline JSON in the FPS lanes, and per-host
   numbers in the same format.
8. **PP5020 family (4G B/W, Photo, Color, mini 1G/2G)** *(clicky)* — a new
   PortalPlayer machine behind PP5020/PP5021; list the device deltas (HD66753
   vs BCM2722, mini audio, OPTO wheel). Breadth work, after the main path.
9. **Nano track** *(qemu-ipod-nano, nano1g-unicorn-c, NanoEmu, Anachronano)* —
   nano 3G is the cheapest next S5L8702 guest (NAND/FTL + JPEG references);
   nano 1G is a PP5021 variant; nano 6G/7G are a different OS family (Pixo OS)
   with a GPU. Park per `02-firmware-matrix.md`; keep the references here.
10. **PP5002 1G/2G and FireWire/SBP-2 disk mode** *(emupod)* — a new SoC model;
    not on the Y2 critical path. Take the "host end of the cable" *idea* for the
    USB bridge's eject semantics, and the PP5002 device facts for the archive.

Explicit no-gos, restated: no keys/games/firmware in the repo; no code from
unlicensed projects; reference names stay inside `docs/plan/`; fixes stay in the
machine that needs them (a PP5022 change must not move `s5l8702.c`).

---

## 6. Sources checked (2027-01-01)

- Emulation General Wiki `IPod_emulators` (page content fetched 14:40Z) —
  emulator list, model grid, OS grid, accessory grid, and the prose links for
  NanoEmu, Fliwheel, nano1g-unicorn-c, Anachronano.
- Each project's README and GitHub API metadata (pushed_at, licence, stars,
  default branch) read 14:50–14:52Z:
  `siggifly/ipod-emulator`, `daniel5151/clicky` (+`STATUS.md`),
  `davidmonterocrespo24/qemu-ipod-classic`, `freemyipod/qemu`,
  `lemonjesus/qemu-ipod-nano`, `lemonjesus/iPod-n3g-emulator`,
  `davidbarnhart/emupod.com`, `tenspav/NanoEmu`, `Hackin7/nano1g-unicorn-c`,
  `surfine/Anachronano`, `xXJSONDeruloXx/fliwheel`.
- vPod side: `00-mental-model.md`, `02-firmware-matrix.md`,
  `06-reference-implementations.md`, `../VPOD-PLAY-PLAN.md`, and the local
  `fliwheel` checkout at `4533865` via `fliwheel-main/docs/FLIWHEEL_BASELINE.md`.
