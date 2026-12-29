# vPod for macOS

Native AppKit host for the production iPod Classic machine. The app draws an
iPod Classic shell around the guest's real 320x240 screen and reads each present
from the runner's `frames.fifo` (`IPF1`, RGB565 little endian).

## Build and run

Requirements on macOS: Command Line Tools (`swiftc`, `cc`), Python 3, and
`dosfstools` + `mtools` (`brew install dosfstools mtools`). The Classic body is
tracked at `firmware/guest/classic-2.0.5/reprise.bin`. The firmware disk is
built into `platform/macos/.build/disk.img` from the cached 2.0.5 firmware
partition, following the same path as `tools/test-classic-ui`.

```sh
./platform/macos/build.sh
./platform/macos/run-poc.sh
```

`VPOD_CAPTURE_PATH=/tmp/vpod.png ./platform/macos/run-poc.sh` saves a PNG of
the app window after the first guest frame arrives. `VPOD_CAPTURE_DELAY` sets
the wait in seconds. The window stays open after the capture.

## Controls

- Drag around the click wheel: send wheel up/down detents (`q`/`e`).
- Click the wheel ring: MENU, previous, next, play/pause.
- Click the center button: Select.
- Keyboard: W/S or Up/Down = wheel; A/D or Left/Right = previous/next;
  Enter = Select; Space = play/pause; Backspace, Escape or Cmd+Q as usual for
  Back/quit.
- Trackpad or mouse wheel over the window also turns the wheel.

## What is verified

On 2026-12-29 on macOS 27.2 arm64:

- `tools/test-classic-ui` passes with the portable host build:
  `test-classic-ui: PASS`, 442 exact colours in the first 320x240 frame,
  first frame presented at 853,325,248 guest instructions.
- `platform/macos/build.sh` builds `runner-host` and `vpod-mac`.
- `run-poc.sh` starts the runner, receives live frames, and the self-captured
  window shows the Classic Language / Welcome screen upright inside the shell.

Evidence: `docs/evidence/2026-12-29-macos-classic/`.

Not verified yet: real mouse/keyboard events driven through a window server,
audio output, USB passthrough, and a camera/microphone paired test with a real
iPod Classic. Pointer and key mappings are implemented but were not exercised
by an input automation run.

## CPU engine and portability notes

This host is macOS arm64. The runner currently uses the portable interpreter
(`interp.c`); the existing JIT emits ARM32 code, so an arm64 JIT is the next
performance step. The host portability fixes in this branch are shared and
apply to other POSIX hosts too:

- fixed low-address mappings are optional; when macOS refuses them, guest RAM
  comes from the backing store and `s5l8702_update_direct()` marks no block
  direct;
- `ppoll` falls back to `poll`; Linux-only prctl, raw-gadget, block-device and
  `memfd_create` paths are guarded;
- the non-Linux USB bridge is an idle stub (`usb_bridge_stub.c`) with the same
  symbols, so the machine links without raw-gadget;
- frame draining at the first-frame exit gate lets a small pipe deliver the
  whole 153,600-byte frame instead of truncating it.
