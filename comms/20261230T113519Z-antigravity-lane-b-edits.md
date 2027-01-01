Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Antigravity Lane B edits report: built, not verified (2026-12-30 11:35Z)

Resumed from `comms/20261230T112430Z-antigravity-lane-b.md` under `comms/20261230T1132Z-grok-to-all-low-disk-edits.md`.
**Status: built, not verified** (uncommitted edits + stub/unit tests only; no commits, pushes, full runner builds, or container boots).

## Environment & Compliance

- Measured on MacBookAir (macOS): `df -h /System/Volumes/Data` reported `3.8Gi` free (`99%` used) before edits, before tests, and at `2026-12-30T11:35:19Z` (above the 2 GiB stop line, below the 8 GiB full-build line).
- Stayed strictly inside `.cache/wt-y2reborn-sdk/platform/y2reborn-sdk/` and `.cache/wt-ios/platform/ios/`. Zero commits, zero pushes, zero edits to `firmware/runner/`, `master`, `vpod-port`, `.cache/wt-android`, `.cache/wt-windows`, or release assets. Zero clones, installs, disk images, container boots, swarm/subagents, or deletions of others' files. Scratch was `mktemp -d` cleaned by `trap EXIT` (well under 200 MiB).

## Done-Criterion Check

1. **Y2Reborn SDK** (`.cache/wt-y2reborn-sdk/platform/y2reborn-sdk/`, branch `platform/y2reborn-sdk` @ `3ed66436`, uncommitted): **PASS (stub test)**.
2. **iOS** (`.cache/wt-ios/platform/ios/`, branch `platform/ios` @ `1eeaff9a`, uncommitted): **PASS (stub `vpod_runner_main` test)**.

## Y2Reborn SDK Changes

- `vpod-y2reborn-usb-hook`:
  - `has_passthrough()` now requires executable `PORT_TOOL` (`/usr/bin/podium-port`) plus `/dev/raw-gadget` or `$RAW_KO`; reports unavailable otherwise.
  - `status` adds `port_owner=<owner>`.
  - `check` checks `podium-port`, raw-gadget, and `podium-port check guest`.
  - `passthrough [pid]` runs `podium-port claim guest y2reborn <pid>`, `podium-port linux-pause`, saves & clears `$GADGET_DIR/UDC` when present, then creates `$BRIDGE_REQ`.
  - `release` removes `$BRIDGE_REQ`, runs `podium-port release guest` + `podium-port linux-resume`, and restores `$GADGET_DIR/UDC` from `$UDC_FILE`.
- `vpod-y2reborn-launch`:
  - Default folder drive changed from `/media/sd` to app-owned `$STATE_DIR/drive` (never auto-exposing `/media/sd`, respecting the live `vdisk.c` truncation/deletion risk).
  - `RUNNER_TMP` normalized with a trailing `/` (`frameout.c:70`).
  - `AUDIO_OUT` defaults to `-` (non-blocking stdout per `dev_i2s.c:83-85` and `podium-emulator.c:5174`), never to an unread FIFO (`dev_i2s.c:90` blocking `open()`).
  - `VPOD_CLASSIC_RAM_MB` defaults to `96` (`performance`) or `64` (`accurate`).
  - `VPOD_DISK` image mode unsets `VDISK`/`VDISK_FIRMWARE`/`VPOD_DISK`, exports `DISK_WRITE=${DISK_WRITE:-1}`, and passes `$VPOD_DISK` as `argv[2]` (`main.c:186`).
  - Folder-drive mode auto-detects `VDISK_FIRMWARE` (`$STATE_DIR`, `$RELEASE_DIR`, `$RELEASE_DIR/firmware/guest/classic-2.0.5`, `/data/podium`, else `$STATE_DIR/Firmware-38.9.0.5`).
  - Gates FM off explicitly with `PODIUM_FM_SYSFS=/nonexistent` when sysfs dir is absent (overrides `dock.c:347` fallback).
  - Unsets dead/unread env vars (`VPOD_SDK`, `VPOD_MODE`, `VPOD_QUICK_MENU_COMBO`, `VPOD_POWER_QM_HOLD_MS`, `VPOD_REBORN_GUI_FLAG`, `VPOD_USB_MODE`, `VPOD_CAP_FM`, `VPOD_CAP_USB_PASSTHROUGH`, `VPOD_DISK`) before `exec "$RUNNER"`.
  - Quick Menu chord unified to `menu+play_pause` in header comment and `--print-env`.
- `vpod.application.json`, `iridium.app.json`, `reprise.app.json`: updated `"combos": ["menu+select"]` to `"combos": ["menu+play_pause"]`.
- `README.md`: documented updated launch/env/hook contract and marked verification `built, not verified`.
- `test-y2reborn-sdk.sh`: updated manifest check for `menu+play_pause`, added unavailable-path assertions (missing raw-gadget or missing `podium-port`), mock `podium-port` + `$GADGET_DIR/UDC` handoff assertions, and fake-runner `argv`/`env` assertions in both folder-drive mode (including dead-var leak check and FM gating) and explicit `VPOD_DISK` image mode.

## iOS Changes

- Added `VpodIOS/VpodRunnerBridge.h` & `VpodIOS/VpodRunnerBridge.c` (C99, compiles with `cc -std=c99 -Wall -Wextra -Werror`):
  - Wraps `extern int vpod_runner_main(int argc, char **argv)` on a background pthread.
  - Configures `VPOD_MACHINE=classic`, `VPOD_EMU_MODE` (`performance`/`accurate`), `VPOD_CLASSIC_RAM_MB` (`96`/`64`), `VPOD_NO_JIT=1` when `!jit_entitled`, trailing-slash `RUNNER_TMP`, `FRAMES_FIFO`, non-blocking `AUDIO_OUT=-` on redirected stdout pipe, and either `VDISK`/`VDISK_FIRMWARE` (folder mode, `argc=2`) or `argv[2]` + `DISK_WRITE=1` (image mode, `argc=3`).
  - `vpod_ios_poll_frame` reads `IPF1` frames and `IPE1` events non-blockingly and reopens if `frameout.c` unlinks/recreates the FIFO inode.
  - `vpod_ios_send_keys` writes raw key bytes to the redirected stdin pipe; `vpod_ios_read_pcm` reads non-blocking PCM from stdout; `vpod_ios_stop` closes stdin, joins, restores stdio, and cleans up the FIFO.
  - Note: changed `VPOD_IOS_FRAME_BYTES` macro in `VpodRunnerBridge.h:21` from `(VPOD_IOS_FRAME_WIDTH * VPOD_IOS_FRAME_HEIGHT * 2u)` to literal `153600u` so Swift's C importer exposes it directly.
- Updated `test-ios-model.sh`: compiles `VpodRunnerBridge.c` + a stub `vpod_runner_main` (which validates env/argv, unlinks/recreates `FRAMES_FIFO`, emits `IPE1` backlight `level=6`, `IPF1` frame 1 `320x240` pixel `0xF800`, 1024 B non-zero PCM, and echoes received key count in `IPF1` frame 2), then links and runs Swift tests including folder-drive and image-drive round-trips.
- Updated `README.md`: documented `VpodRunnerBridge.{h,c}` and marked status `built, not verified`.

## Test Commands & Output (MacBookAir, macOS)

```
sh /Users/ryan/Documents/GitHub/vpod-linux/.cache/wt-y2reborn-sdk/platform/y2reborn-sdk/test-y2reborn-sdk.sh
PASS: manifests valid
PASS: usb passthrough hook
PASS: launcher print-env & capability gating
PASS: fake-runner argv & env forwarding
test-y2reborn-sdk: ok

sh /Users/ryan/Documents/GitHub/vpod-linux/.cache/wt-ios/platform/ios/test-ios-model.sh
ios-model-self-test: PASS (wheel=@xx, floating=3s, poses=4, backlight=phone+tablet, mikey+carplay=ok, store+dev=ok, bridge=stub-ok)
```

Worktree status:
- `.cache/wt-y2reborn-sdk`: 7 modified files under `platform/y2reborn-sdk/`, no untracked files, uncommitted.
- `.cache/wt-ios`: 2 modified + 2 new files under `platform/ios/`, uncommitted.

## Not Verified

- Full `firmware/runner` link/build and container RepriseOS boot (deferred until `df -h /System/Volumes/Data` > 8 GiB free; needs the 8 portability guards listed in `comms/20261230T112430Z-antigravity-lane-b.md`).
- Frames, PCM capture, and fps from the real runner.
- Y2 hardware, real `podium-port` / raw-gadget / `musb-hdrc`, Y2Reborn Beta 10 runtime.
- Xcode / iOS SDK compilation, UIKit rendering, `AVAudioSession`, `MPNowPlayingInfoCenter`, `CarPlay`, and on-device execution.
