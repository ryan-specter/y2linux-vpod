# Y1 host (Innioasis Y1, MT6572, Nugget OS / Iridium layer)

vPod on the Innioasis Y1 runs the iPod Classic guest on the player's own
processor. Linux — the Nugget OS kernel (6.18) with the InniLib 2.0 audio layer
— supplies the panel, the capacitive wheel, the sound, the card, the battery
and the USB port.

This branch (`platform/y1`) is forked from the Y1 port author's `y1` branch
(864dc399) and carries the Y1 host work for the parity wave: wheel-source
fixes, the Y1-profile tests, and the capability status. The port author's
branch is never rewritten.

## The Y1 front end

The Y1 has the player's own screen, the capacitive 5-button wheel and no touch,
trackpad, mouse or Power button, so the host paints no chrome of its own:

- **The guest owns the screen.** Its 320x240 frames are scaled onto the
  480x360 panel on the CPU path, unmodified — the front end draws its own
  screen only between guests (boot splash, status pages) and for the host's
  own overlays.
- **The wheel is the input.** The 8-pad ring is read from
  `/proc/y1_wheel_pads` (`firmware/poc/iridium-wheel-pad.h`, Y1 profile): pad 2
  at 12 o'clock, 16 positions a turn, 8 rows a turn, the same guest wire
  positions (0..119) and the same contract key bytes as every other host.
- **The Quick Menu is a chord.** With no Power button, **Menu/Back + Play/Pause**
  opens it (and **Menu + Select** too); **Left + Right + Play/Pause** toggles
  guest upscaling. While hold is on every host gesture is refused.
- **Hold** is the player's physical switch; the front end mirrors the guest's
  hold state on the contract bytes and gates its own gestures.
- **No desktop surfaces.** Gaming Extras, the Play shelf, Now Playing and the
  self-update UI belong in in-guest RepriseOS extensions or the Iridium menu
  rows, never a host window.

## Device profile

`firmware/devices/y1_nugget/device.h` declares the hardware, and the shared
code gates on the capability flags rather than on a platform name:

| flag | Y1 |
| --- | --- |
| `IR_DEV_PANEL_WIDTH/HEIGHT` | 480 x 360 (simplefb `/dev/fb0`) |
| `IR_DEV_HAS_POWER_KEY` | 0 — Center Select is the wake button |
| `IR_DEV_HAS_VOLUME_KEYS` | 0 |
| `IR_DEV_HAS_WHEEL_I2C_PAD` | 0 — 8-pad `/proc/y1_wheel_pads` source |
| `IR_DEV_HAS_GPU_DRM` | 0 — CPU scaler drives the panel |
| `IR_DEV_HAS_RAW_GADGET` | 1 — raw-gadget on `musb-hdrc.1.auto` for USB passthrough |
| `IR_DEV_FOLDER_DISK_ONLY` | 1 — card-root store, no folder picker |

Build and package with `tools/build-y1-nugget.sh` (ARMv7 hard-float static
binaries; needs InniLib 2.0 headers and `build/libinni.a`). The launcher
`firmware/devices/y1_nugget/vpod` sets up the Iridium/vPod layout on the card
and runs `podium-conduit` → `podium-emulator`.

## Tests

| test | what it covers |
| --- | --- |
| `firmware/poc/tests/test-y1-host.sh` | Y1 device profile, 8-pad geometry, no-Power-button Quick Menu chords |
| `firmware/poc/tests/test-wheel-pad.sh` | wheel-pad follower, both ring geometries (Y2 15-pad and Y1 8-pad) |
| `firmware/poc/tests/test-emulator-hal.sh` | hold, backlight, battery map, wheel poll (idle test-mode re-assert, 4 ms touch cadence) |
| `firmware/poc/tests/test-emulator-ui.sh` | the front end's own screens and the guest frame on the 480x360 panel, both profiles |

`test-emulator-ui.sh` and `test-emulator-hal.sh` run in a disposable
`debian:bookworm` container when the host has no Linux UAPI headers.

## Status

`platform/y1/parity-status.json` records all 27 contract capabilities for the
Y1 with the reason and the evidence file behind each one. In short: the
host-side rows the Y1 hardware supports are implemented and covered by the
tests above; touch and trackpad are excluded by hardware; the shared-runner
and in-guest rows that the `y1` branch does not carry yet are listed as gaps.

### Open gaps (sync requests to the Y1 port author)

- C06–C09 Gaming Extras (save states, pause, rewind, toggle): need the shared
  runner state save/load and rewind ring from master, then a host surface.
- C13–C15 Play shelf, no-GUI launch/exit, USB-debug default: no `play-launcher`
  extension or Play flow on the `y1` branch.
- C12 install progress, C11/C22 host update state: in-guest only today.
