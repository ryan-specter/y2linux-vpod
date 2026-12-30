# vPod as a Y2Reborn / Y2Linux application

This target packages vPod as an application for the Y2Reborn / Y2Linux app SDK
instead of as a built-in part of Iridium Linux. It uses the same shared
`firmware/runner` Classic machine and the same `frameout` frame stream.

## Package contents

- `vpod.application.json` - shared draft manifest (`schema: org.y2reborn.app/v0`,
  id `org.vpod.classic`) linking both SDK variants.
- `iridium.app.json` - **Iridium SDK** launch manifest (host adapter with
  optional FM radio, microSD folder-backed `VDISK`, and raw-gadget USB passthrough).
- `reprise.app.json` - **RepriseOS SDK** launch manifest (adds RepriseOS
  extension API `2.21` metadata and `Reprise/Extensions` directory).
- `vpod-y2reborn-launch` - launch wrapper supporting `--sdk iridium|reprise`,
  `--mode performance|accurate` (default `performance`), `--print-env`, Quick
  Menu triggers, capability gating, and microSD `VDISK` default.
- `vpod-y2reborn-usb-hook` - USB passthrough hook (`status`, `check`,
  `passthrough`, `release`) that preserves Y1/Y2 disk and USB passthrough
  instead of switching Y1/Y2 to track ingestion (`AGENTS.md §2g`).
- `test-y2reborn-sdk.sh` - standalone host self-test (no root or player needed).

## Quick Menu and USB passthrough contract

- **Quick Menu:** `Menu/Back + Play/Pause` opens the Quick Menu immediately on
  both Y1 (no power button) and Y2; in exclusive Reborn GUI mode
  (`/data/iridium/reborn-gui-mode`), holding `Power` or `Menu + Select` for
  3000 ms opens the Quick Menu so Reborn's own power menu keeps working.
- **USB passthrough:** Y1/Y2 keep raw-gadget USB and disk passthrough via
  `vpod-y2reborn-usb-hook` (`/run/podium-usb-bridge`, `/usr/bin/podium-port`).
  Capability checks disable FM radio (`VPOD_CAP_FM=0`) and USB passthrough
  (`VPOD_CAP_USB_PASSTHROUGH=0`) when the underlying hardware nodes are absent.

## Lifecycle adapter

The app SDK host adapter needs four functions, matching every vPod host:

1. Start the runner (or `vpod-y2reborn-launch --sdk iridium|reprise`) with the
   Classic body and disk, setting `RUNNER_TMP`, `FRAMES_FIFO`,
   `VPOD_MACHINE=classic`, `VPOD_CLASSIC_RAM_MB=96`, `VPOD_EMU_MODE`, and
   `TMPDIR` to writable app state.
2. Read `IPF1` frames and hand the 320x240 RGB565 buffer to the SDK display
   surface; forward `IPE1` events (click, volume, backlight, radio, audio rate).
3. Map SDK input events to the raw key bytes documented in
   `docs/PLATFORMS.md` (`q`/`e`, `\n`/`0`, `M`/`m`, `B`/`b`, `F`/`f`, `P`/`p`).
4. Publish capability state from the SDK; hide FM radio when no FM hardware is
   available instead of opening a radio socket.

## Engine

On armv7 Linux hosts where executable guest mappings are allowed, run the
native/JIT engine (`VPOD_EMU_MODE=performance`, default). On hosts where W^X or
missing engine support blocks JIT, fall back to `interp_run` while keeping the
same behavior. `VPOD_EMU_MODE=accurate` enables stricter per-slice fidelity.

## Verification

Run `sh platform/y2reborn-sdk/test-y2reborn-sdk.sh` on any POSIX host with
`python3`.

- Verified: host self-test (`test-y2reborn-sdk.sh`) validates all three JSON
  manifests, `vpod-y2reborn-usb-hook`, and `vpod-y2reborn-launch` env defaults
  and capability gating.
- Not verified: live launch inside a Y2Reborn / Y2Linux Beta 10 SDK runtime
  (upstream SDK schema is not yet published in local checkouts). No upstream PRs
  were opened; `origin/y1` was not touched.
