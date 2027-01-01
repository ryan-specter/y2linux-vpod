# vPod Play plan: surpass fliwheel on every vPod target

Status: revision 2, 2027-01-01 20:20Z. Planning analysis; read-only inspection,
no product code changed by this document.

Revision 2 adds, on top of the first plan (written against fliwheel `4533865`):

1. the **fliwheel 1.4.0 user-facing feature list** as the parity bar (§1.5, §4);
2. **Classy (ClassyPlayer/Classy) Y1/Y2 scrollwheel hardware research** and what
   vPod's Y1/Y2 wheel needs to match it (§5);
3. the **target UX**: vPod Play as a fliwheel-like experience where users only
   see the running game or vPod Play's own launch menu, never the iPod GUI (§3);
4. **fliwheel's USB/IP implementation vs vPod's Y1/Y2 USB passthrough** and
   what the Y1/Y2 path needs to work as expected (§6);
5. the **firmware-free game mode** (fliwheel/Classy-style HLE) as an
   alternative for vPod Play builds where store rules disallow bundling Apple
   binaries (§7).

Sources inspected (all local, read 2027-01-01 17:00–20:15Z):

- `~/Documents/GitHub/fliwheel-1.4.0` — fliwheel **v1.4.0**, commit `eac1f01`
  (2026-12-24): `README.md`, `runtime/src/{usbip.rs,ipod_usb.rs,server.rs,states.rs,config.rs}`,
  `runtime/web/{ipod.js,app.html,index.html}`, `runtime/games.toml`.
  **Note:** `~/Documents/GitHub/fliwheel` is `4533865` (1.3.0) and has no
  USBIP code (`runtime/src` has no `usbip.rs` / `ipod_usb.rs`); the USB/IP
  implementation is in `fliwheel-1.4.0`.
- `vpod-linux/fliwheel-main` and `vpod-linux/fliwheel-feat-wheel-touch` —
  local untracked snapshots of the earlier fliwheel baseline (`core` +
  `desktop` only, `docs/FLIWHEEL_BASELINE.md`; no `runtime/`, `app/` or
  USBIP). `fliwheel-feat-wheel-touch` adds an `android/` crate and the
  wheel-touch code in `core/src/sys/eapp/mod.rs` (`wheel_touch: Option<u8>`,
  `touch_wheel_bits`, `lost_touch_bits`: touch angle byte with bit 30, the
  four quadrants for Bejeweled/Lost). Both predate v1.4.0; the 1.4.0 checkout
  is the parity bar.
- Companion pages: `docs/plan/fliwheel-analysis.md` (deep-dive on fliwheel
  1.4.0: CPU core, HLE, interface, 1.3/1.4 deltas) and
  `docs/plan/ipod-emulators-analysis.md` (the 11-project iPod emulator
  inventory from the emulation.gametechwiki.com list, per-project gap-fill
  and the prioritised vPod gap plan).
- `~/Documents/GitHub/classy` — ClassyPlayer/Classy **`8f0832b`** (2026-12-15,
  main): `tools/y1_wheel/{README.md,y1_wheelfw.c,y1_testadc.c}`,
  `tools/y2_wheel/{README.md,y2_wheelfw.c,y2_wheelangle.c}`,
  `tools/wheel_kmod/wheelfw_{head,main}.h`,
  `app/src/main/java/com/themoon/y1/navigation/{PadWheel,PadTrack,WheelProc,TestModeGuard}.kt`,
  `app/src/main/java/com/themoon/y1/games/{WheelPads,WheelSensor,GameKeys,FliwheelBridge}.kt`,
  `app/src/main/java/com/themoon/y1/managers/WheelModules.kt`.
  **Note:** `~/Documents/GitHub/Classy-main` (no git metadata, Dec 11) is an
  older snapshot (single Y2 wheel firmware `20251218` only, no flash-compare,
  no `classy` line in `/proc/tpd_y2_regs`); `~/Documents/GitHub/vpod-linux/Classy-main`
  (Nov 28) predates `tools/y1_wheel` and `tools/y2_wheel` entirely. Use
  `classy` @ `8f0832b`.
- `vpod-port` @ `d96fee35` (dirty: `VpodPlay.swift` 1,429 lines,
  `docs/GAMING-EXTRAS.md`, `docs/GAMES.md`, `play-launcher` v7,
  `play-usb-debug`) and `vpod-linux` master @ `c1061fff`; comms
  `20270101T{1448Z,1628Z,1634Z,1710Z,1720Z,1736Z,1755Z,1812Z,1845Z}` and the
  VPOD-103 handoff (`captain-vee-vpod-captain/handoffs/VPOD-103/{01,02,03}`).
- vPod USB: `docs/{PLATFORMS.md,USB-ACCESS.md,USB-BRIDGE.md,USB-IP-LINK.md,USB-SYNC.md,USB-MATRIX-NOTES.md,STORAGE.md,USB-FORMAT.md,VPOD-USB-GOAL.md,BUNDLING.md}`,
  `firmware/runner/{usb_bridge.h,usb_classic.h,usb_role.h}`,
  `firmware/poc/{podium-usb,podium-usbd,usbip/usbip-export.sh}`,
  `platform/y2reborn-sdk/vpod-y2reborn-usb-hook`, `origin/y1`
  `firmware/devices/y1_nugget/device.h`, `origin/platform/y1`
  `platform/y1/{README.md,parity-status.json}`.
- vPod wheel: `firmware/poc/iridium-wheel-pad.h` (master and branches),
  `firmware/poc/podium-emulator.c` (master, `platform/iridium-y2` @ `fabb1d81`,
  `origin/y1` @ `864dc399`, `platform/y1` @ `532d8d13`).

This is a source-derived plan. Live execution of fliwheel, Classy or vPod Play
was not performed for this document; see **Not verified** at the end.

## 1. Fliewheel mental model

### 1.1 Execution core: HLE, not a machine

Fliewheel is an EAPP high-level-emulation (HLE) runner for individual
click-wheel games. At 1.4.0 it has **three execution machines** behind one
runtime (games HLE, iPod 5.5G firmware, iPod nano 3G firmware); §1.1–§1.3 cover
the games HLE machine that the Play Lite option in §7 depends on.

- **CPU:** the vendored `armv4t_emu` crate (`vendor/armv4t_emu/src/lib.rs`).
  `Cpu` is at line 130 and `Cpu::step()` at line 187; `Eapp::from_bundle_dir`
  creates `Cpu::new()` and sets PC/CPSR/SP/LR (`core/src/sys/eapp/mod.rs:1137-1141`).
  The step loop calls `self.cpu.step(&mut mem)` (`mod.rs:2506`); `run()` and
  `run_cycles()` are at lines 1480-1493.
- **ISA:** ARMv4T baseline with interpreter support for ARMv5TE additions
  (`vendor/armv4t_emu/src/arm.rs:124`, `thumb.rs:129`). That covers 5G
  (ARMv4T) and nano 3G builds (ARMv5TE/ARM926 code paths). The CPU is an
  interpreter; no JIT or executable code cache exists in fliwheel.
- **Memory/bus:** `EappBus` implements `Memory` and maps the EAPP image,
  work RAM, heap, synthetic hardware stubs, DMA framebuffer, trampolines and
  guest stack (`core/src/sys/eapp/mod.rs:51-75`, `233-248`, `992`). A
  `MemoryAdapter` turns bus faults into per-step exceptions for HLE traps
  (`core/src/memory/armv4t_adaptor.rs:1-17`).
- **No full device model:** there is no RTXC kernel, ATA/CE-ATA disk, USB,
  BootROM/NOR, power management, display compositor or firmware UI. Each game
  supplies the program; fliwheel supplies imported framework services.
- The firmware machines are separate: the 5.5G runs RetailOS 1.3 on a vendored
  `ipod-emulator` machine (`vendor/ipod-emulator/`, `runtime/src/firmware.rs`);
  the nano 3G runs RetailOS 1.1.3 on fliwheel's own S5L8702 machine (`n3g/`,
  `runtime/src/nano3g.rs`). Neither has working guest audio (the nano has no
  sound at all).

### 1.2 EAPP container, packages and DRM

- **EAPP image:** `eapp` header at `0x10001000`, code/data loaded around
  `0x18000000`, import tables and trampolines (`core/src/sys/eapp/mod.rs:51-54`,
  `383-388`; `docs/EAPP_FORMAT_SPECIFICATION.md`). Platform executable is
  selected from `Manifest.plist` by `bundle_platform_executable()`; platform
  1 is 5G and platform 2 is nano 3G/classic, selected with `FLIWHEEL_PLATFORM`.
- **Bundles:** a `Games_RO` directory or a folder with `Manifest.plist` beside
  `Executables/`. `.ipg` is a zip bundle unpacked once into the local cache
  (`runtime/src/ipg.rs`).
- **FairPlay/keys:** encrypted executables are decrypted in memory using user
  keys from `FLIWHEEL_KEYS` or the platform data folder
  (`core/src/sys/eapp/fairplay.rs`). Fliewheel ships no keys and no games; it
  accepts `.ipg` directly and lists `.ipg` files beside bundles.

### 1.3 HLE contracts and game support

- **Framework/import traps:** EAPP import table resolution, trampolines and
  per-import handlers in the 15k-line `core/src/sys/eapp/mod.rs`.
- **Files and saves:** async file I/O (`retail_io.rs`), save data under
  `.fliwheel-saves` / `.clicky-saves` beside the bundle or `FLIWHEEL_SAVE_ROOT`,
  plus a global nano `users.txt` in the data folder (`nano.rs`).
- **Graphics:** OpenGLES fixed-function HLE with several paths: `retail_gl.rs`,
  `live_gl.rs` (2.6k lines), `nano_gl.rs`, `gl_decode.rs`, `gl_trace.rs`, and a
  software `rasterizer.rs` (1.1k lines) with RGB565, RGBA5551/4444/8888,
  palette8 and texture uploads. Five titles need the live-GL path
  (`runtime/games.toml`).
- **Audio:** game sound descriptors become host audio events; desktop uses
  `rodio` (4-voice limit, one music sink), web uses WebAudio. Music library is
  synthetic or from `FLIWHEEL_MUSIC_DIR` (`core/src/sys/eapp/music.rs`).
- **Input:** click wheel press/touch, four buttons, center select; `EappKey`
  and `EappBinds` at `core/src/sys/eapp/mod.rs:472-490`; wheel touch position
  is a first-class mode (`WheelTouch` in `server.rs`).
- **Coverage:** the 1.4.0 README reports **63/63 5G titles reach real gameplay**
  and **49/49 tested nano builds reach real gameplay**; `runtime/games.toml`
  has 63 title entries (4 touch wheel, 5 live GL).
- **Agent testing channel:** `eapp --control ADDR` plus `fliwheel-ctl`
  (`press`, `wheel`, `touch`, `wait`, `shot`, `peek`, `trace`, `state save|load N`,
  `statefile`, lockstep mode, `FLIWHEEL_VIRTUAL_CLOCK=1` for frame-exact replay).

### 1.4 User-facing interface at 1.4.0

- **Shared runtime server** (`runtime/src/server.rs`): serves `/` (library),
  `/play` (device/game view), `/phone` (LAN page), `/art/<id>`, `/audio/<token>`
  and the settings/game API (`/api/games`, `/api/game-settings`, `/api/start`,
  `/api/stop`, `/api/delete-saves`, `/api/settings`, save-state slot/thumbnail
  endpoints, rewind/fast-forward controls). Frames go over a WebSocket as
  zlib-compressed RGB565; input returns on the same channel.
- **Native app** (`app/src-tauri`): Tauri starts that server on localhost (or
  `0.0.0.0:8080` with LAN on) and shows `/` in a webview; Android/iOS get a
  native bridge (`FliwheelNative`).
- **CLI/desktop runner** (`desktop/src/bin/eapp.rs`): one game in a minifb
  320x240 window or `--headless`, optional `--control` channel, or the library
  launcher with no bundle argument.
- **Settings** (`runtime/src/config.rs`, `settings.json`): game folders, music
  folders, LAN serving, housing (`white`/`black`/`screen`; web adds every nano
  colour and `housings.js`), dual-screen (`auto`/`off`), haptics, on-device
  buttons, FPS counter, rewind on/off, fast-forward speed (`ff_speed`, default
  4, 0 = as fast as the device can), **interface** (`ui`: `library` or `ipod`),
  clicker, **show iPod Firmware in the library** (`firmware`, default true),
  play counts / last played, keyboard bindings, turn step, per-game model and
  wheel mode (`press`/`touch`).
- **Pause menu and slot picker** (`runtime/web/index.html`, `states.rs`):
  Resume, Save state… (F5 quick), Load state… (F9 quick), wheel mode, housing,
  restart, quit to library; the slot picker is a 3-column grid of thumbnails
  (5 on wide handhelds) showing when each slot was saved. Apple's firmware
  hides save states, rewind and wheel modes (`body.firmware`).

### 1.5 Fliewheel 1.4.0 user-facing feature list (the parity bar)

Read from the 1.4.0 README, `config.rs`, `states.rs`, `ipod.js`, `app.html`
and `server.rs`; "vPod Play today" is the state after VPOD-97/99/100 and the
Gaming Extras lane (see §2.2). Status: **DONE** = shipped and visible;
**IN LANE** = code exists but uncommitted/partial; **GAP** = nothing yet;
**EXCEEDS** = vPod has a strictly better answer.

| # | Fliwheel 1.4.0 feature (user-facing) | What fliwheel does | vPod Play today | Status |
| --- | --- | --- | --- | --- |
| 1 | Click-wheel game playback | HLE of one eApp + data; 63/63 5G, 49/49 nano builds reach gameplay (project's own tour) | Real Classic OS (RepriseOS) runs the game inside the guest; macOS/Android shelves stage a `play-launcher` request; live launch still blocked by the guest launch-crash work (VPOD-33) and no measured N/N claim yet | **IN LANE** |
| 2 | **Game launch menu / iPod interface** (`Settings → Interface → iPod`) | Menus drawn inside the device screen, modelled on the nano 3G: **Games** (artwork, play counts; centre plays, ⏭ opens a game's options: model, wheel, save states), **Recently Played**, **Shuffle Games**, and every setting down to **Reset Settings**; wheel/keyboard/controller driven; dual-screen and phone page use it | Play has its own host shelf (macOS `VpodPlayHomeView`, web Play tab); no in-guest Play menu; other hosts lack a Play shelf. Target UX is vPod Play's **own** launch menu, never the iPod GUI (§3) | **IN LANE / GAP** |
| 3 | **Show iPod firmware in the library** (`firmware` setting) | Library entries for Apple's own firmware: **iPod Firmware** (RetailOS 1.3 on emulated 5.5G: menus, Clock, Calendar, Notes, Stopwatch, Screen Lock, Brick/Parachute/Solitaire/Music Quiz; downloads 6.5 MB from Apple, SHA-256 checked; sparse 8 GiB drive ~15 MB; parks on quit; clock follows host; can be hidden) and **iPod nano Firmware** (RetailOS 1.1.3 on own S5L8702; needs user's decrypted `osos-1.1.3.bin` 10,790,256 B; downloads 61 MB bundle; 20 s first boot; parks) | vPod boots full Classic firmware as the primary mode (retail 2.0.5, RepriseOS 0.5.5, Rockbox 4.0, forks); Play boots the guest silently and exposes it only via the **Expose full firmware** toggle (default off) | **EXCEEDS** (firmware) / **IN LANE** (toggle) |
| 4 | **Save states** | Quick slot + 8 named slots (9 total), each `slotN.fws.z` + `slotN.png` thumbnail under `<data>/states/<game>_<model>/`; whole moment incl. the game's own save files; F5/F9 quick; load/save from pause menu and from the iPod interface's per-game options | Shared runner `s5l8702_state_save/load` + `machine.c` `gx.*` + `docs/GAMING-EXTRAS.md` + macOS `GamingExtras.swift` exist in `vpod-port` **uncommitted**; no shelf slots/thumbnails UI; VGS1 state is ~96.5 MB | **IN LANE** |
| 5 | **Pause / rewind** | Pause menu + device sleep pause; hold rewind (R / left trigger / on-screen) steps back through an in-memory ring; rewind toggle in settings | Gaming Extras contract: pause, rewind ring (1 s interval, 48 MB cap ≈ 20–24 s, step back/fwd), gated by **Gaming Extras** (ON in Play, OFF in regular vPod); macOS menu rows exist uncommitted | **IN LANE** |
| 6 | **Fast-forward** | Hold F / Tab / right trigger: 2×, 4×, 8× or as fast as it goes (setting); tap to latch; lifts the 30 fps cap | No fast-forward in the runner; no virtual clock | **GAP** |
| 7 | **Pause menu / game options** | Resume, save/load, wheel mode, housing, restart, quit to library; per-game sheet on the library card (model, wheel Press/Touch, delete saves, keys) | Host Now Playing + toggle pause; Gaming Extras pause/save/load rows; no unified in-game overlay on the Play shelf yet | **IN LANE** |
| 8 | **Touch wheel mode** | Per-game `wheel = touch` (4 titles): D-pad/arrows touch that side of the wheel, Y = Play, finger position reported | Guest contract has `@xx`/`&` touch bytes; hosts map touch/ring position; per-title touch defaults not curated | **GAP** (defaults + verification) |
| 9 | **Housings / skins** | White/black 5G + Classic, every nano colour, screen-only; housing button in-game | Y2 colourways/themes, host window materials; no housing picker in Play | **GAP** (cosmetic) |
| 10 | **Adding games** | Point at folders / `Games_RO` / `.ipg`, import files; per-game keys in Settings; encrypted banner | Combined catalogue (RepriseOS homebrew + click-wheel archive) via `vpod-install-ctl`; **Install from File…** for `.zip`/`.ipg`; store Play lists RepriseOS homebrew only; Apple-owned titles filtered | **EXCEEDS** (catalogue) |
| 11 | **Music for games** | Music folders (`.m4a/.mp3/.aac/.wav`, tags) feed games that browse iPod music (musika, iQuiz); no `.m4p` | Real iTunesDB/podium-library on the guest drive; guest's own decoder | **EXCEEDS** |
| 12 | **In-app self-update** | GitHub latest release; Android installs APK, Windows runs installer, macOS/Linux open release page, iOS `.ipa` | `tools/vpod-update-ctl` (RepriseOS + own channels, SHA-256, atomic, store builds refuse) wired on macOS; other hosts gap; app binary self-update gap | **DONE (macOS) / GAP** |
| 13 | **Phone / LAN page** | `/phone` serves the library with wheel + streamed audio; Settings → Play on a phone | Web target exists; thin Play tab | **GAP** |
| 14 | **USB / sync** | USB/IP device on `127.0.0.1:3241` (5.5G bus 1-2, nano 1-1); iOpenPod pushes encrypted games, guest decrypts, decrypted copy kept; sync from Windows/Linux host | Real device-side USB passthrough (raw-gadget bridge) + Linux disk mode; `podium-usb`/`podium-usbd`; host drive install; see §6 | **EXCEEDS** (real cable) / USB/IP host-side **GAP** |
| 15 | **Agent control channel** | `eapp --control` + `fliwheel-ctl` (frames, keys, wheel, touch, states, peek/trace, headless lockstep) | `tools/parity` harness + runner frame/input hooks (`WHEEL_TRACE`, `boot-canary`); no scripted shelf→launch→gameplay→exit contract yet | **DONE / GAP** (Play path) |
| 16 | **Platforms shipped** | Windows, macOS universal, Linux (AppImage/deb/rpm), Android arm64, iOS `.ipa` unsigned | macOS, Android, iOS, Linux, Windows, Alpine ARMv7, Iridium Y2, Y2Reborn SDK, Y1, web | **EXCEEDS** (reach) |

### 1.6 Fliewheel limits that vPod can beat

- No full iPod Classic in its default path: no RepriseOS, Rockbox, music/photos/
  videos/calendars/radio/extensions/sync as a real guest; its firmware entries
  are 5.5G and nano 3G only, with **no working guest audio** in the 5.5G
  firmware and **no sound at all** in the nano.
- No bundled firmware or games, no catalogue/installer; the user brings owned
  copies and keys (FairPlay titles need user keys; `.m4p` unsupported).
- HLE is per-title: each new title needs import/renderer/audio work; the
  README acknowledges per-title defaults in `runtime/games.toml`.
- Nano software rendering is slow (~7 fps note in `games.toml`); desktop/web
  paced at 30 guest fps by default; interpreter only (no JIT).
- macOS builds are not notarised; no native iOS App Store app (unsigned `.ipa`).
- Library metadata is thin (`runtime/src/library.rs`: id/title/platforms/
  locked/source; only `Manifest.plist` `Name`); no developer/publisher/
  description/splash UI.

## 2. vPod and vPod Play today

### 2.1 vPod machine

- vPod boots real iPod Classic firmware through the shared `firmware/runner`
  S5L8702 machine (`docs/PLATFORMS.md`). It models CPU, RAM, display
  compositor, click wheel, audio (I2S/DSP relay), disk/vdisk, USB,
  power/battery, FM radio, microphone and guest extensions. This is the
  opposite trade from fliwheel: full firmware fidelity and all iPod features
  first, game HLE second.
- CPU engine: shared `jit.c` selects ARM32 template JIT, ARM64 JIT
  (`jit_arm64.c`) and x86-64 JIT (`jit_x86_64.c`), with `interp.c` fallback;
  Performance (Augmented) vs Accurate mode contract is in `docs/JIT-AND-3D.md`.
  Measured on Apple M1: 253.7 MIPS and 3.15 s cold boot to live UI for
  RepriseOS, with the 3D audit showing Vincent software GL ES and the JIT path
  for game code.
- vPod Play is not a separate emulator: same runner/guest/disk contract,
  focused home, combined catalogue, host Now Playing
  (`platform/macos/Sources/VpodMac/VpodPlay.swift`).

### 2.2 Existing vPod Play pieces

- **macOS (`VpodPlay.swift`, 1,429 lines, uncommitted in `vpod-port`):** Play
  main window = installed-games shelf (launch) + combined installable list
  (icon, name, developer, version, size, Get/Installed/Update + per-row
  progress: Staging → Applying → Restarting) + **Install from File…** row;
  Apple-owned titles filtered in every build (45 of 48 click-wheel rows show
  in direct builds; the RepriseOS homebrew set is always listed); store build
  lists RepriseOS homebrew only; no folder choice. Launch: stage
  `play-launcher` request, install `play-launcher.rvx` + `play-usb-debug.rvx`
  once, restart/start the runner; poll the launcher status file (0.25 s);
  `FRAMEOUT_EVENT_GAME_LIFE` 1 → hardware view, 0 → stop guest and return to
  the Play menu; **Expose full firmware** (`vpod.play.exposeFirmware`, default
  off) keeps the guest visible instead; Play boots with `showGame(playing:
  false)` so the guest is never painted before a game runs; host Now Playing
  via MediaPlayer (toggle play/pause → guest `P`).
- **Web:** `platform/web/app.js` has a vPod Play tab, shelf, drive scanning,
  per-game icon/name/publisher/version/source, Add More, play-launcher staging;
  no description/splash/developer; Add More needs a writable directory drive.
- **Play launcher extension (VPOD-99, v7):** reads
  `/Reprise/Data/Extensions/play-launcher/request`, builds/reads the Games list
  itself (fixed row lookup: `GameList` storage is an array of entry pointers;
  identifier is a NativeString at entry + 0x14), requests the launch outside
  the `BuildList` chain, writes status lines (`launched <id> row N`, `no-game`,
  `list-failed`, `no-row`, `build-failed`, `svc-null`), and writes `exit` from
  the `GamesService_ResetAfterGame` hook. Inert with no request file.
  **Open:** after the direct launch the guest returns to menu idle and no game
  frame is presented (`GAME_LIFE` 1 fires once, no exit hook); VPOD-55 shows
  Doom runs when started from Extras > Games; VPOD-33 is deciding between
  driving the menu open for one frame (A) and calling
  `GameRuntime_RequestLaunch` (B).
- **play-usb-debug companion (VPOD-99):** seeds the `usb-debug` setting
  records (`/Reprise/Data/Extensions/usb-debug/.settings/0003` = Debugging on,
  `0002` = Disk Mode off; verified bytes `01 04 01 00 00 00` /
  `01 04 00 00 00 00`) on every Play boot and re-writes them on Settings >
  Reset Settings via `RV_SITE_SettingsModel_ResetAllSettings_call` (reset hook
  built, not yet exercised live).
- **Gaming Extras (VPOD-100):** `docs/GAMING-EXTRAS.md` (in `vpod-port`, not on
  master), runner `firmware/runner/machine.c` + `s5l8702.c/.h` (`s5l8702_state_*`,
  `dram/ iram` pointers), command file `gx.cmd` (`pause`, `resume`, `save <slot>`,
  `load <slot>`, `delete <slot>`, `rewind on|off|back|fwd`), status file
  `gx.state` (`paused`, `last`, `slots`, `rewind_frames`, `rewind_bytes`,
  `capture_us`, `guest_us`), VGS1 save format (build stamp + drive sector count
  checked), rewind ring (content-addressed 4 KB pages, 48 MB default ≈ 20–24 s
  at 1 s), save ≈ 96.5 MB, capture 30–55 ms per snapshot. Default ON in vPod
  Play / store games variety, OFF in regular vPod. Classic machine only
  (PP502x/Video reports `enabled=0`). macOS host side: `GamingExtras.swift`,
  `RunnerBridge.swift` env (`VPOD_GAMING_EXTRAS=1`, `VPOD_GAMING_DIR`,
  `VPOD_GAMING_GAME`), `Popovers.swift` toggle, `main.swift` menu rows.
- **Other hosts:** iOS/Android/Linux/Windows/Alpine have Get More/local game
  install and partial Play pieces; only Android has a `VpodPlay` scanner/request
  stager with tests. **Y1 (`platform/y1` @ `532d8d13`, VPOD-108):** no Play
  shelf, no `play-launcher` in its guest payload, no Gaming Extras runner
  (C06–C09, C13–C15 missing in `platform/y1/parity-status.json`); C24 USB
  passthrough implemented (raw-gadget on `musb-hdrc.1.auto`, §6). **Y2
  Iridium:** C24 implemented (raw-gadget
  bridge + disk passthrough); C15 partial. **Y2Reborn SDK:** C24 partial (usb
  hook mock tests pass, no device run); C15 implemented (usb-debug seeding).

### 2.3 Firmware bundling and store rules (schema 3)

`docs/BUNDLING.md` and `tools/bundle-policy.json` are the policy of record:

- Every vPod and vPod Play build carries the same firmware payload set
  (`reprise.bin`, `osos.bin`, RepriseOS `.rvx` set, Rockbox + forks, Classic
  firmware resource) plus preinstalled RepriseOS homebrew games (7 titles).
  Self-installed builds boot RepriseOS by default.
- **Store variants** (`macos/appstore`, `android/play`, `ios/appstore`) are
  Rockbox 4.0 stable (with forks) by default, ship the payload undisclosed,
  preinstall the homebrew set with Doom renamed Freedoom, carry **no**
  click-wheel catalogue and **no** click-wheel/`.ipg` packages; the RepriseOS
  guest appears only after the user imports a `reprise.bin` of their own.
  Store copy never mentions iPod/Apple/osos/2.0.5 (App Store strict, Play
  warns). **vPod Play store variants** use the `store-play` class:
  RepriseOS-first, homebrew catalogue on, click-wheel titles only from a
  user-provided file.
- `tools/check-bundle.py` runs on every finished artifact and fails the build
  on a mismatch; `tools/test-check-bundle.sh` is the offline test.
- The tension to resolve for §7: schema 3 relies on bundled Apple binaries
  being present-but-undisclosed in store builds; if store review disallows
  bundling Apple binaries at all, the store variant needs a genuinely
  Apple-free path (Rockbox + firmware-free game mode).

### 2.4 Self-update state

- `vpod-install-ctl` merges the RepriseOS extension catalogue, RepriseOS
  homebrew catalogue and vPod's own package catalogue; `--update-all` reloads/
  stages the catalogue only. macOS `vpod-drive-ctl update reprise` refreshes
  the RepriseOS body; `tools/vpod-update-ctl` (VPOD-87) has `reprise` and `own`
  channels with SHA-256, atomic swap and store-build refusal, wired on macOS.
  Other hosts lack the full "update RepriseOS build + extensions" path; there
  is no app-binary self-update yet.

## 3. Target UX: the game or vPod Play's own launch menu, never the iPod GUI

Owner direction (Ryan 2027-01-01 16:51Z via Captain): vPod Play is to be a
superior competitor to fliwheel, a Fliwheel-like experience where **users only
see the game or vPod Play's own launch menu, never the iPod GUI**. The iPod GUI
stays available as an explicit, off-by-default toggle ("Expose full firmware").

### 3.1 The rule

In a Play build, at every moment the screen shows exactly one of:

1. **vPod Play's own launch menu** (host-rendered shelf/list/settings/dialogs);
2. **the running game's 320×240 frame** (the guest compositor output while a
   game runs), presented on the hardware view;
3. a host-rendered transient state that belongs to Play's own UI (launching /
   "Starting <game>…", install progress, error toast, save/load/rewind
   overlay).

The RepriseOS boot sequence, main menu, Extras, Games list, Now Playing, lock
screen, restore/reboot notices and any other guest frame **must never be
presented** in a Play build unless the user has turned **Expose full firmware**
on. This is the same contract fliwheel gives its library UI (the device shows
the game; its iPod-style menus are the app's own drawing, not the firmware),
but vPod achieves it without ever drawing a fake iPod UI: Play's menu is the
host's own.

### 3.2 Surfaces and state machine

```text
Play menu ──(Play game)──▶ Booting (guest silent, frames gated)
                              │  play-launcher status: launched / row N
                              ▼
                         Launching (guest builds Games list, starts game)
                              │  FRAMEOUT_EVENT_GAME_LIFE 1  (or launcher "launched")
                              ▼
                         In game (hardware view shows game frames only)
                              │  GAME_LIFE 0  or  launcher status "exit"
                              ▼
                         Exiting (stop guest) ──▶ Play menu
```

- **Booting:** start the runner with the request already staged. Do not show
  the hardware view (or show only the Play UI). `frameArrived` while a request
  is pending must not present guest frames unless `exposeFirmware`.
- **Launching:** drive/await the launch (VPOD-99 extension; VPOD-33's
  `GameRuntime_RequestLaunch` route once settled). Show the game name and a
  progress state in Play's own UI; never show Extras > Games.
- **In game:** present the guest frame on the hardware view; host Now Playing
  on the OS; Gaming Extras (pause/save/load/rewind) available from host
  controls.
- **Exiting:** on `FRAMEOUT_EVENT_GAME_LIFE 0` or the launcher's `exit` status
  (written from `GamesService_ResetAfterGame`), stop the guest and return to
  the Play menu (refresh installed/catalogue state). If `exposeFirmware` is on,
  keep the guest running on the hardware view instead.
- **Failure (launch never reaches a game frame):** report the status line in
  the Play menu (`no-row`, `build-failed`, `svc-null`, `list-failed`,
  `no-game`, timeout) and return to the Play menu after stopping the guest.
  Never fall back to showing the guest menu.
- **Expose full firmware on/off while running:** on → show the hardware view
  with the guest's own UI; off → if no game is running, hide the hardware view
  and keep the guest running hidden (or stop it on exit); if a game is
  running, keep showing the game frame.

### 3.3 The launch menu (vPod Play's own UI)

Shared structure for every host (host-native widgets; same information
architecture):

- **Home — installed shelf:** cover art (`iTunesArtwork`/icon), title,
  publisher/developer, version, source (RepriseOS homebrew / click-wheel /
  imported file), last played / play count; one action to play; per-game
  options sheet: Play, Save states (quick + 8 slots with thumbnails; save /
  load / delete), Wheel mode (Press / Touch), Model/build when the bundle has
  more than one, Remove (with confirmation; never deletes saves silently).
- **Home — installable list:** one combined list (RepriseOS homebrew +
  click-wheel archive in direct builds; RepriseOS homebrew only in store
  builds; Apple-owned titles never shown), icon, name, developer, version,
  size, state (Get / Installed / Update), per-row progress (Staging →
  Applying → Restarting); **Install from File…** as the last row.
- **Search / sort / filter:** name search, sort by name / recently played /
  most played; filter by source (direct builds).
- **Settings (Play):** Gaming Extras (default ON), **Expose full firmware**
  (default OFF), controls (keyboard bindings, gamepad mapping, wheel turn
  step), housing/skin, haptics, phone/LAN page (web host), software update
  (RepriseOS + extensions + own packages; disabled in store builds), About.
- **Launch menu is not the iPod GUI:** no guest-drawn menus, no fake iPod
  chrome required; the hardware view (screen bezel + wheel/screen) appears
  only while a game runs. Where a host has no host window (Y1/Y2 on the
  device), the Play menu is the host front end's own screen (Iridium Quick
  Menu/Play rows) or an in-guest RepriseOS **Play** extension that lists games
  and launches them — still not the iPod's own Extras > Games GUI; choose per
  host and record it.

### 3.4 In-game overlay (host-rendered, never the iPod GUI)

A single host overlay (keyboard shortcut, controller Start, or hold/tap the
centre button) with: Resume; Pause; Save state… / Load state… (quick slot +
8 slots with thumbnails); Rewind (hold) and frame step back/forward; Fast
forward (2×/4×/8×/max); Wheel mode; Housing; Restart game; **Exit to Play
menu**. It is drawn by the host over the game frame; it never opens a guest
menu. The guest's own Exit (in-game menu → Exit, or `ResetAfterGame`) returns
to the Play menu through the launch contract.

### 3.5 Expose full firmware toggle

- Default OFF in every Play build; persisted per app
  (`vpod.play.exposeFirmware` on macOS). Label: **Expose full firmware**;
  one-line explanation: "Show the full iPod firmware (menus, music, settings)
  instead of only the game and the Play menu."
- Turning it on shows the hardware view with the guest's own RepriseOS UI
  (full vPod behaviour inside Play); turning it off returns to the Play menu
  (stopping the guest if no game is running).
- Regular (non-Play) vPod builds are unchanged: they show the full firmware
  by default.

### 3.6 Failure states and invariants

1. No guest frame is presented before `GAME_LIFE 1` (or the launcher's
   `launched` status) unless `exposeFirmware` is on.
2. No guest menu is ever presented on a launch failure; the Play menu shows
   the error and stops the guest.
3. Exit is driven by two independent signals: `FRAMEOUT_EVENT_GAME_LIFE 0`
   and the launcher's `exit` status; either returns to the Play menu.
4. Play never deletes saves or installed games without confirmation; state
   slots survive app restart and guest switch (per-game folder).
5. Store builds keep the Play menu Apple-free (no Apple-owned titles, no
   click-wheel catalogue; see §2.3 and §7).
6. Full vPod capability is never removed: the toggle exposes it, and regular
   builds keep it.

### 3.7 How to verify "never the iPod GUI"

- Add a Play-path check module (`tools/parity/checks/play-ux.sh` or similar):
  start the Play runner with a request, capture the frame stream/`frameout`
  events and assert that no guest frame is presented before the game-life
  event, and that after exit the hardware view is hidden and the Play menu is
  back. Capture screenshots of the Play menu, the game frame, the overlay and
  the toggle state.
- On a device (Y2/Y1), pair the frame/panel capture with a camera frame per
  AGENTS.md §0; label what was not observed.
- Scripted contract: shelf → launch → gameplay frame (N frames advancing) →
  exit → Play menu again, on every host that can run Play.

### 3.8 Per-host shape

| Host | Play menu surface | Game view | Expose full firmware |
| --- | --- | --- | --- |
| macOS | `VpodPlayHomeView` (AppKit) | hardware view (bezel + screen) | toggle in Play home/Settings |
| Web | Play tab (`app.js`) | canvas/device view | toggle in Play settings |
| Android | Play shelf activity/compose | full-screen guest frame | toggle in Play settings |
| iOS | Play shelf view | full-screen guest frame | toggle in Play settings |
| Linux / Windows / Alpine | host Play shelf/Quick Menu entry | guest frame in host window | toggle in Play settings |
| Y2 (Iridium) | Iridium Play rows / host front end | guest frame on panel | row in Play menu |
| Y1 (Nugget) | Iridium/Play rows or in-guest Play extension | guest frame on panel | row in Play menu |
| Y2Reborn SDK | app Play surface (`vpod-play`) | app guest frame | toggle in app Play settings |

## 4. Feature comparison

| Area | Fliewheel 1.4.0 | vPod / vPod Play today | vPod Play target |
| --- | --- | --- | --- |
| Execution | EAPP ARMv4T/ARMv5TE interpreter + HLE; plus 5.5G and nano 3G firmware machines | Full S5L8702 machine + ARM32/ARM64/x86-64 JIT with interpreter fallback | Full Classic machine, Performance + Accurate; firmware-free HLE mode only for store builds (§7) |
| Games supported | 63/63 5G, 49/49 nano builds reach gameplay (own tour) | Click-wheel bundles on the drive; Play launch path in lane (VPOD-33 launch crash open); no measured N/N | Measured per-title table for the catalogue on Classic; `play-launcher` as one contract |
| Game formats | Folders, `Games_RO`, `.ipg`, user FairPlay keys | Click-wheel zips, RepriseOS zips, `.ipg` local import; encrypted identity via guest `IC-Info.sidb` | Accept `.zip`/`.ipg`, installed `Reprise/Games`, `Games_RO`; `Manifest.plist`; no bundled keys |
| Firmware | 5.5G RetailOS 1.3 + nano 3G 1.1.3 entries (no guest audio / no nano sound); user supplies nano `osos` | RepriseOS/OSOS/Rockbox + forks bundled in direct builds; store payload undisclosed | Direct: full payload; store: Apple-free path per §7 |
| Launch menu | Own library + iPod-style menus (Games, Recently Played, Shuffle Games, Settings) | macOS shelf/list + web Play tab; other hosts partial | Shared Play launch menu on every host; never the iPod GUI (§3) |
| Catalogue / discovery | Local folders only; no online catalogue | Combined RepriseOS + click-wheel + own catalogues via `vpod-install-ctl`; web Add More | One combined catalogue + offline metadata JSON; search/filter/favourites/recent; progress + SHA-256 |
| Metadata assets | `iTunesArtwork`; thin library record | `Manifest.plist`, `iTunesArtwork`, `iTunesMetaData`; catalogue extracts name/version/publisher/release | Extract manifests/icons/splash/description; `metadata.json`; site page |
| Controls | Wheel press/touch, keyboard, controller, Android buttons/dual-screen, LAN phone | mac trackpad/wheel/keyboard; Android touch/keys; iOS touch; desktop wheel; controller incomplete | Keyboard/gamepad/touch/dual-screen/haptics; wheel touch mode per title; Y1/Y2 hardware wheel (§5) |
| Save states / rewind / FF | Quick + 8 slots with thumbnails; rewind ring; FF 2×/4×/8×/max; virtual clock | Gaming Extras in lane (pause/save/load/rewind, VGS1); no FF, no virtual clock | Shelf slots + thumbnails; rewind; FF; per-title touch defaults; docs on master |
| In-game overlay | Pause menu (resume, save/load, wheel, housing, restart, quit) | Host Now Playing + menu rows | Unified host overlay (§3.4) |
| Audio / music | Host audio events; music folders for games | Guest audio via host backends; real iTunesDB library | Keep full guest audio + library; host Now Playing every host |
| Saves | `.fliwheel-saves` per bundle; delete in sheet | Guest owns saves on drive | Save backup/delete/restore on the shelf; never destroy silently |
| Full iPod | None (only 5.5G/nano firmware entries) | RepriseOS/OSOS/Rockbox, music, photos, video, calendars, radio, USB, extensions | Keep as Expose full firmware; Play never removes it |
| Self-update | GitHub release; per-platform install/open | `vpod-update-ctl` macOS; partial elsewhere | All platforms: RepriseOS + extensions + own packages, digest-checked, atomic, rollback, store disabled; app self-update |
| USB / sync | USB/IP device 127.0.0.1:3241; iOpenPod; guest decrypts, decrypted copy kept | Real device-side passthrough (raw-gadget) + Linux disk mode; podium-usb/usbd/msc; see §6 | Real cable path on Y1/Y2; optional host-side USB/IP device; verified Finder/iTunes sync |
| Housings | White/black/nano colours/screen-only | Themes/colourways; no Play housing picker | Cosmetic housing picker in Play |
| Packaging | Tauri desktop/Android/iOS `.ipa` | Per-platform direct + store flavours; bundling checker | All targets built with payload (direct) or Apple-free store path (§7) |
| Agent hooks | `eapp --control` + `fliwheel-ctl` | `tools/parity` harness + runner hooks | Scripted Play path (shelf→launch→gameplay→exit) in parity harness |

## 5. Classy Y1/Y2 scrollwheel hardware research and vPod plan

Read from Classy `8f0832b` (source above) and vPod's wheel code. Classy is
GPL-3.0 and vPod's runner is GPL-2.0: what follows is hardware behaviour and
register facts only; no Classy code, table or constant table is copied.

### 5.1 The hardware and stock software

| | Y2 | Y1 |
| --- | --- | --- |
| Stock Android kernel | 3.4.67 (MT6582) | 3.4.5 (MT6572; Android 4.2) |
| Wheel controller | I²C **0x51** on bus 0; own 8051 firmware in the kernel as `spt511x_firmware`, driver `spt511x_*`, programming port `0-0060` | I²C **0x51** on bus 1; same `spt511x_*` driver family, programming port `1-0060` (Classy's Y1 modules call it `spt511x`; vPod's Y1 profile in `iridium-wheel-pad.h` says `APT32F1203 via /proc/y1_wheel_pads` and an `apt32f-wheel` IRQ handler — confirm against the board, §5.5 W2) |
| Touch pads round the ring | **15** (12° apart, 30 half-pad positions a turn) | **8** (22.5° apart, 16 half-pad positions a turn) |
| Pad geometry | Menu/Next/Play-Pause/Previous at pads 3.75/7.5/11.25/15(=0); a 12 o'clock tap centres on pad 4 | pad **2** at 12 o'clock (Menu zone = pads 1-2-3) |
| Stock registers the host can read | regs 0–8 (`20251218_b9cdb6ae`, 0xef3 B) or regs 0–10 (`20260810_74c50539`, 0xf58 B, + touch-threshold command: reg 9 = 1–3 for 3000/5000/7000, reg 10 = threshold now) | regs 0–6 only (`20231204_a32f5dd4`, 0xf79 B) — **no pad mask in stock** |
| Stock step keys | firmware emits step keys (rows); stock app's Classic mode uses them | same; Y1 step keys give 8 rows a turn |
| Internal angle | controller computes 0..199 a turn (0xff = no thumb) in normal mode only, used for its own step keys; pad p sits at p × 200 / 15 | not used |
| Sleep | chip sleeps when ring idle; kernel driver wakes it on the touch interrupt → "opened" does not mean "live" | stock test mode (reg 5 = 2) sleeps 3 s after the last touch |
| Stock `/proc` | `/proc/tpd_testAdcCh` in the stock instrumented driver: write 1/0 = test mode on/off (reg 5 ← 2/0); read = pad mask (`reg8 << 8 \| reg7`) | none |

**Test mode.** Writing reg 5 = 2 puts the controller into the mode the stock
instrumented driver uses. Reg 5 = 0 is normal (step keys), reg 5 = 1 is
sleep-now for the kernel's suspend. In test mode the controller stops sending
steps and, at each change of the mask, **repeats the last step key** (the Y2
does this; the Y1 keeps its step keys in test mode). The stock Y1 firmware
neither exposes the mask nor stays awake in test mode.

### 5.2 What Classy adds on top of stock (kernel modules + chip firmware patch)

Both are Linux 3.4 modules loaded with `insmod`, built against the stock
config in Docker (`tools/wheel_kmod/build.sh y1|y2`), shipped in the APK and
installed to `/system/lib/modules` by the Classy ROM (boot script from
`/system/etc/install-recovery.sh`) and by the app (`WheelModules.ensure()` at
each start, with root). No firmware file in the repo: the modules patch the
kernel's own `spt511x_firmware` image in memory and flash it through the
kernel's own update functions (`spt511x_asu_connect/unlock/chip_erase/
write_flash/read_flash/flash_verify/eeprom_read/write/erase/reboot_soft`,
`mt_set_gpio_out`), after checking the stock firmware CRC, tag and patched
bytes. The tag is erased first so a failed write is repaired by the kernel's
boot-time update; the modules always return `-EAGAIN` (one-shot).

- **`y1_wheelfw.ko`** (Y1; modes `probe|install|trial|stock`): three 8051 byte
  patches — I²C read limit regs 0–9 (was 0–6), a read helper returning the pad
  mask for regs 7/8 (RAM 0x3f/0x3e, built by the stock main loop from touch
  status at XDATA 0xc829–0xc830) and marker `0xa5` for reg 9, and reg 5 ≠ 1
  acts as awake (so test mode reg 5 = 2 keeps the chip awake). Classy firmware
  length 0xfa0, CRC checked against the stock `0xa32f5dd4` image; type A and
  type B (pre-2.0.0) share the same firmware and tag. `install` compares the
  flash first and writes nothing when the Classy firmware + stock tag are
  already there.
- **`y1_testadc.ko`**: creates `/proc/tpd_testAdcCh` (0666, same text as Y2)
  only when reg 9 = `0xa5` at load time; write `1`/`0` → reg 5 ← 2/0 (a failed
  write keeps the mode and returns an error); read → mask or "Not in test
  mode"; `/proc/tpd_y1_regs` (root) dumps regs 0–15. Calls the stock driver's
  `tpd_read_byte`/`tpd_write_byte` (I²C `1-0051`) so it shares the driver's
  client and mutex.
- **`y2_wheelfw.ko`** (Y2; two known stock kernels, picked by the tag in
  `spt511x_firmware_update`): patches the firmware to add, after the stock
  regs, a **marker**, the controller's own angle (0..199, 0xff = no thumb) and
  the low 16 bits of the 15 pad signals (high byte first); and makes test mode
  (reg 5 = 2) compute the angle too. `20251218`: marker reg 9 = `0xa6`, angle
  reg 10, pads regs 11–40. `20260810`: marker reg 11 = `0xa7`, angle reg 12,
  pads regs 13–42 (its own regs 9/10 are the touch threshold). CRC of the
  patched firmware is checked (`57813372` / `add6be8e`); on an unknown kernel
  or firmware it writes nothing.
- **`y2_wheelangle.ko`**: creates `/proc/tpd_wheelAngle` (0444) only when the
  kernel's Classy marker is present: read = angle `0..599` (clockwise; pad p
  at p × 40), or `-1` with no thumb. The controller's 200-step angle jumps
  6–8 steps (≈13°) at pad edges (it uses the strongest pad + 2 neighbours), so
  the module reads the strongest pad and two neighbours on each side from the
  pad-signal regs, subtracts a noise floor (400; rest ≈ ≤300, thumb ≈ 11000),
  and returns the weighted centre — even, 1.8° inside a pad, no edge jumps.
  `/proc/tpd_y2_regs` (root) dumps regs 0–15 and `classy 1|0`. Requires screen
  on (asleep controller returns 0xff); the kernel resets the controller when
  the screen goes on.

### 5.3 Classy's app-side wheel pipeline and measured timing

- **Sources:** `PadSource`/`WheelProc` reads `/proc/tpd_wheelAngle` when present
  (600 fine positions a turn, 20 per mask position) else `/proc/tpd_testAdcCh`
  mask (30 positions Y2 / 16 Y1); `WheelGeometry` (Y2: 15 pads, top 3.75,
  rows/turn `[9,10,15]` for Smooth/Quick/Fine, value positions 3, slop 2,
  jump 4; Y1: 8 pads, top 2.0, rows/turn `[8,8,16]`, value 2, slop 1, jump 2);
  `PadDecoder` maps a mask (one group of neighbouring pads, gap of one joins)
  to the ring centre; `PadFollower`/`PadTrack` dead band 1 position, lift
  after `LIFT_MS = 60`, jump limit 4 (Y2) / 2 (Y1), fast slide is not a lift.
- **Poll cadence:** 8 ms idle, 4 ms with a thumb (`IDLE_POLL_MS`/`TOUCH_POLL_MS`).
- **Timing guards measured on hardware (`PadWheel.kt`):** a ring button
  touches the pads up to ~100 ms before its key arrives, so **no move for the
  first `HOLD_MS = 120` ms** of a touch (or until it moves `SLOP_POSITIONS`);
  **drop moves for `AFTER_BUTTON_MS = 80` ms after a ring-button key release**
  (`BUTTON_MAX_MS = 3000` cap when the release never comes); **drop the last
  `LIFT_GUARD_MS = 40` ms of moves before a lift** (a lifting thumb rolls); one
  read with no pad is not a lift (`LIFT_MS = 60`); max 30 rows per batch after
  a main-thread stall; letter jump uses speed over a 160 ms window.
- **Test-mode guard (`TestModeGuard.kt`):** arm = write 0 then 1 (a write of 1
  alone does nothing on the Y2 kernel when its flag is already on); a step key
  with no pad in the mask in the previous `REAL_STEP_MS = 150` ms is a real
  step (the controller went back to steps after screen-on); check 60 ms after
  the key, at most one re-arm per `REARM_MIN_MS = 500`; **no arm and no pad
  poll for `SCREEN_ON_WAIT_MS = 1000` after screen-on** (arming while the Y2
  GPU/display wake up caused 3–14 s Mali GPU stalls and late keys); the Y1
  keeps its step keys in test mode, so `filterKey` drops the chip's repeated
  step keys while the thumb is on the pads (only from the `mtk-tpd` device).
- **Games (`WheelSensor.kt`):** same `PadSource`/follower; test mode on at
  game start, off at stop (a finger on the wheel lifts); 4 ms poll; step keys
  dropped; `GameKeys`: centre hold = app's Resume/Quit Game menu, top
  (Back) double-tap within 350 ms = game Menu, etc. On Y1 the app's games do
  not exist (Android 4.2); games on the Y2 run fliwheel's core inside the APK
  (`libfliwheel_android.so`, `FliwheelBridge.kt`), so Classy is not evidence
  that a real-OS host drives the Y2 wheel for games.
- **Wheel Mode UI:** Classic (step keys), Smooth (default), Quick, Fine (with
  the angle only), plus value/letter rings; the app shows pads only when the
  Classy firmware marker is present (`WheelModules`/`WheelProc`).

### 5.4 What vPod has today

- `firmware/poc/iridium-wheel-pad.h` (header-only, per front end): Y2 15 pads,
  30 positions a turn, top pad 4.0, `IWP_LIFT_MS = 60`, dead band 1, jump 4,
  max 4 turns/s, 15 quarter-positions a row = 8 rows/turn; opens the
  controller on I²C 0x51, writes reg 5 = 2 (test mode) on open and 0 on close,
  reads the frame at reg 0, mask in regs 7/8 (bit i = pad i clockwise); turns
  the mask into a ring position (0..119 guest wire positions), rows, down/lift
  and the guest touch packet (`@xx`/`&`); reads only, no firmware changes.
  Y1 profile under `-DIR_DEVICE_Y1_NUGGET=1`: 8 pads, 16 positions, top pad
  2.0, row pos 8, jump 3, and reads `/proc/y1_wheel_pads` (`sscanf("0x%x")`,
  write 1/0 on open/close) — the proc exists only in the Nugget kernel, not
  in `vpod-linux`.
- `firmware/poc/podium-emulator.c` `wheel_pad_poll()`: VPOD-54/80 fixes landed
  on `platform/iridium-y2` @ `fabb1d81` and `platform/y1` @ `532d8d13` (idle
  test-mode re-assert once a second on zero-mask frames; 4 ms cadence starts
  at once when a touch is seen at the idle probe); VPOD-108 added tests for
  both and the Y1 8-pad geometry test (`test-wheel-pad` runs both geometries;
  `test-y1-host.c` covers the Y1 profile and the no-Power-button Quick Menu
  chords).
- Y1 device profile (`origin/y1` `firmware/devices/y1_nugget/device.h`):
  `IR_DEV_WHEEL_PADS_PROC "/proc/y1_wheel_pads"`, `IR_DEV_HAS_WHEEL_I2C_PAD 0`,
  `IR_DEV_HAS_RAW_GADGET 1`, no Power/Volume keys, 480×360 panel.
- No host test exercises the Y2 fine angle or Classy-style timing guards; no
  wheel capability report on the Play shelf; Y1 proc format and physical
  orientation are unverified on hardware.

### 5.5 Gap list and plan (W1–W12)

Priorities: **P0** blocks a real-hardware wheel/Play claim, **P1** closes a
measured gap, **P2** optional. Owners are suggestions; the Captain names them.

| # | Step | Owner (suggestion) | Done when | Pri |
| --- | --- | --- | --- | --- |
| W1 | **Y1 pad source:** document the Nugget kernel's `/proc/y1_wheel_pads` protocol (text format, write 1/0 meaning, producer, which driver binds the chip) in-tree and add a host test that feeds a synthetic mask through the Y1 geometry; if no in-tree producer exists, add a small module the way Classy does (fresh implementation from register facts) | norocoral (`origin/y1`) + VPOD-80/VPOD-54 | doc line + synthetic-mask host test | P0 |
| W2 | **Y1 controller identity:** Classy's Y1 modules call the driver `spt511x_*` (same family as Y2); our Y1 profile (`iridium-wheel-pad.h` under `IR_DEVICE_Y1_NUGGET`) says `APT32F1203 via /proc/y1_wheel_pads` and an `apt32f-wheel` IRQ handler. Read the Nugget driver source or Y1 registers and record which register map applies | norocoral / VPOD-54 (read-only) | note in `iridium-wheel-pad.h` naming the chip and register read | P1 |
| W3 | **Adopt Classy's measured timing guards** in `iwp_read`/`wheel_pad_poll`: 120 ms hold after touch start, 80 ms drop after ring-button release (3 s cap), 40 ms lift guard, one empty read is not a lift, dead band/jump per geometry | VPOD-54/VPOD-80 (Y2 first, then Y1) | synthetic mask-sequence tests for each guard; no regression in `test-wheel-pad` | P1 |
| W4 | **Step-key filtering in test mode:** drop the chip's repeated step key while the thumb is on the pads (Y2 repeats at each mask change; Y1 keeps emitting steps) | Y1 host owner + VPOD-54 | a Y1/Y2 run shows no double row per mask change | P1 |
| W5 | **Re-arm on real step key:** re-assert test mode when a step key arrives with an empty mask (arm = write 0 then 1; at most once per 500 ms; no arm/poll for 1 s after screen-on to avoid the measured Y2 GPU stall) | VPOD-54 | test: step key + empty mask ⇒ test mode re-asserted; screen-on wait covered | P1 |
| W6 | **Y1 kernel decision:** support the Y1 only on Nugget 6.18 (where `/proc/y1_wheel_pads` exists), or also on stock Android 4.2 (3.4.5), where there is no pad mask without a chip-firmware patch + module (Classy's model). A chip patch is a flash operation on the wheel controller: vPod's rule is never flash the player's controllers without explicit owner approval | Captain / owner decision, then VPOD-54 | one sentence in the Y1 doc + a lane or explicit "not now" | P1 (decision) |
| W7 | **Y1 8-pad geometry test** (already landed by VPOD-108 on `platform/y1` @ `532d8d13`: both geometries in `test-wheel-pad`) — carry to `y1`/master when synced | VPOD-80/108 | test passes with and without `-DIR_DEVICE_Y1_NUGGET=1` | done on platform/y1 |
| W8 | **Optional fine angle on Y2 (600 steps/turn):** requires patching the controller's 8051 firmware (Classy's route, opt-in module, kernel flash functions) — risky and needs owner approval. Cheaper fallback: interpolate/smooth the 30-position mask (dead-band + sub-position weighting) and measure whether menus feel better before committing to a chip patch | VPOD-54 if owner wants it | measured comparison (positions/turn vs accidental rows) first | P2 |
| W9 | **Wheel capability report** for the Play shelf: wheel kind (touch pads / steps only / angle), geometry (pads, positions, rows/turn), and whether test mode is live; mirrors Classy's Wheel Mode labels | Play shelf owner (VPOD-97/99) + wheel lane | shelf/Play menu shows the wheel kind on Y1/Y2 hosts | P2 |
| W10 | **Y2/Y1 hardware run evidence:** wheel/buttons/touch rows on the real Y2 (paired with the real Classic per AGENTS.md §0 for GUI) and Y1; device checks stay `skip` until then | VPOD-54/VPOD-80 | JSON rows with device evidence or explicit blocked note | P1 |
| W11 | **Play touch-mode defaults:** per-title touch wheel for the four titles that read finger position (same list as fliwheel's `games.toml`), and verify the guest receives `@xx`/`&` through the real-OS path | Play shelf owner + VPOD-52 | per-title table with trace evidence | P1 |
| W12 | **Keep Classy's game convention out:** Classy's 96-detents/8-bit CCW angle is for its HLE core; vPod's guest takes the real touch packet — no work, only do not regress it | — | — | — |

### 5.6 Licence and risk boundary

- Classy is GPL-3.0; the vPod runner is GPL-2.0. Do not copy Classy code,
  tables or constants into vPod files. Register facts and measured timings may
  inform a fresh implementation; a vPod module would be written fresh and
  carry its own licence/notice.
- Classy's modules flash the wheel controller's 8051 firmware through the
  kernel's flash functions. vPod's standing rules forbid flashing the Y2
  without owner approval; W8/W6 must stay opt-in and never part of the default
  path.
- Y2 chip firmware versions are matched by CRC; a new stock firmware (e.g. a
  future Y2/Y1 update) must be treated as unknown and the wheel must fall back
  to the step keys, never guess.

## 6. USB: fliwheel's USB/IP device vs vPod's Y1/Y2 passthrough

### 6.1 Fliwheel 1.4.0 USB/IP implementation

- **Where:** `runtime/src/usbip.rs` (USB/IP protocol 1.1.1 server, ~360 lines),
  `runtime/src/ipod_usb.rs` (Bulk-Only Transport mass-storage device model,
  ~530 lines), `runtime/src/server.rs` `UsbExports`/`Lent`/`UsbIpod`
  (lines ~1384–1610). Started when the app runs unless `FLIWHEEL_USBIP=off`;
  default `127.0.0.1:3241` (3240 is often taken by usbipd-win).
- **Protocol:** one TCP connection lists exports (`OP_REQ_DEVLIST` 0x8005 /
  `OP_REP_DEVLIST` 0x0005) or imports one (`OP_REQ_IMPORT` 0x8003 /
  `OP_REP_IMPORT` 0x0003), then carries URBs (`CMD_SUBMIT` 1, `CMD_UNLINK` 2,
  `RET_SUBMIT` 3, `RET_UNLINK` 4) until detach/socket close. Big-endian;
  312-byte `usbip_usb_device` record with path `/sys/devices/fliwheel/<busid>`,
  busid, bus/dev numbers, speed (high = 3), VID/PID, bcdDevice, class,
  configuration(s), interface count. Devices answer synchronously; a bulk IN
  with nothing yet is queued and retried after each OUT in submission order;
  unlink returns `-ECONNRESET`; stall is `-EPIPE`; isochronous URBs get
  `-EPIPE`.
- **Exports:** two emulated iPods while the `firmware` setting is on and their
  drive exists: **iPod 5.5G** on busid `1-2` (`05ac:1209`, block 512,
  SysInfoExtended `ipod5.5g-SysInfoExtended.plist`, serial from the machine
  identity) and **iPod nano 3G** on busid `1-1` (`05ac:1262`, block from
  `n3g::mkdisk::BLOCK`, serial suffix `Y0R`, SysInfoExtended
  `nano3g-SysInfoExtended.plist`, serial/guid from its drive).
- **Device model (`IpodDisk`):** USB descriptors: vendor `Apple Inc.`,
  product `iPod`/`iPod nano`, serial = GUID hex; one configuration, one
  interface class 8 (mass storage) subclass 6 (SCSI) protocol 0x50, bulk IN
  `0x81` / OUT `0x02`, max packet 512, bMaxPower 250 (500 mA). SCSI commands:
  TEST UNIT READY / several no-ops, REQUEST SENSE, INQUIRY (standard
  `Apple   ` / `iPod            ` / `1.62`; EVPD pages 0x00, 0x80 serial,
  0x83 GUID descriptor, 0xC0 list of 0xC2..0xFF pages, 0xC2..0xFF =
  SysInfoExtended split into 248-byte chunks), READ CAPACITY(10)/(16),
  MODE SENSE, READ(10)/(16) (≤ 16 MiB), WRITE(10)/(16) to the drive image,
  READ BUFFER (vendor channel), START STOP UNIT with LoEj/Start → `ejected`
  (all further commands except INQUIRY/REQUEST SENSE fail NOT PRESENT);
  WRITE BUFFER/MODE SELECT data is drained and accepted.
- **Lifecycle:** importing a busid calls `lend_to_usb` (stops/pauses the
  running firmware session, parks it), opens the drive image as `IpodDisk`,
  and wraps it in `Lent`; `START STOP UNIT` eject or dropping the connection
  gives the drive back (`back_from_usb`) and pushes a `{"a":"usb","on":false}`
  event; the firmware then boots afresh. The computer attaches with
  **usbip-win2** on Windows (`usbip --tcp-port 3241 attach -r 127.0.0.1 -b 1-2`,
  `-b 1-1` for nano) or Linux `vhci-hcd` (`usbip attach ...`); macOS has no
  native client (same limitation as vPod's USB/IP runbook).
- **Sync flow:** iOpenPod (2.1+) sees a real iPod identity and pushes games
  (encrypted); the guest firmware decrypts them and fliwheel keeps the
  decrypted copy in a `From the iPod` folder (`unlocked.rs`, `KEPT_DIR`) for
  the library.
- **What it is not:** no USB controller model, no guest USB stack, no cable,
  no USB/IP *device* controller (`usbip-vudc`) involved; it is a userspace TCP
  device that parses SCSI itself.

### 6.2 vPod's Y1/Y2 USB passthrough path

- **Device side (Y2, and Y1 per its device profile):** the guest's own USB
  stack owns the player's real UDC through `/dev/raw-gadget` (`raw_gadget.ko`;
  Y1 `IR_DEV_HAS_RAW_GADGET 1` on `musb-hdrc.1.auto`). `firmware/runner/usb_bridge.c`
  takes `/dev/raw-gadget`, raises the guest's cable sense lines, and forwards
  control, bulk and interrupt transfers and bus resets to the guest's
  controller model (`dev_arc.c` for the Y2/Video controller; `dev_dwc2.c` /
  `usb_classic.c` for the Classic's DWC2 + LUN). It does not parse SCSI/HID/
  audio: the guest answers INQUIRY EVPD 0xC0/0xC2+, Apple vendor request 0x40,
  etc. itself. Endpoints are remapped onto the board's fixed endpoints
  (packet size clamped); an interface the controller cannot serve is removed
  whole and `wTotalLength`/`bNumInterfaces` rewritten; a function the guest
  did not declare is never added.
- **One owner (`podium-port`):** `/run/podium-usb.owner` =
  `owner=guest|linux|free, mode=..., pid=..., since=...`; a guest claim is live
  only while its pid exists; a guest may not take the port while the drive is
  exported (disk mode); Linux may not claim while a guest owns the port or
  `/run/podium-usb-bridge` exists; `linux-pause` stops MTP/USB-network/SCSI
  responders for the session and `linux-resume` starts back only what it
  stopped. A running guest keeps the port until it leaves; the two deliberate
  handovers are Quick Menu **Connect to computer** and
  `/data/podium/usb-linux-disk`.
- **Disk mode / fallback:** `podium-usbd` stops the guest and gives the
  computer the drive when the guest does not answer within 45 s or resets in a
  loop, or on the owner's request: Linux configfs gadget (`y2`, mass storage
  `mass_storage.vpod`) or the userspace FunctionFS responder `podium-msc`
  (Apple INQUIRY + EVPD pages from `/data/podium/checkpoint.xml`, block I/O,
  write protection, host eject tracking `START STOP UNIT`). `podium-usb`
  exports the disk as an iPod (Apple IDs, SCSI identity, SysInfoExtended,
  identity profiles `video`/`video55`/`photo`/`classic6`/`classic7`/`nano3`/
  `nano4`/`nano5`), with 4096-byte FAT sectors matching the guest LUN's
  4096-byte logical blocks (macOS rejects 512-byte FAT on that LUN).
  `podium-drive host-format-repair` restores the firmware partition after
  host writes.
- **Roles (`usb_role.c`):** BC1.1 classification via
  `/sys/class/power_supply/y2-usb-presence/usb_type` (`SDP`/`CDP` = data host;
  `DCP`/`APPLE_BRICK_ID` = charge-only; `UNKNOWN` during detection); the
  connector role machine withdraws the simulated iAP accessory and quiets the
  iAP link before the bridge starts. Presentation modes: `computer`, `charge`,
  `dock`, `serial`, `audio` (`/data/podium/usb-present`; Quick Menu > USB
  settings).
- **Y2Reborn / Y2Linux app SDK:** `platform/y2reborn-sdk/vpod-y2reborn-usb-hook`
  (`status|check|passthrough|release`): claims the port via `podium-port`,
  `linux-pause`, saves and clears the configfs gadget `UDC` (`/run/podium-usb.udc`),
  creates `/run/podium-usb-bridge`; release removes the request, releases the
  port, resumes Linux and restores the UDC. `check` requires `podium-port`,
  raw-gadget node/module and `podium-port check guest`. Mock tests pass
  (`test-y2reborn-sdk.sh`), no device run; raw-gadget is not an SDK permission
  (Phase A full-access app only).
- **USB/IP on the player:** `firmware/poc/usbip/usbip-export.sh` exports a
  file-backed LUN gadget on `usbip-vudc.0` with `usbipd --device` (port 3240).
  `docs/USB-IP-LINK.md` / `USB-MATRIX-NOTES.md` record that the shipped
  usbip 2.0 build has **no vUDC serving code** (`usbip list -l --device`
  lists nothing; `usbip bind -b usbip-vudc.0` fails) — the player-side vUDC
  path is a dead end in that userspace. The working bulk path is a
  `dummy_hcd` gadget exported from a Linux box and attached by the player
  (measured 2.72 MB/s, 2026-12-05), not hardware.
- **Evidence (2026-12-04/05):** Y2 on a Linux host as `05ac:1209` busid
  `7-1.1`, serial `000A2709203608FA`; `/dev/sdb3` HFS+ checked OK; iTunesDB
  parsed; **no iTunes/Finder sync observed yet**. On the device: a Mac
  enumerated the retail guest's APM, mounted, wrote and ejected its HFS+
  volume (2026-12-04); `diskutil mount disk5s3` → `/Volumes/IPOD` with a
  small write/readback and `diskutil eject`; INQUIRY, TEST UNIT READY, READ
  CAPACITY, one-block READ(10) and MODE SENSE served. Open: guest USB stack
  init without a real cable event, disk-mode handover, UDC re-enumeration
  host recovery, Finder/iTunes database sync, large write.

### 6.3 Comparison

| | Fliwheel USB/IP | vPod Y1/Y2 passthrough |
| --- | --- | --- |
| Where the device lives | Userspace TCP server on the host (`127.0.0.1:3241`), USB/IP 1.1.1 | Real USB device controller on the player via raw-gadget |
| Who answers the host | Fliwheel's `IpodDisk` SCSI parser | The guest firmware's own USB stack (or `podium-msc` Linux fallback) |
| Identity source | SysInfoExtended templates + GUID/serial from drive/boot ROM | Guest's own descriptors, INQUIRY EVPD, Apple vendor channel; Linux profiles for disk mode |
| Hardware needed | None (cable not needed) | Player on a real cable; host USB/IP client only over network |
| Cable-free sync | Yes over TCP (Windows usbip-win2 / Linux vhci-hcd; no native macOS client) | USB/IP export on the player is dead in the current usbip build; host-side USB/IP device is not implemented |
| Disk-mode fallback | Not needed (device is always the disk) | Yes: Linux gadget / `podium-msc` after 45 s or on request |
| Guest USB stack exercised | No | Yes — the point of the design; it is also why the Y2/Y1 need the raw-gadget bridge |
| What the host sees | iPod (Apple IDs + SCSI + SysInfoExtended) | iPod retail guest (or Rockbox/fork) exactly as the firmware presents it |
| Maturity / evidence | 1.4.0, code + unit tests for the USB/IP session | Device: mount/write/readback/eject on macOS; no full iTunes/Finder sync yet; Y1/Y2Reborn no device run |

### 6.4 What Y1/Y2 USB passthrough needs to work as expected (U1–U12)

| # | Gap / step | Owner (suggestion) | Done when | Pri |
| --- | --- | --- | --- | --- |
| U1 | **Y1 device run:** confirm raw-gadget on Nugget 6.18 (`/dev/raw-gadget`, `musb-hdrc.1.auto`), `podium-port`/`podium-usbd` presence, and that `podium-emulator` runs `usb_bridge_poll()` on the Y1 profile | Y1 host owner (norocoral) + VPOD-54 | Y1 enumerates on a host as its guest presents it (log/camera evidence) | P0 |
| U2 | **Y2Reborn app path:** raw-gadget is not an SDK permission — ship Phase A full-access app or ask upstream; wire `vpod-y2reborn-usb-hook passthrough/release` into the launcher; verify MTP + USB network return after release | Y2Reborn SDK lane | device run: guest owns port, host sees iPod; MTP/SSH return on release | P1 |
| U3 | **Real sync proof:** Finder/iTunes/Apple Devices (Mac) and Rhythmbox/gtkpod (Linux) sync a track to the Y2 guest over the cable; large write; database update; eject → guest usable again | USB lane + VPOD-54 | sync observed on both hosts with capture/log | P0 |
| U4 | **Guest USB stack init without a real cable event** (open question in USB-BRIDGE §9): the model raises connect pin + PORTSC/USBSTS together; verify a cold boot with the cable already attached | VPOD-54 | log shows enumeration on cold plug | P1 |
| U5 | **Disk-mode handover:** while the guest owns the port its own SCSI serves the disk; Linux mass storage must stay out of the same partition; verify handover both ways without host-visible re-enumeration failure | USB lane | test-usb / device run passes | P1 |
| U6 | **UDC re-enumeration recovery:** handing the UDC between raw-gadget and the configfs gadget without a re-enumeration the host cannot recover from | Y2Reborn/USB lane | host re-attaches after guest→Linux→guest cycle | P1 |
| U7 | **Identity channels:** confirm the guest answers INQUIRY EVPD 0xC0/0xC2+ and Apple vendor 0x40 itself (SysInfoExtended), compare with libgpod's reader; keep Linux profiles consistent for disk mode | VPOD-54 | Mac lists iPod in Finder/Music, not just an HFS+ disk | P0 |
| U8 | **4096-byte sector consistency:** keep FAT/logical-block alignment (macOS rejects 512-byte FAT on a 4096-byte LUN); document per-host expectations vs fliwheel's 512/2048 block choices | USB lane | host matrix rows pass on macOS/Linux/Windows | P1 |
| U9 | **Do not chase `usbip-vudc` on the player** (dead in that usbip 2.0 build). If cable-free sync is wanted, implement a **host-side USB/IP device** (the fliwheel model) backed by the vPod drive image or `podium-msc`-style identity; it needs no guest USB stack and works while no guest runs | USB lane + desktop lanes | host-side USB/IP device lists/attaches and syncs with iOpenPod | P2 |
| U10 | **Mac client limitation:** macOS has no native USB/IP client (`usbipd-mac` can only share unbound devices); document the supported paths (cable, Linux/Windows client, SSH tunnel) so nobody promises Mac-over-USB/IP | USB lane | note in `docs/USB-TRANSPORTS.md` | P2 |
| U11 | **Play-mode USB:** in Play, USB-debug seeding keeps Debugging on / Disk Mode off (VPOD-99); when a computer is attached during a game, decide the rule (guest owns the port; do not paint the iPod "Connected" screen in Play unless Expose full firmware is on) and test it | Play shelf + USB lane | Play run with cable attached: game keeps running or Play shows a clear status, no iPod GUI | P1 |
| U12 | **Verification automation:** extend `tools/usb-trace.py` / `test-usb-*` and the parity harness with Y1/Y2 USB rows; keep `usb_bridge` host tests; add the Play-path cable case | VPOD-49/54 | parity matrix rows for Y1/Y2 USB with evidence | P1 |

## 7. Firmware-free game mode: vPod Play Lite (fliwheel/Classy-style)

### 7.1 Why it exists

Store builds today (schema 3) carry the Classic payload **undisclosed** and
unlock RepriseOS only after the user imports a `reprise.bin`. That works for
the current policy, but if App Store / Play Store review disallows bundling
Apple binaries at all — or a target cannot legally ship them — vPod Play needs
a path that runs click-wheel games **without any Apple firmware**. Fliwheel and
Classy already do exactly that: a high-level EAPP runner (fliwheel's core,
embedded in Classy's APK as `libfliwheel_android.so` on the Y2) runs a game's
own executable and stands in for the iPod game runtime. That is the
"firmware-free game running approach" to add as an alternative Play mode.

### 7.2 What it is

A second execution mode inside vPod Play, selected when no firmware guest is
available or the build forbids Apple binaries:

- Input: an unencrypted click-wheel bundle (folder/`Games_RO`/`.ipg`/zip) from
  the user (archive titles are unencrypted; FairPlay-encrypted titles need
  user-supplied keys, never bundled).
- Machine: the EAPP image (`eapp` header, code/data, import tables,
  trampolines) on an ARMv4T/ARMv5TE CPU with HLE traps for the iPod game
  framework (files/saves, GLES fixed-function → host GL or software
  rasterizer, audio descriptors → host audio, click wheel press/touch, music
  library, timers).
- UX: the same Play launch menu (§3), same shelf/catalogue metadata/save-state
  and rewind/fast-forward controls; the running game is a 320×240 frame in the
  hardware view; no guest firmware, no iPod GUI.
- What it does **not** cover: RepriseOS homebrew games (they target the
  RepriseOS guest API, not the classic EAPP runtime) and full vPod features
  (music/photos/video/calendar/radio/USB/extensions). Those still need the
  RepriseOS guest (direct builds bundle it; store builds unlock it with the
  user's `reprise.bin`).

### 7.3 Options and recommendation

| Option | What | Licence | Effort | Risk |
| --- | --- | --- | --- | --- |
| **A. Separate GPL-3.0 game runtime component** | Ship a fliwheel-derived (or forked) game runner as a **separate** GPL-3.0 program/library launched by Play only in the firmware-free mode; keep the GPL-2.0 vPod runner untouched; publish its source and notices per GPL-3.0 | fliwheel core/runtime GPL-3.0-or-later; keep as separate work, never linked into the GPL-2.0 runner binary; update `licenses/THIRD-PARTY.md` and credits | M (integrate + package + UI contract) | GPL-3.0 obligations (source offer, notices); fliwheel's per-title defaults and FairPlay key handling; two emulators in one product |
| **B. Clean-room HLE inside vPod (GPL-2.0)** | Implement a minimal EAPP HLE in vPod: reuse the runner's ARM JIT for guest code, host GL/software rasterizer, audio, files, input; no fliwheel code | GPL-2.0 | L–XL (fliwheel's eapp module alone is ~15k lines + GL/rasterizer; per-title compatibility work) | Longest path to 63/63; duplicate of work already done in fliwheel |
| **C. Hybrid** | Start with A for the store/Apple-free mode (fast, proven 63/63 + 49/49 coverage); invest in B only for parts where vPod's JIT/host audio gives a measurable win, or if GPL-3.0 is unacceptable for the product | mixed, kept in separate binaries/modules | M then optional L | must keep the boundary clean (separate process/module, no mixed binary) |

**Recommendation:** Option **C** — ship Option A as the store/Apple-free
"Play Lite" runtime first (it already reaches real gameplay for 63 5G + 49
nano builds per fliwheel's own tour and runs in Classy on the Y2), keep it a
separate GPL-3.0 component with clear notices, and only consider clean-room B
for specific gaps (JIT speed, host audio, save states integration) with the
owner's licence decision. Do not bundle keys or Apple binaries in any variant.

### 7.4 Scope, phases and acceptance

| # | Step | Owner (suggestion) | Done when | Pri |
| --- | --- | --- | --- | --- |
| L1 | **Spike:** run one unencrypted archive title through a firmware-free HLE runtime on macOS and on the Y2 (host-side), from a Play shelf request; capture frames + input | Play Lite lane (new) | game frame advances from the Play menu with no firmware loaded | P0 |
| L2 | **Coverage tour:** run the unencrypted click-wheel catalogue (excluding Apple-owned titles) through the Lite runtime; publish a per-title table like fliwheel's | Play Lite lane + VPOD-55 | N/N measured table with frames captured | P0 |
| L3 | **Contract:** the Lite runtime speaks the same Play contract (request → running → exit, status lines) and shares the shelf/metadata/save-state UX; per-game wheel mode (Press/Touch) and save management | Play shelf owners | same shelf works with either engine; no iPod GUI | P1 |
| L4 | **Store variant policy:** add a store class (`store-play-lite` or schema 4) that carries **no** Apple firmware at all: Rockbox (GPL) + Lite runtime + homebrew catalogue only if a guest is unlocked by the user; `tools/check-bundle.py` forbids `reprise.bin`/`osos.bin`/Apple-owned titles/catalogues in it; update `docs/BUNDLING.md`, `tools/test-check-bundle.sh` | VPOD-96 + release lanes | check-bundle passes a Lite bundle and refuses Apple payload in it | P0 (if store policy requires) |
| L5 | **Licence/notices:** GPL-3.0 source offer for the Lite component, `licenses/THIRD-PARTY.md`, credits page, no reference names in product docs (AGENTS.md §1) | release lanes + owner approval | notices shipped; source available | P0 |
| L6 | **Controls/hardware:** wheel/buttons/touch on every host for the Lite engine (Y1/Y2 hardware wheel per §5; desktop keyboard/gamepad; Android/iOS touch) | Play Lite + wheel lanes | input trace per host | P1 |
| L7 | **Gaming Extras in Lite mode:** pause, save states (quick + 8 slots with thumbnails), rewind, fast-forward — fliwheel has all four for its HLE engine; align the shelf UX | Gaming Extras + Play Lite | shelf actions work in Lite mode | P1 |
| L8 | **Decide default engine per variant:** direct = RepriseOS guest; store = Lite runtime for click-wheel games + Rockbox player; user-imported `reprise.bin` unlocks the RepriseOS guest (homebrew + full vPod) | Captain/owner | one paragraph in `docs/BUNDLING.md` + build scripts | P1 (decision) |

### 7.5 Risks and boundaries

- **DRM/redistribution:** no keys, no purchased games, no Apple-owned titles
  in any build; click-wheel archive in direct builds only (store lists none);
  encrypted titles need the user's own keys. Preserve the preservation
  project's rules.
- **Licence:** fliwheel core/runtime GPL-3.0-or-later, Classy GPL-3.0, vPod
  runner GPL-2.0; keep the Lite component a separate GPL-3.0 work with source
  and notices; never mix it into the GPL-2.0 runner binary without a licence
  decision from the owner.
- **Two engines:** keep one Play contract/shelf; never fork the machine
  (`firmware/runner`) — Lite is a separate engine behind the same contract.
- **Store review:** Apple-free means no `reprise.bin`/`osos.bin`, no Apple
  IDs/names in metadata or UI; `check-bundle.py` enforces it.

## 8. Concrete plan

### Phase 0 — Preserve and measure

1. Record a baseline matrix of each host's current Play/update support, build
   artifact contents and tests. Keep evidence per target; never treat one
   target's build as proof for another.
2. Keep `firmware/runner` as the only Classic machine. Hosts add Play UI,
   metadata, catalogue, update and lifecycle adapters only.
3. Land the uncommitted Play/Gaming Extras work on master + `vpod-port`
   (VPOD-100 docs, VPOD-99 launcher, VPOD-33 launch fix) so every lane builds
   on the same contract.

### Phase 1 — Game metadata, manifests, icons and preservation page

1. Extraction tool for every repository click-wheel zip: `Manifest.plist`,
   `iTunesMetaData`, `iTunesArtwork`/splash → files alongside the zips
   (`manifests/`, `icons/`, `splash/`) + `metadata.json` keyed by GUID.
2. Keep `catalog-clickwheel.tsv` compatible; richer fields in `metadata.json`.
3. GitHub Pages page for the Click Wheel Games Preservation Project from the
   repo zips/metadata; link it from the Games page/site nav.
4. Bundle `metadata.json` + icons in sideload builds; store builds bundle no
   game data.

### Phase 2 — Shared Play contract and catalogue

1. One metadata schema + one launch contract for every host: scan installed
   bundles; launch = stage `play-launcher.rvx` + request; leave = stop guest
   and return to the Play menu; status/error lines surfaced in Play's UI.
2. Every sideload host ships `play-launcher.rvx` (and `play-usb-debug.rvx` for
   Play); inert without a request file.
3. Share catalogue parsing/filtering (click-wheel, RepriseOS homebrew,
   extensions) and row metadata; keep `vpod-install-ctl` CLI compatibility;
   offline seed for bundled metadata.
4. Expose game detail fields everywhere (icon/art, splash, name, version, GUID,
   developer/publisher, release date, description, platform chips,
   installed/update state).

### Phase 3 — Target UX (never the iPod GUI)

1. Implement the §3 state machine on macOS (`VpodPlay.swift`), then Web,
   Android, iOS, Linux, Windows, Alpine, Y2/Y1 and Y2Reborn: silent boot,
   hardware view only on `GAME_LIFE 1`, exit on `GAME_LIFE 0` or launcher
   `exit`, failure → Play menu, `Expose full firmware` default off.
2. Play launch menu (installed shelf + installable list + per-game sheet +
   Play settings) per §3.3; in-game overlay per §3.4.
3. Add the Play-path parity check (no guest frame before game life; shelf →
   launch → gameplay → exit) and capture menu/game/overlay/toggle screenshots.

### Phase 4 — vPod Play on every platform

- **macOS:** `VpodPlay.swift` already has the shelf/list; add metadata,
  description/splash, search/filter, save slots/thumbnails, controller input,
  clearer Add More, bundle metadata + launcher in both flavours, fix
  `build.sh` so `VPOD_PLAY=1` + `VPOD_STORE_BUILD=1` combine, unique app
  names/IDs.
- **iOS:** Play mode/shelf (UIKit/SwiftUI), icons/metadata, combined catalogue,
  local `.zip`/`.ipg` install, request staging, return to shelf, store-build
  manual import only, keep full Classic mode + touch wheel.
- **Android:** Play shelf (adaptive layout), icons/metadata, combined catalogue,
  local zip install, request, return to shelf, hardware keys/gamepad/circular
  wheel; store flavour hides online catalogue, local import only.
- **Linux / Alpine:** Play shelf in the GTK/SDL host and/or `--play`/Quick Menu
  entry; keep Quick Menu full-vPod access.
- **Windows:** mirror the Linux/desktop Play shelf in the Win32 host; store
  manual-only.
- **Web:** enrich the Play tab with `metadata.json`/splash/description,
  combined offline catalogue, Add More progress/errors for folder drives.
- **Y2 / Iridium / Y2Reborn:** surface Play rows/shelf in the Iridium menu/app
  (self-installed targets keep bundled firmware); Y1: Play rows or in-guest
  Play extension once `play-launcher` is in the Y1 guest payload.

### Phase 5 — Gaming Extras parity (save states, rewind, fast-forward)

1. Land the runner half + `docs/GAMING-EXTRAS.md` on master (VPOD-103 A1).
2. Shelf-visible save slots: quick + 8 named slots per game, thumbnails,
   save/load/delete; state format tests; keep VGS1 ~96.5 MB in mind for disk
   space (surface free-space errors).
3. Fast-forward for the Classic guest (2×/4×/8×/max) and virtual-clock
   determinism where feasible; measure fps vs 1×, no audio claim without a
   capture.
4. Pause/rewind/FF controls in the §3.4 overlay on every host; Y1/Y2 menu rows.
5. Per-title touch-wheel defaults (4 titles) and trace evidence.

### Phase 6 — Y1/Y2 scrollwheel (W1–W12)

1. W1/W2 Y1 pad source + controller identity; W3 timing guards; W4 step-key
   filtering; W5 re-arm rule; W6 Y1 kernel decision; W8 optional fine angle;
   W9 capability report; W10 device evidence; W11 touch defaults.
2. Keep Classy's licence boundary: fresh implementation from register facts,
   no code copied, no controller flashing without owner approval.

### Phase 7 — USB (U1–U12)

1. Y1 device run, Y2Reborn app hook wiring, real sync proof (Finder/iTunes/
   Linux), guest init without cable event, disk-mode handover, UDC
   re-enumeration, identity channels, sector-size consistency.
2. Optional host-side USB/IP device (fliwheel model) only if cable-free sync
   is wanted; do not chase `usbip-vudc` on the player.
3. Play-mode USB rule (U11) and parity rows.

### Phase 8 — Firmware-free Play Lite (L1–L8)

1. Spike, coverage tour, shared Play contract, store variant class +
   `check-bundle` enforcement, licence/notices, controls, Gaming Extras in
   Lite mode, default-engine decision.

### Phase 9 — Self-update on every platform

1. Extend the shared updater with **Update RepriseOS & Extensions** (fetch
   latest release metadata, digest/size check, guest-stopped atomic stage,
   backup/rollback, refresh extension + own package catalogues, report
   versions/errors).
2. Wire it into every host UI and CLI; keep `VPOD_STORE_BUILD=1` updates
   disabled; test with fixtures (latest/same/bad digest/offline/interrupted/
   guest running/rollback/store refusal).
3. App-binary self-update per platform (fliwheel parity): offer + install
   newer vPod build, digest-checked, store builds refuse.

### Phase 10 — Dogfood, optimize and release

1. On each available target, install a clean sideload build with no external
   firmware, launch vPod Play, install a click-wheel game from the combined
   catalogue or a local zip, play it, exit to the shelf, restart and confirm
   persistence; same with a RepriseOS homebrew game.
2. Verify store build has no proprietary firmware/games (or the Lite class has
   no Apple binaries), refuses online catalogue/update, and still imports a
   local firmware zip and game zip.
3. Run each target's tests/builds; capture frames/screenshots and logs. Never
   claim gameplay until observed on that target; pair device GUI runs with the
   real Classic per AGENTS.md §0.
4. Publish cohesive releases for every platform from the same base, with
   source/licence notes (GPL-2.0 runner, GPL-3.0 extensions/Lite component).

## 9. Risks and boundaries

- **Game redistribution/DRM:** Do not bundle purchased Apple games or keys in
  source control or store builds. Use the preservation project's permitted
  zips and local user-owned imports; keep key files out of tracked files.
- **Firmware licensing:** Only bundle firmware allowed for each target and
  flavour; store builds stay Apple-free where required (schema 3 or the Lite
  class in §7); App Store metadata never names Apple/iPod/osos/2.0.5.
- **GPL:** fliwheel is GPL-3.0-or-later; Classy GPL-3.0; vPod runner GPL-2.0
  (derived from retailos-y1). Any code adapted from fliwheel/Classy must keep
  licence and attribution; keep the GPL-3.0 Lite component separate from the
  GPL-2.0 runner; no Classy code in vPod files.
- **Scope realism:** fliwheel's 63+49 coverage comes from per-title HLE; vPod's
  Play value is full iPod behaviour plus firmware-accurate game execution. The
  Lite mode is the Apple-free fallback, not a replacement for the full guest.
  Treat per-title compatibility as measured work, not a promise.
- **Platform constraints:** iOS/Android W^X may force interpreter fallback;
  desktop JIT and GPU paths differ; store rules limit downloads/imports;
  macOS has no native USB/IP client.
- **Y1/Y2 hardware:** never flash the wheel controller or the player without
  owner approval; never write the attached real iPod Classic; device runs
  stay read-only until an owner-approved window.
- **Do not fork the machine:** all Play, metadata, catalogue and update work
  stays host adapters or shared host-neutral helpers around
  `firmware/runner`; the Lite engine is a separate component behind the same
  Play contract.

## Not verified

- No fliwheel, Classy or vPod Play binary was executed and no game was played
  for this document; findings come from reading source, docs, tests, comms and
  evidence reports.
- Fliewheel's 63/63 and 49/49 coverage is its project's own tour, not an
  independent measurement; its USB/IP server and SCSI model were read, not
  exercised against a host.
- Classy's modules and proc files were read, not run; the Y1/Y2 pad geometry
  and timing guards come from Classy's source/comments and measurements, not
  from a device run here. Y1 controller identity (`spt511x` vs `APT32F1203`)
  and `/proc/y1_wheel_pads` producer are unconfirmed.
- vPod Play was not launched on any host; the VPOD-99 no-GUI boot/launch path
  is in lane and its live gameplay still depends on VPOD-33's launch fix. The
  Play-path "no iPod GUI" checks in §3.7 are proposed, not run.
- The exact Play shelf/update/overlay state on iOS, Android, Linux, Windows,
  Alpine, Y1, Y2 Iridium, Y2Reborn and Web beyond the files read is not
  proven; each owner must verify its target.
- USB: vPod's Y2 mount/write/readback/eject on macOS and Linux disk-mode
  checks are prior lane observations (2026-12-04/05); a full Finder/iTunes/
  Music database sync and Y1/Y2Reborn device runs were not observed here.
- The proposed metadata extractor, preservation page, self-updater, wheel
  timing guards, USB host-side device and Play Lite mode are plans, not
  implemented by this document.
