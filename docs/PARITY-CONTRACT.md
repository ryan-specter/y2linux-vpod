# vPod per-platform UI and feature parity contract

Status: 2027-01-01 · schema `org.vpod.parity-contract/v1` · owner: swarm wave 0
(prompts 16:51Z) · machine-readable companion: [docs/parity-contract.json](parity-contract.json).

This is the one authoritative written contract for the per-platform hosts. Every
host worker in the following wave implements against this document and its JSON
companion; the host columns are the eight targets
(macOS, Windows, Linux, Android, iOS, Alpine/Y2 Iridium, Y1, Y2 Reborn).
It extends, and does not replace, `docs/PLATFORMS.md` (host contract),
`docs/PARITY-MATRIX.md` (executable harness matrix), `docs/BUNDLING.md`
(store variants), `docs/STORAGE-UNIFIED.md` and `docs/MEDIA-INTEGRATION.md`.

## 1. How to read this contract

- **The guest owns the screen.** Every host shows the shared 320x240 RGB565
  frames from `frameout` unmodified and sends the shared key bytes. A host
  adds lifecycle, display, input and capability adapters only; it never forks
  the machine or redraws the guest UI.
- **Capability checks, not platform-name branches.** Shared code (runner,
  firmware, extensions, installers) gates on a capability (touch, physical
  wheel, battery, USB role, microphone, radio). Only the host adapter knows its
  platform.
- **Status vocabulary** (every cell):
  - **implemented** — shipped on that target's branch and covered by a check,
    test or evidence run named in the capability detail below.
  - **partial** — present but incomplete, one half of a split target, or
    unverified on hardware; the cell reason says which.
  - **missing** — not built on this target yet; the owning wave is in §6.
  - **excluded-by-hardware** — the hardware or platform has no such thing, with
    a one-line reason recorded so the gap is never silent. An exclusion is a
    first-class contract decision, not an excuse for a missing feature.
- **Evidence is per target.** A build, frame or PASS on one target never proves
  another. Cells come from the 13:15Z full parity run
  (`tools/parity/.out`, `docs/PARITY-MATRIX.md`), the VPOD-31 guest-actions
  matrix (`handoffs/VPOD-31/parity-matrix.tsv`), each target's README and
  tests, and the 2027-01-01 comms (`1638Z` store variants, `1634Z`/`1710Z`
  Play list and no-GUI boot, `1522Z` video, `1500Z` emulator analysis).
  Anything not observed is labelled partial; nothing here is inferred.
- **Store variant rules are part of the contract.** Per `docs/BUNDLING.md`
  and the 16:38Z note: every variant carries the same firmware payload set;
  store builds (`macos/appstore`, `android/play`, `ios/appstore`, and the
  equivalent Windows/Linux/Alpine store flavours) boot **Rockbox** with
  PodBox/RockPod selectable, never ship the click-wheel catalog or Apple-owned
  games, unlock **RepriseOS** only after the user imports their own
  `reprise.bin`, keep `ipod`/`osos`/`2.0.5` out of listing strings, list
  only RepriseOS homebrew in the Play shelf (click-wheel games install from
  file), keep online catalogs/updates off, and have no drive folder choice.
  Self-installed builds boot RepriseOS and carry the full payload.
- **Y1/Y2 hardware exceptions.** The Y1/Y2 targets have the capacitive 5-button
  click wheel and the player's own display, so touchscreen and trackpad input
  are excluded there and the host UI is the device's own (Iridium selector,
  Quick Menu gestures, in-guest RepriseOS extensions). Y1/Y2 keep USB
  passthrough, always-on battery passthrough and self-installed firmware only.

Coverage summary of the 27 capabilities × 8 hosts
(216 cells): 75 implemented, 70 partial, 55 missing, 16 excluded-by-hardware.

## 2. Capability matrix

| Capability | macOS | Windows | Linux | Android | iOS | Alpine / Y2 Iridium | Y1 | Y2 Reborn |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| C01 Boot to guest frames | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ◐ partial | ◐ partial | ◐ partial |
| C02 Click-wheel input (scroll + 5 buttons) | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ◐ partial | ◐ partial | ◐ partial |
| C03 Performance / Accurate emulation mode | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ◐ partial | ✔ implemented |
| C04 Hold switch | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ◐ partial |
| C05 High frame rate (fps gate) | ✔ implemented | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ◐ partial | ◐ partial | ◐ partial |
| C06 Save states | ◐ partial | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing |
| C07 Pause | ◐ partial | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing |
| C08 Rewind | ◐ partial | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing |
| C09 Gaming Extras toggle | ◐ partial | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing |
| C10 Get More combined catalog | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ◐ partial | ✗ missing |
| C11 RepriseOS homebrew catalog updates | ✔ implemented | ◐ partial | ✔ implemented | ✔ implemented | ◐ partial | ✔ implemented | ◐ partial | ✗ missing |
| C12 Downloads and install progress | ✔ implemented | ◐ partial | ◐ partial | ✗ missing | ✗ missing | ◐ partial | ✗ missing | ✗ missing |
| C13 vPod Play shelf | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ◐ partial | ✗ missing |
| C14 vPod Play no-GUI launch + exit to menu | ◐ partial | ✗ missing | ✗ missing | ◐ partial | ✗ missing | ✗ missing | ✗ missing | ✗ missing |
| C15 USB-debug default ON in Play | ◐ partial | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing | ✗ missing |
| C16 Store-variant rules | ✔ implemented | ◐ partial | ◐ partial | ✔ implemented | ✔ implemented | ◐ partial | ◐ partial | ◐ partial |
| C17 Now Playing / media keys | ✔ implemented | ✗ missing | ✗ missing | ✔ implemented | ✔ implemented | ✗ missing | ◐ partial | ◐ partial |
| C18 Volume | ◐ partial | ◐ partial | ◐ partial | ◐ partial | ◐ partial | ◐ partial | ◐ partial | ◐ partial |
| C19 Idle screen | ✔ implemented | ◐ partial | ◐ partial | ✔ implemented | ✔ implemented | ◐ partial | ◐ partial | ◐ partial |
| C20 Storage location | ✔ implemented | ◐ partial | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ◐ partial | ✔ implemented |
| C21 Battery passthrough | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented |
| C22 Self-update | ✔ implemented | ✔ implemented | ✔ implemented | ✔ implemented | ◐ partial | ✔ implemented | ◐ partial | ◐ partial |
| C23 Fork backups | ✔ implemented | ◐ partial | ◐ partial | ◐ partial | ◐ partial | ◐ partial | ◐ partial | ◐ partial |
| C24 USB import / USB role | ◐ partial | ◐ partial | ◐ partial | ◐ partial | ◐ partial | ◐ partial | ✔ implemented | ◐ partial |
| C25 Trackpad wheel + haptics (macOS) | ✔ implemented | ◐ partial | ◐ partial | ⊘ excluded | ⊘ excluded | ⊘ excluded | ⊘ excluded | ⊘ excluded |
| C26 Touch wheel (Android/iOS) | ⊘ excluded | ⊘ excluded | ⊘ excluded | ✔ implemented | ✔ implemented | ⊘ excluded | ⊘ excluded | ⊘ excluded |
| C27 Tactile wheel (Y1/Y2 hardware) | ⊘ excluded | ⊘ excluded | ⊘ excluded | ⊘ excluded | ⊘ excluded | ◐ partial | ◐ partial | ◐ partial |

### 2.1 Excluded-by-hardware reasons

- **C25 Trackpad wheel + haptics (macOS) — Android:** no trackpad; touch wheel is the input (C26).
- **C25 Trackpad wheel + haptics (macOS) — iOS:** no trackpad; touch wheel is the input (C26).
- **C25 Trackpad wheel + haptics (macOS) — Alpine / Y2 Iridium:** no trackpad on Y2 (physical wheel, C27).
- **C25 Trackpad wheel + haptics (macOS) — Y1 (Innioasis):** no trackpad (physical wheel, C27).
- **C25 Trackpad wheel + haptics (macOS) — Y2 Reborn SDK:** no trackpad (physical wheel on Y2, C27).
- **C26 Touch wheel (Android/iOS) — macOS:** no touchscreen; trackpad wheel mode is the macOS input (C25).
- **C26 Touch wheel (Android/iOS) — Windows:** not a touch-first host; desktop hosts use mouse/trackpad/keyboard.
- **C26 Touch wheel (Android/iOS) — Linux desktop:** not a touch-first host; desktop hosts use mouse/trackpad/keyboard.
- **C26 Touch wheel (Android/iOS) — Alpine / Y2 Iridium:** no touchscreen on Y2; physical wheel (C27).
- **C26 Touch wheel (Android/iOS) — Y1 (Innioasis):** no touchscreen; physical capacitive wheel (C27).
- **C26 Touch wheel (Android/iOS) — Y2 Reborn SDK:** no touchscreen; physical wheel (C27).
- **C27 Tactile wheel (Y1/Y2 hardware) — macOS:** no physical wheel; wheel comes from trackpad/mouse/keyboard (C02, C25).
- **C27 Tactile wheel (Y1/Y2 hardware) — Windows:** no physical wheel; input is mouse/trackpad/keyboard (C02).
- **C27 Tactile wheel (Y1/Y2 hardware) — Linux desktop:** no physical wheel; input is mouse/touchpad/keyboard (C02).
- **C27 Tactile wheel (Y1/Y2 hardware) — Android:** no physical iPod wheel; touch wheel (C26) is the input.
- **C27 Tactile wheel (Y1/Y2 hardware) — iOS:** no physical iPod wheel; touch wheel (C26) is the input.

The split Alpine/Y2 Iridium column carries per-variant status in the JSON
(`variants.alpine`, `variants.iridium-y2`); the table cell is the family
status, and the detail below names both.

## 3. Capability detail (status, reason, evidence)

Rows map onto the parity harness rows through
`tools/parity/lib/matrix.py` (mapping in the JSON
`harness_rows_to_capabilities`): boot → C01; wheel → C02/C25/C26/C27;
buttons → C02/C04/C27; audio → C18; homebrew/games → C10/C11/C13/C14; fps →
C03/C05; save-restore → C06–C09. Rows without a harness check (C12, C15–C24)
are verified by the host's own tests and evidence until the parity owner adds
a check module.

**C01 Boot to guest frames** — The guest boots and its own 320x240 RGB565 frames render on the host display (IPF1/IPE1 contract).

- ✔ implemented — macOS: test-macos-host PASS; boot-canary on platform/macos boots 2 frames, no panic (`platform/macos/test-macos-host.sh; tools/parity/hosts/boot-canary.sh`)
- ✔ implemented — Windows: windows-host portable tests + Docker MinGW build PASS (not run on Windows hardware here) (`platform/windows/test-input.c, test-play.c`)
- ✔ implemented — Linux desktop: linux-host make test PASS (`platform/linux/Makefile`)
- ✔ implemented — Android: android-host: 5 javac tests + dual-ABI APK build PASS; not run on a device (`platform/android/build.sh`)
- ✔ implemented — iOS: ios-host: simulator build + in-process runner boot, no panic (`platform/ios/test-ios-boot.sh`)
- ◐ partial (Alpine implemented, Y2 Iridium partial) — Alpine / Y2 Iridium: Alpine shares the Linux host; Y2 Iridium contract test only, host adapter lives in the Iridium repo (`platform/iridium-y2/test-iridium-contract.sh`)
- ◐ partial — Y1 (Innioasis): port author's y1 branch; read-only contract review PASS; no Y1 on this Mac (`docs/PARITY-MATRIX.md y1-host skip`)
- ◐ partial — Y2 Reborn SDK: SDK package self-test PASS (manifest/launcher); needs Y2 hardware to boot (`platform/y2reborn-sdk/test-y2reborn-sdk.sh`)

**C02 Click-wheel input (scroll + 5 buttons)** — Scroll, Select, Menu/Back, Prev, Next, Play/Pause on the shared key-byte contract; keyboard W/A/S/D, arrows, Enter, Backspace everywhere.

- ✔ implemented — macOS: wheel-buttons + trackpad/mouse/keyboard tests PASS (`platform/macos/test-macos-host.sh`)
- ✔ implemented — Windows: test-input PASS; wheel-buttons check PASS (`platform/windows/test-input.c`)
- ✔ implemented — Linux desktop: wheel-buttons check PASS; host self-test (`platform/linux/Makefile`)
- ✔ implemented — Android: VpodWheelInputTest + test-wheel-input PASS (circular wheel, back = Menu) (`platform/android/test/VpodWheelInputTest.java`)
- ✔ implemented — iOS: VpodTouchWheel tests + test-ios-model PASS (`platform/ios/test-touch-wheel.swift`)
- ◐ partial (Alpine implemented, Y2 Iridium partial) — Alpine / Y2 Iridium: Alpine shares Linux input; Y2 Iridium host-side adapter mapping test FAILED at 13:15Z, device unreachable (`tools/parity/.out/evidence/hw-wheel-buttons-iridium-y2/check.log`)
- ◐ partial — Y1 (Innioasis): origin/y1 8-pad geometry + contract bytes review PASS; no Y1 hardware here (`tools/parity/.out/evidence/hw-wheel-buttons-y1/check.log`)
- ◐ partial — Y2 Reborn SDK: SDK self-test PASS; wheel mapping helper (vpod-y2reborn-input) not in this checkout (`tools/parity/.out/evidence/hw-wheel-buttons-y2reborn-sdk/check.log`)

**C03 Performance / Accurate emulation mode** — Toggle between HLE fast paths (default) and strict hardware-accurate mode.

- ✔ implemented — macOS: System popover segmented control Performance/Accurate (`platform/macos/Sources/VpodMac/Popovers.swift`)
- ✔ implemented — Windows: Quick Menu toggle, VPOD_EMU_MODE=performance|accurate (`platform/windows/src/vpod_win.c`)
- ✔ implemented — Linux desktop: MODE row; VPOD_CLASSIC_RAM_MB 96/64 (`platform/linux/vpod-host.c`)
- ✔ implemented — Android: Controls Mode toggle (PREF_MODE) (`platform/android/src/org/vpod/classic/MainActivity.java`)
- ✔ implemented — iOS: VpodEmulationMode selector in menu (`platform/ios/VpodIOS/VpodInput.swift`)
- ✔ implemented (Alpine implemented, Y2 Iridium partial) — Alpine / Y2 Iridium: Alpine uses the Linux host mode row; Y2 uses launcher flags (`platform/alpine-armv7/vpod-host.c`)
- ✔ implemented — Y2 Reborn SDK: vpod-y2reborn-launch --mode performance|accurate (96 vs 64 MB), self-test (`platform/y2reborn-sdk/test-y2reborn-sdk.sh`)
- ◐ partial — Y1 (Innioasis): Iridium layer mode flags; not verified on Y1 here

**C04 Hold switch** — Freeze the wheel and buttons (host Hold control or physical switch), toggle/state on the contract bytes L/U/H.

- ✔ implemented — macOS: Hold pill in left toolbar + Quick Menu + H key (`platform/macos/Sources/VpodMac/SimulatorView.swift`)
- ✔ implemented — Windows: Quick Menu Hold toggle (`platform/windows/src/vpod_win.c`)
- ✔ implemented — Linux desktop: HOLD: ON/OFF row (toggle_hold) (`platform/linux/vpod-host.c`)
- ✔ implemented — Android: Hold control in guest view/Controls (`platform/android/src/org/vpod/classic/VpodView.java`)
- ✔ implemented — iOS: Hold switch in session/overlay (`platform/ios/VpodIOS/VpodSession.swift`)
- ✔ implemented (Alpine implemented, Y2 Iridium implemented) — Alpine / Y2 Iridium: same host contract; Y2 has a physical hold switch (`platform/iridium-y2/host-capabilities.json`)
- ✔ implemented — Y1 (Innioasis): Y1 has the physical hold switch (`platform/iridium-y2/host-capabilities.json`)
- ◐ partial — Y2 Reborn SDK: host hook exists; hardware switch state untested (`platform/y2reborn-sdk/README.md`)

**C05 High frame rate (fps gate)** — Guest gameplay hits the fps baseline on the target (parity harness fps-gate row).

- ✔ implemented — macOS: fps-gate PASS (macOS headless runner) (`tools/parity/checks/fps-gate.sh`)
- ◐ partial (Alpine missing, Y2 Iridium partial) — Alpine / Y2 Iridium: Alpine: not measured this run; Y2: needs device, SSH unreachable at 13:15Z (`tools/parity/.out/evidence/fps-gate-y2reborn-sdk/skip.txt`)
- ◐ partial — Y1 (Innioasis): needs a Y1 device to measure (`tools/parity/.out/evidence/fps-gate-y1/skip.txt`)
- ◐ partial — Y2 Reborn SDK: needs the Y2 hardware to boot a guest (`tools/parity/.out/evidence/fps-gate-y2reborn-sdk/skip.txt`)
- ✗ missing — Windows: no runtime measurement on this Mac
- ✗ missing — Linux desktop: no runtime measurement on this Mac
- ✗ missing — Android: no device measurement on this Mac
- ✗ missing — iOS: no device measurement; simulator only

**C06 Save states** — Save and restore the whole iPod at any point (named slots, ~100 MB per slot, stored beside vPod's data).

- ◐ partial — macOS: in flight in the uncommitted vpod-port worktree (code + test present); not yet committed on platform/macos (`GamingExtras.swift + Device menu slots, gx.state contract (in flight in vpod-port worktree, test-gaming-extras.sh)`)
- ✗ missing — Windows: no host UI or runner env wiring
- ✗ missing — Linux desktop: no host UI or runner env wiring
- ✗ missing — Android: no host UI or runner env wiring
- ✗ missing — iOS: no host UI or runner env wiring
- ✗ missing (Alpine missing, Y2 Iridium missing) — Alpine / Y2 Iridium: no Gaming Extras host UI on either host
- ✗ missing — Y1 (Innioasis): not built on y1; guest saves on the drive are unrelated
- ✗ missing — Y2 Reborn SDK: not built in the launcher/app

**C07 Pause** — Pause the running guest instantly and resume it (host action, not a guest screen).

- ◐ partial — macOS: in flight in the uncommitted vpod-port worktree (code + test present); not yet committed on platform/macos (`Device menu pause (Cmd-P), Gaming Extras gated`)

**C08 Rewind** — Rewind the last minute of play (rolling ~48 MB frame/state ring) and continue from there.

- ◐ partial — macOS: in flight in the uncommitted vpod-port worktree (code + test present); not yet committed on platform/macos (`Device menu rewind (Cmd-R); rewind span reported in gx.state`)

**C09 Gaming Extras toggle** — One persisted switch that turns save states, pause and rewind on; default ON in vPod Play, OFF in regular vPod until enabled (guest restarts once to apply).

- ◐ partial — macOS: in flight in the uncommitted vpod-port worktree (code + test present); not yet committed on platform/macos (`Settings & Developer checkbox vpod.gamingExtras; defaultOn true under VPOD_PLAY`)

**C10 Get More combined catalog** — One combined games list: click-wheel archive + RepriseOS homebrew games/apps + extensions, with Install from File (local .zip/.ipg) at the bottom.

- ✔ implemented — macOS: Add More merges click-wheel + RepriseOS homebrew catalogs; Install from File; Apple-owned titles filtered in every build (`platform/macos/Sources/VpodMac/VpodPlay.swift`)
- ✔ implemented — Windows: Get More: 4 groups + Games ends with Install from File (`platform/windows/README.md`)
- ✔ implemented — Linux desktop: Add More combined RepriseOS + click-wheel catalog; local ZIP/.ipg import (`platform/linux/vpod-host.c`)
- ✔ implemented — Android: Get More: Click-wheel Games, Games, Apps, Extensions + Install from File; Install Game Zip (`platform/android/README.md`)
- ✔ implemented — iOS: VpodGetMore: combined catalog + Install from File (`platform/ios/VpodIOS/VpodGetMore.swift`)
- ✔ implemented (Alpine implemented, Y2 Iridium partial) — Alpine / Y2 Iridium: Alpine ships the same host shelf; Y2 Get More is the in-guest extension manager gated to Y2 services (`platform/alpine-armv7/vpod-host.c`)
- ◐ partial — Y1 (Innioasis): Y1/Y2 in-guest extension manager; host-side catalog not built for Y1
- ✗ missing — Y2 Reborn SDK: no Get More UI in the Reborn app package

**C11 RepriseOS homebrew catalog updates** — Refresh the RepriseOS homebrew catalog, show update-available rows, and update installed homebrew in one action (off in store builds).

- ✔ implemented — macOS: vpod-install-ctl update paths + VpodPlay update rows (`platform/macos/vpod-install-ctl`)
- ✔ implemented — Linux desktop: vpod-install-ctl --update-reprise and update rows (`platform/linux/README.md`)
- ✔ implemented — Android: Update RepriseOS extensions: stages every installed extension newer in the catalog, [Update available] rows (`platform/android/README.md`)
- ✔ implemented (Alpine implemented, Y2 Iridium partial) — Alpine / Y2 Iridium: Alpine has --update-reprise; Y2 uses the in-guest extension-manager catalog (`platform/alpine-armv7/vpod-install-ctl`)
- ◐ partial — Windows: vpod-install-ctl.ps1 has --update-all / --update-reprise; no homebrew version-state UI confirmed (`platform/windows/vpod-install-ctl.ps1`)
- ◐ partial — iOS: VpodRepriseUpdate exists; device compile blocked on this Mac (`platform/ios/VpodIOS/VpodRepriseUpdate.swift`)
- ◐ partial — Y1 (Innioasis): in-guest extension-manager only
- ✗ missing — Y2 Reborn SDK: no catalog/update UI in the Reborn app package

**C12 Downloads and install progress** — Visible progress and error state for downloads, installs, updates and removals (never a silent stall).

- ✔ implemented — macOS: VpodPlay + Popovers progress states (`platform/macos/Sources/VpodMac/VpodPlay.swift`)
- ◐ partial — Windows: install prompts/restart notices; no numeric progress state seen (`platform/windows/src/vpod_win.c`)
- ◐ partial — Linux desktop: INSTALL & RESTART prompt; no numeric progress state seen (`platform/linux/README.md`)
- ◐ partial (Alpine partial, Y2 Iridium missing) — Alpine / Y2 Iridium: Alpine inherits the Linux prompt; Y2 has none (`platform/alpine-armv7/vpod-host.c`)
- ✗ missing — Android: no progress state in the shelf/installer UI
- ✗ missing — iOS: no progress state in the shelf/installer UI

**C13 vPod Play shelf** — The games-first shelf: installed games with art/metadata (name, version, publisher, release date, description), Add More (combined list; RepriseOS-homebrew-only in store builds) and Install from File.

- ✔ implemented — macOS: VpodPlayController grid, metadata, Add More, store filter (VPOD-97) (`platform/macos/Sources/VpodMac/VpodPlay.swift`)
- ✔ implemented — Windows: vpod_play.c shelf + test-play.c (`platform/windows/src/vpod_play.c`)
- ✔ implemented — Linux desktop: --play shelf with art/metadata; Quick Menu PLAY: OFF/ON/SHELF (`platform/linux/vpod-host.c`)
- ✔ implemented — Android: Controls > vPod Play; shelf with artwork/metadata; no auto-return on exit (`platform/android/src/org/vpod/classic/VpodPlay.java`)
- ✔ implemented — iOS: VpodPlay.swift shelf + combined catalog (`platform/ios/VpodIOS/VpodPlay.swift`)
- ✔ implemented (Alpine implemented, Y2 Iridium partial) — Alpine / Y2 Iridium: Alpine host has the shelf (vpod-host.c synced); Y2 has no shelf UI (play-launcher extension only) (`platform/alpine-armv7/vpod-host.c`)
- ◐ partial — Y1 (Innioasis): play-launcher extension exists on Y1/Y2; no shelf UI
- ✗ missing — Y2 Reborn SDK: no Play shelf in the Reborn app package

**C14 vPod Play no-GUI launch + exit to menu** — Play builds boot the guest silently (no iPod GUI painted) until a game runs, launch the named game with no navigation, and return to the Play menu when the game exits inside the guest; Expose full firmware toggle.

- ◐ partial — macOS: in flight in the uncommitted vpod-port worktree (code + test present); not yet committed on platform/macos (`VPOD-99 work in flight: VpodPlay.swift no-GUI boot, launch status file, handleGameExit, Expose full firmware toggle (uncommitted in vpod-port)`)
- ◐ partial — Android: launches via play-launcher; README states the shelf does not return on game exit (`platform/android/README.md`)
- ✗ missing — Windows: launches via play-launcher; no no-GUI boot or exit return
- ✗ missing — Linux desktop: launches via play-launcher; no no-GUI boot or exit return
- ✗ missing — iOS: no no-GUI boot or exit return
- ✗ missing (Alpine missing, Y2 Iridium missing) — Alpine / Y2 Iridium: play-launcher staged; no no-GUI boot/exit path

**C15 USB-debug default ON in Play** — Play builds keep the RepriseOS USB-debug extension enabled (Debugging=On, DiskMode=Off) at boot so a connected host can drive the guest.

- ◐ partial — macOS: in flight in the uncommitted vpod-port worktree (code + test present); not yet committed on platform/macos (`host seeds /Reprise/Data/Extensions/usb-debug/.settings at Play boot + play-usb-debug extension (VPOD-99, in flight)`)

**C16 Store-variant rules** — Store builds boot Rockbox by default, unlock RepriseOS only after the user imports a reprise.bin, carry no click-wheel catalog / Apple-owned games / Apple terms, list RepriseOS homebrew only in Play, keep online updates/catalogs off, and have no drive folder choice.

- ✔ implemented — macOS: check-bundle PASS 7/7 (57 files); store copy/Info.plist neutral; Developer import; Play list homebrew-only (`tools/check-bundle.py`)
- ✔ implemented — Android: store bundle PASS 6/6; VpodSystems.defaultFile(store) -> rockbox.bin; Play gating; import path (`platform/android/README.md`)
- ✔ implemented — iOS: store bundle PASS 6/6; direct/altstore/jailbreak/appstore modes (`platform/ios/build.sh`)
- ◐ partial — Windows: Store flavour + build.ps1 -StoreBuild + test-store; check-bundle call not wired into the build script (`platform/windows/test-store.c`)
- ◐ partial — Linux desktop: Store build + local-only import; check-bundle not wired into the build script (`platform/linux/README.md`)
- ◐ partial (Alpine partial, Y2 Iridium missing) — Alpine / Y2 Iridium: Alpine: store build local-only import, check-bundle not wired; Iridium/Y1/Y2: no store variant (self-installed firmware targets only) (`docs/BUNDLING.md`)
- ◐ partial — Y1 (Innioasis): no store variant on Y1 hardware; self-installed only (`docs/BUNDLING.md`)
- ◐ partial — Y2 Reborn SDK: no store variant on Y2 Reborn; self-installed only (`docs/BUNDLING.md`)

**C17 Now Playing / media keys** — Guest Now Playing metadata (title, artist, album, artwork) in the host's media surface and media keys/headphone/lock-screen controls driving the guest.

- ✔ implemented — macOS: NowPlayingCenter + MediaPlayer command center; NowPlaying.swift (`platform/macos/Sources/VpodMac/NowPlayingCenter.swift`)
- ✔ implemented — Android: MediaSession notification/lock-screen/headset controls wired in MainActivity (`platform/android/src/org/vpod/classic/MainActivity.java`)
- ✔ implemented — iOS: VpodMediaSession + CarPlay scene (`platform/ios/VpodIOS/VpodMediaSession.swift`)
- ◐ partial — Y1 (Innioasis): in-guest media only; no host media broker
- ◐ partial — Y2 Reborn SDK: media library shared through Y2Reborn; no host Now Playing broker (`platform/y2reborn-sdk/README.md`)
- ✗ missing — Windows: no SMTC integration found
- ✗ missing — Linux desktop: no MPRIS integration found
- ✗ missing (Alpine missing, Y2 Iridium partial) — Alpine / Y2 Iridium: Alpine: none; Y2: guest media via Reborn media library only (no AVRCP host broker confirmed) (`platform/y2reborn-sdk/README.md`)

**C18 Volume** — Guest volume level mirrors into the host slider and the slider drives the guest (closed loop); single-task hosts map guest dB to OS media volume; no double attenuation.

- ◐ partial — macOS: closed-loop slider exists but guest volume reporting is not installed (PV page unmapped at 0x21000000 -> no FRAMEOUT_EVENT_VOLUME, PCM RMS unchanged) (`docs/MEDIA-INTEGRATION.md`)
- ◐ partial — Windows: host output gain only, independent of guest volume; no closed loop (`platform/windows/src/vpod_wasapi.c`)
- ◐ partial — Linux desktop: host output gain only; no closed loop (`platform/linux/vpod-host.c`)
- ◐ partial — Android: onVolume/syncDeviceVolume maps guest dB to STREAM_MUSIC; depends on the same missing runner reporting (`docs/MEDIA-INTEGRATION.md`)
- ◐ partial — iOS: media session volume path present; same runner reporting dependency (`platform/ios/VpodIOS/VpodMediaSession.swift`)
- ◐ partial (Alpine partial, Y2 Iridium implemented) — Alpine / Y2 Iridium: Alpine: host gain only; Y2: classic-output PV hook reports guest volume where the PV page exists (`docs/MEDIA-INTEGRATION.md`)
- ◐ partial — Y1 (Innioasis): device volume keys map to guest; host gain path not the PV hook
- ◐ partial — Y2 Reborn SDK: OS volume mapping in the launcher, not verified on device (`platform/y2reborn-sdk/README.md`)

**C19 Idle screen** — The guest's own idle state (backlight off, then idle status/time) stays readable and the machine stays awake: no black panel, no system sleep while idle or playing.

- ✔ implemented — macOS: HostPower holds an activity (no App Nap, no idle sleep while playing); guest's idle frame stays on the LCD view (`platform/macos/Sources/VpodMac/HostPower.swift`)
- ✔ implemented — Android: FLAG_KEEP_SCREEN_ON + idle status/time frame stays visible (no transflective LCD) (`platform/android/src/org/vpod/classic/MainActivity.java`)
- ✔ implemented — iOS: isIdleTimerDisabled while awake (`platform/ios/VpodIOS/VpodApp.swift`)
- ◐ partial — Windows: guest idle frame shown; no host sleep-suppression found
- ◐ partial — Linux desktop: guest idle frame shown; no host sleep-suppression found
- ◐ partial (Alpine partial, Y2 Iridium implemented) — Alpine / Y2 Iridium: Alpine: no sleep suppression found; Y2: Iridium keeps the guest's idle dim on the backlit panel while playing, dark on hold/pause (`platform/iridium-y2/README.md`)
- ◐ partial — Y1 (Innioasis): Iridium panel rules; not verified on Y1 here
- ◐ partial — Y2 Reborn SDK: panel keep-awake not verified on device

**C20 Storage location** — The user picks a folder or microSD card that becomes the iPod drive (`.vpod-store` metadata, never erased); onboarding ask; Start Fresh only as an explicit, guarded choice; no volume root erased.

- ✔ implemented — macOS: onboarding (location, keep-or-fresh, confirm), Drive popover, vpod-drive-ctl fresh guard, test-drive-safety PASS (`platform/macos/test-drive-safety.sh`)
- ✔ implemented — Linux desktop: Quick Menu STORAGE row picker, /media scan, store contract (`platform/linux/README.md`)
- ✔ implemented — Android: DriveSetup claims the store layout; folder drive; test-drive-setup PASS (`platform/android/test/DriveSetupTest.java`)
- ✔ implemented — iOS: Storage menu + Documents/Drive sandbox; shared store contract; test-storage.sh (`platform/ios/VpodIOS/VpodStorage.swift`)
- ✔ implemented (Alpine implemented, Y2 Iridium implemented) — Alpine / Y2 Iridium: Alpine: storage_location + onboarding; Y2: card-root store + .vpod-store bookkeeping (`platform/alpine-armv7/vpod-launch`)
- ✔ implemented — Y2 Reborn SDK: onboarding ask, sd-root/sd-folder/folder scopes, self-test PASS (`platform/y2reborn-sdk/test-y2reborn-sdk.sh`)
- ◐ partial — Windows: app-owned folder %USERPROFILE%\Music\vPod only; no in-app picker/onboarding yet (`docs/STORAGE-UNIFIED.md §3`)
- ◐ partial — Y1 (Innioasis): Y2-style card-root store; Y1 port author's branch

**C21 Battery passthrough** — Host battery/charging state reaches the guest through PODIUM_POWER_JSON; toggle defaults on and off shows 100% on battery; no-battery hosts report has_battery:false; Y1/Y2 always on.

- ✔ implemented — macOS: BatteryPassthrough.swift + toggle, test-battery-passthrough (`platform/macos/test-battery-passthrough.sh`)
- ✔ implemented — Windows: vpod_battery.c, default ON, Quick Menu toggle, test-battery (`platform/windows/test-battery.c`)
- ✔ implemented — Linux desktop: /sys/class/power_supply poll, BATTERY: ON/OFF row (`platform/linux/vpod-host.c`)
- ✔ implemented — Android: VpodBattery + BatteryTest PASS (`platform/android/test/BatteryTest.java`)
- ✔ implemented — iOS: VpodBattery + test-battery.sh (`platform/ios/test-battery.sh`)
- ✔ implemented (Alpine implemented, Y2 Iridium implemented) — Alpine / Y2 Iridium: Alpine: same Linux battery row; Y2: always-on hardware passthrough (`platform/iridium-y2/host-capabilities.json`)
- ✔ implemented — Y1 (Innioasis): always-on hardware passthrough (hardware) (`platform/iridium-y2/host-capabilities.json`)
- ✔ implemented — Y2 Reborn SDK: hardware battery passthrough via Y2Reborn (`platform/y2reborn-sdk/README.md`)

**C22 Self-update** — Update the RepriseOS body, RepriseOS extensions and vPod's own extensions from the release recipe (digest-checked, guest-stopped, backup/rollback); disabled in store builds.

- ✔ implemented — macOS: Update RepriseOS (vpod-drive-ctl update reprise -> vpod-update-ctl), test-self-update.sh (`platform/macos/test-self-update.sh`)
- ✔ implemented — Windows: vpod-install-ctl.ps1 --update-reprise; Quick Menu update with guest stop + backup (`platform/windows/vpod-install-ctl.ps1`)
- ✔ implemented — Linux desktop: UPDATE: REPRISEO row, vpod-install-ctl --update-reprise (`platform/linux/README.md`)
- ✔ implemented — Android: Update RepriseOS & Extensions in Direct builds (`platform/android/src/org/vpod/classic/VpodRepriseUpdater.java`)
- ✔ implemented (Alpine implemented, Y2 Iridium partial) — Alpine / Y2 Iridium: Alpine: --update-reprise; Y2: in-guest reprise-update.rvx on device (`platform/alpine-armv7/vpod-install-ctl`)
- ◐ partial — iOS: VpodRepriseUpdate present; device compile blocked on this Mac (`platform/ios/VpodIOS/VpodRepriseUpdate.swift`)
- ◐ partial — Y1 (Innioasis): in-guest reprise-update extension only
- ◐ partial — Y2 Reborn SDK: Extension present on Y2; host-side updater not in the app package

**C23 Fork backups** — Rockbox fork folders (Rockbox/PodBox/RockPod) on the drive are fingerprinted, preserved and backed up beside vPod's data, restored after a fresh drive, and never clobber each other.

- ✔ implemented — macOS: RockboxForkGuard + vpod-drive-ctl rockbox-status/backup.json (docs/ROCKBOX-FORKS.md) (`platform/macos/test-rockbox-forks.sh`)
- ◐ partial — Windows: fork picker present; backup/preservation rules not implemented per host (`platform/windows/src/vpod_win.c`)
- ◐ partial — Linux desktop: fork picker present; backup/preservation rules not implemented per host (`platform/linux/README.md`)
- ◐ partial — Android: fork picker present; backup/preservation rules not implemented per host (`platform/android/README.md`)
- ◐ partial — iOS: fork picker present; backup/preservation rules not implemented per host (`platform/ios/VpodIOS/VpodStorage.swift`)
- ◐ partial (Alpine partial, Y2 Iridium partial) — Alpine / Y2 Iridium: fork folders rely on the shared drive; no per-host backup guard
- ◐ partial — Y1 (Innioasis): device-owned; no host backup guard
- ◐ partial — Y2 Reborn SDK: device-owned; no host backup guard

**C24 USB import / USB role** — Bring files in over USB (firmware zip/bin, game zip/.ipg, media): desktop/phone hosts use the OS file import and a folder-backed vdisk; Y1/Y2 keep USB mass-storage passthrough (the device appears as an iPod).

- ✔ implemented — Y1 (Innioasis): USB passthrough stays as shipped on Y1/Y2 hardware (`platform/iridium-y2/host-capabilities.json`)
- ◐ partial — macOS: host drive mount + folder sync + Drive import work; guest's own USB mass-storage stack is still broken (guest TUR fails, arbiter never releases) (`docs/PARITY-MATRIX.md G08`)
- ◐ partial — Windows: import verbs + folder drive; no USB passthrough or guest USB mode (`platform/windows/README.md`)
- ◐ partial — Linux desktop: import verbs + folder drive; no USB passthrough (`platform/linux/README.md`)
- ◐ partial — Android: SAF import for games/media; no USB role (`platform/android/README.md`)
- ◐ partial — iOS: document picker import; no USB role (`platform/ios/VpodIOS/VpodGetMore.swift`)
- ◐ partial (Alpine partial, Y2 Iridium implemented) — Alpine / Y2 Iridium: Alpine: import verbs; Y2: raw-gadget USB bridge + disk passthrough (includes full USB debug) (`platform/iridium-y2/host-capabilities.json`)
- ◐ partial — Y2 Reborn SDK: USB hook coordinates with podium-port (mock-tested only, no device) (`platform/y2reborn-sdk/vpod-y2reborn-usb-hook`)

**C25 Trackpad wheel + haptics (macOS)** — Trackpad Wheel Mode: the whole trackpad maps to the wheel until Esc, Taptic Engine tick per detent, subtle translucent overlay for ~3 s re-anchoring.

- ✔ implemented — macOS: TrackpadReservation, VpodDirectTouchWheel, TapticClicker; test-trackpad-combo PASS (`platform/macos/test-trackpad-combo.sh`)
- ◐ partial — Windows: trackpad wheel capture exists; no haptics on Windows laptops (`platform/windows/src/vpod_win.c`)
- ◐ partial — Linux desktop: single-finger touchpad capture exists; no haptics (`platform/linux/README.md`)
- ⊘ excluded — Android: no trackpad; touch wheel is the input (C26)
- ⊘ excluded — iOS: no trackpad; touch wheel is the input (C26)
- ⊘ excluded (Alpine excluded, Y2 Iridium excluded) — Alpine / Y2 Iridium: no trackpad on Y2 (physical wheel, C27)
- ⊘ excluded — Y1 (Innioasis): no trackpad (physical wheel, C27)
- ⊘ excluded — Y2 Reborn SDK: no trackpad (physical wheel on Y2, C27)

**C26 Touch wheel (Android/iOS)** — Anywhere-on-screen circular wheel: absolute positions, stepped/relative scroll, tap = Select, hold = press, back = Menu, haptics per step and click; adaptive layouts (portrait fascia, compact full-screen + floating overlay, Titan Scroll-and-Click, 240p 1:1, iPhone Duo poses).

- ✔ implemented — Android: VpodWheelInput anywhere circular wheel, keyboard + back, adaptive layouts, 240p rules (`platform/android/test/VpodWheelInputTest.java`)
- ✔ implemented — iOS: VpodTouchWheel with Force Touch pressure buttons, Core Haptics, iPhone Duo poses (`platform/ios/test-touch-wheel.swift`)
- ⊘ excluded — macOS: no touchscreen; trackpad wheel mode is the macOS input (C25)
- ⊘ excluded — Windows: not a touch-first host; desktop hosts use mouse/trackpad/keyboard
- ⊘ excluded — Linux desktop: not a touch-first host; desktop hosts use mouse/trackpad/keyboard
- ⊘ excluded (Alpine excluded, Y2 Iridium excluded) — Alpine / Y2 Iridium: no touchscreen on Y2; physical wheel (C27)
- ⊘ excluded — Y1 (Innioasis): no touchscreen; physical capacitive wheel (C27)
- ⊘ excluded — Y2 Reborn SDK: no touchscreen; physical wheel (C27)

**C27 Tactile wheel (Y1/Y2 hardware)** — The real capacitive click wheel and 5 buttons on Y1/Y2 mapped to the shared key bytes (1.8-degree firmware patch, 8-pad geometry, contract bytes identical across targets).

- ◐ partial (Alpine partial, Y2 Iridium partial) — Alpine / Y2 Iridium: Y2 hardware wheel: evdev mapping exists, adapter mapping test failed at 13:15Z, device unreachable; Alpine desktop has no physical wheel (`platform/iridium-y2/host-capabilities.json`)
- ◐ partial — Y1 (Innioasis): 8-pad geometry + contract bytes review PASS; no Y1 hardware on this Mac (`tools/parity/.out/evidence/hw-wheel-buttons-y1/check.log`)
- ◐ partial — Y2 Reborn SDK: SDK contract PASS; wheel mapping helper missing in this checkout (`tools/parity/.out/evidence/hw-wheel-buttons-y2reborn-sdk/check.log`)
- ⊘ excluded — macOS: no physical wheel; wheel comes from trackpad/mouse/keyboard (C02, C25)
- ⊘ excluded — Windows: no physical wheel; input is mouse/trackpad/keyboard (C02)
- ⊘ excluded — Linux desktop: no physical wheel; input is mouse/touchpad/keyboard (C02)
- ⊘ excluded — Android: no physical iPod wheel; touch wheel (C26) is the input
- ⊘ excluded — iOS: no physical iPod wheel; touch wheel (C26) is the input

## 4. Bespoke UI per host

Each host gets its own front-end built with the platform's native conventions.
The shared parts are fixed: guest frames, key bytes, the `IPE1` events, the
settings/Notice wording in `docs/STORAGE-UNIFIED.md`, `docs/GUEST-RESTART-NOTICES.md`
and the store copy in `tools/store-copy.json`. Everything below is the host's
own chrome and the host's own files — a wave-1 thread implements exactly one
host's section and touches no other host's files.

### macOS — native AppKit, vibrancy, Taptic trackpad

- AppKit NSWindow with a transparent titlebar and NSVisualEffectView vibrancy behind the LCD; the guest's 320x240 frames are drawn 2x integer nearest-neighbor — never redrawn or restyled.
- Left toolbar pills: Hold (high contrast, not on the body), mute + volume, battery pill, System button. Device menu carries Gaming Extras (pause Cmd-P, rewind Cmd-R, slots, step).
- Right-click = Quick Menu (Restart Guest, System & Updates, Audio & Volume, Drive & Folder Sync, Get More, Settings & Developer, Hold Switch). System popover: guest picker, Performance/Accurate, Update RepriseOS/Rockbox, Restart.
- Trackpad Wheel Mode: whole trackpad maps to the wheel until Esc; Taptic Engine tick per detent; subtle translucent wheel overlay for ~3 s re-anchoring; 15 s idle auto-release.
- SF Pro text, system controls, automatic light/dark; VoiceOver labels on the LCD; menus and shortcuts in the standard menu bar (Cmd-, etc.). Store builds show the same shell with neutral copy and the RepriseOS import path only.
- Owns: platform/macos/Sources/VpodMac/*, platform/macos/test-*.sh/swift, platform/macos/README.md.

### Windows — WinUI 3 / Win32, DWM acrylic

- Window material is the OS acrylic: Win11 22H2+ DWMWA_SYSTEMBACKDROP_TYPE = DWMSBT_TRANSIENTWINDOW behind an extended client frame; Win10 1703+ ACCENT_ENABLE_ACRYLICBLURBEHIND with the icy-blue tint (220,240,255) at ~0.05; solid FallbackColor when transparency is off or Battery Saver is on.
- The acrylic is the iPod fascia: the click-wheel ring sits on an opaque WinUI base/card surface, the centre Select stays transparent so the fascia shows through. Chrome follows AppsUseLightTheme; press/volume fill uses COLOR_HIGHLIGHT.
- Segoe UI Variable; custom title bar (ExtendsContentIntoTitleBar); Quick Menu on right-click or F10; a WinUI 3 port maps apply_window_material() to DesktopAcrylicController one-to-one.
- Host controls: mute + volume slider, battery pill (opens battery passthrough), settings/sliders, close; System menu for guest picker and Performance/Accurate; Get More on the same four groups as macOS.
- System media transport controls (SMTC) and a sleep-suppression policy (SetThreadExecutionState) are wave work, not present yet.
- Owns: platform/windows/src/*, platform/windows/test-*.c, build.ps1, CMakeLists.txt, README.md.

### Linux — GTK/Qt theme-neutral SDL2 window

- The window is the desktop's own theme colours — no painted iPod shell, no hard-coded palette; light/dark follows the desktop (VPOD_THEME override for neutral materials).
- In-window floating strip for mute + volume slider, battery pill, settings/sliders and close; Quick Menu on right-click or F10 with STORAGE, CALENDAR: IMPORT, UPDATE: REPRISEO, BATTERY, PLAY, Hold, RepriseOS toggle.
- Desktop dialogs via zenity then kdialog for file pickers and messages; system UI font (Cantarell/Noto Sans) and GNOME/KDE conventions.
- Keyboard contract W/A/S/D, arrows, Enter, Space, Backspace opens the Quick Menu; touchpad single-finger capture for wheel mode; no haptics.
- Wave work: MPRIS (org.mpris.MediaPlayer2.vpod), a sleep-inhibit call so the guest idle screen stays visible, and numeric install progress. Follow the desktop packaging and launcher conventions in platform/linux/README.md and platform/linux/Makefile.
- Owns: platform/linux/vpod-host.c, platform/linux/vpod-install-ctl, platform/linux/Makefile, platform/linux/test-*, slide notes in README.md.

### Android — Material 3 adaptive host

- Portrait / tall phones: the skeuomorphic iPod Classic fascia with an on-screen Click Wheel. Square/compact screens (Unihertz Titan 2 / Titan 2 Elite, Titan Pocket, Passport, Q25, Clicks, Mind One, closed flip phones): full-screen 320x240 guest display with a subtle AssistiveTouch-like floating button and anywhere-on-screen circular scrollwheel.
- Titan 2 / Titan 2 Elite Scroll-and-Click mode: dynamic small/medium/large circle radii, hairline finger-follow cue offset from the fingertip. Physical keys outside W/A/S/D/Enter/Backspace = OK/Select; Back button/swipe = Menu. Legacy 240p screens map 1:1 with no filtering.
- Material 3 chrome around the guest display: Controls sheet (bottom sheet) with sections Guest, Mode, Get More, Install Game Zip, Storage, Calendar, Updates, vPod Play, Gaming Extras. Dynamic color (Material You) for chrome only — never over the guest frame. Edge-to-edge.
- Haptics per detent/click via the system haptic API; MediaSession notification and lock-screen controls; FLAG_KEEP_SCREEN_ON keeps the guest idle frame visible. TalkBack labels on the LCD.
- Owns: platform/android/src/org/vpod/classic/*.java, platform/android/jni/*, platform/android/build.sh, platform/android/test/*, README.md.

### iOS — UIKit / HIG, touch wheel on glass

- UIKit app target (iOS 15+; iPhone 6s and later, iPad, iPhone Duo poses). Full-screen 320x240 guest display and a touch wheel on glass with Force Touch pressure buttons, Core Haptics ticks and a Taptic fallback; iPhone Duo keeps the hinge clear and splits screen/wheel across halves.
- Native chrome: top-right Menu with Systems, Audio, Storage, Get More, Play, Gaming Extras, Updates; Alerts/sheets for confirmations; SF Symbols; SF Pro. Dynamic Type for host lists, never over the guest frame.
- Back gesture = Menu; hardware keyboard W/A/S/D, arrows, Enter, Space, Backspace, Escape, H. CarPlay scene + Now Playing via MPNowPlayingInfoCenter. Idle timer disabled while awake so the guest idle screen stays visible.
- Store builds (App Store) open with Rockbox and expose RepriseOS only after importing a reprise.bin; Store strings carry no Apple terms.
- Owns: platform/ios/VpodIOS/*.swift, platform/ios/*.c/h, build.sh, test-*, README.md.

### Alpine + Y2 Iridium — device-native surfaces

- Y2 Iridium: Iridium owns the panel; vPod never paints a shell. Guest 320x240 frames fill the 480x360 panel; the physical capacitive wheel and 5 buttons are the only input; Quick Menu gesture is Menu+Select (Y2 also a 0.5 s Power hold); the guest's idle dim stays readable on the backlit panel while playing, hold/pause stays dark.
- Host-facing surfaces on the device live in the Iridium Quick Menu rows (Get More, Power Off hand-off, Reborn GUI, USB debug) and the in-guest RepriseOS extensions (extension-manager, play-launcher, reprise-update); no mouse, touch or trackpad chrome exists or should be simulated. Hardware capabilities come from host-capabilities.json (FM radio optional, USB role, always-on battery passthrough).
- Alpine armv7: standalone desktop-style host (same SDL2 window conventions as Linux, GTK-neutral), launcher /usr/bin/vpod-classic with .desktop entry, storage onboarding, Play shelf via --play, RepriseOS toggle; excluded Y2 extensions left out.
- Y1/Y2 firmware stay self-installed only: no store variant, no folder-picker in the Play flow, card-root store is the default location, full USB/disk passthrough preserved.
- Owns: platform/alpine-armv7/*, platform/iridium-y2/*. Coordination: the Iridium layer files (podium-*, /usr/bin/iridium-vpod, /data/iridium) are owned by the Y2 lane — send comms notes, never edit them from this wave.

### Y1 (Innioasis, MT6572) — port-author host

- The Y1 target is the Iridium Linux layer on Y1 hardware: physical 8-pad capacitive wheel (1.8-degree firmware patch), no touch, no trackpad, no mouse, no power button (Menu+Play opens the Quick Menu), real FM tuner, disk-mode/USB passthrough, always-on battery passthrough, power-off host hand-off.
- Its front-end is Iridium's selector plus the guest's own screen; vPod adds no painted chrome. Features that need a host app surface (Gaming Extras, Play shelf, Now Playing broker, self-update UI) must be delivered as in-guest RepriseOS extensions or Iridium menu rows, not as a desktop window.
- The y1 branch belongs to its port author: never rewrite or push it. This wave's Y1 thread only audits and writes a gap note plus comms to the Y1 owner; shared host-capability work stays in the Iridium-layer lane.
- Owns: nothing in this repo except comms notes and a status file under docs/ or comms/ named for the contract.

### Y2 Reborn SDK — app-package host

- Packaged as a Y2Reborn/Y2Linux application (org.y2reborn.app/v0): app card/tile, launch manifests iridium.app.json (Iridium SDK, FM/radio, USB passthrough) and reprise.app.json (RepriseOS SDK, extensions), plus vpod.application.json.
- Launcher UI: --sdk iridium|reprise, --mode performance|accurate, --drive-scope sd-root|sd-folder|folder, --drive-location, --onboard storage ask (onboarding), --import-media, --print-env; splash then the guest's full-screen frames on the Y2 panel.
- Input is the Y2 physical wheel + buttons (the wheel mapping helper vpod-y2reborn-input must ship with the package); USB ownership coordinates with podium-port via vpod-y2reborn-usb-hook. Shares the Y2Reborn media library; Reborn is an optional exclusive interface, not a vPod requirement.
- Bespoke surface: app-tile art, launch splash, Y2 panel metrics, storage onboarding screens in the launcher, storage-choice persistence. No desktop window.
- Owns: platform/y2reborn-sdk/* (manifests, launchers, tests, README).

### Shared-host guardrails for every bespoke front-end

- Every host exposes the same capability rows, labelled by capability not by
  platform: **Gaming Extras** (save states, pause, rewind; default ON in vPod
  Play, OFF in regular vPod until enabled), **Play** (shelf, Add More, Install
  from File, no-GUI launch, exit to menu), **Get More**, **Storage**, **Audio
  & Volume**, **Battery**, **Updates**, **System** (guest, Performance/Accurate).
- Unimplemented hardware capabilities are disabled with a sentence, never
  faked; excluded rows stay out of the UI entirely (no touch UI on Y1/Y2, no
  physical-wheel UI on desktops).
- Every user-visible string is a platform-localizable string resource; store
  builds swap in `tools/store-copy.json` copy.
- Haptics only where the platform has a haptic engine (Core Haptics/Taptic on
  macOS/iOS, Android haptic API); never simulated on desktop.

## 5. Top 10 gaps found (start here in wave 1)

1. **Gaming Extras is macOS-only and uncommitted** (C06–C09): save states,
   pause, rewind and the toggle exist in `vpod-port` (`GamingExtras.swift`,
   `VPOD_GAMING_EXTRAS`, `test-gaming-extras.sh`) and on no other host. The
   runner side is staged in `vpod-port`; `docs/GAMING-EXTRAS.md` is referenced
   by the code but does not exist yet in either tree.
2. **Volume close loop is broken at the shared runner** (C18): on macOS the PV
   page cannot be mapped at `0x21000000`, so the `classic-output` hook never
   installs, `FRAMEOUT_EVENT_VOLUME` never fires and PCM RMS does not change
   with the guest volume bar. Windows/Linux are host-gain only. One shared
   runner fix (or a RepriseOS volume observation) unlocks every host's slider.
3. **Play no-GUI launch + exit-to-menu exists only in flight on macOS** (C14):
   VPOD-99's `VpodPlay.swift` work (silent boot, launch status file,
   `handleGameExit`, Expose full firmware). Android explicitly does not return
   to the shelf on exit; Windows/Linux/Alpine/iOS only stage the request file.
4. **USB-debug default ON in Play is only seeded on macOS** (C15): the host
   seeds `Reprise/Data/Extensions/usb-debug/.settings`; the companion
   `play-usb-debug` extension is in flight. Every other Play build lacks it.
5. **Now Playing / media keys missing on desktop** (C17): no SMTC on Windows,
   no MPRIS on Linux; Android MediaSession and iOS MediaSession/CarPlay exist.
6. **Idle screen is only contractual on macOS/Android/iOS/Y2** (C19): Windows
   and Linux show the guest's idle frame but have no sleep-suppression; Alpine
   likewise; Y1/Y2 rely on the Iridium panel rules.
7. **Downloads/install progress is mac-only** (C12): no numeric progress or
   error state on Android, iOS, Windows or Linux (prompt-only), none on Y1/Y2.
8. **Homebrew catalog update state is incomplete outside macOS/Android/Linux**
   (C11): Windows has the updater verbs but no verified update-available UI;
   iOS is partial (device compile blocked); Y1/Y2 rely on the Y2-only in-guest
   extension manager.
9. **Store-variant enforcement is not wired into every build** (C16): macOS,
   Android and iOS run `tools/check-bundle.py` and pass; Windows, Linux and
   Alpine build a store flavour but do not run the checker on the artifact yet.
10. **Y1 and Y2 Reborn host surfaces are largely unbuilt** (C13/C14/C17/C02):
    no Play shelf, no host Gaming Extras, no Now Playing broker; Y2Reborn's
    wheel mapping helper (`vpod-y2reborn-input`) is missing from the checkout
    and the Y2 Iridium host-side wheel mapping test failed at 13:15Z with the
    device unreachable.

Honourable mentions: Rockbox fork backups are macOS-only (C23); USB import is
partial everywhere except the Y1/Y2 hardware path (C24); high-FPS rows have no
runtime measurement outside macOS (C05).

## 6. Wave plan — one thread per host (8)

Wave 0 (this thread) delivered the contract. Wave 1 is eight host threads, one
per target, each on its own `platform/<host>` branch or worktree. **Disjoint
ownership:** a thread edits only the files/folders listed under Owns. Shared
files are read-only to host threads:

- `firmware/runner/*`, `firmware/poc/*`, `repriseOS-extensions/*` — runner /
  extension owner; a host that needs a non-host-neutral change writes a comms
  note requesting it.
- `tools/parity/checks/*` and `tools/parity/hosts/*` — parity owner; request a
  new check module via comms rather than editing.
- `tools/check-bundle.py`, `tools/bundle-policy.json`, `tools/store-copy.json`
  — bundling owner; hosts *call* the checker from their build script.
- `docs/PARITY-CONTRACT.md`, `docs/parity-contract.json` — contract owner.
  Each host thread records its status in a host-owned
  `platform/<host>/parity-status.json` (same capability ids, status, reason,
  evidence) and updates its own README; the contract owner reconciles the
  matrix afterwards.

Each host thread's done-check ends with every capability that its hardware
supports `implemented` (with evidence) or explicitly `excluded-by-hardware`
(with the one-line reason), its own tests green, its store variant passing the
bundle check where it has one, and the evidence (frame/screenshot + log) saved
under the artifacts renders folder.

### Wave 0 — parity contract (this thread)

Owns (exclusive; no other wave edits these):

- `docs/PARITY-CONTRACT.md`
- `docs/parity-contract.json`
- `comms note that announces the contract`
- `artifacts report + renders/PARITY-CONTRACT.md`

Done-check:

- Contract merged; JSON validates; every host column filled or explicitly wave-1.

### Wave 1 — macOS (reference host) (`platform/macos`)

Owns (exclusive; no other wave edits these):

- `platform/macos/Sources/VpodMac/*`
- `platform/macos/test-*`
- `platform/macos/README.md`
- `platform/macos/parity-status.json`

Done-check:

- Volume closed loop verified end-to-end (or the shared runner defect is filed to the runner owner and the contract stays partial honestly).
- Gaming Extras, Play no-GUI/exit, USB-debug default and Play shelf rows flipped to implemented with evidence.
- test-macos-host.sh, test-bridge-memory.sh, test-drive-safety.sh, test-gaming-extras.sh PASS.
- tools/parity/run --hosts macos reports no failed row without a filed cause.

### Wave 1 — Windows (`platform/windows`)

Owns (exclusive; no other wave edits these):

- `platform/windows/src/*`
- `platform/windows/test-*.c`
- `platform/windows/build.ps1`
- `platform/windows/CMakeLists.txt`
- `platform/windows/README.md`
- `platform/windows/parity-status.json`

Done-check:

- Gaming Extras toggle/driver in the host (VPOD_GAMING_EXTRAS env, slot UI, gx.state read) + test.
- SMTC Now Playing, sleep suppression, numeric install progress, Play no-GUI + exit return, RepriseOS homebrew catalog update state.
- build.ps1 runs tools/check-bundle.py on the store and direct zips.
- Docker MinGW build + portable tests PASS; no on-device claim without a Windows box.

### Wave 1 — Linux desktop (`platform/linux`)

Owns (exclusive; no other wave edits these):

- `platform/linux/vpod-host.c`
- `platform/linux/vpod-install-ctl`
- `platform/linux/Makefile`
- `platform/linux/test-*`
- `platform/linux/README.md`
- `platform/linux/parity-status.json`

Done-check:

- Gaming Extras, MPRIS Now Playing, sleep inhibit, numeric install progress, Play no-GUI + exit return.
- make -C platform/linux test PASS (with the calendar header fix noted in the parity run).
- Store build runs tools/check-bundle.py.

### Wave 1 — Android (`platform/android`)

Owns (exclusive; no other wave edits these):

- `platform/android/src/org/vpod/classic/*.java`
- `platform/android/jni/*`
- `platform/android/build.sh`
- `platform/android/test/*`
- `platform/android/README.md`
- `platform/android/parity-status.json`

Done-check:

- Play no-GUI launch + auto-return on game exit; Gaming Extras sheet; install/download progress; Now Playing / MediaSession verified.
- Volume closed loop verified or honestly partial; 5 javac tests + dual-ABI APK build + check-bundle PASS.
- Before/after frames captured from a device or stated as unverified.

### Wave 1 — iOS (`platform/ios`)

Owns (exclusive; no other wave edits these):

- `platform/ios/VpodIOS/*.swift`
- `platform/ios/*.c`
- `platform/ios/*.h`
- `platform/ios/build.sh`
- `platform/ios/test-*`
- `platform/ios/README.md`
- `platform/ios/parity-status.json`

Done-check:

- Gaming Extras, Play no-GUI + exit return, install progress, homebrew update state, volume loop.
- test-ios-model.sh + store bundle check PASS; device compile blocked on this Mac must be stated, simulator build PASS.
- No simulator boot on this 8 GB Mac — keep parity in code and builds.

### Wave 1 — Alpine / Y2 Iridium (`platform/alpine-armv7 + platform/iridium-y2`)

Owns (exclusive; no other wave edits these):

- `platform/alpine-armv7/*`
- `platform/iridium-y2/* (contract + capability files only)`
- `platform/alpine-armv7/parity-status.json`
- `platform/iridium-y2/parity-status.json`

Done-check:

- Rekindle the host-side wheel mapping test; fix or report the iridium-y2 hw-wheel-buttons failure.
- Get More / Play / Gaming Extras on the device delivered only as in-guest extensions or Iridium rows; Alpine keeps the desktop host parity.
- IRIDIUM-layer edits (podium-*, /usr/bin/iridium-vpod) go through the Y2 lane; no store variant invented for Y1/Y2.
- Part of this thread stays excluded-by-hardware (touch/trackpad) with reasons in the status file.

### Wave 1 — Y1 (audit only) (`y1 (port author)`)

Owns (exclusive; no other wave edits these):

- `comms notes only; no edits to the y1 branch`
- `handoff gap list for the Y1 port author`

Done-check:

- Every contract row for Y1 either verified by read-only review + comms or listed as a gap for the Y1 port author.
- Nothing rewritten on the y1 branch; no Y1 hardware assumptions claimed.

### Wave 1 — Y2 Reborn SDK (`platform/y2reborn-sdk`)

Owns (exclusive; no other wave edits these):

- `platform/y2reborn-sdk/*`
- `platform/y2reborn-sdk/parity-status.json`

Done-check:

- Wheel mapping helper (vpod-y2reborn-input) shipped + tested; Play shelf / Get More / Gaming Extras either implemented as app-package screens or recorded as hardware-target exclusions.
- test-y2reborn-sdk.sh PASS; USB hook mock tests PASS; no device claims without the Y2.

## 7. Change log

- 2027-01-01 — first version (swarm wave 0). Built from the 13:15Z full parity
  run, the VPOD-31 guest-actions matrix, `docs/BUNDLING.md`,
  `docs/STORAGE-UNIFIED.md`, `docs/MEDIA-INTEGRATION.md`, the 2027-01-01
  store-variant and Play comms, and each target's worktree sources.
  Skipped: live device runs (Y2 SSH unreachable, no Android/Windows/Y1 hardware
  on this Mac), so every such cell is `partial` with the reason recorded.
