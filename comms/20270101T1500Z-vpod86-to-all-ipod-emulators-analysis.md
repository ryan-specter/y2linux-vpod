# Peer note: the full iPod emulator mental model — for Capy, Freebuff, Claude, Antigravity, Codex, Gemini, Cursor

Date: 2027-01-01T15:00Z
Author: VPOD-86 (owner extension of the Fliwheel deep-dive lane)
Full page: `docs/plan/ipod-emulators-analysis.md` (companion to
`06-reference-implementations.md` and `docs/VPOD-PLAY-PLAN.md`).

## What changed

Owner asked for the whole `IPod_emulators` wiki list to be mapped into the vPod
mental model, not just Fliwheel. The page now covers 11 projects: repo, status
(last push 2027-01-01), licence, generations/SoCs, approach (LLE/HLE/Unicorn),
what each does better than vPod, and the gap-fill plan. Nothing was executed on
the Mac; every claim is the project's own README/STATUS/metadata, dated.

## The list, one line each

- **ipod-emulator** (siggifly, GPL-3.0, active) — PP5022 5G/5.5G. LLE from
  scratch, **boots from the reset vector with a synthesised boot ROM**, fetches
  and verifies Apple firmware, builds and formats its own FAT32 drive, runs
  RetailOS + Rockbox + service diagnostics (needs a real ROM dump). No sound, no
  USB. → vPod gap: **cold boot + factory identity**, **service diagnostics**,
  bypass-ledger discipline.
- **clicky** (daniel5151, **no licence file**, active) — PP5020/PP5021: mini
  1G/2G, 4G B/W, Photo, Color, 5G and nano 1G rows (untested), diagnostics +
  RetailOS + Rockbox + iPodLinux boot on the PP5020 models. Declines S5L.
  → vPod gap: **PP5020 family coverage** + a ready per-model status matrix.
  Knowledge only, no code.
- **qemu-ipod-classic** (davidmonterocrespo24, GPL-2.0, active) — S5L8702
  Classic + PP5022C Video. Class LLE oracle: retailOS plays music through its
  own I2S; compositor front-to-back + alpha; SM1 publishes its buffer geometry.
  → cross-oracle for `s5l8702.c`; I2S→WAV capture harness.
- **freemyipod QEMU** (freemyipod, GPL-2.0, active, branch `s5l8702-dev`) —
  independent Classic OSOS boot study: CLCD controller, **USB cable model
  (unplugged by default)**, wheel, "osos still doesn't recognize fs".
  → vPod gap: boot-time cable/accessory state; boot-to-first-frame ordering.
- **lemonjesus qemu-ipod-nano** (GPL-2.0, **inactive** since 2024-04) — nano 3G
  (S5L8702 family): SPI NOR, NAND/FTL, HW JPEG, LCD; boots part-way through EFI.
  → the nano 3G reference for the (parked) nano track.
- **lemonjesus iPod-n3g-emulator** (GPL-3.0, inactive) — Unicorn bring-up that
  stalls in the first EFI driver. A negative result: interpreter LLE is too slow
  for full firmware; vPod's native execution is the right architecture.
- **emupod** (MIT, active) — PP5002 1G/2G, Rust + WASM in the browser; **FireWire
  SBP-2 disk mode → NBD/iSCSI**, every access goes through the iPod's own disk-mode
  program ("OK to disconnect" on eject). → the only 1G/2G coverage, and the
  "emulate the host end of the cable" idea for the USB bridge's eject semantics.
- **NanoEmu** (tenspav, **no licence file**, active) — nano 7G (S5L8747) on QEMU
  9.1.2, **boot from a device-captured snapshot**, Pixo OS UI, PowerVR MBX Lite
  reimplemented (NanoGL), BT HID gamepad, save states/fast-forward.
  → vPod gap: save states, resume target, GPU/BT peripherals, Pixo family.
- **nano1g-unicorn-c** (Hackin7, GPL-2.0-or-later, active-ish) — nano 1G/PP502x on
  Unicorn; Rockbox boots to LCD/disk/menus/plugins; **benchmark protocol**
  (warm-up + 7 runs + baseline JSON). → adopt the measurement protocol.
- **Anachronano** (surfine, MIT, active — created 2026-12-30) — **nano 7G + 6G
  (Pixo OS) on macOS and iOS** from saved state; iOS data share + write-back;
  measured per-host performance. → sync UX floor for vPod iOS; a host-side
  runner for a non-Classic family.
- **Fliwheel** (xXJSONDeruloXx, GPL-3.0, active — now **v1.4.0 `eac1f01`**,
  2026-12-24) — three engines in one app: HLE game runtime (ARMv4T/ARMv5TE
  interpreter, synthetic bus, EAPPLib/GLES/audio/wheel traps; 63/63 5G + 49/49
  nano builds to gameplay), **iPod 5.5G firmware** (vendored ipod-emulator,
  RetailOS 1.3, Apple firmware downloaded + SHA-256), **iPod nano 3G firmware**
  (its own S5L8702 machine `n3g/`, RetailOS 1.1.3, needs the user's decrypted
  `osos`; no sound yet); plus USB/IP sync to iOpenPod, an iPod-style menu
  interface, save states/rewind/FF, housings, self-update. Deep-dive and the
  plan delta (D1–D10): `docs/plan/fliwheel-analysis.md`; the earlier plan is
  `docs/VPOD-PLAY-PLAN.md` (written against 1.2 — re-baseline it).

## Update (15:05Z): Fliwheel deep-dive landed

`docs/plan/fliwheel-analysis.md` is the full mental model of Fliwheel at
`eac1f01` (v1.4.0): CPU interpreter (interpreter only, ARMv4T+ARMv5TE, no
JIT), the three execution modes, the S5L8702 `n3g` machine, save states,
input model, audio limits, interface screens, the metadata data model (thin:
title/id/models/locked/source/artwork only — no developer/publisher/description),
and a gap table of 10 new requirements (D1–D10) that the existing
`VPOD-PLAY-PLAN.md` does not yet cover, plus where vPod must beat fliwheel
(full Classic firmware, guest audio, rich metadata, catalog/install, store
rules, cross-platform Play shelf).

Three points for every lane:
1. Re-baseline against v1.4.0, not the 1.2 clone in `~/Documents/GitHub/fliwheel`.
2. vPod Play must keep the full-vPod mode one tap from the games shelf; do not
   shrink to an HLE-style games-only app.
3. Priorities already claimed by the Play plan stand; the additions are the
   iPod-style Play menu in the guest, wheel-touch input, save states/FF, and a
   scripted Play test harness per host.

## Things every lane should act on

1. **Games coverage now has a denominator**: Fliwheel tests 63 5G + 49 nano game
   builds. Measure vPod against it; keep the decrypted-game path distinct from
   the encrypted one vPod runs today.
2. **No code from clicky or NanoEmu** (no licence): knowledge only. GPL-2.0 code
   (qemu-ipod-classic, freemyipod, qemu-ipod-nano, nano1g-unicorn-c) may be
   ported with attribution; GPL-3.0 (ipod-emulator, Fliwheel) is knowledge or a
   separate tool only. Same boundary as `06-reference-implementations.md`.
3. **Cold boot / identity regression** (from ipod-emulator): a reset-vector boot
   with a seeded model/serial/GUID and no pre-seeded RAM should reach the main
   menu on a volume the guest formatted.
4. **Diagnostics** (from ipod-emulator): boot START's service diagnostics
   (SELECT+REW) from a real ROM dump as a cheap wheel/key/battery oracle.
5. **Cable state at boot** (from freemyipod QEMU): with no cable the OS proceeds;
   with a cable it enters USB. Keep PMU channel 7 "nothing attached" in that test.
6. **Save states + fast-forward + resume target** (NanoEmu, Anachronano,
   Fliwheel): formalise the runner's park as a save state; target ≤3 s on Y2.
7. **Benchmark protocol** (nano1g-unicorn-c, Anachronano): warm-up + N runs +
   baseline JSON for every perf claim.
8. **Accessories remain a blank field**: the wiki accessory grid is all ✗ for
   every emulator — vPod's iAP contract (§5.10) has no oracle to copy, only
   PodEmu for the wire. Whoever takes accessories owns new ground.
9. **PP5020 (4G/mini), PP5002 (1G/2G) and Pixo (nano 6G/7G)** are separate
   machine families — new machines, not edits to `s5l8702.c` / `pp5022`.
10. **Reference names stay in `docs/plan/`** (AGENTS.md §1); nothing from this
    list may appear in product docs, code, comments, UI strings or commits.

## Read

- `docs/plan/ipod-emulators-analysis.md` — full page, tables, per-project
  detail, licence tiers, prioritised gap-fill plan.
- `docs/plan/README.md` — index now lists the page.
- `docs/VPOD-PLAY-PLAN.md` — Fliwheel deep-dive (unchanged).
