# vPod as a Y2Reborn / Y2Linux application

This target packages vPod as an application for the Y2Reborn / Y2Linux app SDK
instead of as a built-in part of Iridium Linux. It uses the same shared
`firmware/runner` Classic machine and the same `frameout` frame stream.

## Application contract

- Application id: `org.vpod.classic`; name: `vPod`.
- One main window; the SDK gives it a display surface and an input channel.
- The app tells the SDK its capabilities and degrades when an optional one is
  absent. FM radio, microphone and USB role are optional and inactive when the
  SDK or hardware does not provide them.
- Full-screen touch hosts use the shared gesture contract: circular wheel drag
  anywhere on the screen, tap to confirm, back gesture as Menu/Back.
- Hardware keyboards support W/A/S/D, arrows, Enter, Space, Backspace/Escape.
- State and releases live under `/data/apps/vpod/`; the Classic body and disk
  image are read-only inputs or the owner's data, never shipped into `/usr`.

`vpod.application.json` is a draft manifest using `schema:
org.y2reborn.app/v0`. The upstream Y2Reborn / Y2Linux app SDK schema was not
present in the local `y2reborn`/`y2linux` checkouts reviewed on 2026-12-29, so
the adapter must map these fields to the published schema when it lands without
dropping the capability list or changing the id.

## Lifecycle adapter

The app SDK host adapter needs four functions, matching every vPod host:

1. Start the runner in-process with the Classic body and disk, setting
   `RUNNER_TMP`, `FRAMES_FIFO`, `VPOD_MACHINE=classic`, `VPOD_CLASSIC_RAM_MB=96`
   and `TMPDIR` to writable app state.
2. Read `IPF1` frames and hand the 320x240 RGB565 buffer to the SDK display
   surface; forward `IPE1` events (click, volume, backlight, radio, audio rate).
3. Map SDK input events to the raw key bytes documented in
   `docs/PLATFORMS.md` (`q`/`e`, `\n`/`0`, `M`/`m`, `B`/`b`, `F`/`f`, `P`/`p`).
4. Publish capability state from the SDK; hide FM radio when no FM hardware is
   available instead of opening a radio socket.

The host implementation can reuse the Android JNI pattern (runner compiled as
a shared library with `main` renamed, started on a worker thread) or a Linux
in-process C adapter. Do not require root and do not spawn an external binary
if the SDK sandbox forbids it.

## Engine

Where the SDK runs on armv7 Linux with an ARM32 JIT/native path available, use
it when executable guest mappings are allowed. On arm64 hosts use the
interpreter until an arm64 JIT is added, and keep the same behavior. Record the
engine and a measurement before merging this target.

## Verified

- Contract and draft manifest only. No Y2Reborn / Y2Linux SDK build exists yet;
  the app has not been launched inside Reborn. Built, not verified.
