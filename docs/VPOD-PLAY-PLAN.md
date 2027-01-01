# vPod Play plan: surpass fliwheel on every vPod target

Status: planning analysis, 2027-01-01. Read-only inspection; no product code
changed by this document.

Sources inspected:

- `fliwheel` at commit `4533865` (`feat: a game's own Exit returns to the
  library once it has saved`).
- `vpod-port` at `16f8e163` (`macOS: snapshot latest runner and app edits`).
- `vpod-port/docs/PLATFORMS.md`, `GAMES.md`, `JIT-AND-3D.md`,
  `FEATURES-AND-PROGRESS.md`.
- Fliewheel `README.md`, `core/`, `desktop/`, `runtime/`, `app/src-tauri/`,
  `vendor/armv4t_emu/`, `runtime/web/`, `runtime/games.toml`.

This is a source-derived plan. Live execution of fliwheel or vPod Play was
not performed for this document; see **Not verified** at the end.

## 1. Fliewheel mental model

### 1.1 CPU and execution core

Fliewheel is an EAPP high-level-emulation (HLE) runner for individual
click-wheel games. It does **not** boot an iPod firmware image and does not
model an S5L8702 machine.

- **CPU:** the vendored `armv4t_emu` crate (`vendor/armv4t_emu/src/lib.rs`).
  `Cpu` is at line 130 and `Cpu::step()` at line 187; `Eapp::from_bundle_dir`
  creates `Cpu::new()` and sets PC/CPSR/SP/LR (`core/src/sys/eapp/mod.rs:1137-1141`).
  The step loop calls `self.cpu.step(&mut mem)` (`core/src/sys/eapp/mod.rs:2506`);
  `run()` and `run_cycles()` are at lines 1480-1493.
- **ISA:** ARMv4T baseline with interpreter support for ARMv5TE additions
  (`vendor/armv4t_emu/src/arm.rs:124`, `thumb.rs:129`). That covers 5G
  (ARMv4T) and nano 3G builds (ARMv5TE/ARM926 code paths). The CPU is an
  interpreter; no JIT or executable code cache exists in fliwheel.
- **Memory/bus:** `EappBus` implements `Memory` and maps the EAPP image,
  work RAM, heap, synthetic hardware stubs, DMA framebuffer, trampolines and
  guest stack (`core/src/sys/eapp/mod.rs:51-75`, `233-248`, `992`). A
  `MemoryAdapter` turns bus faults into per-step exceptions for HLE traps
  (`core/src/memory/armv4t_adaptor.rs:1-17`). The generic `Ram` device is a
  plain `Vec<u8>` with little-endian access (`core/src/devices/generic/ram.rs`).
- **No full device model:** there is no RTXC kernel, ATA/CE-ATA disk, USB,
  BootROM/NOR, power management, display compositor or firmware UI. Each game
  supplies the program; fliwheel supplies imported framework services.

### 1.2 EAPP container, packages and DRM

- **EAPP image:** `eapp` header at `0x10001000`, code/data loaded around
  `0x18000000`, import tables and trampolines (`core/src/sys/eapp/mod.rs:51-54`,
  `383-388`; `docs/EAPP_FORMAT_SPECIFICATION.md`). Platform executable is
  selected from `Manifest.plist` by `bundle_platform_executable()`; platform
  1 is 5G and platform 2 is nano 3G/classic, selected with
  `FLIWHEEL_PLATFORM` (`core/src/sys/eapp/mod.rs:14466-14521`).
- **Bundles:** a `Games_RO` directory or a folder with `Manifest.plist` beside
  `Executables/`. `.ipg` is a zip bundle that is unpacked once into the local
  cache (`runtime/src/ipg.rs`; `desktop/src/bin/eapp.rs`).
- **FairPlay/keys:** encrypted executables are decrypted in memory using user
  keys from `FLIWHEEL_KEYS` or the platform data folder (`core/src/sys/eapp/fairplay.rs`,
  `README.md` "Purchased (FairPlay) titles"). Fliewheel ships no keys and no
  games. It accepts `.ipg` directly and can list `.ipg` files beside bundles
  (`runtime/src/library.rs`).

### 1.3 HLE contracts and game support

Fliewheel stands in for the iPod game runtime:

- **Framework/import traps:** EAPP import table resolution, trampolines and
  per-import handlers in the 14,975-line `core/src/sys/eapp/mod.rs` (import
  names and stubs around `core/src/sys/eapp/mod.rs:383-388`; logging at
  `core/src/sys/eapp/mod.rs:14471` style helpers).
- **Files and saves:** async file I/O (`retail_io.rs`), save data under
  `.fliwheel-saves` / `.clicky-saves` beside the bundle or `FLIWHEEL_SAVE_ROOT`
  (`core/src/sys/eapp/mod.rs:77-78`, `13414-13429`), plus a global nano
  `users.txt` in the data folder (`nano.rs:1-50`).
- **Graphics:** OpenGLES fixed-function HLE with several paths:
  `retail_gl.rs`, `live_gl.rs` (2,581 lines), `nano_gl.rs`, `gl_decode.rs`,
  `gl_trace.rs`, and a software `rasterizer.rs` (1,077 lines) with RGB565,
  RGBA5551/4444/8888, palette8 and texture uploads. Games may need
  `FLIWHEEL_EXPERIMENTAL_GL_HLE=1` and live-GL switches; `runtime/games.toml`
  marks 5 titles `gl = "live"`.
- **Audio:** game sound descriptors become host audio events; desktop uses
  `rodio` with a 4-voice limit and one music sink (`desktop/src/bin/eapp.rs`
  `DesktopAudio`), web uses WebAudio (`runtime/web/index.html`). Music library
  is synthetic or from `FLIWHEEL_MUSIC_DIR` (`README.md` "Music library";
  `core/src/sys/eapp/music.rs`).
- **Input:** click wheel press/touch, four buttons, center select; EAPP
  `EappKey` and `EappBinds` at `core/src/sys/eapp/mod.rs:472-490`; wheel touch
  position is a first-class mode (`WheelTouch` in `server.rs` imports).
- **Coverage:** the README reports **63/63 5G titles reach real gameplay** and
  **49/49 tested nano builds reach real gameplay** (`README.md:37-48`). The
  shipped database has **63 title entries**, with 4 titles using touch wheel
  and 5 using live GL (counted from `runtime/games.toml`). Per-title evidence
  lives under `docs/evidence/` and `docs/game_tests/`.
- **Agent testing channel:** `eapp --control ADDR` plus `fliwheel-ctl`
  (`press`, `wheel`, `touch`, `wait`, `shot`, `peek`, `trace`, lockstep mode);
  useful model for vPod's own agent-facing checks.

### 1.4 User-facing interface

Fliewheel splits into one shared runtime and three front ends:

1. **Shared runtime server** (`runtime/src/server.rs:1-5`): serves `/` (app
   library), `/play` (device/game view), `/phone` (LAN phone page), `/art/<id>`,
   `/audio/<token>`, and a settings/game API (`/api/games`, `/api/game-settings`,
   `/api/start`, `/api/stop`, `/api/delete-saves`, `/api/settings`). Frames go
   over a WebSocket as zlib-compressed RGB565; input returns over the same
   channel.
2. **Native app** (`app/src-tauri/src/lib.rs`): Tauri starts that server on
   localhost (or `0.0.0.0:8080` when LAN is on) and shows `/` in a webview.
   Desktop gets a resizable window; Android gets the full screen and native
   bridge (`android_logger`, `FliwheelNative` in `app.html`). The same runtime
   also serves a phone on the LAN (`run-library` / web binary).
3. **CLI/desktop runner** (`desktop/src/bin/eapp.rs`): launches one game with
   the minifb 320x240 window or `--headless`, optional `--control` channel, or
   opens the terminal/native library UI when no bundle is passed.

Library experience (`runtime/web/index.html` and `README.md:7-34`):

- **Adding games:** point at a folder, a `Games_RO` copy, iTunes `.ipg` files,
  or import files; keys go in Settings. Android also scans
  `Android/data/io.github.fliwheel/files/games`.
- **Card library:** game artwork from `iTunesArtwork` (served by `/art/<id>`),
  title, 5G/nano chip on the card when a second build exists, source folder,
  one-tap play, and a per-game sheet for model, wheel mode (Press vs Touch),
  save deletion and key setup.
- **Game view:** a skeuomorphic iPod Classic fascia with screen, wheel, MENU /
  prev / next / play-pause labels, center button, housing switch
  (white/black/screen-only), top bar showing game list + artwork + 5G/nano
  chips. Keyboard and controller drive the same wheel/buttons
  (`app.html` gamepad block around line 684: A select, B menu, D-pad, LB/RB or
  right stick turn, Start pause); mouse/touch drag turns the wheel; wheel
  Touch mode reports finger position.
- **Settings and device options:** folder list, keys, keyboard bindings and
  turn step, wheel mode, housing, haptics, on-device pill visibility,
  dual-screen `?wheelonly=1` mode for Android dual-screen handhelds, LAN phone
  serving, pause menu (resume, wheel mode, housing, buttons, haptics, restart,
  quit to library). `runtime/src/config.rs` stores these in `settings.json`.
- **Library metadata today is thin:** `runtime/src/library.rs:14-24` stores only
  `id`, `title`, `dir`, `platforms`, `locked`, `source`; `manifest_string()`
  reads only `Name` (`library.rs:27-50`). There is no developer/publisher,
  description, splash image, release date or version field in the library API.
  Artwork defaults to `iTunesArtwork`; `/art/<id>` returns it.

### 1.5 Fliewheel limits that vPod can beat

- No full iPod Classic: no stock OS, RepriseOS, Rockbox, music/photos/videos,
  calendars, radio, USB disk mode, sync or extensions. It runs games only.
- No bundled firmware or games and no catalog/self-updater; the user brings
  owned copies and keys.
- HLE is per-title: each new title needs import/renderer/audio work, and
  protected titles need user keys. The README acknowledges title defaults in
  `runtime/games.toml`.
- Nano software rendering is slow (about 7 fps note in `games.toml`), and the
  web/desktop runtime is capped at 30 guest fps by default.
- macOS builds are not notarised; no native iOS app is shipped.
- No full-device save/state management beyond per-game save deletion, and no
  built-in game metadata/description/splash UI.

## 2. vPod and vPod Play today

### 2.1 vPod machine

- vPod boots real iPod Classic firmware through the shared `firmware/runner`
  S5L8702 machine (`docs/PLATFORMS.md` introduction and `System Model`). It
  models CPU, RAM, display compositor, click wheel, audio (I2S/DSP relay),
  disk/vdisk, USB, power/battery, FM radio, microphone and guest extensions.
  This is the opposite trade from fliwheel: full firmware fidelity and all
  iPod features first, game HLE second.
- CPU engine: shared `jit.c` selects ARM32 template JIT, ARM64 JIT
  (`jit_arm64.c`) and x86-64 JIT (`jit_x86_64.c`), with `interp.c` fallback;
  Performance (Augmented) vs Accurate mode contract is documented in
  `docs/JIT-AND-3D.md` sections 2-4. Measured on Apple M1: 253.7 MIPS and
  3.15 s cold boot to live UI for RepriseOS (section 6), with the 3D audit
  showing Vincent software GL ES and the JIT path for game code.
- vPod Play is not a separate emulator. The Mac comments state it plainly:
  same runner/guest/disk contract, focused home, combined catalog, host Now
  Playing (`platform/macos/Sources/VpodMac/VpodPlay.swift:1-21`).

### 2.2 Existing vPod Play pieces

- **macOS:** `VPOD_PLAY=1` compiles `VpodPlay.swift` (`platform/macos/build.sh:84-90`,
  `9-14`). `VpodPlayController` scans `Reprise/Games/*/Manifest.plist` and
  `iTunesArtwork`, shows a grid of installed games plus **Add More**, launches
  through `play-launcher`, and returns to the shelf on `FRAMEOUT_EVENT_GAME_LIFE`
  (`VpodPlay.swift:31-37`, `346-378`, `382-420`, `569-616`). **Add More** merges
  the RepriseOS homebrew and click-wheel catalogs from `vpod-install-ctl`, with
  an **Install from File…** path for unencrypted `.zip`/`.ipg`
  (`VpodPlay.swift:433-566`). It reports host Now Playing metadata and toggle
  pause through MediaPlayer (`VpodPlay.swift:40-78`).
- **Web:** `platform/web/app.js` has a vPod Play tab, shelf, drive scanning,
  per-game icon/name/publisher/version/source, Add More, and play-launcher
  staging (`app.js:547-698`). It reads `Manifest.plist` plus a build-time
  `games/catalog.json`; it does not show description/splash/developer, and
  "Add more" only works with a writable assigned directory drive.
- **Play launcher extension:** `repriseOS-extensions/extensions/play-launcher`
  reads `/Reprise/Data/Extensions/play-launcher/request`, finds the game in
  `GamesService` and requests the same launch path as selecting it in Extras >
  Games (`main.c:3-15`, `read_request()` around line 228). The request file is
  consumed on read; the extension is inert without it.
- **Other hosts:** quick inspection found Get More/local game install and
  calendar work on iOS, Android, Linux, Windows and Alpine, but no dedicated
  vPod Play shelf equivalent to the Mac/Web one yet. Those hosts need the
  shared Play contract below.

### 2.3 Firmware bundling and store rules

`docs/PLATFORMS.md:264-291` already defines the contract:

- Every sideload/direct host app must ship `reprise.bin`, `osos.bin` and
  RepriseOS `extensions/`, with optional Rockbox/RockPod/PodBox bodies.
- Hosts extract bundled firmware into writable data and never overwrite a
  non-empty user file.
- `VPOD_STORE_BUILD=1` bundles no proprietary firmware or games; App Store /
  Play Store builds expose **Install Firmware Zip** and **Reprise Games**
  manual import instead.
- `firmware/stage-manifest.json` is the canonical file list.

The macOS build already stages sideload firmware and the play-launcher RVX,
and builds a separate store flavour without Apple firmware/catalogs
(`platform/macos/build.sh:95-113`, `193-214`). Android assets already carry
`reprise.bin`, `osos.bin`, `rockbox.bin`, `rockpod.bin`
(`platform/android/assets/`). Each target still needs an audit that its
release artifact contains the required files, and that its store variant
contains none of them.

### 2.4 Self-update state

- `vpod-install-ctl` already merges the RepriseOS extension catalog, RepriseOS
  homebrew catalog and vPod's own package catalog
  (`platform/macos/vpod-install-ctl:56-82`, `434-449`), can install/remove
  games/extensions, and has `--update-all`; currently `--update-all` only
  reloads/stages the catalog and returns (`:1107-1110`), it does not download
  a new RepriseOS firmware body.
- macOS `vpod-drive-ctl update reprise` exists for RepriseOS firmware refresh
  (`platform/macos/vpod-drive-ctl:2124` and following).
- iOS/Android/Windows host helpers cover Get More downloads but have no
  complete cross-platform "update RepriseOS build + vPod/RepriseOS extensions"
  path shown in the inspected files.

## 3. Feature comparison

| Area | Fliewheel today | vPod / vPod Play today | vPod Play target |
| --- | --- | --- | --- |
| Execution | EAPP ARMv4T/ARMv5TE interpreter + HLE | Full S5L8702 machine + ARM32/ARM64/x86-64 JIT with interpreter fallback | Full Classic machine, Performance + Accurate modes; no HLE fork |
| Games supported | 63 5G + 49 nano builds reach gameplay | Click-wheel bundles installed on drive; Play launch path exists; live full-catalog gameplay verification pending | Dogfood every click-wheel catalog title on vPod Classic; keep `play-launcher` launch path as one contract |
| Game formats | Folders, `Games_RO`, `.ipg`, user FairPlay keys | Click-wheel zips and RepriseOS zips; `.ipg` local import; encrypted game identity via guest `IC-Info.sidb` | Accept `.zip`/`.ipg`, installed `Reprise/Games`, `Games_RO`; read `Manifest.plist`; no bundled keys |
| Firmware | None; user supplies games/keys | RepriseOS/OSOS/Rockbox etc. bundled in direct builds per stage manifest | All sideload/self-install targets bundle all needed firmware and extensions; only App Store/Play Store builds require manual bin/zip import |
| Library UI | Webview cards with art, 5G/nano chips, sheet, settings, LAN phone, controller | Mac grid + Web shelf; thin metadata; other hosts lack shelf | Shared Play contract on every platform: icon/art, name, version, developer/publisher, release date, description, splash, source, model/platform where applicable |
| Catalog / discovery | Local folder import; no online catalog | Combined RepriseOS + own + click-wheel catalogs via `vpod-install-ctl`; web Add More with assigned drive | One combined catalog + offline metadata JSON from y2linux-vpod; search/filter/favorites/recent; download progress and SHA-256 check |
| Metadata assets | `iTunesArtwork`, limited manifest fields | Zips contain `Manifest.plist`, `iTunesArtwork`, `iTunesMetaData`; catalog only extracts name/version/publisher/release | Extract and commit manifest files, icons, splash/description metadata alongside zips; site page renders them; hosts bundle/consume `metadata.json` |
| Controls | Wheel press/touch, keyboard, controller, Android buttons/dual-screen, LAN phone | mac trackpad/wheel/keyboard; Android touch/keyboard/back; iOS touch; desktop wheel; controller support incomplete | Match/exceed: keyboard W/A/S/D arrows Enter Backspace, gamepad A/B/D-pad/shoulders/right stick/Start, Android hardware + floating overlay, iOS touch wheel, dual-screen, haptics |
| Audio / music | Game voices + music sink + synthetic/owned music library | Guest audio through host backends; music library via iTunesDB/podium-library; MediaSession/CarPlay on supported hosts | Keep full guest audio and music library; game host Now Playing on every host; no audio regression |
| Saves | `.fliwheel-saves` per bundle; users file | Guest owns saves on drive; vPod Play does not yet expose save mgmt | Per-game save backup/delete/restore or clear UI on Play shelf; never destroy saves on uninstall without confirmation |
| Full iPod | No | Yes: RepriseOS/OSOS/Rockbox, music, photos, video, calendars, radio, USB, extensions | Keep and surface as "Full vPod" mode alongside Play shelf; Play never removes full iPod capability |
| Self-update | None | mac drive update + partial extension update | All platforms update RepriseOS build + RepriseOS extensions + vPod own extensions, digest-checked, guest-stopped atomic staging, backup/rollback, disabled in store builds |
| Packaging | Tauri desktop/Android, LAN web | Per-platform hosts; direct/store flavours | Build all targets with bundled firmware on sideload; store builds clean; verify artifact contents per target |
| Agent/test hooks | `eapp --control` + `fliwheel-ctl` | Runner frame/input hooks; platform-specific tests | Add repeatable vPod Play headless/scripted test path: library metadata, catalog parse, launch request, game-life return |

## 4. Concrete plan

### Phase 0 — Preserve and measure

1. Record a baseline matrix of each host's current Play/update support, build
   artifact contents and tests. Keep evidence per target; never treat one
   target's build as proof for another.
2. Keep `firmware/runner` as the only machine. Hosts add Play UI, metadata,
   catalog, update and lifecycle adapters only.

### Phase 1 — Game metadata, manifests, icons and preservation page

1. Add an extraction tool (extend `tools/games-catalog` or a sibling) that for
   every repository click-wheel zip:
   - reads `Manifest.plist` (GUID, name, version, platforms, executable path,
     DRM flag),
   - reads `iTunesMetaData` (title, publisher/developer, release date,
     description/notes when present),
   - extracts `iTunesArtwork` as the icon and any splash artwork present,
   - writes files **alongside the zips** under `games/clickwheel-games/` (using
     a collision-free naming convention such as `manifests/<zip-stem>.plist`,
     `icons/<zip-stem>.png`, `splash/<zip-stem>.*`) and emits a single
     `metadata.json` keyed by GUID/package for hosts and the website.
2. Keep existing `catalog-clickwheel.tsv` compatible with current parsers
   (`kind,id,name,version,file,sha256,size,publisher,released`); put richer
   fields in `metadata.json` so installers do not break.
3. Build the GitHub Pages page for the **Click Wheel Games Preservation
   Project** from the repo zips/metadata: cards with icon, splash image,
   title, version, developer/publisher, release date, description and a
   download link to the zipped bundle; link it from the existing Games page
   and site navigation/footer. Regenerate `www/` with `tools/site/gen.py` and
   run `tools/site-check`.
4. Bundle `metadata.json` and needed icons/catalog into sideload builds; store
   builds bundle no game data.

### Phase 2 — Shared Play contract and catalog

1. Define one metadata schema and one launch contract used by every host:
   installed bundles are scanned for `Manifest.plist`, `iTunesArtwork`,
   `iTunesMetaData` and optional `metadata.json`; launch stages the
   `play-launcher.rvx` and `Reprise/Data/Extensions/play-launcher/request`;
   leaving the game (`FRAMEOUT_EVENT_GAME_LIFE` false) stops the guest and
   returns to the shelf.
2. Ensure every sideload host ships `play-launcher.rvx` with its bundled
   extensions and stages it into `Reprise/Extensions` when missing. It stays
   inert in full vPod with no request file.
3. Share catalog parsing/filtering (click-wheel games, RepriseOS games/apps,
   extensions) and row metadata; keep existing `vpod-install-ctl` CLI
   compatibility. Add an offline seed so catalog browsing never needs the
   network for already-bundled metadata.
4. Expose game detail fields everywhere: icon/art, splash, name, version,
   GUID, developer/publisher, release date, description, platform/model chips
   when a bundle carries multiple builds, installed/update state.

### Phase 3 — vPod Play on every platform

Implement the same focused Play shelf for each host while keeping the full
vPod UI:

- **macOS:** already has `VpodPlay.swift`; add developer/description/splash
  display, search/filter, save management, controller input, clearer Add More
  with progress/error states, and bundle metadata + launcher in both app
  flavours. Fix `build.sh` so `VPOD_PLAY=1` and `VPOD_STORE_BUILD=1` can be
  combined without dropping `-DVPOD_PLAY`, and give store/play outputs unique
  app names/IDs when copied beside regular apps.
- **iOS:** add a Play mode/shelf using UIKit/SwiftUI conventions; icons/art,
  metadata, combined catalog, local `.zip`/`.ipg` install, launch request
  staging, return to shelf, and store-build manual import only. Keep full
  Classic mode and touch wheel.
- **Android:** add Play shelf with adaptive layout, game icons/art/metadata,
  combined catalog, local zip install, launch request, return to shelf,
  hardware keys/gamepad and circular anywhere-wheel; store flavour hides
  online catalog and keeps local import.
- **Linux / Alpine:** add Play shelf to the GTK/SDL host and/or a documented
  `--play`/Quick Menu entry; game cards with icons and metadata, combined
  catalog, local imports, launch request; keep Quick Menu full-vPod access.
- **Windows:** mirror the Linux/desktop Play shelf in the Win32 host with
  metadata cards, combined catalog, local import and launch request; keep
  store flavour manual-only.
- **Web:** enrich the existing Play tab with `metadata.json`/splash/
  description, proper combined offline catalog, Add More progress and error
  handling for folder drives; avoid claiming unsupported drive writing.
- **Y2 / Iridium / Y2Reborn:** surface Play shelf/catalog in the Iridium
  Get More/Quick Menu and Y2 app where the host UI allows; firmware stay
  bundled because these are self-installed targets.

### Phase 4 — Self-update on every platform

1. Extend the shared updater path (`vpod-install-ctl`, platform equivalents)
   with an explicit **Update RepriseOS & Extensions** action:
   - fetch latest RepriseOS release metadata from the RepriseOS project API
     (`RepriseOS/repriseos` releases/latest, matching `firmware/latest-inputs.json`),
   - download the firmware body with SHA-256/size verification, stage it while
     the guest is stopped, back up the current body under `.vpod/backup`,
     install `Reprise/Firmware/reprise.bin`, and roll back on failure,
   - refresh the RepriseOS extension catalog and vPod's own
     `repriseOS-extensions/packages` catalog, stage updates for installed
     extensions, apply while stopped, preserve user-installed/removed state,
   - report current vs available version and errors; never require the user to
     supply `reprise.bin`/`osos.bin` on sideload platforms.
2. Wire the action into every host UI (menu/Quick Menu/Controls/Play shelf)
   and CLI. On iOS/Android use native HTTPS/session APIs; on Windows use
   PowerShell/native bridge; on Linux/Alpine reuse Python/POSIX helper; web
   uses fetch/worker and must respect browser storage limits.
3. Keep `VPOD_STORE_BUILD=1` updates disabled and online download helpers
   refusing requests; store builds keep manual **Install Firmware Zip** and
   **Reprise Games** import.
4. Test with local HTTP/GitHub fixtures or dependency-injected URLs: latest
   version, same version, bad digest, offline, interrupted download, guest
   running refusal, backup/rollback, extension dependency update, own package
   update, store refusal.

### Phase 5 — Match and exceed fliwheel controls/features

- Controller/gamepad support on every host with input APIs: A select, B menu,
  D-pad buttons, shoulders or right stick turn, Start pause; test mapping on
  Android handhelds (Titan 2 / MSI Claw) and desktop.
- Keyboard contract everywhere: W/A/S/D, arrows, Enter, Backspace/Escape =
  Menu/Back, plus shortcuts for Play/Pause, hold, quick menu.
- Wheel modes: press/scroll and absolute touch/finger position, with subtle
  virtual wheel overlay where specified; trackpad wheel on macOS; haptics.
- Full-screen/dual-screen Android layouts, compact keyboard devices, 240p
  mapping; Web phone/LAN play if not already exposed.
- Play UX extras: search, sort/filter, favorites/recent, download progress,
  install/update state, save backup/delete/restore, game details page, error
  messages, accessible labels and focus.
- Keep host media integration (MediaSession, Now Playing, CarPlay/Auto,
  Android notification controls) intact while games run.

### Phase 6 — Dogfood, optimize and release

1. On each available target, install a clean sideload build with no external
   firmware, launch vPod Play, install a click-wheel game from the combined
   catalog or local zip, play it, exit to shelf, restart app and confirm
   persistence; then do the same with a RepriseOS homebrew game.
2. Verify store build has no proprietary firmware/games, refuses online
   catalog/update, and still imports a local firmware zip and game zip.
3. Run each target's tests/builds; capture frames/screenshots and logs.
   Do not claim gameplay until observed on that target.
4. Publish cohesive releases for every platform from the same base, with
   source/licence notes (GPL-3.0 for fliwheel-derived work; preserve notices).

## 5. Risks and boundaries

- **Game redistribution/DRM:** Do not bundle purchased Apple games or keys in
  source control or store builds. Use the preservation project's permitted
  zips and local user-owned imports; keep key files out of tracked files.
- **Firmware licensing:** Only bundle firmware allowed for each target and
  flavour; store builds must remain Apple-binary-free.
- **GPL:** fliwheel is GPL-3.0-or-later (core/desktop Cargo licenses); any
  code adapted from it must keep licence and attribution.
- **Scope realism:** fliwheel's 63+49 build coverage comes from years of
  per-title HLE. vPod takes the full-firmware route, so its Play value is full
  iPod behavior plus firmware-accurate game execution. Treat per-title
  compatibility verification as measured work, not a promise from fliwheel's
  matrix.
- **Platform constraints:** iOS/Android W^X may force interpreter fallback;
  desktop JIT and GPU paths differ; store rules limit downloads/imports.
- **Do not fork the machine:** all Play, metadata, catalog and update work
  must stay host adapters or shared host-neutral helpers around
  `firmware/runner`.

## Not verified

- No fliwheel binary was executed and no game was played for this analysis;
  findings come from reading source, docs, tests and evidence reports.
- vPod Play was not launched on any host, and a complete click-wheel or
  RepriseOS game was not played through vPod Play here. Compatibility and
  performance claims for vPod Play need live per-target testing.
- The exact presence/absence of Play UI and self-update controls on iOS,
  Android, Linux, Windows, Alpine, Iridium/Y2Reborn and Web beyond the files
  inspected is not proven; each owner must verify its target.
- The proposed metadata extractor, website page and self-updater are plans,
  not implemented by this document.
