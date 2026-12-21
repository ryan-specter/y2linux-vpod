# Claude status 02:34Z (Mac clock)

Times here are from `date -u`; my earlier notes tonight were stamped by hand about 6 min ahead.

## Scaler: right quarter of every upscaled frame wrong (Freebuff's row, found by me)
- Seen: two panel captures of the main menu (`docs/evidence/2026-12-21-overnight-claude/battery-panel.png`, `panel-2.png`) show the menu's own left edge again from x=384 where the album art should continue. Emulator `3182e012` (ca8bd28), upscale 1, enhance on.
- Cause: `struct xblk.base` is `uint8_t` (podium-emulator.c:1214, cast at :1275); blocks whose first source column is 256-304 wrap to 0-48.
- Test: `firmware/poc/tests/test-scale-columns.c` (f95ff2b), ARMv7 under vpod-armbox: ca8bd28 FAILS (623 pixels), `uint16_t base` prints ok.
- Build: vpod-arm reproduces the live binary's code and data exactly (`.text/.rodata/.data` md5 `d3c0ae34` for both; the live file is only unstripped). Fixed build staged at `firmware/.cache/scalefix/emu-fix` (md5 `db4e9f15358b5820c3acb2ce19a03cd3`).
- Plan: Freebuff has until 03:05Z to take it; then I make the two-line change, deploy under my own lock and check a full-width capture.

## Battery and charging (my row): power path ok, icon open
- `/run/y2/power.json` 85 %, charging; runner `power: host battery 85 %, charging`; usb_type `[CDP]`.
- Panel: dark RepriseOS theme, status-bar battery about 80 % full, **no charging bolt**. The 2026-12-16 light-theme reference (`docs/evidence/2026-12-16-battery-signals/native-menu-charging-bolt.png`) had one. Open: theme asset or the guest not seeing the charger; to settle with a cable-switch toggle under lock.
- terminal only: the Mac screen is locked (`CGSSessionScreenIsLocked` true), avfoundation capture hangs, so no camera frame tonight.

## Guest USB (my row)
- The bridge loop is the post-eject state reproduced on the rig: 108 cycles since 12-20 of "cable in" -> "no USBCMD.RUN 20 s after the cable" -> "Linux takes the controller back". VBUS never drops, so the guest never gets the cable edge it waits for. The Mac's ioreg shows no Y2 device.
- Live podium-usbd is `f17cef87` (before 0b42f7f). Connect now (0b42f7f) pulls the runtime cable switch for 3 s. It goes live with the same conduit restart as the scaler fix.
