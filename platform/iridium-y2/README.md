# vPod as the Iridium Linux Y2 hardware target

Iridium Linux is one host for vPod, not the definition of vPod. On the
Innioasis Y2, Iridium supplies hardware and system services; vPod supplies the
Classic machine. Other targets (Alpine armv7, Y2Reborn app SDK, Android, iOS,
macOS, Linux, Windows) use the same shared runner and never depend on Iridium.

## Hardware host adapter (Iridium side)

- **Display:** passes the guest's 320x240 `IPF1` frames to the Y2 panel; never
  redraws the Classic UI.
- **Physical click wheel and buttons:** map the Y2 wheel and keys onto the
  shared key bytes (`q`/`e`, `\n`/`0`, `M`/`m`, `B`/`b`, `F`/`f`, `P`/`p`).
  The existing Iridium evdev mapping is the reference.
- **Audio and power:** route I2S audio to the Y2 output and forward battery,
  charging, backlight and hold state through the runner's event interface.
- **Storage:** provide the Classic body and disk image as owner data under the
  Iridium data partition; never write user data into `/usr`.
- **USB role:** raw-gadget bridge on Linux when the Y2 USB controller is
  available. Other hosts use `usb_bridge_stub.c` or their own capability.
- **FM radio:** an optional capability owned by this adapter. The Y2 radio
  hardware and Iridium radio service are bound only when present. With no FM
  hardware (or in a host without the capability), FM features stay inactive:
  no Radio menu injection, no scan, no radio socket.

The capability list is `host-capabilities.json`.

## Branch boundary

This branch owns Iridium-specific host integration only. Shared changes to
`firmware/runner` belong on the shared target branch and merge back to `main`.
When porting improvements learned here to other systems, send the hardware or
protocol fixes upstream to Iridium/Y2Linux/Y2Reborn as required by `AGENTS.md`
section 2c.

## Engine

On the Y2 armv7 host the existing ARM32 native/JIT path is the intended engine
when kernel settings allow executable guest mappings. Record the engine and
boot/frame measurement on the player before claiming this target verified.

## Verified

- Contract only on this branch; no new Iridium host build or hardware run was
  made in this session. The shared runner's existing Y2 behavior is unchanged.
