# macOS Classic host PoC (2026-12-29)

Host: macOS 27.2 arm64, Apple Silicon, no Xcode (Command Line Tools only).

## What was run

```sh
export PATH="/opt/homebrew/sbin:/opt/homebrew/bin:$PATH"
CLASSIC_UI_KEEP=/tmp/vpod-classic-first ./tools/test-classic-ui
./platform/macos/build.sh
VPOD_CAPTURE_PATH=/tmp/vpod-mac-window.png VPOD_CAPTURE_DELAY=1.0 \
    ./platform/macos/run-poc.sh
```

## What was observed

- `tools/test-classic-ui` built the production Classic machine for macOS and
  passed: `test-classic-ui: PASS`, first frame at 853,325,248 instructions,
  355 sampled colours, 442 exact colours.
- The headless frame is `frame-0001.png` in this folder.
- The native app self-captured `window.png` after the first live guest frame.
  The capture shows the Classic Language / Welcome UI upright in a 320x240
  screen inside a native iPod Classic shell with a click wheel and controls
  hint.
- Runner log showed live presents (`presents 12`) and a guest screen at
  871,511,818 instructions by the time of capture.

## What was not verified

- No synthetic mouse drag or key press was sent through the macOS window
  server; the click-wheel and keyboard mapping code is built but not exercised
  by an input automation run.
- Audio, USB, backlight, and power events from the guest were not exercised.
- This is a computer-only PoC. It was not photographed on a Y2 or a real iPod
  Classic, and no camera/microphone paired test was run.
- iOS was not built: this machine has only Command Line Tools, with no iOS SDK
  or simulator.

## Files

- `frame-0001.ppm` / `frame-0001.png`: first headless guest frame (320x240).
- `frames.json`: headless capture metadata.
- `window.png`: self-captured app window after the first live frame.
