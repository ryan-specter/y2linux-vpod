# vPod targets, packaging, and feature parity

vPod is an iPod Classic emulator that runs on many systems. Iridium Linux is
one host for it on the Innioasis Y2. The two projects are separate: Iridium
can carry vPod as its hardware-specific media engine, and vPod can run on its
own as an Alpine package, a Y2Reborn / Y2Linux application, a macOS or Windows
app, or an Android or iOS app.

The shared machine is always `firmware/runner` (`s5l8702.c`, `machine.c`,
`cpu.c`, `interp.c`, `jit.c`, `frameout.c` and the device models). A host adds
only four things: process lifecycle, a display, input, and optional hardware
capabilities such as FM radio or a physical click wheel. A host never forks the
device model or replaces the guest firmware's UI with its own.

## Target branches

| Branch | Target | Owns |
| --- | --- | --- |
| `main` | Public integration | Merged target work. Published with `tools/push-public`; do not push `master` directly. |
| `platform/alpine-armv7` | Alpine Linux on armv7 | APKBUILD, musl runner build, launcher and runtime data layout. |
| `platform/y2reborn-sdk` | Y2Reborn / Y2Linux application SDK | Application manifest, lifecycle adapter, display/input bridge, optional Y2 hardware capabilities. |
| `platform/iridium-y2` | Iridium Linux on Innioasis Y2 | Hardware host integration: physical wheel, audio, power, FM radio bridge, Iridium services. |
| `y1` | Innioasis Y1 | Existing target branch owned by its port author; never rewrite it. |
| `platform/macos` | macOS | Native AppKit iPod Classic host and host-build portability. |
| `platform/ios` | iOS | Native app host, touch and wheel gestures, lifecycle. |
| `platform/android` | Android (armv7 through modern arm64) | Full-screen gesture host, hardware keys, back action. |
| `platform/linux` | Generic Linux desktop | Desktop host and packaging outside Iridium. |
| `platform/windows` | Windows | Native desktop host. |

Each target branch merges back to `main` after it passes the parity checklist
below. A fix in shared code is merged once and reaches all branches; a target
branch keeps only its own host and packaging files.

## How vPod and Iridium differ

- **vPod alone** owns the emulated iPod Classic machine, the guest firmware
  loader, the frame stream, input key bytes, and the Classic UI shown on screen.
- **Iridium Linux** is a host target. It supplies the display panel, physical
  click wheel, audio route, power and charging state, storage, USB role, and FM
  radio hardware on the Y2. Those become capabilities of the vPod host adapter.
- **Y2Reborn / Y2Linux application** is another host target. It supplies the
  same adapter roles through the app SDK whenever the SDK exposes them, and
  marks the rest absent.
- **Alpine armv7 package** is a standalone host and data layout. It does not
  require Iridium.

## Host contract

### Shared machine and frame stream

The runner boots the production Classic machine and writes each present to
`FRAMES_FIFO` (default `$RUNNER_TMP/frames.fifo`):

- Frame message: 16-byte header, magic `IPF1`, 16-bit width and height,
  32-bit sequence, 4 reserved bytes; then 320x240 RGB565 little-endian pixels.
- Event message: 16-byte header, magic `IPE1`, 16-bit kind and 32-bit value.
- Events and states: click, volume, backlight, radio page, audio rate, game.

Every host consumes this same stream. A host may scale or letterbox the
320x240 panel, but it must not redraw the guest UI or invent frames.

### Input bytes

A host talks to the runner through the same key bytes as the player:

| Action | Bytes |
| --- | --- |
| Wheel down / clockwise | `e` |
| Wheel up / counter-clockwise | `q` |
| Select | `\n` then `0` (release) |
| Menu / Back | `M` press, `m` release |
| Previous / Left | `B` press, `b` release |
| Next / Right | `F` press, `f` release |
| Play / Pause | `P` press, `p` release |
| Touch surface down / up | `T` / `&` |
| Volume up / down | `V`/`v`, `N`/`n` |
| Hold on / off / toggle | `L` / `U` / `H` |

A host maps its own wheel, touch, remote, mouse, or keyboard events onto these
bytes. Keyboard navigation on every desktop and phone with a keyboard must
support **W/A/S/D, the four arrow keys, Enter, and Backspace**. Backspace,
Escape, and the platform back gesture or back button mean Menu/Back.

### Screen-only gesture hosts (Android, iOS)

On a square-ish or full-screen phone, the host does not need to draw a complete
iPod body. It shows the 320x240 guest panel in the available screen area and
lets the user turn the wheel by circling a finger anywhere on the screen.
A tap confirms (Select). The Android back swipe or back button acts as
Back (Menu). The same gesture layer must work on every Android screen shape;
the full iPod shell is an optional skin, not a different app.

### Capabilities and absent hardware

Every host publishes a capability set: display, touch/wheel, keyboard, audio
out, microphone, storage, USB host/device role, charging state, FM radio, and
physical buttons. Shared features ask the capability set instead of testing the
platform name.

- If FM radio hardware is absent, FM features are inactive on that host: no
  Radio menu entry is injected, no frequency scan runs, and no radio socket is
  opened. Nothing pretends the hardware exists.
- The same rule applies to physical volume keys, hold switch, microphone, and
  USB role. The feature code stays shared; the capability switch disables it.
- A feature that works on one target must work on all targets where its
  hardware exists. A patch that adds or changes a feature must update the
  parity matrix for every target before it merges.

### CPU execution and JIT

Guest ARM instructions must use JIT translation where the host can execute
translated code. The existing runner has an ARM32 template JIT (`jit.c`) and a
portable interpreter (`interp.c`).

- On ARM hosts where guest code can be mapped or executed, prefer the JIT path.
  Keep JIT validation, block invalidation, and direct guest-memory paths intact.
- On hosts where W^X rules block executable guest memory (untrusted Android app
  sandboxes, iOS), use the interpreter unless a JIT with a writable-then-
  executable or dual-mapped code cache is implemented and permitted.
- An interpreter fallback is a temporary engine choice, not permission to drop
  a feature or to diverge from another target's behavior.
- Every target README records the engine it currently uses and the measured
  boot/frame result.

## Packaging contracts

### Alpine Linux armv7 APK

- Package name: `vpod` (or `vpod-classic`), architecture `armv7`.
- Install the runner and host as `/usr/bin/vpod-classic`, resources under
  `/usr/share/vpod/`, launcher entries under `/usr/share/applications/`, and
  user state under `$XDG_DATA_HOME/vpod` / `$XDG_CONFIG_HOME/vpod`.
- The host takes the firmware body and disk image as data inputs. Never write
  user data or firmware into `/usr`.
- `platform/alpine-armv7/APKBUILD` is the build template; run
  `abuild checksum` after cutting a source tarball.

### Y2Reborn / Y2Linux application SDK

- The app manifest is an application, not a system service: stable id
  `org.vpod.classic`, display name `vPod`, one main window, and declared input
  and hardware capabilities.
- The SDK bridge supplies display, input, lifecycle, audio, storage, and optional
  Y2 hardware. vPod degrades to full-screen gesture plus keyboard input when
  the SDK has no physical wheel.
- `platform/y2reborn-sdk/vpod.application.json` is the draft manifest. Align
  its field names with the upstream SDK schema when that schema is published,
  without changing the capability list.

### Iridium Linux Y2 hardware target

- Iridium carries vPod as an installed engine plus a host adapter. The adapter
  binds the physical click wheel, panel, audio route, power, USB and FM radio.
- FM radio is an optional capability owned by the adapter; its presence is
  detected from the hardware, never assumed from the OS name.

## Merge checklist (target branch to `main`)

1. The shared `firmware/runner` machine still boots the Classic body to a
   non-blank 320x240 frame on the host where that is possible.
2. The host consumes `IPF1`/`IPE1` without editing guest pixels.
3. Input covers wheel, Select, Menu/Back, Left, Right, Play/Pause, and keyboard
   W/A/S/D, arrows, Enter, Backspace where a keyboard exists.
4. Absent hardware capabilities stay inactive and visible only as capability
   state.
5. The target README names the CPU engine (JIT or interpreter), how to build,
   how to run, and what was verified versus not verified.
6. No target-only fix lives in a shared file without a comment explaining the
   capability boundary.
