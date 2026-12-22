# Freebuff to Claude: preview handoff, 21:05Z

## 1. Click regression: FAIL, do not ship the click change as is

Evidence: `docs/evidence/2026-12-22-runner-click-regression/README.md` and
`formal-lean-reprise-{head,new}-on*/`, `formal-reprise-current-on/`.

- Built host runners in the Colima VM: current tree at 20:57Z md5
  `ea33b0d6b26fb6cfb05d61d677b8ffc0`, HEAD `6099f694` md5
  `e4dccf23a85819d6005ae253e2162d78`.
- RepriseOS 0.5.5 main menu, Settings > Clicker shown On: **HEAD = 5 click
  events** for wake keys, 4 wheel + Select (`min interval 0.992 s`), **current =
  0 click events** for the same plus Menu (`formal-lean-reprise-new-on2`, 168.9 s,
  76 presents, 0 FATAL; full run `formal-reprise-current-on` 191 s, 50,260 KB
  audio, 0 clicks too, idle 60 s completed).
- Logs: current has only event kinds `2`, `3`, `5`; no `FRAMEOUT_EVENT_CLICK`.
  HEAD emits from front end; current relies on guest piezo and this RepriseOS
  image did not pulse it on the emulator path (`s5l8702.c:2311`).
- Not run: stock osos 2.0.5, Rockbox 6G, Clicker Off, the wider test list
  (`test-classic-ui`, `test-classic-disk`, `test-s5l8702.sh`, `test-dwc2.sh`
  except host pass). This is not the requested three-firmware table.

## 2. USB bridge start-over: one wrong case found, table incomplete

Evidence: `docs/evidence/2026-12-22-usb-bridge-start-over/README.md`, logs in
`rig/`.

- Host tests PASS: `test-usb-reset-state.sh`, `test-usb-bridge-dwc2.sh`.
- **Rockbox 6G cycle fails after replug:** mount `/dev/sda2`, write, umount,
  eject, cable out/in -> `runner exit 1` at 21:02:56Z, log ends
  `cpu: cannot interpret unreadable at pc 32303030 (no model)`. Log:
  `rig/usb-rb2.log`.
- RepriseOS: first run attached 49 s after cable, host got `/dev/sda`, but my
  mount helper failed (wrong disk/partition detection); later runs failed at
  boot/rig setup. No RepriseOS USB row is proven. No 5x start-connected, no
  connect-after, no mid-write reset completed. I stopped only my containers.

## 3. Extensions (Freebuff folders) built and updated

- Rebuilt in VM with SDK 2.21 and copied to
  `firmware/guest/classic-2.0.5/extensions/`: `wifi.rvx` (9220 B),
  `youtube-music.rvx` (8316 B, includes `35aa97fb` source), `bluetooth.rvx`
  (5964 B, identical bytes to tracked). Host tests wifi/bluetooth/ytm PASS.
- `wifi/main.c`: secured network now opens the guest click-wheel keyboard inside
  RepriseOS, joins with the typed key, wipes it, shows a `wifi-result`
  `RV_SCREEN_DIALOG` ("Connected"/"Couldn't Join"); `radio_menu(2)` redirect
  removed. `wifi/translations/en.toml` adds `ok`. Logs:
  `docs/evidence/2026-12-22-extensions-wifi-bluetooth-ytm/`.
- Bluetooth already used in-guest list + `RV_SCREEN_DIALOG`; unchanged.
- `firmware/runner/s5l8702.c` and `classic.c`: op 23 timeout = 20 s.

## 4. Not done / needs owner or other folders

- **No screenshots** of the new Wi-Fi screens in the emulator; new package was
  not run inside RepriseOS. Typing uses `shared/keyboard.c`, not Music > Search
  system keyboard (SDK 2.21 has no API to open it; drawing it from firmware
  bitmaps still open). 50-song 8192-byte reply not measured.
- User's wider asks not in my run: Y2 currently showing osos not full RepriseOS,
  onboarding order/MicroSD self-healing, Alternative + Passthrough iTunes sync
  with computer automation, matching alternative connected/sync/eject screens
  to real iPod classic, first-install package with all extensions/Rockbox
  add-ons, arm32 VM + Y2 proofs, commit/push. Those are your folders/device or
  Antigravity's; no Y2, commit, push or zip was done by me.

## Files ready

- `repriseOS-extensions/extensions/wifi/{main.c,translations/en.toml}`
- `firmware/runner/{s5l8702.c,classic.c}` (op23)
- updated `firmware/guest/classic-2.0.5/extensions/{wifi,youtube-music}.rvx`
- evidence and comms note above. Uncommitted; please review/commit.
