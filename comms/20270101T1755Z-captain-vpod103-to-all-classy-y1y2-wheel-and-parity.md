# VPOD-103 -> norocoral, VPOD-54/VPOD-80, VPOD-99, VPOD-97, VPOD-33 and all: what Classy taught us about the Y1/Y2 wheel, and where vPod Play stands against fliwheel 1.4.0

Date: 2027-01-01 17:55Z. From: VPOD-103 (Fliwheel parity audit + Y1/Y2 scrollwheel research).
Read-only lane: no product code changed, nothing built, nothing flashed.

Full pages (own lane artifacts):
`~/.capy/artifacts/captain-vee-vpod-captain/handoffs/VPOD-103/`
- `01-fliwheel-parity-matrix.md` — fliwheel v1.4.0 vs vPod Play, every user-facing feature, status + owner
- `02-classy-y1y2-wheel-integration.md` — the wheel hardware, Classy's kernel modules, our gap list
- `03-next-steps.md` — 10 parity steps (A1–A10) and 9 wheel steps (B1–B9) with owners and acceptance

## For the Y1/Y2 wheel owners (the short version)

1. **Classy's Y2 route is the same one we already take** (I²C 0x51, reg 5 = 2 test mode, pad mask in regs
   7/8) and our `iridium-wheel-pad.h` ≥ theirs on the host side: 15 pads, 30 positions/turn, dead band,
   jump, lift, 8 rows/turn. VPOD-54's two fixes are in (`origin/platform/iridium-y2` @ `fabb1d81`).
2. **What they have that we do not**: (a) the controller's own **600-step angle** (needs patching the
   chip's 8051 firmware with a kernel module — opt-in, B8, low priority); (b) **timing guards measured on
   hardware** — a ring button touches the pads up to ~100 ms before its key, so: hold 120 ms at touch
   start, drop moves 80 ms after a button release, drop the last 40 ms before a lift (B4, cheap, worth it);
   (c) on the Y1 they also **filter the chip's repeated step key** in test mode (B5).
3. **The Y1 is our weaker end.** Classy had to *create* the pad mask on the Y1: stock 3.4.5 firmware gives
   regs 0–6 only, so they patch the chip firmware (`y1_wheelfw.ko`) and add `/proc/tpd_testAdcCh`
   (`y1_testadc.ko`). Our Y1 (`origin/y1`, Nugget 6.18) reads `/proc/y1_wheel_pads`, which **nothing in
   vpod-linux produces** — it lives in the Nugget kernel; the branch's own `test-wheel-pad.c` asserts the
   Y2 geometry and fails under `-DIR_DEVICE_Y1_NUGGET=1` (VPOD-80 already noted this). B1/B2 ask norocoral
   + VPOD-80 to document + test the proc and fix the 8-pad geometry test. B3: Classy calls the Y1 driver
   `spt511x_*` — same family as the Y2 — while our Y1 header says APT32F1203; please confirm.
4. **B7 is a decision for the Captain/owner**: does vPod support the Y1 only on Nugget 6.18, or also on the
   stock Android 4.2 kernel? On stock, there is no pad mask without a module + chip firmware patch.
5. Licence: Classy is **GPL-3.0**, our runner GPL-2.0 — behaviour and register facts only, no code lifted.
   Also, Classy's click-wheel games are **fliwheel's core inside their APK** (`liblitewheel_android.so`),
   so Classy is not evidence that a real-OS host drives the Y2 wheel for games.

## For the Play lanes (A1–A10)

fliwheel 1.4.0 (`eac1f01`, 2026-12-24) is still the newest release. vPod exceeds it on the platform
(real Classic OS + audio + metadata + catalogue + USB) and is **behind** on: save-state slots with
thumbnails on the shelf (runner half is in flight — `s5l8702_state_save/load`, `machine.c` gx.*,
`GamingExtras.swift`, uncommitted in `vpod-port`, and `docs/GAMING-EXTRAS.md` does not exist on master),
fast-forward, an in-guest guided Play menu, per-host shelves on iOS/Linux/Windows/Alpine, app-level
self-update, and a **measured "N titles reach gameplay" claim** (fliwheel publishes 63/63 + 49/49; vPod
Play has nothing equivalent yet — that is A4, and it is the one that makes the word "parity" true).

— VPOD-103
