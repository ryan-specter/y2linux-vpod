# Fliwheel deep-dive: the CPU emulator, the interface, and the gap to surpass it

Status: 2027-01-01. Internal planning page (names reference projects; names stay
inside `docs/plan/` and `comms/`).

Examined revision: **v1.4.0, commit `eac1f01` (2026-12-24)** — read from a
shallow clone of github.com/xXJSONDeruloXx/fliwheel. The local checkout at
`~/Documents/GitHub/fliwheel` is `4533865` (2026-12-11) and is one release
behind; the 1.3.0 and 1.4.0 release notes and the source diff are included
below because they change the bar. Nothing was executed; claims are read from
the repository and quote its own README/release notes.

Companion pages: `docs/VPOD-PLAY-PLAN.md` (the existing plan, written against
`4533865`), `docs/plan/ipod-emulators-analysis.md` (Fliwheel beside every other
iPod emulator), `docs/plan/00-mental-model.md` (vPod's own model).

---

## 1. What fliwheel is at 1.4.0

It is no longer only an HLE game runtime. It is **one app with three execution
machines** behind a shared library/runner, plus a device-sync path and a
phone page:

| Mode | What runs | Engine | Where |
|---|---|---|---|
| **Games (HLE)** | one decrypted eApp executable + its data | ARMv4T/ARMv5TE interpreter (`vendor/armv4t_emu`) + HLE traps | `core/src/sys/eapp/` |
| **iPod Firmware** | Apple's RetailOS 1.3 on an emulated **iPod 5.5G** (PP5022) | `ipod-emulator`'s machine, vendored | `vendor/ipod-emulator/`, driven by `runtime/src/firmware.rs` |
| **iPod nano Firmware** | Apple's RetailOS 1.1.3 on an emulated **iPod nano 3G** (S5L8702) | fliwheel's own machine `n3g/` on the same ARM interpreter | `n3g/src/`, driven by `runtime/src/nano3g.rs` |

Supporting runtime: a single Rust server (`runtime/src/server.rs`, 1 618 lines)
serves the library page, the device page, the phone page, artwork and the API;
a Tauri shell (`app/src-tauri/src/lib.rs`, 157 lines) wraps it for desktop,
Android and iOS; a USB/IP server (`runtime/src/usbip.rs`) exports the two
firmware iPods to a computer; `runtime/src/ipod_usb.rs` answers as an iPod in
disk mode (Apple USB ids, SCSI INQUIRY, SysInfoExtended, FireWire GUID, block
size, serial).

Workspace crates (`Cargo.toml`): `core`, `desktop`, `runtime`, `app/src-tauri`,
`n3g`; `vendor/armv4t_emu` is patched in.

---

## 2. The CPU emulator and the execution model

### 2.1 The interpreter (`vendor/armv4t_emu`)

- A pure **interpreter**, no JIT, no dynarec: ~2 800 lines in
  `vendor/armv4t_emu/src/` (`arm.rs` 1 066, `thumb.rs` 620, `reg.rs` 312,
  `lib.rs` 295, `util.rs` 260, `alignment.rs` 71, `mode.rs` 56,
  `exception.rs` 55).
- Original ISA is ARMv4T (ARM7TDMI); fliwheel has **added ARMv5TE** for the
  nano 3G's ARM926 code paths: `execute_arm_v5` and the `V5_KEY` decode table
  (`arm.rs:67–108`, `:235–238`) for `BLX <reg>`, `CLZ`, the ARMv5TE
  multiplies and interworking, and Thumb `BLX` pairs (`thumb.rs:129`).
- CPU struct (`lib.rs:136`): register file, `semihost` flag (SWI `0x123456`),
  `vector_base` (0 or `0xFFFF0000` for ARM9 high vectors), optional Capstone
  disassembler. No caches/TLB hardware state — the nano machine keeps a Cp15
  struct with control/TTB/DACR/FSR/FAR/PID and a translation map beside the
  CPU (`n3g/src/lib.rs:41–53`).
- Execution is **step + memory-bus** (`Cpu::step(&mut bus)`); the memory model
  is a trait implemented by each machine. No threading inside the guest.

### 2.2 Mode A — the HLE game runtime

- `Eapp` (`core/src/sys/eapp/mod.rs`, the largest file at 15 278 lines) owns
  the CPU, a synthetic 64 MiB RAM/heap bus, framework-import traps, async file
  I/O (`retail_io.rs`, 911 lines), audio descriptors (`music.rs`, 706), input
  keys/bindings, injectable save paths, FairPlay decryption in memory
  (`fairplay.rs`, 289), and the OpenGLES model:
  - `retail_gl.rs` (1 449) — fixed-function GL replay,
  - `live_gl.rs` (2 585) — live GL path for titles that need it,
  - `nano_gl.rs` (1 241) — the nano build's GL,
  - `rasterizer.rs` (1 080), `hle_blit.rs` (1 415), `gl_decode.rs` (186),
    `gl_trace.rs` (256), `usse.rs` (262 — nano vertex/user state),
    `nano.rs` (334 — nano platform differences), `control.rs` (274 — the
    control socket).
- Entry: `Eapp::run` (`mod.rs:1514`), `run_cycles` (`:1523`), `step`
  (`:2216`); run budgets and per-instruction hooks give the agent control
  channel a frame boundary. `Eapp` struct at `:710`.
- **Accuracy is per-title**, by construction: the HLE answers each framework
  call; `runtime/games.toml` records per-title needs (`wheel = "touch"`,
  `gl = "live"`), and `docs/game_tests/` records the per-title evidence. The
  README reports 63/63 5G and 49/49 nano builds reach real gameplay; the
  header says "the 5G status comes from the headed tour of 2026-12-10", so
  that is the project's own measurement, not an independent one.

### 2.3 Mode B — the 5.5G firmware (`runtime/src/firmware.rs`)

- Runs **siggifly/ipod-emulator's machine**, vendored under
  `vendor/ipod-emulator/` (`ipod-machine`, `arm7tdmi`).
- The boot follows ipod-emulator's own window: a **synthesised boot ROM**
  names the iPod, the OS is copied from the drive's firmware partition to
  SDRAM, the handoff block a real boot ROM leaves is written, and both
  cores start at the OS entry (`firmware.rs:1–8`).
- Drive: built once from Apple's `iPod_25.1.3.ipsw`, downloaded from Apple
  and SHA-256-checked; sparse 8 GiB image (~15 MB on disk per README).
- Two framework gaps are answered on the host (`runtime/src/title_host.rs`):
  - **OpenGLES** lives on the co-processor that is not emulated; the firmware
    hands those calls to `core`'s `RetailGl`.
  - **The music player**: the emulated RetailOS starts a track but its
    decoder's output is not the song and the codec DACs are never turned on,
    so `Player` keeps transport on the host for titles that need a song to
    end (e.g. Chess and Backgammon's splash jingle).
- Parking: quitting parks the machine and the next launch resumes; clock
  follows the host.

### 2.4 Mode C — the nano 3G machine (`n3g/`, 3 183 lines)

- A from-scratch **Samsung S5L8702 machine**: ARM926EJ-S, 32 MB SDRAM at
  `0x08000000`, 256 KB IRAM at `0x22000000` (`n3g/src/lib.rs:1–33`), modelled
  from Rockbox/freemyipod notes and qemu-ipod-classic's Classic machine "with
  the nano 3G's own differences on top".
- Modules: `vic.rs`, `timer.rs`, `i2c.rs`, `lcd.rs`, `disp.rs` (compositor),
  `dma.rs` (DMAC0/1), `wheel.rs` (click-wheel controller), `sha1.rs`,
  `aes.rs`, `sm1.rs` (audio DSP), `disk.rs` + `mkdisk.rs`.
- Storage is the deliberate shortcut: the nano's NAND sits behind Apple's FTL,
  so the machine **serves the FTL's logical sectors from a disk image** instead
  of emulating flash (`lib.rs:6–10`).
- Uses the same interpreter, with ARMv5TE enabled; a Cp15 struct with a page
  translation map; an instruction-count clock (`INSN_PER_ECLK = 8.0`);
  semihosting; PC history sampling for debugging (`pc_hist`, `sample`).
- **Snapshot serialisation** is built in: `bincode` of
  `(SNAPSHOT_VERSION, cpu, bus)` (`lib.rs:747–754`); `Machine::run(n)`
  (`:763`).
- OS input: the player's decrypted `osos-1.1.3.bin` (10 790 256 bytes,
  SHA-256 checked) plus Apple's `iPod_26.1.1.3.ipsw` bundle (61 MB) for the
  drive. First boot ~20 s, later starts resume.
- Known gap it states itself: **"Sound isn't played yet"** (1.3.0 notes).

### 2.5 Performance posture

- Desktop/Android rate: 30 guest fps default (`FLIWHEEL_FPS`, 0 = unthrottled);
  fast-forward raises the cap to 2×/4×/8× or unlimited.
- Nano in HLE software rendering is slow (per `games.toml` note); firmware
  nano boots ~20 s first time and resumes at once; 5.5G firmware resumes in
  about three seconds by parking.
- A **virtual clock** (`FLIWHEEL_VIRTUAL_CLOCK=1`) makes a state-resumed run
  repeat frame-for-frame — deterministic verification.

### 2.6 Save states, rewind, fast-forward (`runtime/src/states.rs`, `core/src/sys/eapp/state.rs`)

- A state is "the whole emulated iPod at one moment": RAM kept as shared
  pages (`RamSnapshot`, so a state costs only changed pages), everything else
  serde-serialised; hosts/IO handles are excluded and restored in place.
- Slots: files `<data>/states/<game>_<model>/slotN.fws.z` (zlib) + `slotN.png`
  thumbnail; a quick slot plus eight; kept on disk; the nano machine has the
  same pattern via its bincode snapshot.
- Rewind keeps snapshots every few frames in a byte-budgeted ring; hold to
  step back through them. Fast-forward lifts the frame cap.
- This is a feature vPod Play's plan still has none of.

---

## 3. Boot paths and identity

1. **HLE game**: no firmware boot; the executable is loaded and its imports
   are trapped. Fast, no OS.
2. **5.5G firmware**: synthesised ROM/identity → firmware partition copied to
   RAM → handoff block → both cores at OS entry. No real boot ROM; the
   diagnostics program is not available in this mode (ipod-emulator itself
   needs a real 1 MB NOR dump for diagnostics).
3. **nano 3G firmware**: `n3g` machine executes the decrypted OSOS at SDRAM
   base; disk built from the Apple ipsw with the firmware partition and an
   empty FAT32 data volume; FTL logical sectors served from the image.

**USB/IP identity** (`runtime/src/ipod_usb.rs`, `runtime/src/usbip.rs`):
- USB/IP protocol 1.1.1 on `127.0.0.1:3241`; 5.5G on bus `1-2`, nano 3G on
  `1-1`.
- Device identity: Apple USB ids; SCSI INQUIRY `Apple`/`iPod`; EVPD pages
  from `0xC2` (listed by `0xC0`) carrying SysInfoExtended with `{GUID}` and
  `{SERIAL}`; the FireWire GUID the firmware runs under; the drive in the
  iPod's own block size; 5.5G = MA450 firmware 1.3 (updater family 25), nano =
  8 GB MA980 on 1.1.3 (family 26).
- While a computer holds the iPod, the guest pauses; it boots afresh after
  eject.
- Syncing with iOpenPod 2.1.4 installed whole encrypted games; the emulated
  iPod's **own FairPlay** decrypted them; a title played once is then copied
  off the drive decrypted into `imported/From the iPod` so the HLE path can
  play it without keys (`runtime/src/unlocked.rs`, `runtime/src/drive_games.rs`).
- vPod already owns a USB path to the host (guest stack bridge + Linux disk
  mode), so USB/IP is an emulator-host luxury rather than a vPod need; what
  matters is the *identity and sync behaviour* it demonstrates.

---

## 4. Formats, DRM and data model

- **Inputs**: bundle folders (`Manifest.plist` + `Executables/`), an iPod's
  `Games_RO`, `.ipg` packages (unzipped to a cache), JS/vendor test bundles.
  `runtime/src/library.rs` scans player folders and up to two levels below;
  `identify()` (`library.rs:50–68`) derives the id/title from
  `Title [ID]` folder names, a five-hex-digit id, or `Manifest.plist`'s `Name`
  plus the shipped `games.toml` database (63 `[id]` entries; fields `title`,
  `status { g5, nano }`, `wheel`, `gl`).
- **Library record** (`library.rs:14–28`): `id`, `title`, `dir`,
  `platforms` (1 = 5G, 2 = nano), `locked` (encrypted, no key),
  `source`. **That is all**: there is no developer, publisher, release date,
  description, version, genre, file size, splash or screenshots in the data
  model (searched: those words appear only in the music tag code). Artwork is
  the bundle's `iTunesArtwork` only (`server.rs:1273`), served through
  `/art/<id>`.
- **FairPlay**: HLE path decrypts in memory with the user's own keys
  (`FLIWHEEL_KEYS`/`keys.txt`: `account` and `content` lines); ships no keys,
  no games, no firmware.
- **Music library for games** (`music.rs`): synthetic library built from
  user folders' `.m4a/.mp3/.aac/.wav` tags; `.m4p` unsupported;
  `FLIWHEEL_MUSIC_FORCE_MS` shortens reports for tests.

---

## 5. Input model

- **Wheel modes**: `press` (ticks + buttons) or `touch` (finger position; four
  titles: LOST and the games that read position). D-pad/arrows act as wheel
  touch in Touch mode.
- **Sources**: on-screen wheel (drag, tap buttons), keyboard (Enter select,
  Backspace menu, arrows, Q/E turn, Esc pause), controller (A/B/D-pad,
  shoulders or right stick turn, Start pause, Y = Play), Android hardware
  buttons/sticks and back, mouse.
- **Synthetic key delivery** (`scripts/control/send_key.ps1`) for automating
  the minifb window; **agent control socket** (`eapp --control 127.0.0.1:7777`
  + `fliwheel-ctl`): `frame`, `press KEY [N]`, `wheel DELTA [N]`,
  `touch SIDE|BYTE [N]`, `wait N`, `shot PATH`, `peek/trace`, `state
  save|load`, `statefile`, lockstep default, `--headless`.

---

## 6. Audio

- HLE games: audio-descriptor events (`AUDIO_EVENT_VOICE`, `MUSIC`,
  `PRELOAD`, …) surfaced to the host player; synthetic music library for
  music-using titles; `FLIWHEEL_MUSIC_FORCE_MS` for tests.
- 5.5G firmware: **not full** — the guest's decoder output is wrong and the
  codec DACs are never enabled, so `title_host.rs`'s `Player` runs transport
  on the host for the games whose flow needs a song to end. Brick etc. have no
  music.
- nano 3G firmware: **no sound yet** (1.3.0 notes).
- Hardware volume/scaling: games that scale effects by iPod volume now hear
  full volume (1.3.0 fix).

---

## 7. The interface

- **App shell**: Tauri window hosting the runtime's `/` page
  (`runtime/web/app.html`, 705 lines) — the library as cards with artwork,
  title, model chips (5G / nano), lock banner, `⋯` options sheet (model,
  wheel mode, delete saves, keys), Add/import, folders and keys settings,
  music folders, housing picker (white/black, every nano colour, screen-only),
  turn step, haptics, buttons, LAN "Play on a phone" URL, dual-screen layout,
  interface switch (`ui = library | ipod`), bindings, software update,
  about.
- **iPod interface** (`/play?ui=ipod`, `runtime/web/index.html` 1 558 lines +
  `ipod.js` 360): swaps the library for **the iPod nano's own menu look**,
  driven by the wheel: Games with artwork and play counts, Recently Played,
  Shuffle Games, and every setting, down to Reset Settings; the centre plays,
  ⏭ opens a game's options (model, wheel, save states). This is the
  "games-centric, guided" experience the owner asked vPod Play to match.
- **Play view**: live frame + wheel + pause menu (save/load slots with
  thumbnails, rewind button, fast-forward button, quit), housing, save-state
  pictures.
- **Phone page** (`/phone`): browsers on the same Wi-Fi get an iPod classic
  with the game list, wheel, and audio stream from the PC.
- **Self-update**: checks GitHub releases, offers an update in the library and
  in the iPod menus; Android installs its APK, Windows runs its installer,
  macOS/Linux open the release page, iPhone installs the `.ipa` the same way.

---

## 8. Platforms, packaging and the feature ledger at 1.4.0

| Capability | Fliwheel 1.4.0 |
|---|---|
| Game playback (HLE) | 63/63 5G, 49/49 nano builds reach gameplay (project's own tour, 2026-12-10) |
| Click-wheel game library | Cards: art, title, 5G/nano chips, lock banner, source; options sheet; **no** developer/publisher/description/version/release date/genre |
| iPod-style interface | Menus after the nano's own UI, wheel-driven; Games with art/pay counts, Recently Played, Shuffle Games, settings |
| Save states / rewind / fast-forward | Quick slot + 8 slots with thumbnails; hold-rewind ring; 2×–unlimited FF; virtual-clock determinism |
| 5.5G firmware | RetailOS 1.3, downloads Apple firmware (SHA-256), sparse 8 GiB drive; parks; clock follows host; built-in games; **no working guest audio** |
| nano 3G firmware | RetailOS 1.1.3 on own S5L8702; needs user's own decrypted `osos-1.1.3.bin`; first boot ~20 s; **no sound yet** |
| Computer sync | USB/IP export (iOpenPod syncs games; guest's FairPlay decrypts; decrypted copies kept) |
| Music in games | Synthetic library from user folders; tags; MP3/AAC/M4A/WAV; no `.m4p` |
| Housings | White/black iPod, all nano colours, screen-only |
| Phone/LAN | Serves the library with a wheel page; game audio streamed |
| Platforms | Windows, macOS (universal, not notarised), Linux (AppImage/deb/rpm), Android (arm64), iPhone/iPad `.ipa` (unsigned sideload) |
| Self-update | Yes (per platform as above) |
| Agent hooks | `eapp --control` socket + `fliwheel-ctl` (frames, keys, wheel, touch, states, peek/trace, headless lockstep) |
| Not present | Classic 6G/7G, RepriseOS, Rockbox, music/photos/video/calendar/radio/extensions, real guest audio, accessory emulation, a real boot ROM, decryption without user keys, a catalog/installer |

---

## 9. The gap: what vPod Play must add or beat to surpass this

The existing plan (`docs/VPOD-PLAY-PLAN.md`, written against `4533865`) already
covers metadata, the shared Play contract, per-platform shelves, firmware
bundling, store rules and self-update. **Since 1.4.0 the bar has moved.** The
delta below is what is new or still missing; the labels are priorities.

### 9.1 New in fliwheel 1.3–1.4 and not yet in the plan — must match or use vPod's own better answer

| # | Fliwheel 1.3/1.4 feature | vPod's equivalent today | What vPod Play must ship |
|---|---|---|---|
| D1 | **5.5G firmware inside the app** (download, verify, build drive, boot RetailOS 1.3, park/resume) | vPod's home turf: Classic 6G/7G retail + Reprise on Y2/Mac (LIVE) | Keep the full-simulator floor and make it reachable from the Play shelf in one tap: "Full vPod" mode with the games shelf as an equal first-class mode. vPod must *not* fall back to a 5.5G-only HLE app |
| D2 | **nano 3G firmware on fliwheel's own S5L8702** | vPod has no nano; `02-firmware-matrix.md` parks it | Decide as a lane, not a surprise: a nano 3G guest is the cheapest new S5L8702 target if the owner wants coverage beyond Classic; note Fliwheel's shortcut (FTP sectors from a disk image) and its limit (no sound) |
| D3 | **Sync via USB/IP** (iOpenPod pushes encrypted games; guest FairPlay decrypts; decrypted copy kept) | vPod: guest USB bridge (FAIL TUR 02/04/01) + Linux disk mode (LIVE) | vPod's real USB bridge is the stronger path; the plan should add the **host sync of games** and the "decrypted copy kept for the shelf" behaviour once the guest USB works, and a Linux-disk-mode sync that works today |
| D4 | **An iPod-style game interface** (nano menus, wheel-driven; Games with art/play counts, Recently Played, Shuffle Games) | Mac/Web shelves exist; no iPod-style Play menu | Add the shell: the Play experience must be available *inside the guest UI* (an RVX/extension or a Reprise menu) and on the host shelf; wheels, keyboard and controllers all drive it |
| D5 | **Save states + rewind + fast-forward** with thumbnails, 8 slots, virtual-clock determinism | Guest owns saves; vPod Play exposes nothing | Ship state management on the shelf first (backup/restore/delete per game). Then, if the runner can snapshot guest RAM/device state, a true save state — the runner already parks; formalise it and add FF for games |
| D6 | **Self-update** on every platform | Partial (macOS drive update + extension `--update-all`) | As Phase 4 of the existing plan: digest-checked, guest-stopped, atomic, rollback, disabled in store builds |
| D7 | **Phone page over LAN** with wheel and streamed audio | Web host exists (thin Play tab) | The web target must get the shared Play contract and the controller/wheel parity the plan lists (already Phase 3; re-scope with the 1.4 bar) |
| D8 | **Wheel touch mode** (position input, four titles) | Unknown/not implemented | Add touch semantics to the input contract so the four touch titles work; keep press mode as default |
| D9 | **Housings and hardware skins** | Thematic only | Cosmetic parity: a housing/skin picker in Play (all nano colours; white/black Classic) — cheap, highly visible |
| D10 | **Agent control channel** (frames, input, peek/trace, states, headless lockstep) | Runner frame/input hooks and platform tests | Build the Play test harness as a first-class contract: scripted library → launch → frames → input → return; it is also what keeps the "dogfood" rule honest on every host |

### 9.2 Where vPod can and must beat fliwheel (the owner's "surpass" bar)

| Area | Why vPod wins if it ships |
|---|---|
| **Full iPod emulation** | vPod runs the real Classic OS (retail 2.0.5, RepriseOS), Rockbox 6G/Video, PodBox, RockPod, media, photos, video, calendar, radio, extensions, accessories, sleep/charge — fliwheel has none of these |
| **Audio** | vPod carries the guest's real audio path (I2S/DSP relay); fliwheel's firmware modes have no working guest audio |
| **Game metadata in the main UI** | Flawheel's record is thin (title/id/models/locked/art). vPod Play's plan already promises developer/publisher, release date, description, splash, version, genre; make it real from the repo zips (`Manifest.plist`, `iTunesMetaData`, artwork) and render it in the shelf, the game sheet and the site |
| **Catalog, install and discovery** | Flawheel has none: users find and copy files. vPod has `vpod-install-ctl` catalogs, Get More, and install-from-file; turn that into a curated, guided Play experience (search/filter/recent/favourites, install progress, SHA-256) |
| **Firmware bundling + store rules** | vPod ships sideload builds with firmware bundled and keeps store builds clean — a policy fliwheel sidesteps by asking users for firmware, keys and decrypted OS files |
| **Save-state depth** | Flawheel snapshots the game runtime only; vPod can snapshot the whole machine (guest-owned saves, drive state) if the runner exposes it; at minimum per-game save backup/restore/delete on the shelf |
| **Cross-platform reach** | vPod targets iOS, Android, Linux, Windows, Alpine and Y1/Y2 with the same runner; use the shared Play contract everywhere (the standing parity rule) |
| **Dogfood proof** | Flawheel's coverage is its own tour; vPod's claim must be measured on the real device path (claim → run → screenshot/video), per the dogfood rule |

### 9.3 Ordered plan delta (append to `docs/VPOD-PLAY-PLAN.md`)

1. **Phase 0.5 — Re-baseline at fliwheel 1.4.0**: update the comparison table
   with D1–D10 and record which are already live in vPod. Re-read
   `runtime/src/server.rs`, `runtime/src/library.rs`, `runtime/src/states.rs`
   and `n3g/` at `eac1f01` when this page is revised.
2. **Phase 1 (extend) — metadata beyond fliwheel**: keep the plan's manifest /
   `iTunesMetaData` / artwork extraction; add `developer`, `publisher`,
   `version`, `releaseDate`, `description`, `genre`, `splash`, screenshots to
   `metadata.json` and render them in shelf cards, the game sheet and the site.
3. **Phase 2 (extend) — the iPod-style Play shell**: a wheel-driven Play menu
   inside the guest (Reprise extension) that mirrors the guided experience
   (Games with artwork and play counts, Recently Played, Shuffle, settings),
   backed by the same library service as the host shelf.
4. **Phase 3 (extend) — per-host parity of the shell and input**: wheel touch
   (D8), controller mapping (A/B/D-pad/right stick), keyboard W/A/S/D, Enter,
   Backspace; haptics; housings (D9); phone/LAN page (D7); dual-screen.
5. **Phase 4 — save states + fast-forward**: shelf-level save management first,
   then runner snapshot states if the contract allows; expose rewind only if
   measured cost is negligible on Y2.
6. **Phase 5 — sync the games like fliwheel does (D3)**: make the guest USB
   bridge path work (the Classic's own USB stack) and keep the encrypted game
   sync semantics; add the "decrypted copy stays playable on the shelf" rule
   only where the guest's FairPlay did the decrypting.
7. **Phase 6 — agent/test harness (D10)**: a scripted Play control path per
   host, used for every Play claim.

### 9.4 Boundaries kept

- No keys, games or firmware added to the repo by any lane; the store-build
  rules from `VPOD-PLAY-PLAN.md` §2.3 stand.
- Flawheel's code is GPL-3.0: knowledge and behaviour only, never linked into
  vPod's GPL-2.0 runner. `armv4t_emu` is MIT and `n3g` GPL-3.0 — the `n3g`
  approach is knowledge; the interpreter licence is separate from fliwheel's.
- Fliwheel's own limits are kept honest here: no boot ROM, no Classic, no
  guest audio in firmware mode, no metadata richness, no catalog.

---

## 10. Sources

- github.com/xXJSONDeruloXx/fliwheel at `eac1f01` (v1.4.0, 2026-12-24):
  README.md, docs/releases/v1.2.0–v1.4.0.md, `Cargo.toml`,
  `vendor/armv4t_emu/src/`, `core/src/sys/eapp/`, `n3g/src/`, `runtime/src/`,
  `runtime/web/`, `runtime/games.toml`, `app/src-tauri/src/lib.rs`.
- Local checkout `~/Documents/GitHub/fliwheel` at `4533865` (2026-12-11) for
  the delta; `fliwheel-main/docs/FLIWHEEL_BASELINE.md`.
- vPod side: `docs/VPOD-PLAY-PLAN.md`, `docs/plan/00-mental-model.md`,
  `docs/plan/02-firmware-matrix.md`, `docs/plan/ipod-emulators-analysis.md`.
- Not run: no build, no launch, no measurement on this Mac.
