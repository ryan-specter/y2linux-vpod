# vPod for generic Linux desktop

This target is vPod as a standalone Linux application, outside Iridium Linux.
Iridium on the Y2 stays in `platform/iridium-y2`; both use the same
`firmware/runner` machine and `frameout` protocol.

## Host scope

- Native runner build from `firmware/runner` with the Linux USB bridge
  (`usb_bridge.c`) or `usb_bridge_stub.c` for desktop builds without
  raw-gadget.
- A desktop window that shows the guest's 320x240 `IPF1` frames. Prefer a
  toolkit already present on the system (GTK, Qt or SDL2) rather than adding a
  heavy runtime.
- Input: wheel drag and clickable ring/center, plus W/A/S/D, arrow keys,
  Enter, Space, Backspace/Escape mapped to the shared key bytes. Optional
  mouse wheel turns the click wheel.
- Optional hardware through capabilities: audio out, USB device role (only
  with raw-gadget), microphone and FM radio when a device exists. Absent
  hardware stays inactive as in `docs/PLATFORMS.md`.

## Engine

On x86_64 and arm64 Linux hosts the portable interpreter (`interp.c`) is the
current engine. On 32-bit ARM Linux hosts the existing ARM32 native/JIT path
is available when the host permits executable guest mappings. Record the
engine and a measured boot result in this README before merging a Linux host.

## Current state

Host portability guards from the macOS branch (`__APPLE__` guards and the USB
stub) are harmless on Linux. A generic Linux GUI host has not been added or
verified on this branch yet; the production runner on Linux is already built by
`tools/test-classic-ui`. This branch is the place for the desktop front end
and distribution packages (Flatpak/AppImage/deb/rpm as chosen later).

## Verified

- Nothing on this target branch yet. Built, not verified.
