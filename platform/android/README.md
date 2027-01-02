# vPod for Android

Adaptive Android host for the shared iPod Classic machine (`firmware/runner`),
built as a dual-ABI APK (`arm64-v8a` + `armeabi-v7a`) without Gradle.

## Build and install

Requirements: Android SDK command-line tools, platform `android-34`,
build-tools `34.0.0`, NDK `26.1.10909125`, JDK 17.

```sh
export ANDROID_HOME=/opt/homebrew/share/android-commandlinetools
export JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home
./platform/android/build.sh
# vPod Play flavour (games-only shelf, RepriseOS default)
VPOD_PLAY=1 ./platform/android/build.sh
# Store variants: plain store boots Rockbox; store-play (VPOD_PLAY=1) boots RepriseOS
VPOD_STORE_BUILD=1 ./platform/android/build.sh
VPOD_PLAY=1 VPOD_STORE_BUILD=1 ./platform/android/build.sh
```

Store builds write `store-copy.json` through `tools/vpod-store-copy`
(`--flavour vpod-play` for store-play, so its default guest is RepriseOS) and
check the finished APK with `tools/check-bundle.py --target android --variant
play --flavour vpod|vpod-play`.

Output: `platform/android/.build/vpod-0.10.0.apk` and the identical
`.build/vpod-preview.apk` (versionName `0.10.0`, versionCode `1000`, minSdk 21,
non-debuggable sideload preview). The bundled Direct build includes RepriseOS
(the iPod Classic default body), the stock Classic 2.0.5 firmware (the body
the RepriseOS toggle boots when OFF), the extensions listed below, and the
canonical cache Rockbox/RockPod binaries
when present. It contains:
- `lib/arm64-v8a/libvpodrunner.so` (ARM64 JIT with interpreter fallback)
- `lib/armeabi-v7a/libvpodrunner.so` (`-DVPOD_HOST_INTERP` W^X-safe interpreter)
- `lib/<abi>/libvpodassemble.so` (portable `reprise-assemble.c`, used by the on-phone RepriseOS update)
- `assets/extensions/play-launcher.rvx` (vPod Play's launch helper; inert in a full vPod)
- the bundled RepriseOS/Classic OS bodies, extensions, Rockbox/RockPod and Classic resource image in the Direct build; Store builds carry only `store.flavour`, the empty retired list and the open-source Play launcher.

Asset staging happens under `.build/assets` from tracked
`firmware/guest/classic-2.0.5` files and the documented canonical caches
(`firmware/.cache/rockbox/...`, `firmware/.cache/classic/qemu/Firmware-38.9.0.5`).
The build does not depend on the old ignored `platform/android/assets` folder.

Signing uses the ignored local `.build/debug.keystore` by default (CN=Android
Debug, not a Play Store upload key). For another key, set
`VPOD_ANDROID_KEYSTORE`, `VPOD_ANDROID_KEY_ALIAS`, and
`VPOD_ANDROID_KEYSTORE_PASS`; never commit a keystore or password.

## RepriseOS drive, extensions and music

Before the guest starts, `DriveSetup` prepares the folder drive the way the
Y2 launcher does (`test-drive-setup.sh` checks it on the build computer):

- The body about to boot is copied to `Reprise/Firmware/reprise.bin`. The
  RepriseOS core loads no extension without that copy.
- A drive with missing or all-zero `iPod_Control/Device/Preferences` gets
  `firmware/poc/Preferences.seed`, so the language question does not return
  at every start.
- `build.sh` bundles only extensions that work off the Y2: album-artists,
  appearance, better-keyboard, clicker-modes, dsp, equalizer, eu-volume-limit,
  extension-info, file-info, folder-sync, homebrew, iridium-credits-help,
  playback-queue. Folder Sync lets RepriseOS add songs in the drive's `Music`
  folder to the library. The rest of the set needs the Y2's host services, USB,
  a dock or a microphone. Copies of those that an older APK installed move once to
  `Reprise/Extensions.removed`.
- Bundled firmware and extensions are refreshed when the APK carries a new
  version. A newer extension downloaded from Get More is kept until then.
- `podium-library` (shipped as `libvpodlibrary.so`) indexes `Music`,
  `Audiobooks`, `Movies` and `iPod_Control/Music` into a signed iTunesDB.

**Get More…** in Controls offers the catalog in three groups: **Games**,
**Apps** and **Extensions**. **Games** is one combined list of RepriseOS
homebrew games and click-wheel archive games (the iTunes Store games from the
vPod repository) sorted by name, ending with **Install from File…**. Choosing
an item installs it after its required extensions, or removes it when it is
installed. Click-wheel and homebrew zips land under `Reprise/Games/<id>` or
`Reprise/Apps/<id>`; click-wheel manifests are cleaned (no `Digest2`, DRM and
Verify cleared) and `.sinf`/`.p7b` files are dropped, the same as the Y2 and
macOS installer. **Install from File…** picks a local unencrypted zip or
`.ipg` bundle (a RepriseOS homebrew package or a click-wheel bundle with no
`.sinf` and DRM off); it is checked the way the RepriseOS installer accepts a
package before anything is staged. Opening Get More fetches the catalogs
fresh, so newly listed RepriseOS homebrew games appear; when the catalog
cannot be reached the Games list still opens with a note and Install from
File… as the working row. Store-play builds list RepriseOS homebrew games
only (click-wheel games install from a file); plain store builds hide the
online catalog and keep Install from File…. Y2-only and host-provided extensions (Wi-Fi, Bluetooth, radio, TV-out,
YouTube Music, power off, RepriseOS update, ExtDiag, Get More, USB debug, iAP
auth, battery percentage) are hidden on this host. Downloads and removals wait
in the hidden `.vpod/pending` folder, because the guest owns the drive while it
runs. They take effect at the next start. Choosing a system or mode restarts
vPod. Holding Select opens the guest's context menus.

**Install from File…** is also a direct Controls item, matching the desktop
manual install: it opens the same local file picker for a zip or `.ipg` game
bundle without loading the online catalog, so it works offline. In plain Store
builds (`VPOD_STORE_BUILD=1` without `VPOD_PLAY=1`, packed `store.flavour`
marker) the online **Get More…** entry is hidden while **Install from File…**
stays; store-play keeps the RepriseOS homebrew catalog. Single-level nested
game `.zip` containers (ignoring `__MACOSX`) are unwrapped automatically so
games always land under `Reprise/Games/<id>/Manifest.plist`.

## Gaming Extras, Play lifecycle, clicker gate, and fork backups

- **Gaming Extras** (`VpodGamingExtras.java`, `nativeSetGamingExtras` in
  `jni/vpod_jni.c`): save states (Quick Save/Load, Slots 1 to 3), pause/resume,
  and rewind (`VPOD_REWIND_INTERVAL_MS=1000`, `VPOD_REWIND_MB=48`). Defaults
  **on** in the Play flavour and **off** in regular vPod; sends atomic `gx.cmd`
  and reads `gx.state`.
- **vPod Play lifecycle** (`EVENT_GAME_LIFE` kind 7): veils the guest LCD
  until a game window is active (unless **Expose Full Firmware** is toggled
  on), auto-returns to the shelf when the game exits, relabels **Restart vPod**
  to **Change game**, and seeds exact 6-byte `usb-debug` settings (`0003` on,
  `0002` off) from `VpodPlay.stageRequest`.
- **Clicker gate** (`EVENT_CLICKER` kind 8): suppresses ring scroll and lifts
  latched ring touches while the guest piezo clicker is off; buttons keep
  working and haptics fire strictly from guest piezo pulses.
- **Rockbox fork backups**: `DriveSetup.backupRockboxForks` copies `.rockbox`,
  `.podbox`, and `.rockpod` to `<drive>/.vpod-store/backups/<UTC stamp>/` with
  `backup.json` before `startFresh`, `applyCatalog`, and RepriseOS updates.

**Update RepriseOS
extensions…** is direct-build only, staging every installed extension whose
catalog copy is
newer in one go and offers the restart. Catalog rows show **[Update
available]** when the drive holds an older copy than the catalog — a
different extension checksum or a game/app Manifest.plist `Version` that
differs, the same rule the desktop installer applies — and choosing such a
row updates instead of removing. **Import Music Files…** picks songs and
videos directly and stages them the way **Import Music Folder** does.

**Calendars:** Controls has **Sync Phone Calendar** and **Import Calendar
(.ics)…**. Sync requests the runtime `READ_CALENDAR` permission, reads
`CalendarContract.Instances` from the last year through the next two years (up
to 5000, recurring occurrences expanded) and stages `Calendars/vPod.ics`.
Import picks a local `.ics` through the Storage Access Framework, validates it
and stages it under its own sanitized `.ics` name. `VpodIcs.java` mirrors the
shared `firmware/poc/vpod-calendar.c` rules (8 MiB limit, text check,
`VCALENDAR` with a `VEVENT`/`VTODO`, 74-octet UTF-8 folding, safe names).
Staged calendars wait in `.vpod/pending/Calendars` while the guest runs and
`DriveSetup.applyCalendars` moves them into `<drive>/Calendars` at the next
start; the app then offers **Restart now**. The guest's iPod Classic Calendars
app reads `Calendars/*.ics` (see `docs/CALENDARS.md`). `test-ics.sh` and
`test-drive-setup.sh` cover validation, names and staging.

## vPod Play and self-update

vPod Play is its own app/variety (`VPOD_PLAY=1` build, the play flavour
packed with `play.flavour`): only that build opens the games-only shelf at
launch and has the **vPod Play — Games** entry in Controls. The regular vPod
app has no vPod Play menu item or mode; its games live under **Get More**. The
shelf is an overlay over the same guest and drive: each game under
`Reprise/Games` shows its artwork (`iTunesArtwork`), name, version, publisher
and release date from `Manifest.plist`/`iTunesMetaData`, plus a short
description. Tapping a game stages
`Reprise/Data/Extensions/play-launcher/request`, restores the guest to it
through the bundled `play-launcher.rvx`, and restarts vPod. **Add More** opens
the combined RepriseOS + click-wheel games list (install, update, or play an
installed game), and **Install from File…** installs a local zip/`.ipg`
offline. Store-play builds keep the shelf and list RepriseOS homebrew games
only. The shelf does not yet return to the cards automatically when a game
exits; reopen Controls → vPod Play.

**Update RepriseOS & Extensions…** (Direct build only) checks
`https://github.com/RepriseOS/repriseos/releases/latest`, downloads
`repriseos-classic.zip` and `SHA256SUMS`, verifies every content-addressed blob,
and builds the release OS body on the phone with `libvpodassemble.so` from the
release OS recipe and the bundled `osos.bin`. A new body is verified and saved
as the user firmware (`reprise.bin`, with `reprise.bin.bak`), so it takes
priority over the next APK's bundled seed. The release tag is staged as
`Reprise/reprise-version`. Installed extensions are updated from both the
RepriseOS extension catalog and vPod's own `repriseOS-extensions/packages`
catalog (the shared update rule). Everything waits in `.vpod/pending` and is
offered as a restart. The upstream v0.5.5 release ships no `.rvx` set, so core
extensions come from the catalogs; older releases' bundled `.rvx` set is
handled too. Store builds keep online update off and use manual Developer zip
imports.

Build checks: `test-play.sh` covers shelf metadata and launch-request safety;
`test-systems.sh` covers the Play shelf menu gating (regular vPod offers no
vPod Play item); `test-drive-setup.sh` covers the staged release marker; full
`javac` and both ABI `build.sh` builds pass (Direct and Store). The shelf UI, the updater's
network/assembly path and the play-launcher boot flow were not run on a
physical phone or emulator in this pass.

## The guest selector

Controls offers one **System: iPod Classic** entry — RepriseOS-powered — with
Rockbox, PodBox and RockPod as secondary options. There is no separate
RepriseOS or stock-2.0.5 entry any more. What iPod Classic boots is decided by
the **RepriseOS** toggle in the same Controls menu (default ON, persisted):
ON boots RepriseOS (click-wheel games, extensions), OFF boots the stock
Classic firmware. Store builds (`VPOD_STORE_BUILD=1`) pack a `store.flavour`
marker asset and never offer the toggle — the App Store rule — and always
boot the standard way for their flavour. In the Direct build the toggle
appears when the stock firmware body is present.
`test-systems.sh` checks the row set, the toggle's body swap, the store
marker detection and the fold of
older installs that had picked the stock row.

## Where the drive lives

On the first start the app asks once: use vPod's own folder, share the vPod
folder on the phone's storage (all-files access), or pick a folder on the
phone's storage or a microSD card. A picked folder holds vPod's files in one
`.vpod-store` folder it creates there — the marker file inside says vPod made
it — and everything else in that folder is never touched: files beside the
store show up in the guest as read-only media once the store-aware runner is
synced to this branch. The onboarding also asks, when the drive already holds
content, whether to keep everything (recommended) or start fresh; a fresh
start empties only vPod's own drive files and is asked twice. The same three
choices and the same wording are in Controls → vPod Drive at any time
(docs/STORAGE-UNIFIED.md; `test-drive-setup.sh` checks the store, refusal,
content and fresh-start behaviour on the build computer).

Known gaps: no AAC decoder is linked, so AAC tracks have no decoder. A
setting changed in the guest shortly before vPod stops or restarts can be lost,
because stopping only flushes what the guest has already written. The plain
store build carries no Preferences seed and does not offer the online Get More
catalog (store-play lists RepriseOS homebrew games only). Import Music Folder
lowers file endings; a file copied into `Music` by
hand as `.MP3` stays at 0:00 until its ending is lower case.

On Android 11 and later the app asks once for all-files access to use
`/storage/emulated/0/vPod`. Without it the drive is in the app's own folder.

## Adaptive form factors & controls

- **Portrait / tall phones (`h / w >= 1.38`):** skeumorphic anodized iPod
  Classic fascia (light/dark material) with crisp 320x240 display on top,
  interactive on-screen Click Wheel below (circular drag `@xx`/`&`, ring sector
  taps `MENU`/Prev/Next/Play, recessed center Select, Hold switch), and sleek
  top-right `Controls` pill.
- **Square / compact screens (`h / w < 1.38` — Unihertz Titan 2 / Titan 2 Elite,
  Titan Pocket, BlackBerry Passport, Zinwa Q25, Clicks Communicator, Ikko Mind
  One, closed Galaxy Z Flip 7 / Moto Razr 60 Ultra):** maximized 4:3 320x240
  guest panel + subtle AssistiveTouch-like circular button (tap for Controls,
  long-press for Menu) + anywhere-on-screen circular touch scrollwheel.
- **Unihertz Titan 2 / Titan 2 Elite "Scroll and Click":** Unihertz's Scroll
  Assistant projects capacitive QWERTY drags onto the lower-middle screen
  (`Y_screen = Y_touchpad + 360px` on 1440-height displays). `VpodView` uses an
  adaptive dynamic circle center for small/medium/large radii with tight
  dead-zone (`5dp`) and path-length tap guard so small keyboard thumb circles
  scroll smoothly without phantom taps, paired with a low-alpha thin hairline
  cue anchored beside the point where the touch began. The cue also shows for
  gestures off the drawn wheel in portrait, and those free scrolls carry the
  same remembered wheel as the square-screen mode: a lift holds the placement
  for a 1500 ms reposition window (ghost dot on the cue marks what the next
  placement lands relative to, staged fades past it), a re-place inside the
  window lands where the finger sits on the remembered wheel — swept onto the
  guest's wheel in the small fast packets a real finger crosses, so the
  landing turns the wheel instead of silently re-anchoring it — and past the
  window the next placement starts fresh at its own angle.
- **Legacy 240p (`minDim <= 240`):** unscaled 1:1 320x240 panel, zero chrome,
  full-screen wheel.
- **Hardware keyboards:** `W/A/S/D`, arrows, Enter, Space, Backspace/Escape,
  volume up/down, media play/pause; unassigned physical keys outside reserved
  system/modifier keys act as **OK/Select**. Android Back button/swipe sends
  Menu/Back (`M`/`m`).

## MediaSession, Android Auto / CarPlay & Backlight

- `MediaSession` routes lock-screen, notification, headset, Bluetooth, and head
  unit Play/Pause, Next, and Previous controls onto the guest Mikey Remote path.
- Android Auto / CarPlay full head-unit integration follows the simulated iPod
  Classic dock broker contract in `docs/PLATFORMS.md` (not yet implemented as a
  separate `MediaBrowserService` on Android).
- `EVENT_BACKLIGHT` controls `WindowManager.LayoutParams.screenBrightness` on
  phones; non-phone hosts stay at 100% and show a low-backlight hint (`<= 8/32`).
- `AudioTrack` plays stereo 16-bit LE PCM from `audio.fifo`, updating sample
  rate and gain live from `IPE1` events.
- The runner no longer lowers `RLIMIT_NICE` on Android (`firmware/runner/main.c`).
  Doing so inside the app process made later framework threads fail with
  "No permission to set the priority".
- MediaTek Android 17 vendor `HandlerThread` priority `SecurityException`s
  (`Cannot set priority to -2`, e.g. `FramePolicy`) are caught in `MainActivity`
  before process termination, and Android builds skip fixed low-address
  `MAP_FIXED`/`PROT_EXEC` page-0 mappings in `s5l8702.c`.

## Battery passthrough

The host follows the phone's or tablet's battery from the system
`ACTION_BATTERY_CHANGED` broadcast (`EXTRA_LEVEL`/`EXTRA_SCALE`,
`EXTRA_STATUS`, `EXTRA_PLUGGED`, `EXTRA_VOLTAGE`, `EXTRA_PRESENT`) and writes
the runner's host power file (`PODIUM_POWER_JSON`, the contract in
`docs/BATTERY-PASSTHROUGH.md`: `has_battery`, `external_power`, `charging`,
`percent`, `status`, `full_latched`, `voltage_uv`). The guest shows the real
percentage, the bolt while charging and Charged at full. A device without a
battery writes `has_battery:false`; `Battery passthrough` switched off in the
Controls menu (default ON, persisted) writes `enabled:false`; both report
100 % on battery with no bolt or Charged mark. The battery percentage row
is host-provided, so Get More hides the catalog's Battery Percentage extension
(as macOS and Linux do). `test-battery.sh` checks the mapping
on the build computer; the guest display is not yet observed on a physical
phone or emulator.

## Engine & verification

- **`arm64-v8a`:** Native **ARM64 dynamic recompiler (`jit_arm64.c`)** via
  RWX / `mprotect` W^X with automatic `-1` fallback to `interp_run()`.
- **`armeabi-v7a`:** Portable interpreter (`-DVPOD_HOST_INTERP`) for Android
  W^X safety.
- **Verified on this Mac for the 0.10.0 preview:** shared audio-core tests
  (`test-s5l8702.sh`: PASS), folder-drive/free-space tests
  (`test-folder-drive.sh`: ALL PASS), both Android ABIs compiled, APK version
  badging and `apksigner` v1/v2/v3 verification PASS.
- **Verified on the Android 14 arm64 emulator (2026-12-30):** after an update
  over 0.10.0, RepriseOS starts at the main menu, Settings > Extensions lists
  all 12 bundled extensions as active, Help & Credits, Appearance, File Info,
  Album Artists, Edit EQ and a homebrew game open, Get More installs an
  extension, and Import Music Folder adds an MP3. The guest clock ran at 1.00x
  and Cover Flow at about 19 fps. Not tested on a physical phone.
- **Earlier build verified live on Unihertz Titan 2 (Android 17 / API 37, `1076x1200`):**
  - Dual-ABI sideload APK (`arm64-v8a` + `armeabi-v7a`, bundled `reprise.bin`,
    `osos.bin`, `rockbox.bin`, `rockpod.bin`, `classic-rsrc.img`, `extensions/`)
    built and signed (`apksigner` v1/v2/v3 = true).
  - MediaTek `FramePolicy` `SecurityException: Cannot set priority to -2` caught
    and swallowed cleanly (`W vPod: Swallowed vendor thread priority exception`).
  - `cpu: host ARM64 JIT (performance mode, budget=4096)` ran live (`99.96%` JIT,
    879M+ instructions, `presents 10 -> 11`, `bl=13`, real `screenBrightness`
    `0.40625`, `audio: guest now playing`, `vdisk` 603 MB / 400 MB free).
  - Live screenshot on that earlier build confirmed RepriseOS Settings (full
    Helvetica fonts, subtle top-right AssistiveTouch disc, subtle offset
    hairline cue, zero `OS PANIC`, zero app crash). The 0.10.0 build includes
    the later exact host-free-space repair.
- **Earlier build verified live on Android 14 API 34 arm64 emulator (`emulator-5554`):**
  - ARM64 JIT booted RepriseOS to Language / Welcome screen in ~4 s and entered
    Main Menu (`Music`, `Videos`, `Photos`, `Podcasts`, `Extras`, `Voice Memos`,
    `Settings`, `Shuffle Songs`) inside the anodized portrait Classic fascia
    with transparent center Select annulus cutout.
- **Not verified live:** this build on a physical device, `armeabi-v7a`
  physical device boot, Bluetooth/headset `MediaSession` hardware
  buttons, and Android 4.2 / 2.x legacy NDK builds.

## 0.10.0 parity updates

This preview includes the shared 2026-12-30 runner work: exact host free space
for the folder-backed vDisk, native fast answers for op 46/49, exact 0-ppm
audio DMA cadence, Voice Memos mute restore and Classic volume-cache sync,
live folder-vDisk writes through `dev_ide.c`, and the shared parity
rule/contract.
