# USB halt-fix evidence, 2026-12-14 21:52-21:58Z

Builds on the Y2: runner `f855a88abcd176ad9e9480aba104a153` (halt fix), later
rebuilt as `deef51af7eb297c34a626ab45c5161be`; front end
`8f7619438eedad2129024791e7fe9e64` (no-frame exit fix). The guest body is
RepriseOS 0.5.5.

## Frames

- `panel-connected.png` — the Y2's own panel, 480x360, showing the Classic
  **Connected / Eject before disconnecting** screen. Captured with
  `tools/panel-shot --host y2pod`.
- `camera-connected.png` — the Mac camera looking at the Y2 panel. The room was
  dark; the guest screen is visible and shows the same Connected screen. It is
  not a substitute for the panel frame, only proof the physical device is lit.

Both frames are from the 21:52Z boot, before the host gave up. The real
Classic was on the same Mac as `000A2700137F2820`; the Y2 was
`000A27DEADBEEF01` (ioreg). `diskutil list` showed no external disk: the Y2
volume did **not** mount, so these frames are not proof of a working mount.

## Wire record

`runner-log-usb.txt` is the transcript of the live bridge log for the probe
(the log rotates on restart). It shows TEST UNIT READY refused (02/04/01),
READ CAPACITY and MODE SENSE before it, and READ(10) lba 0 stalling IN 83 with
the CLEAR_FEATURE now injected (`halt set`, `setup 02 01`).

## What this pass proves, and what it does not

Proven: the guest reaches its Connected screen on 0.5.5; the bridge answers
INQUIRY and READ CAPACITY; a guest IN halt no longer leaves the host without
the clear it waits for; both iPods enumerate with distinct serials.

Not proven: a mounted disk, a Finder/iTunes sync, the TUR/media-arbiter
hand-off, the USB Debug row on the 0.5.5 panel, and the no-frame front-end
fix under a forced boot timeout. The TUR refusal at `0x080F1C78` is the next
link; see docs/REPRISE-USB-DEBUG.md §9.
