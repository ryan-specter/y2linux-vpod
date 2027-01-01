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
| `main` | Public integration | Merged target work. Shared changes are synced, committed and pushed to every active platform branch (owner rule 2026-12-31); public copies use `tools/push-public`. |
| `platform/alpine-armv7` | Alpine Linux on armv7 | APKBUILD, musl runner build, launcher and runtime data layout. |
| `platform/y2reborn-sdk` | Y2Reborn / Y2Linux application SDK | Application manifest, lifecycle adapter, display/input bridge, optional Y2 hardware capabilities; vPod as a Y2Reborn app and single-firmware RepriseOS/Rockbox apps are a top priority equal to Iridium/Y2. |
| `platform/iridium-y2` | Iridium Linux on Innioasis Y2 | Hardware host integration: physical wheel, audio, power, FM radio bridge, Iridium services. |
| `y1` | Innioasis Y1 | Existing target branch owned by its port author; never rewrite it. |
| `platform/macos` | macOS | Native AppKit iPod Classic host and host-build portability. |
| `platform/ios` | iOS | Native app host, touch and wheel gestures, lifecycle. |
| `platform/visionos` (planned) | visionOS | Spatial vPod you can hold with hand occlusion. |
| `platform/android` | Android (armv7 through modern arm64) | Full-screen gesture host, hardware keys, back action. |
| `platform/linux` | Generic Linux desktop | Desktop host and packaging outside Iridium. |
| `platform/windows` | Windows | Native desktop host. |

Each target branch merges back to `main` after it passes the parity checklist
below. A fix in shared code is merged once and reaches all branches; a target
branch keeps only its own host and packaging files.

**Standing parity rule (owner, 2026-12-31 21:14Z):** every non-platform-specific
feature must reach all platform targets where it fits — iOS and Android parity
always included. Skip only where it makes no sense (for example, no mouse
functionality on the scroll-wheel Y1/Y2 targets). Only Y1/Y2 get flashable
firmware-specific Iridium builds and single-firmware packaged Reborn apps.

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

### Battery and charging passthrough

Every host reports its battery through `PODIUM_POWER_JSON`: `percent`,
`external_power`, `charging` and `has_battery` in the `"battery"` object. A host
with no battery writes `{"battery":{"has_battery":false}}` and the guest shows
100 % on battery with no bolt or Charged mark; toggling passthrough off writes
`{"battery":{"enabled":false}}` and shows the same fixed 100 %. The setting
defaults on (opt-out) on general-purpose hosts; Innioasis Y1 and Y2 hardware
targets stay always on with no toggle. External power drives the charger path
only, never a USB data session. Full contract, state table and examples:
`docs/BATTERY-PASSTHROUGH.md`.

### Adaptive layouts, gesture hosts, and compact/keyboard phones

- **Portrait / tall phones:** show the skeumorphic iPod Classic body/fascia
  with an on-screen Click Wheel.
- **Square / compact screens** (**Unihertz Titan 2**, **Titan 2 Elite**,
  **Titan Pocket**, **BlackBerry Passport**, **Zinwa Q25**, **Clicks
  Communicator**, **Ikko Mind One**, closed **Galaxy Z Flip 7** / **Moto Razr
  60 Ultra**): show the full-screen 320x240 guest display with a subtle
  AssistiveTouch-like floating button/overlay and anywhere-on-screen circular
  scrollwheel.
- **Unihertz Titan 2 / Titan 2 Elite "Scroll and Click" mode:** the stock
  Scroll Assistant projects capacitive QWERTY keyboard drags onto the
  lower-middle screen (`Y_screen = Y_touchpad + 360px` on a 1440-height
  display). Circular touch-wheel detection works anywhere on screen with
  dynamic center and small/medium/large circle radii so small thumb circles
  scroll cleanly without phantom taps, paired with a subtle low-alpha hairline
  finger-follow circle cue offset away from the fingertip.
- **Physical keyboard & Back mappings:** unassigned physical keypresses outside
  W/A/S/D/Enter/Backspace map to OK/Select; a single tap maps to center Select;
  Back button and Back swipe map to Menu/Back.
- **iPhone Duo multi-pose:** iOS layout adapts across folded/unfolded poses.
  It reads the hinge from UIKit's reserved regions (iOS 27.1+), keeps the
  hinge clear, and puts the screen on one half and the wheel on the other.
- **iPhone touch wheel (owner, 2026-12-30):** the iOS app offers the features
  of macOS Trackpad Wheel Mode on the touch screen: absolute capacitive touch,
  stepped and relative scrolling, holds, multi-finger button combos, and
  Taptic Engine feedback for each step and click. It must feel good on every
  iPhone size and in every iPhone Duo pose. See `platform/ios/README.md` on
  `platform/ios`.
- **Legacy Android:** support rooted Android as far back as the toolchain
  allows (Android 4.2+/2+ where viable alongside armv7 and arm64; NDK r26 floor
  is API 21, while API 14-19 and 2.x require legacy NDKs).

### Legacy 240p display and backlight rules

On a phone whose screen is 240p (HTC Chacha, Samsung keyboard Android phones),
the vPod display maps one to one to the iPod's display with no scaling. The
phone's keyboard controls the emulator. Touch maps to scrollwheel interaction
from any spot: up/down joystick-style swipes send continuous clockwise and
counter-clockwise scrollwheel movement, circular movements map to the
scrollwheel, taps select, holds are button holds. Swipe from the edge of the
screen and the Android back button act as back. Button and hardware navigation
buttons are supported; gesture controls on newer Android. Keep the emulator
near-native on 32-bit Android. If 32-bit code runs on a 64-bit platform without
translation, take the path of least resistance.

On laptops and tablets (non-phone, non-DAP hosts), the simulated backlight
stays at 100 percent until the user changes it in the guest. When the guest
backlight is low (`<= 8/32`), show a hint on screen unless the host controls
real backlight brightness. Where possible (rooted or not), vPod controls host
Bluetooth, Wi-Fi, audio output and volume. On phones, vPod controls the
phone's actual media volume and brightness (`EVENT_BACKLIGHT` ->
`screenBrightness`).

### Desktop wheel, Quick Menu, MediaSession, CarPlay/Auto, and Web (WASM)

- **Active focus devices:** Innioasis Y2, Android **Unihertz Titan 2 Elite**,
  Mac (**M1 MacBook Air Base**, universal `arm64 + x86_64`, Ventura+), and
  Windows PC (**MSI Claw 8 AI+**).
- **Real iPod capacitive scrollwheel feel:** non-Y1/Y2 hosts preserve absolute
  `@xx` capacitive positions (slight thumb wiggle hops between two adjacent
  menu items; one key = one step).
- **Floating virtual scrollwheel overlay (~3 s):** on Android and in macOS
  entire-trackpad wheel mode, show a subtle translucent virtual scrollwheel
  overlay for ~3 s where the user gestures, re-anchoring if they gesture
  elsewhere (helps click-wheel games such as Bejeweled and Spore Origins).
- **macOS Trackpad Wheel Mode & Hold switch:** optional toolbar/menu toggle
  capturing the entire trackpad as the circular scroll wheel until `Esc`
  releases capture. The **Hold** switch sits in the **left toolbar** (pill
  look, high-contrast font, not on the iPod body).
- **Quick Menu triggers:** **right-click** opens the Quick Menu on desktop and
  non-touch hosts; **Menu/Back + Play/Pause** opens the instant Quick Menu on
  both **Y1** (no power button) and **Y2** (alongside Y2's 0.5 s Power hold).
  Hosts without the Y2 physical overlay may also expose a simulated Quick Menu
  drawn inside the emulated iPod screen.
- **Android MediaSession:** notification/lock-screen transport controls map to
  emulated Mikey Remote input.
- **CarPlay / Android Auto:** automotive playback uses a simulated iPod Classic
  dock head-unit broker contract (metadata, transport, artwork) over the host
  media APIs.
- **Web browser (`platform/web`):** WebAssembly target using Canvas, WebAudio,
  and click-wheel / touch / keyboard input from the same shared machine.
- **Deferred backlog ("not now"):** protected Apple Music tracks via
  placeholder files triggering Apple Music APIs (ripped and purchased tracks
  live directly on vPod), plus **Apple Watch** and **WearOS** targets.

### Storage: Y1/Y2 USB passthrough vs Track Ingestion helper

- **Y1 and Y2** (both **Iridium** front-end and **Y2Linux + Reborn** app
  targets, with Iridium SDK and RepriseOS SDK versions) support USB
  passthrough / mass storage so computers see a native iPod Classic, using the
  raw USB gadget over regular Y2Linux/Y2Reborn alongside MTP where possible.
  Iridium's front end keeps the real vPod drive; the writable card folder
  drive is opt-in (`PODIUM_FOLDER_DRIVE=1`, `docs/STORAGE.md`).
- **Desktop, smartphone, and tablet hosts** use a **Track Ingestion helper**
  (`podium-library` / `vpod-library-ctl` / Android SAF / Apple Music
  `iTunesLibrary` on macOS and `MediaPlayer` on iOS) feeding a folder-backed
  virtual FAT32 (`vdisk`) drive.
- **One drive model everywhere:** the folder/card the user picks is the vPod
  drive, with vPod's marker and manifest in `<location>/.vpod-store` inside it;
  older `<location>/.vpod-store/drive` stores stay supported. Pick a dedicated
  folder or card, **not a Music library folder**; additions use Imports or
  Wi-Fi sync (the iTunes Wi-Fi sync broker is still a plan,
  `docs/plan/22-itunes-wifi-sync.md`). A drive already synced by iTunes, Finder,
  Apple Devices or libgpod keeps its own `iTunesDB`, `ArtworkDB` and `SysInfo`;
  later imports merge into the native database and artwork works on every
  ingest path. A real iPod Classic in disk mode chosen as the drive receives
  vPod changes directly on its disk; tests never write to a real iPod. Details:
  `docs/STORAGE-UNIFIED.md`.

### Emulation modes and cohesive release parity

- **Performance / Augmented mode (default):** uses HLE and paravirtualized fast
  paths for high frame rates, low latency, and lower power draw.
- **Accurate mode (toggleable):** switches to stricter hardware fidelity for
  debugging, verification, and compatibility checks.
- **Cohesive release parity:** every vPod / Iridium release must be accompanied
  by matching vPod smartphone (Android APK) and computer (macOS / Windows /
  Linux) builds/releases from the same unified base.

### Store vs sideload flavours (`VPOD_STORE_BUILD`)

The unified codebase produces two flavours while keeping Y2 Iridium Linux and
Y1 disk/USB passthrough specifics untouched:

- **Sideload / Direct (`VPOD_STORE_BUILD=0`, default):** bundles RepriseOS,
  Rockbox, and the usual assets.
- **App Store / Play Store (`VPOD_STORE_BUILD=1`):** **"Rockbox UI Simulator"**
  app (lets users choose which Rockbox build or fork to run; bundles no
  proprietary Apple firmware or games) with a **Developer Menu** containing:
  1. **Install Firmware Zip:** detects a zip with decrypted OSOS 2.0.5
     firmware files (for manual RepriseOS install) or a Rockbox fork zip.
  2. **Reprise Games:** installs game zips separately into the virtual drive.
- **Apple Music import (macOS / iOS):** local and purchased library import via
  `iTunesLibrary` on macOS and `MediaPlayer` on iOS, alongside
  folder-to-iTunesDB sync.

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

- The app manifest is an application, not a system service: align it to upstream
  schema 1 (`id: vpod`, folder `Apps/vpod/`, `api: 2`, optional `buttons:
  game`; vPod Play uses `id: vpod-play`), display name `vPod`, one main window,
  and declared input and hardware capabilities. The draft file is
  `platform/y2reborn-sdk/vpod.application.json`.
- vPod as a Y2Reborn/Y2Linux app is a top priority equal to the flagship
  Iridium/Y2 experience; single-firmware RepriseOS and Rockbox packaged apps
  are first-class too, and only Y1/Y2 get those flashable/packaged builds.
- The SDK bridge supplies display, input, lifecycle, audio, storage, and optional
  Y2 hardware. vPod degrades to full-screen gesture plus keyboard input when
  the SDK has no physical wheel.
- The chosen microSD/folder is the shared drive (metadata in
  `<location>/.vpod-store`, legacy `.vpod-store/drive` supported), and drive
  setup is part of onboarding. `docs/plan/24-y2reborn-vpod-integration.md`
  records the permission model and phases.

### Iridium Linux Y2 hardware target

- Iridium carries vPod as an installed engine plus a host adapter. The adapter
  binds the physical click wheel, panel, audio route, power, USB and FM radio.
- FM radio is an optional capability owned by the adapter; its presence is
  detected from the hardware, never assumed from the OS name.

## Firmware staging (all host apps)

Every vPod host app (Android APK, macOS `.app`, iOS, tvOS, iPadOS, visionOS,
Alpine APK, Y2Reborn app) must ship with the firmware files its system
selector can boot, so a fresh install runs offline without "Missing Classic
data" or missing-font failures. The canonical list and sources are in
`firmware/stage-manifest.json`.

Required (every sideload/direct build):
- `reprise.bin` (RepriseOS)
- `osos.bin` (iPod Classic OS 2.0.5)
- `extensions/` (RepriseOS RVX extensions, including `folder-sync.rvx` as a
  default extension in every guest)

Optional (when the build includes them):
- `rockbox.bin` (Rockbox)
- `rockpod.bin` (RockPod fork)
- `podbox.bin` (PodBox, from its own build)

Rules:
- Only Y1/Y2 packages ship flashable firmware-specific Iridium builds and
  single-firmware packaged Reborn apps; other targets ship multi-firmware
  emulator builds.
- A host extracts bundled firmware into its writable data dir at first run and
  never overwrites a non-empty existing file.
- A missing required file is surfaced to the user with the expected path.
- App Store / Play Store builds (`VPOD_STORE_BUILD=1`) bundle no proprietary
  firmware and instead expose **Install Firmware Zip** / **Reprise Games**.
- visionOS adds a spatial vPod you can hold with hand occlusion (roadmap).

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
