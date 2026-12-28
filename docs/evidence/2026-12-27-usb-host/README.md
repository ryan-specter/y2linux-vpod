# Host-side USB modes, guest Connect screens and Default idle (2026-12-27)

Host-tested in Docker `vpod-build`. No Y2 run was made in this lane.

## What changed

- **Guest screen protocol.** `podium-usbd` publishes two files while a Linux
  disk export is active:
  - `/run/podium/usb-guest-phase`: `connected`, `syncing` or `ejecting`
    (absent = `idle`).
  - `/run/podium/usb-guest-progress`: `0` to `100` for the syncing bar.
  `podium-radio-ctl usb-cable-state` (bridge operation 49) now prints five
  tab-separated lines: `ask`, `pref`, `answer`, `phase`, `progress`. Bad phase
  values read as `idle`; progress clamps to `0..100`; `usb-cable-answer`
  accepts `connect` as an alias for `sync` (the stored answer is `sync`).
  The RepriseOS `usb-sync-charge` extension and Rockbox USB Connect plugin use
  this same operation, so their parsers must read the extra lines.

- **Phase tracking.** `enter` writes `connected 0` when an export begins.
  While in disk mode, a poll reads the card write-sector counter
  (`/sys/block/.../stat`, the exported device from `/run/podium-usb.disk`
  first, then `mmcblk1`, `mmcblk2`, `mmcblk0`; `PODIUM_CARD_STAT_FILE` is a
  test hook). New writes switch the phase to `syncing` and hold it for three
  quiet seconds (the gaps between songs). Progress fills from 1 to 95 as bytes
  are written since the export began; it is an activity-based fill, not a
  measured percentage of the host's total sync. A host eject
  (`/run/podium-msc/ejected-lun0`) publishes `ejecting 100` until cable-out.
  `leave` removes both files.

- **Prompt over a running guest.** In Alternative mode (`usb-linux-disk` set)
  the daemon now opens the Charge/Connect question whenever a computer is on
  the cable, a guest is running, no ask is pending and `usb-auto-off` is
  absent. Before this it only asked on the plug-in edge, so a cable already
  attached when the guest started never prompted. Default mode is unchanged:
  the question appears only at the Iridium selector (no guest running), and a
  guest in Default mode keeps the USB bridge.

- **Connect keeps the RepriseOS guest on screen.** On a guest `sync`/`connect`
  answer in Alternative mode, a RepriseOS guest (`reprise`) is exported with
  `PODIUM_KEEP_GUEST=1 podium-usb ipod on`; `podium-usb` skips its
  `S90conduit stop` and restart in that one case. `podium-usbd` skips the host
  `podium-radio --usb` notice and publishes the phase files instead, so the
  extension draws the connected, syncing and ejecting pages over the guest.
  On cable-out `leave` stops that guest before `podium-usb disk off` starts a
  fresh guest, so the synced library is read again. Rockbox and the no-screen
  fallback keep the old stop-the-guest path and host notice. If the daemon
  adopts an export while a guest runs, it treats it as kept and does not paint
  a second notice.

- **Default mode with no guest running** still uses the selector's
  Charge/Sync question and `enter ipod` (`podium-usb ipod on` with the same
  identity refresh and gadget path as Alternative), now with the phase files
  set the same way. No behaviour change was needed there beyond the shared
  phase state.

## Files changed

- `firmware/poc/podium-usbd`
- `firmware/poc/podium-radio-ctl`
- `firmware/poc/podium-usb` (small `PODIUM_KEEP_GUEST` guard; outside the
  original host lane list but required to share the card without stopping
  the guest)
- `firmware/poc/tests/test-usb-cable-ask.sh`
- `firmware/poc/tests/test-usbd-guest-ask.sh`
- `firmware/poc/tests/test-usbd-usb-host.sh` (new)

## Tests run

In Docker `vpod-build`:

- `test-usb-cable-ask.sh` PASS (five state lines, phase/progress read and
  clamping, connect alias)
- `test-usbd-guest-ask.sh` PASS (connect alias, prompt helpers and wiring)
- `test-usbd-usb-host.sh` PASS (new: phase/progress transitions, quiet
  timeout, eject, clean, wiring for kept-guest Connect and prompt trigger)
- `test-usbd-adopt.sh`, `test-usbd-eject-stay.sh`, `test-usbd-guest.sh`,
  `test-usb-presentation.sh`, `test-usbd-vbus.sh`, `test-usb.sh`,
  `test-usb-alternative-wake.sh` PASS
- `sh -n` on `podium-usbd`, `podium-radio-ctl`, `podium-usb` PASS

## Limits and things to check

- No Y2 run: the kept-guest export, the phase files reaching a real
  RepriseOS extension, and macOS/iTunes sync progress were not observed on the
  player or a computer.
- Sharing the card while the guest stays running means the guest and Linux's
  gadget both have the image open. The extension's connected/syncing screens
  must keep the firmware from writing the library during the export; the old
  path stopped the guest to remove that risk. Review this before enabling
  keep-guest on a release image.
- `progress` is an activity fill (bytes written since export start), not a
  percentage of an unknown host sync total.
- The conduit was not edited; the selector's own Charge/Sync prompt and its
  `podium-radio --usb` host notice are unchanged.
