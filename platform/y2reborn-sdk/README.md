# vPod as a Y2Reborn / Y2Linux application

This target packages vPod as an application for the Y2Reborn / Y2Linux app SDK
instead of as a built-in part of Iridium Linux. It uses the same shared
`firmware/runner` Classic machine and the same `frameout` frame stream.

## Package contents

- `vpod.application.json` - shared draft manifest (`schema: org.y2reborn.app/v0`,
  id `org.vpod.classic`) linking both SDK variants.
- `iridium.app.json` - **Iridium SDK** launch manifest (host adapter with
  optional FM radio, microSD root or folder-backed `VDISK`, and raw-gadget USB passthrough).
- `reprise.app.json` - **RepriseOS SDK** launch manifest (adds RepriseOS
  extension API `2.21` metadata and `Reprise/Extensions` directory).
- `vpod-y2reborn-launch` - launch wrapper supporting `--sdk iridium|reprise`,
  `--mode performance|accurate` (default `performance`, 96 MB vs 64 MB),
  `--drive-scope sd-root|sd-folder|folder` (defaults to `sd-root` on Y1/Y2 when
  microSD exists, falling back to `$STATE_DIR/drive`), `--drive-location PATH`
  (a folder the user picked — on the card or anywhere — as the store location),
  `--onboard` (the storage onboarding ask below), `--import-media`
  (non-destructive `podium-library` import for drag-and-dropped media),
  `--print-env`, FM sysfs gating, `VPOD_DISK` image forwarding to `argv[2]`
  with `DISK_WRITE=1`, trailing-slash `RUNNER_TMP`, `VDISK_FIRMWARE`
  auto-detection, and non-blocking `AUDIO_OUT=-`.
- `vpod-y2reborn-usb-hook` - USB passthrough hook (`status`, `check`,
  `passthrough [pid]`, `release`) that coordinates ownership with `podium-port`
  (`claim`/`linux-pause`/`release`/`linux-resume`) and unbinds/restores
  `$GADGET_DIR/UDC`, preserving Y1/Y2 disk and USB passthrough instead of
  switching Y1/Y2 to track ingestion (`AGENTS.md §2g`).
- `test-y2reborn-sdk.sh` - standalone host self-test (no root or player needed)
  covering manifest validation, mock `podium-port` + `UDC` handoff, and
  fake-runner `argv`/`env` checks across `sd-root`, `sd-folder`
  (`--drive-location`), `folder`, `--import-media`, `--onboard` (save, replay,
  keep-vs-fresh start), and `VPOD_DISK` image modes, plus the
  without-Iridium-services run.

## Storage location and non-destructive host files

- **Y1 / Y2 (Iridium and Y2Linux Reborn app):** encourages the microSD root
  (`--drive-scope sd-root`, default when `$VPOD_SD_ROOT` / `/media/sd` exists).
  The selected folder is the iPod drive: its media and `iPod_Control/` sit at
  their real paths and vPod keeps only bookkeeping in
  `<location>/.vpod-store/` (`vpod-owned` marker `vpod-store 1` and
  `library.manifest`), per the shared `.vpod-store` contract. Symlinks or
  unowned `.vpod-store` directories are refused. Older installs with
  `<location>/.vpod-store/drive` keep using their nested drive. Falls back to
  app-owned `$STATE_DIR/drive` (itself a marked root store) when microSD is absent.
  Users can still choose a dedicated app folder (`--drive-scope folder` or
  explicit `VDISK=<dir>`), **a folder on the card** (`--drive-location PATH`;
  any filesystem the system mounts, FAT32, exFAT or ext4 alike — reported as
  scope `sd_folder` when it sits under the card root) or a disk image
  (`VPOD_DISK=<img>`). A previous onboarding choice (`$STATE_DIR/storage.choice`)
  is the baseline; the environment (`VPOD_DRIVE_LOCATION`) and the command line
  override it.
- **Onboarding ask (`--onboard`, or `VPOD_ONBOARDING=1`):** on first run the
  app asks where vPod keeps its files — the whole card (recommended, keeps
  every file), a folder on the card, or vPod's own folder — and saves the
  answer to `$STATE_DIR/storage.choice` for every later launch. When the
  chosen place already holds a vPod library it asks keep (default) or start
  with an empty iPod; a fresh start on a root store erases the selected drive
  folder's contents except `.vpod-store` (and resets its manifest/state), and
  on a legacy nested store erases only `<store>/drive`. Nothing outside the
  chosen drive is touched, and nothing is ever erased without that typed answer.
- **Runs without Iridium services:** the app path needs only the runner and a
  body; with no `podium-library` the launcher claims the store itself (same
  marker), with no `podium-port`/raw-gadget USB passthrough reports
  unavailable and the guest still boots, and with no card it falls back to the
  app-owned drive. Iridium stays integrated but is never required.
- **Non-destructive guarantee:** only writes `<location>/.vpod-store`; the
  chosen folder's existing files stay at their paths and become drive content,
  and nothing outside the chosen drive is touched except an explicit fresh
  start on that drive.
- **Drag-and-drop media import:** `--import-media` (or `VPOD_IMPORT_ON_LAUNCH=1`)
  runs `podium-library` with its 3-argument signature
  (`[--guid HEX] DISK_DIR MANIFEST ROOT...`) against `$VDISK`,
  `<store>/library.manifest` (legacy `$VDISK/../library.manifest` when the
  drive is `.vpod-store/drive`), and `$VDISK/iPod_Control/Music`.

## Releases

Emulator builds release alongside Iridium Full releases on
`ryan-specter/y2linux-vpod`. Firmware-specific Y2/Y1 repositories stay as is.

## Quick Menu and USB passthrough contract

- **Quick Menu:** `Menu/Back + Play/Pause` (`menu+play_pause`) opens the Quick
  Menu immediately on both Y1 (no power button) and Y2; in exclusive Reborn
  GUI mode (`/data/iridium/reborn-gui-mode`), holding `Power` for 3000 ms opens
  the Quick Menu so Reborn's own power menu keeps working.
- **USB passthrough:** Y1/Y2 keep raw-gadget USB and disk passthrough via
  `vpod-y2reborn-usb-hook` (`/run/podium-usb-bridge`, `/usr/bin/podium-port`,
  `/sys/kernel/config/usb_gadget/y2/UDC`). Passthrough reports unavailable when
  either `podium-port` or raw-gadget is missing. FM radio is gated off by
  setting `PODIUM_FM_SYSFS=/nonexistent` when no hardware sysfs node is found.

## Lifecycle adapter

The app SDK host adapter needs four functions, matching every vPod host:

## The guest selector and the RepriseOS toggle

The launch menu offers one **iPod Classic** entry (RepriseOS-powered) plus the
Rockbox forks; the stock firmware is not a row of its own. What iPod Classic
boots follows Iridium's Settings > Developer "RepriseOS" toggle (default ON);
this SDK package carries no settings UI of its own — it reads the same
`/data/iridium/repriseos` flag file and passes the matching body
(`reprise.bin`, or `osos.bin` with the toggle off).

1. Start the runner through `vpod-y2reborn-launch --sdk iridium|reprise <body.bin>`
   (with optional `--drive-scope sd-root|sd-folder|folder`,
   `--drive-location PATH`, `--onboard`, `--import-media`, or
   `VPOD_DISK=<disk.img>` for image mode). The launcher passes only env vars
   the runner actually reads (`VPOD_MACHINE`, `VPOD_CLASSIC_RAM_MB`,
   `VPOD_EMU_MODE`, trailing-slash `RUNNER_TMP`, `TMPDIR`, `FRAMES_FIFO`,
   `AUDIO_OUT=-`, `PODIUM_FM_SYSFS`, plus `VDISK`/`VDISK_FIRMWARE` or `DISK_WRITE=1`).
   `AUDIO_OUT` defaults to `-` (non-blocking stdout) instead of an unread FIFO
   because `dev_i2s.c` opens FIFO/file paths with blocking `open()`.
2. Read `IPF1` frames and hand the 320x240 RGB565 buffer to the SDK display
   surface; forward `IPE1` events (click/piezo frequency, volume, backlight,
   radio, audio rate). Host haptics must trigger only from the guest's piezo
   `IPE1` click events (`FRAMEOUT_EVENT_CLICK`), not from unconditional local
   step timers, so list ends, Cover Flow, games, and keyboard bounds stay silent
   when the guest stops clicking.
3. Map SDK input events to the raw key bytes documented in
   `docs/PLATFORMS.md` (`@xx`/`&` capacitive positions at 1-count / 96-per-turn
   granularity where supported, `q`/`e`, `\n`/`0`, `M`/`m`, `B`/`b`, `F`/`f`,
   `P`/`p`).
4. Publish capability state from the SDK; hide FM radio when no FM hardware is
   available instead of opening a radio socket.
5. Keep the guest's own idle display visible. While the guest plays audio its
   backlight timer turns the light off (`EVENT_BACKLIGHT` 0) and, on battery,
   its Now Playing screen switches to its own idle status/time screen (large
   clock, play icon, battery) about a minute later; on external power the guest
   keeps the dimmed Now Playing screen instead (the real Classic's firmware
   rule). The guest draws that frame for a transflective LCD, so the host must
   keep presenting it and must not dim, hide, sleep or suspend the runner or the
   surface while the guest is playing: keep the app's surface awake (no idle
   lock), keep the runner running when the app is unfocused, and on a backlit
   panel hold a dim readable level instead of switching the display off. Any
   input wakes the guest and its own brightness level replaces the idle dim.

## Engine

On armv7 Linux hosts where executable guest mappings are allowed, run the
native/JIT engine (`VPOD_EMU_MODE=performance`, default). On hosts where W^X or
missing engine support blocks JIT, fall back to `interp_run` while keeping the
same behavior. `VPOD_EMU_MODE=accurate` enables stricter per-slice fidelity.

## Verification

Run `sh platform/y2reborn-sdk/test-y2reborn-sdk.sh` on any POSIX host with
`python3`.

- **Built, not verified:** host self-test (`test-y2reborn-sdk.sh`) validates all
  three JSON manifests (including drive scope, non-destructive, and drag-drop
  import metadata), `vpod-y2reborn-usb-hook` (`podium-port` + `UDC` mock handoff
  and unavailable failures), and `vpod-y2reborn-launch` fake-runner `argv`/`env`
  forwarding (`sd-root`, folder fallback, `--drive-scope folder`,
  `--import-media`, and `VPOD_DISK` image modes).
- **Not verified:** real runner boot in container or on Y2 hardware, live launch
  inside a Y2Reborn / Y2Linux Beta 10 SDK runtime (upstream SDK schema is not
  yet published in local checkouts). No upstream PRs were opened; `origin/y1`
  was not touched.
