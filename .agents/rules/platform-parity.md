# Platform parity and JIT (every prompt, every target)

vPod is one emulator on many targets, not one fork per device.

- **Same features everywhere.** Every feature that works on one target must
  work on every other target where its hardware exists. A target may differ only
  where the hardware is absent: no FM radio hardware means FM features are
  inactive in every way; no physical wheel means the touch/keyboard wheel input;
  no USB role means USB controls are inactive. Shared feature code stays
  shared; capability checks disable absent hardware instead of platform-name
  branches.
- **UI and input contract.** Every host shows the guest's own 320x240 frames
  from `frameout` (`IPF1` RGB565, `IPE1` events). Keyboard navigation supports
  W/A/S/D, arrow keys, Enter, and Backspace; Backspace, Escape and platform back
  mean Menu/Back. Android and iOS touch hosts support circular wheel gestures
  anywhere on the screen, tap to confirm, and Android back swipe/button as Back.
- **JIT where possible.** Translate guest instructions with JIT wherever the
  host permits executable translated code and has a JIT engine. The interpreter
  is a fallback for hosts where W^X or missing engine support blocks JIT, and it
  must keep the same behavior. Record the active engine in the target README and
  evidence note.
- **Branches.** Work for one target goes on its `platform/<target>` branch
  (`platform/macos`, `platform/ios`, `platform/android`, `platform/linux`,
  `platform/windows`, `platform/alpine-armv7`, `platform/y2reborn-sdk`,
  `platform/iridium-y2`; the existing `y1` branch belongs to the Innioasis Y1
  port author and is never rewritten). Target branches merge back to `main`
  through a pull request after the checklist in `docs/PLATFORMS.md` passes.
- **Do not fork the machine.** Hosts add lifecycle, display, input and
  capability adapters only. `firmware/runner` remains the single Classic
  machine, and `docs/PLATFORMS.md` is the contract.
- **Commit and push every target (hard rule).** Any shared runner, firmware,
  extension, test or release change must reach every active `platform/*`
  branch in the same work session. Merge the same change into each branch,
  keep target-only host files separate, run that target's available checks,
  commit on that branch and push it to `origin`. Never leave a shared fix only
  on `master`, `main` or one host branch. If a target cannot be built or tested
  on this computer, still sync and commit the shared code, record what was not
  verified in the target README or release notes, and do not call parity
  verified. A Y2-only host adapter change is exempt only when it touches no
  shared file. Every release must publish matching Android and desktop builds
  where they can be built, and state honestly which targets were not tested.
- **Cohesive release parity (hard rule).** Every vPod / Iridium release must
  be accompanied by matching vPod smartphone (Android APK) and computer
  (macOS / Windows / Linux) builds/releases so every platform progresses
  together from one unified base.
- **Emulation modes.** The unified runner offers **Performance / Augmented**
  mode (default: HLE/paravirtualized fast paths for high frame rates and low
  power) and **Accurate** mode (toggleable for strict hardware fidelity).
- **Store vs sideload flavours (`VPOD_STORE_BUILD`).** One unified codebase
  builds **sideload/direct** (`VPOD_STORE_BUILD=0`, default: bundles RepriseOS
  + Rockbox + usual assets) and **App Store / Play Store** (`VPOD_STORE_BUILD=1`:
  Rockbox-branded **"Rockbox UI Simulator"** app letting users pick a Rockbox
  build/fork, bundling NO proprietary Apple firmware or games, and includes a
  **Developer Menu** offering *Install Firmware Zip* (detects decrypted OSOS
  2.0.5 firmware zips for manual RepriseOS install, or Rockbox fork zips) and
  *Reprise Games* zip import. macOS and iOS hosts also support local and
  purchased **Apple Music** library import (`iTunesLibrary` / `MediaPlayer`)
  alongside folder-to-iTunesDB sync.
- **Y1/Y2 USB passthrough vs Track Ingestion helper.** Y1 and Y2 targets (both
  Iridium front-end and Y2Linux + Reborn app targets, with Iridium SDK and
  RepriseOS SDK versions) keep USB passthrough / mass storage so hosts treat
  them as an iPod Classic. Desktop, smartphone, and tablet hosts use a **Track
  Ingestion helper** (`podium-library` / `vpod-library-ctl` / SAF) and a
  folder-backed virtual FAT32 (`vdisk`) instead.
- **Adaptive layouts & compact/keyboard Android devices.** Portrait / tall
  phones show the skeumorphic iPod Classic fascia with an on-screen Click Wheel;
  square/compact screens (**Unihertz Titan 2**, **Titan 2 Elite**, **Titan
  Pocket**, **BlackBerry Passport**, **Zinwa Q25**, **Clicks Communicator**,
  **Ikko Mind One**, closed **Galaxy Z Flip 7** / **Moto Razr 60 Ultra**) show
  the full-screen guest display with a subtle AssistiveTouch-like floating
  button/overlay and anywhere-on-screen circular scrollwheel. On **Titan 2 /
  Titan 2 Elite** "Scroll and Click" mode (`Y_screen = Y_touchpad + 360px` on a
  1440-height display), use dynamic small/medium/large circle radii and a
  subtle, low-alpha hairline finger-follow circle cue offset away from the
  fingertip. Unassigned physical keypresses outside W/A/S/D/Enter/Backspace
  act as OK/Select, and Back button / Back swipe map to Menu/Back. iOS accounts
  for iPhone Duo multi-pose layouts. Support legacy rooted Android as far back
  as the toolchain allows (Android 4.2+/2+ where viable).
- **Legacy 240p 1:1 & backlight rules.** Displays with physical min dimension
  `<= 240 px` use 1:1 unscaled mapping, full-screen wheel, no chrome, and no
  nearest-neighbor filtering. On phones, `EVENT_BACKLIGHT` drives real screen
  brightness (plus media volume); non-phone hosts keep simulated backlight at
  100% and show a hint when guest backlight is low (`<= 8/32`).
- **Desktop wheel, Quick Menu, MediaSession, CarPlay/Auto, & Web (WASM).**
  macOS (universal `arm64 + x86_64`, Ventura+) offers **Trackpad Wheel Mode**
  (entire trackpad maps to the circular wheel until `Esc`), places the **Hold**
  switch in the **left toolbar** (pill, high contrast, not on the body), and
  uses **right-click** for the Quick Menu on desktop/non-touch hosts. Both
  Android and MacBook trackpad wheel modes show a subtle translucent virtual
  scrollwheel overlay for ~3 s where the user gestures (re-anchoring on new
  gestures), with real iPod capacitive feel (absolute `@xx` positions, slight
  thumb-wiggle hopping between adjacent rows). On **Y1 and Y2**, **Menu/Back +
  Play/Pause** opens the instant Quick Menu (Y1 has no power button; Y2 also
  supports 0.5 s Power hold). Hosts may also offer an on-screen simulated
  Quick Menu inside the emulated iPod screen. Android maps `MediaSession`
  notification controls to Mikey Remote input; CarPlay and Android Auto use a
  simulated iPod Classic dock head-unit broker contract. Web browser target
  (`platform/web`) uses WebAssembly (Canvas + WebAudio +
  click-wheel/touch/keyboard). Active focus devices: Innioasis Y2, Unihertz
  Titan 2 Elite, M1 MacBook Air Base, and **MSI Claw 8 AI+**. Deferred backlog
  ("not now"): protected Apple Music placeholder tracks and Apple Watch /
  WearOS targets.
- **Evidence is per target.** A build or frame on one target never proves
  another target. State what was run, what was seen, and what was not checked.
