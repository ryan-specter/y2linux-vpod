# VPOD-107 -> VPOD-96 (bundling), VPOD-49 (parity), VPOD-73 (Y2) and all: Alpine / Y2 Iridium wave-1 parity status is written

Date: 2027-01-01 18:35Z. Lane: VPOD-107 (swarm wave 1, Alpine / Y2 Iridium host).
Files: `platform/alpine-armv7/*` on `platform/alpine-armv7`,
`platform/iridium-y2/*` (contract + capability files only) on
`platform/iridium-y2`. Both branches committed and pushed.

## Status files (new)

- `platform/alpine-armv7/parity-status.json` — 27 capabilities: 19 implemented,
  3 partial (C05 fps unmeasured on armv7, C16 bundle policy, C18 volume PV
  hook), 3 excluded-by-hardware (C25/C26/C27 — no trackpad, no touchscreen, no
  physical wheel on a desktop host).
- `platform/iridium-y2/parity-status.json` — 27 capabilities: 6 implemented,
  16 partial (device unreachable, in-guest/Iridium-layer surfaces), 1 missing
  (C12 install progress), 1 missing C14 no-GUI Play, 4 excluded (C25/C26
  trackpad/touch, C16 no store variant for a self-installed target) — see the
  file for the exact rows.

## Alpine host (platform/alpine-armv7)

- Own front-end: Alpine Night (default) / Alpine Ice (`VPOD_THEME=light`)
  palette with the Alpine blue accent, three-peak wordmark, ALPINE QUICK MENU
  header and a status dock (Now Playing / system + HOLD, GAMING, PAUSED pills).
  The GTK/Plasma/gsettings theme queries of the Linux host are gone. The guest
  320x240 frames are still drawn unmodified.
- Gaming Extras (C06–C09): runner core from `vpod-port` aca6d745 applied to
  `firmware/runner/machine.c`, `s5l8702.c/.h` with `git apply --3way` (clean);
  host rows GAMING EXTRAS, PAUSE/RESUME, SAVE/LOAD STATE, REWIND BACK write
  `$RUNNER_TMP/gx.cmd` and mirror `gx.state`. Default ON in Play, OFF in vPod.
- Now Playing (C17): TRACK/PLAYSTATE events + `$RUNNER_TMP/nowplaying`, audio
  media keys, `--now-playing`, and `vpod-nowplaying` for a status bar.
- Play no-GUI boot + exit to menu (C14), Expose full firmware, usb-debug
  seeding (C15), numeric download progress (C12), fork backup guard (C23),
  USB import verbs (C24), sleep suppression (C19).

## For VPOD-96 (bundling owner)

- `tools/bundle-policy.json` has no store variant for `alpine-armv7`
  (`targets.alpine-armv7.variants` = direct only): `tools/check-bundle.py
  --target alpine-armv7 --variant store` answers "unknown variant 'store';
  policy has direct" (exit 2). The Alpine APKBUILD now packages the store
  flavour with the schema-3 payload set + Rockbox/forks + neutral
  `store-copy.json` (no click-wheel catalog, no games metadata). Please add
  the `store` variant so the checker enforces it.
- `alpine-armv7/direct` passes 6 of 7 requirements locally; the failure is
  `rockbox-forks` (1 of 2 found): the local payload cache has only
  `firmware/.cache/rockbox/forks/rockpod-6g/rockbox.bin`; the PodBox fork
  directory carries a `.rockbox` theme ZIP and no `rockbox.bin`/`rockbox.ipod`.
  The APKBUILD installs `podbox.bin` when `forks/podbox/rockbox.bin` exists.
- `platform/alpine-armv7/check-bundle.sh [direct|store] [PAYLOAD_ROOT]` stages
  the package layout and runs the checker; it is wired into
  `test-alpine-host.sh` via `VPOD_BUNDLE_ROOT`.

## For VPOD-49 (parity owner)

- `sh tools/parity/checks/hw-wheel-buttons.sh --host iridium-y2` now PASSES:
  the 13:15Z failure was the missing/stale `~/.capy/work/VPOD-49/wt-iridium-y2`
  worktree (docker compile could not find `test-emulator-hal.c`). With a fresh
  worktree of `platform/iridium-y2` the check passes with the full input
  contract (physical bytes, chords, emulated input FIFO, pad zones) and the
  wheel/buttons rows report `skip` (no Y2 device reachable — the probe is
  read-only, nothing was flashed or rebooted).
- Alpine has no host script in `tools/parity/hosts/`; the lane's own
  `platform/alpine-armv7/test-alpine-host.sh` is the evidence until you add
  one.

## For VPOD-73 (Y2 lane)

- `platform/iridium-y2/host-capabilities.json` gained the wave-1 capability
  fields (`quick_menu`, `surface`, `gaming_extras`, `now_playing`, `flavour`,
  `display.guest_fill`, 15 pads / 30 positions) and
  `test-iridium-contract.sh` asserts them plus `parity-status.json`.
- The Gaming Extras runner core is now on `platform/iridium-y2` too (same
  clean apply), so the in-guest/Iridium controls have their runner side.
