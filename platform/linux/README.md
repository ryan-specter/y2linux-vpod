# vPod for Linux desktops (Plasma, GTK, X11 and Wayland)

Standalone Linux desktop host for the shared iPod Classic machine
(`firmware/runner`). The window uses the desktop's own theme colors — no
painted shell or iPod body — around the guest's 320x240 RGB565 frames, and
sends the shared key-byte contract to the runner, handles audio output,
folder-to-iTunesDB import, and capability-gated host extensions.

## Build and run

One target builds both the shared runner (with `vpu.c`) and the host:

```sh
make -C platform/linux            # builds vpod-host and vpod-runner
make -C platform/linux test       # host self-test (unit test)
```

The portable headless host has no external GUI headers. Build the windowed
SDL2 host when `libsdl2-dev` (or Homebrew SDL2) is installed:

```sh
make -C platform/linux USE_SDL2=1
./platform/linux/vpod-host
```

`USE_SDL2=1` uses `sdl2-config` or `pkg-config sdl2`. For a non-standard
prefix: `make USE_SDL2=1 SDL2_CFLAGS=... SDL2_LIBS=...`.

The runner is built from `../../firmware/runner` of the same checkout. On
64-bit hosts it links the system FAAD2 (`-lfaad`, `-DVPOD_HOST_FAAD`) when
`neaacdec.h` is installed, which decodes AAC songs; without it AAC jobs are
skipped and MP3 still plays. On 32-bit ARM hosts it links the vendored
fixed-point objects in `firmware/runner/faad/*.o` and a non-PIE text segment
above the guest's fixed low mapping windows.

When `../../firmware/poc/podium-library.c` is present, `make` also builds
`podium-library` beside the host for `--sync`/`--import`.

`vpod-host` looks for the runner, body, firmware partition, Preferences seed,
extensions and library tool beside itself, then in `../../firmware/...` of a
repository checkout, then in `/usr/share/vpod` and `/usr/lib/vpod`. Every
lookup has an environment override (see `--help`).

## Importing a calendar (.ics)

Quick Menu **CALENDAR: IMPORT** opens the desktop file picker (zenity, then
kdialog) for an `.ics` file, stops the guest, validates and copies it into
`<drive>/Calendars/<own name>.ics` with the shared C helper
(`firmware/poc/vpod-calendar.c`), then starts the guest again. Success and
errors go to stderr and a zenity/kdialog message when available. Ubuntu, KDE
and other desktops have no single system calendar API, so this target imports
`.ics` files rather than syncing a system calendar; see `docs/CALENDARS.md`.
The host self-test checks the new `CALENDAR: IMPORT` Quick Menu row and row
counts; `make -C platform/linux` compiles the shared calendar helper into
`vpod-host`.

## vPod Play game shelf

Start with `./vpod-host --play` (or `VPOD_PLAY=1`) to open a game-centric
shelf in the 320x240 panel inside the normal Linux host. The shelf lists
installed games from `<drive>/Reprise/Games` with their `iTunesArtwork` icon
(decoded by the vendored `platform/linux/stb_image.h`), name, version,
developer/publisher, release date and description. Metadata comes from each
bundle's `Manifest.plist`, `iTunesMetaData` and `iTunesArtwork`, with
`firmware/poc/games/catalog-clickwheel.tsv` and
`games/clickwheel-games/metadata.json` as fallbacks, through
`vpod-install-ctl --play-list`.

Use **W/S**, **Up/Down**, the wheel or a click on a tile to select a game;
**Enter/Space** plays it. **Add More** opens the combined RepriseOS and
click-wheel Get More catalog; in a Store build it offers local ZIP/`.ipg`
installation only. Playing stages
`Reprise/Data/Extensions/play-launcher/request` and copies
`play-launcher.rvx` into `Reprise/Extensions/`, then starts the guest straight
into that game. vPod Play is its own variety: the regular vPod Quick Menu has
no Play row (games are reached through Get More); in the `--play` /
`VPOD_PLAY=1` shelf the Quick Menu's **PLAY: ON / SHELF** row returns from a
running game to the shelf or leaves Play. **F10**, right-click or Backspace
opens the Quick Menu.

## Self-update (RepriseOS and our extensions)

In a direct/sideload build, Quick Menu **UPDATE: REPRISEO** stops the guest,
checks the latest RepriseOS release (`RepriseOS/repriseos`), verifies and
installs its core extensions from `repriseos-classic.zip` + `SHA256SUMS`,
updates `Reprise/Firmware/reprise.bin` from the vpod repository's tracked
build, keeps the previous body in `.vpod/backup/reprise.bin`, records the
release in `Reprise/Version/repriseos`, and applies newer copies of our own
RepriseOS extensions from the vpod repository catalog (`--update-all`).
The same operations are available headless as
`vpod-classic --get-more --update-reprise` or
`vpod-install-ctl --update-reprise`. `VPOD_REPRISE_API` and
`VPOD_REPRISE_BODY_URL` override the release/body sources for tests. Store
builds disable all online update verbs and keep manual firmware/game import;\nthe Store Quick Menu **DEV** row opens a picker for a local firmware ZIP or\n`.bin` and imports `reprise.bin`, `osos.bin`, `rockbox.bin`, `rockpod.bin`\nor `podbox.bin` into the host data folder, and the Play shelf's **Add More**\nopens the local game ZIP/`.ipg` picker only.

## Drive: app-owned folder as FAT32 (default)

The guest's iPod drive is a host folder, not a disk image:

- Default folder: `$XDG_DATA_HOME/vpod/drive` (`~/.local/share/vpod/drive`), or
  `$VPOD_DATA_DIR/drive` when `VPOD_DATA_DIR` is set.
- Override: `VPOD_FOLDER=/path/to/folder` or `--folder /path/to/folder`.
- The folder is passed to the runner as `VDISK`; the guest sees a FAT32
  volume whose total and free space match the filesystem holding that folder.
- The live folder drive writes guest changes back into the host folder, and
  `firmware/runner/vdisk.c` can truncate or delete host files it manages. Keep
  the default app-owned folder; point `VPOD_FOLDER` at another directory only
  when the guest may change it. Never use a real music library.
- `VPOD_DISK=/path/to/disk.img` keeps the legacy image-disk fallback only when
  that regular file already exists.
- Before the runner starts, the host prepares the folder: `iPod_Control`
  directories, `Preferences.seed` into `iPod_Control/Device/Preferences` (so
  the first boot skips the language question), the RepriseOS body at
  `/Reprise/Firmware/reprise.bin` (the core loads no extension without it),
  and the desktop `.rvx` extensions into `/Reprise/Extensions`. Y2 hardware
  and online-download extensions are left out, matching the Mac host.
- `VPOD_FIRMWARE=/path/Firmware-38.9.0.5` supplies the firmware partition
  (fonts and resources from the IPSW); it is not shipped with vPod and is
  passed to the runner as `VDISK_FIRMWARE`.

## Importing music

With the guest stopped, import audio files into the folder drive:

```sh
./platform/linux/vpod-host --sync /path/to/music /path/to/drive
./platform/linux/vpod-host --import /path/to/music /path/to/drive
```

The host copies MP3/M4A/M4B/WAV/AIFF files into `<drive>/Import`, then runs
`podium-library --guid <GUID> --ingest` to move them into
`iPod_Control/Music` and write a signed `iTunesDB` for the same GUID the runner
passes to the guest (`PODIUM_GUID`, default `000A270012345678`). An unsigned
database shows No Music on the Classic. `VPOD_PODIUM_LIBRARY` names the tool.

## Theme, materials and hold switch

The window is the user's own desktop theme. The host reads the theme's actual
colors — window background, window text, button background and selection —
and paints every material from them; there is no painted iPod body, glass
wash or bezel left:

- Plasma: `kdeglobals` `[Colors:Window]` (`BackgroundNormal`,
  `ForegroundNormal`), `[Colors:Button]` and `[Colors:Selection]`. A Plasma
  desktop running a Windows 95 theme gives a Windows-95-looking vPod window.
- GTK: the theme's `gtk-color-scheme` (`bg_color`, `fg_color`,
  `selected_bg_color`) in `gtk-3.0` or `gtk-4.0` `settings.ini`.
- When neither names a window color, neutral light/dark materials stand in,
  chosen by theme detection (`GTK_THEME`, `gtk-theme-name`,
  `gtk-application-prefer-dark-theme`, `gsettings` `color-scheme`, the Plasma
  `ColorScheme` name, and `[Colors:Window]` luminance).
- Override with `VPOD_THEME=light|dark` (neutral materials); the Quick Menu
  THEME row toggles between following the desktop and the manual materials.

The 320x240 guest panel and the Click Wheel input surface sit directly on the
theme window background: the wheel is a hairline ring with the theme's own
text as glyph color, the center Select press fills with the theme selection
color, and the toolbar pills use the theme button background. Colors are
re-read every 2 s, so a live theme switch follows within one refresh.

The hold switch is a pill at the left of the toolbar with a readable label in
both themes and the theme selection color as the locked track. Clicking it
(or pressing `H`) sends the runner's hold toggle and stops wheel input
reaching the guest.

## Controls

- Click wheel drag: absolute capacitive pad position (`@xx`, 0..119 clockwise
  from 12 o'clock) with touch lift (`&`). Small back-and-forth thumb wiggles
  cross the guest wheel dead zone and move focus between adjacent items.
- Clicking a wheel sector presses Menu / Next / Play / Prev; pressing the
  center selects. A drag that starts on a sector becomes wheel input, not a
  ring-button click.
- Trackpad/mouse wheel, and `W`/`S` or Up/Down, send one discrete detent per
  event. Key repeat is ignored, so one key press moves one item.
- `A`/`D` or Left/Right: previous/next; `Enter`: select; `Space`: play/pause;
  `Backspace`/`Escape`: Menu/Back; `H`: hold switch; `Q`: quit.
- Right-click anywhere (or press `F10`) to open the in-window **Quick Menu**
  (Resume, Switch System, Mode: Performance/Accurate, Hold, Trackpad Wheel
  Mode, Mouse Lock, Theme: Light/Dark, Play mode on/off/shelf, Developer
  Menu in Store builds, Storage, Calendar: Import, Update RepriseOS
  [direct builds only], Battery: On/Off, RepriseOS toggle for the iPod
  Classic guest, Quit).
- Drag the glass toolbar to move the borderless window; `X` closes it.
- iPod Classic naming + RepriseOS toggle (2026-12-31): host compiles clean
  with `-Wall -Wextra -Werror` on macOS `clang`; `--self-test` passes in
  default and Store modes including the new toggle checks (row count with and
  without the row, ON/OFF label, settings persistence, `resolve_body`
  returning `osos.bin` with the toggle off and `reprise.bin` on, cycling
  never landing on the stock row). Not verified: an SDL2 window on a Linux
  desktop or a real boot of either body on this host.
- System selector pill shows one **iPod Classic** entry (RepriseOS-powered)
  and cycles Rockbox / PodBox / RockPod after it — the stock firmware is not
  a selector row (Rockbox-family only when `VPOD_STORE_BUILD=1` /
  `STORE_BUILD=1`, showing the `"Rockbox UI Simulator"` title and Developer
  Menu). The Performance / Accurate mode toggle
  (`VPOD_EMU_MODE=performance|accurate` + `VPOD_MODE`) lives in the same
  system menu and Quick Menu, and the pill reads `iPod Classic · Acc` in
  Accurate mode and `Press any key to release` while a wheel capture is
  active.
- **RepriseOS toggle** (Quick Menu row, default ON, persisted as
  `repriseos=1|0` in `settings.conf`; `VPOD_REPRISEOS=0|1` overrides):
  decides whether iPod Classic boots RepriseOS or the stock Classic
  firmware. With the toggle off the host stops staging the RepriseOS body
  into the drive. Not offered in locked Store builds; `--system osos` means
  iPod Classic with the stock firmware.
- `EVENT_BACKLIGHT` keeps desktop simulated backlight at 100% and draws a
  `BACKLIGHT LOW` hint when guest backlight is `<= 8/32`.
- `EVENT_CLICKER` (kind 8) gates ring wheel scroll while the guest piezo
  clicker is off; buttons keep working.
- SDL2 builds call `SDL_DisableScreenSaver()` at launch and
  `SDL_EnableScreenSaver()` on exit so the guest's idle frame stays visible.
- `fork_backup_guard()` copies `.rockbox`, `.podbox`, and `.rockpod` into
  `<drive>/.vpod-store/backups/<UTC stamp>/` with `backup.json` before
  `--apply` and `--update-reprise`.
- `vpod-install-ctl` unwraps single-level nested game `.zip` containers
  (ignoring `__MACOSX`) to `Reprise/Games/<id>/Manifest.plist`, and renames
  `Doom` to `Freedoom` when `VPOD_STORE_BUILD=1`.

## Toolbar, trackpad wheel mode and touch screens

The top glass toolbar follows the macOS host left to right: HOLD pill switch,
system selector pill (`iPod Classic`, `iPod Classic · Acc`, or `Press any key
to release` during a capture), `+` Get More (only when the guest firmware
supports it: RepriseOS on non-Store builds or an unlocked Store build; hidden
for Rockbox / PodBox / RockPod and locked Store builds), mute button
with an inline host volume slider, battery pill (`63%` / `AC` / `OFF`,
toggles passthrough), settings/sliders (opens the Quick Menu) and close. The
volume slider sets the host output gain (0..100 %, persisted as
`host_volume` in the settings file); the guest volume stays independent. `+`
opens Get More with the same four groups as the Mac submenus and Android
pages: **Click-wheel Games**, **Games**, **Apps**, **Extensions**. Enter on a
group lists its items from the host catalog tool (`vpod-install-ctl`, shipped
beside the host; override with `VPOD_EXTENSION_CATALOG`), 9 rows at a time
with `n/total` in the footer. **Games** ends with **Install from File…**, which
opens the desktop file picker (zenity, then kdialog) for a local unencrypted
zip or `.ipg` bundle. Choosing an item asks first: `"<name> INSTALL? ENTER:
INSTALL & RESTART  ESC: NOT NOW"` (or UPDATE / REMOVE); Enter stops the guest,
downloads and checks the package, applies it to the folder drive, starts the
guest again and says `"<name> INSTALLED - VPOD RESTARTED"` (the restart-notice
contract, docs/GUEST-RESTART-NOTICES.md). Esc cancels without touching the
drive. Y2-only and host-provided extensions (Wi-Fi, Bluetooth, radio, TV-out,
YouTube Music, power off, RepriseOS update, ExtDiag, Get More, Voice Memos, USB
debug, iAP auth, battery percentage) never appear. The same tool verbs ride the
CLI (`--get-more --list all`, `--stage KIND ID`, `--remove KIND ID`, `--apply
DIR`, `--inspect-file PATH`, `--install-file PATH`).

**Trackpad Wheel Mode** (default ON, persisted `trackpad_wheel=1|0`, toggle
in the Quick Menu): a single-finger touchpad contact while the window is
focused and the pointer is inside it, or a touchpad click, enters capture.
The pointer is hidden and confined to the window; motion moves a virtual
finger around the wheel with the macOS mapping (96 counts per turn, 3.75°
each, `wirePos = ((raw * 5 + 3) / 4) % 120`); a click presses the wheel
button under the virtual finger (center Select, or Menu/Next/Play/Prev
sectors). Any key (Esc) or right-click exits. The host reads the touchpad
directly from `/dev/input/event*` (protocol B multitouch, non-direct
touchpads with `ABS_MT_POSITION_X/Y` and pointer/buttonpad or tool-finger
capabilities); regular mouse motion exits capture immediately, so mice are
unaffected.

**Mouse Lock** (opt-in, default OFF, persisted `mouse_lock=1|0`): a regular
mouse click on the wheel with Mouse Lock on captures relative mouse motion
onto the same virtual wheel; any key, right-click or focus loss releases it.

**Touch screens:** SDL finger events (with `SDL_HINT_TOUCH_MOUSE_EVENTS=0` so
the system does not synthesize a second mouse stream) drive the same wheel
and toolbar hit-testing as the mouse: a tap selects the wheel button under
the finger, a circular drag drives the capacitive wheel (`@xx` + `&`), and
taps on toolbar buttons work. Touch input never starts a window drag.

## Battery and charging passthrough

The host reads `/sys/class/power_supply` (battery `capacity`/`status`,
AC `online`) every 1 s and writes the shared battery contract
(`firmware/runner/host_battery.h`, `docs/BATTERY-PASSTHROUGH.md`) to
`<data>/power/power.json`, passed to the runner as `PODIUM_POWER_JSON`:

- laptop on battery: `has_battery:true`, `external_power:false`, real percent;
- charging on AC: `external_power:true`, `charging:true`, real percent -> bolt;
- full on AC: `status:"Full"`, `full_latched:true`, 100 % -> Charged;
- plugged in, not charging (charge limit): `external_power:true`,
  `charging:false` -> external, not charging;
- no battery (AC-only box): `{"battery":{"has_battery":false}}` -> 100 % on
  battery, no bolt, no Charged mark.

`PODIUM_POWER_SUPPLY_DIR` points at `<data>/power/power_supply` with
`AC/online` = 0, so the runner's USB cable switch stays off (desktop hosts do
not pass USB through). The **Quick Menu** row `BATTERY: ON/OFF` toggles
passthrough (default ON) and persists `battery_passthrough=1|0` in
`$XDG_CONFIG_HOME/vpod/settings.conf` (`~/.config/vpod/settings.conf`);
off writes `{"battery":{"enabled":false}}` -> 100 % on battery, no bolt, no
Charged. `VPOD_BATTERY_PASSTHROUGH=0|1` overrides the setting for a run;
`VPOD_SETTINGS_FILE` and `VPOD_HOST_POWER_DIR` override the settings file and
the power-supply directory for tests.

## Audio

The runner writes PCM to its stdout (`AUDIO_OUT=-`) and the host reads it on a
pipe, so the runner never blocks on a FIFO without a reader and a closed sink
cannot kill either process (`SIGPIPE` is ignored). The audio thread owns the
output sink and swaps it when the guest changes the sample rate; the frame
thread only publishes the rate and volume under a mutex. Sinks, in order:
`VPOD_AUDIO_CMD` (a shell command that receives the rate as `%d`), `pw-cat`,
then `aplay`.

## Video

`VPOD_VIDEO` or a `podium-video` helper beside the host (or in
`/usr/lib/vpod`, `/data/podium/bin`) is passed to the runner as `PODIUM_VIDEO`.
The helper is not built by this target; without it the guest shows video UI
but no decoded picture.

## Engine

On x86_64 and aarch64 Linux hosts the shared runner selects the host JIT where
permitted or falls back to the portable interpreter (`interp.c`). On 32-bit
ARM Linux hosts the existing ARM32 native/JIT path is available when the host
permits executable guest mappings.

## Storage location (unified store)

The Quick Menu's **STORAGE** row picks where vPod keeps its files, matching
the macOS/Android store contract: the app-owned drive folder, the microSD
card or any other mounted volume it finds under `/media` and
`/run/media/<user>` (Raspberry Pi OS desktop mounts land here too), and —
when `zenity` or `kdialog` is installed — a **CHOOSE FOLDER** entry that can
pick a folder *on* the card or anywhere else. The choice is whatever
filesystem the system mounted: the selected folder itself becomes the iPod
drive and vPod keeps its metadata in `<location>/.vpod-store`, guarded by the
`vpod-owned` marker. Existing files show up in the guest as drive contents,
so prefer a dedicated folder rather than your Music library. Older installs
that already have `<location>/.vpod-store/drive` keep using that nested drive.
The choice persists in `settings.conf` as `storage_location=...`; switching
rows restarts the runner onto the new drive. `VPOD_DRIVE_LOCATION=DIR`
overrides it for one run (the same variable the macOS host takes); an unowned
`.vpod-store` or a link in its place is refused with an explanation on stderr
and the app-owned drive stays.

A fresh start is never offered here; erasing remains a clearly-asked choice
in the Y2 setup and the macOS app, never a host side effect.

Tests: `sh test-storage.sh` builds `test-storage.c` (contract helpers:
claim, reuse, refusal, preservation) and drives the real headless host with
a fake runner to check `VDISK=<location>` from both `VPOD_DRIVE_LOCATION`
and the saved settings key, legacy `.vpod-store/drive` compatibility, the
refused-store fallback, and that foreign files and guest files survive a
restart.

## Raspberry Pi OS (apt-based) package notes

Raspbian needs no new repo: this platform's Makefile and host already carry
the armhf path (32-bit ARM links the vendored fixed-point FAAD objects and
moves the text segment out of the guest's low mappings; the runner and host
are the same two binaries everywhere else). A package would install:

- `/usr/lib/vpod/runner` (built from `firmware/runner`, `make runner`);
- `/usr/bin/vpod-host` (this host, `USE_SDL2=1` on desktop; headless works);
- `/usr/bin/vpod-classic` (a copy of `platform/alpine-armv7/vpod-launch` —
  it exports the body/runner paths, keeps `VPOD_FOLDER`/`VPOD_DRIVE_LOCATION`
  overrides, and lets the host's own storage choice apply);
- `/usr/share/vpod/reprise.bin` (guest body) and `Preferences.seed`;
- `/usr/share/applications/vpod-classic.desktop` (already in this platform).

Data layout stays the same as every desktop target: state under
`$XDG_DATA_HOME/vpod` (drive, power JSON), settings at
`$XDG_CONFIG_HOME/vpod/settings.conf`, and — when the user picks a card —
the chosen folder as the drive with metadata in `<location>/.vpod-store`
(legacy nested `.vpod-store/drive` stays supported). An apt package is then a plain `dpkg-deb`
of those files (Section `x11`, Depends `libsdl2-2.0-0 | dummy`, plus the
FAAD objects linked statically on armhf), with `armhf` and `arm64` builds
from the same source. Pi OS desktop's automounts appear under
`/media/<user>/<label>` and the host's mount scan offers them in the STORAGE
row; headless boards get the same choice via `VPOD_DRIVE_LOCATION` or the
saved setting.

## Packaging

`make -C platform/linux stage` builds a self-contained tree under
`platform/linux/.stage`: host, runner, `podium-library`, helpers and
`play-launcher.rvx` when present. Direct builds also carry `reprise.bin`,
`osos.bin`, the bundled desktop extensions and Rockbox/RockPod bodies when
available; `make STORE_BUILD=1 stage` carries only open-source Rockbox bodies
and leaves firmware/game installation to local ZIP import.

## Gaming Extras (pause, save states, rewind)

Quick Menu **GAMING EXTRAS** (also `G` while the guest runs) opens the card
from `docs/GAMING-EXTRAS.md`: the ON/OFF toggle, Pause/Resume, Rewind hold and
step back/forward, and Quick Save/Load plus slots 2 and 3. The setting is
stored as `gaming_extras` (`VPOD_GAMING_EXTRAS` overrides a run) and defaults
**off** in regular vPod and **on** in vPod Play, matching the contract.

The host only talks to the runner: a command is one line `<seq> <verb> [arg]`
written to `$RUNNER_TMP/gx.cmd.tmp` and renamed to `gx.cmd`, and the runner
answers in `gx.state`, which drives the labels (`PAUSE`/`RESUME`,
`REWIND: HOLD`/`STOP`, the slot list and the rewind frame count). Starting the
guest sets `RUNNER_TMP`, `VPOD_GAMING_EXTRAS=1`, `VPOD_GAMING_DIR` (the
per-guest slot folder under `$XDG_DATA_HOME/vpod/gaming/classic`) and
`VPOD_GAMING_GAME`. The runner half of that protocol is being merged into
`platform/linux` from the platform/macos work (comms note) — until it lands the
card says "TAKES EFFECT WITH THE NEXT GUEST" and the rows are inert.

## Now Playing (MPRIS)

The host owns `org.mpris.MediaPlayer2.vpod` on the session bus named in
`DBUS_SESSION_BUS_ADDRESS`: `org.mpris.MediaPlayer2` (Identity, DesktopEntry
`vpod-classic`, CanQuit false) and `org.mpris.MediaPlayer2.Player`
(PlaybackStatus, Metadata, Position, Rate, the Can* flags). PlayPause, Next,
Previous, Play, Pause and Stop become the guest's own key bytes
(`P`/`F`/`B`), so the desktop's media keys work without the host touching the
guest. Metadata comes from the file the runner announced
(`$RUNNER_TMP/nowplaying`), read as ID3v2 `TIT2`/`TPE1`/`TALB` from the
drive — read only, never written — with the file name as a fallback.

The D-Bus client is ~300 lines of the host's own code (no libdbus); the
self-test runs it against a stand-in bus over a socketpair: auth, Hello,
RequestName, Properties.Get returning `Stopped`, and PlayPause landing in the
key log. Live track and play-state events come from the runner's
`FRAMEOUT_EVENT_TRACK`/`FRAMEOUT_EVENT_PLAYSTATE`, which are not on this branch
yet, so a running guest shows `Stopped` until they arrive.

## Idle screen: sleep lock

While the guest is awake the host keeps one `systemd-inhibit --what=idle:sleep
--who=vPod --mode=block` child, so the desktop does not blank or suspend before
the guest shows its own idle frame. It stops with the guest and while HOLD is
on. `VPOD_SLEEP_INHIBIT=0` turns it off; `VPOD_SLEEP_INHIBIT_CMD` replaces the
command for tests.

## Numeric install progress

`vpod-install-ctl` reports its progress as the shared record
(docs/INSTALL-PROGRESS.md): `<pct><TAB><phase><TAB><done><TAB><total><TAB><eta>`
in `$VPOD_PROGRESS_FILE`, rewritten atomically. The phase marks are the same
(`5 DOWNLOADING`, `55 VERIFYING`, `75 STAGED`, `80 INSTALLING`, `100 DONE` or
`FAILED`); a download adds its own byte counts — `<done>` and `<total>` grow
through the DOWNLOADING slice (5–55, byte-proportional) and `<eta>` carries
whole seconds remaining from a rolling 3-second rate window, each `-1` when
unknown. The host runs Get More installs on a worker thread, re-reads the
record and paints a card with the phase, the byte counts and the ETA
(`INSTALL EQUALIZER / DOWNLOADING · 12.3 of 35.2 MB · 2:41 remaining`), a bar
and the number until the tool finishes, then restarts the guest with the same
restart notice as before. Without `VPOD_PROGRESS_FILE` the tool behaves
exactly as it did.

## vPod Play: silent boot, exit return, Expose full firmware

In `--play` the guest boots **silently**: the panel shows the shelf's
`STARTING <game>` card and the guest's boot screens until the launched game
puts its window up (`FRAMEOUT_EVENT_GAME_LIFE` = 1), so the owner only ever
sees the game and the Play window. When the guest leaves the game the
play-launcher extension writes `exit` to
`<drive>/Reprise/Data/Extensions/play-launcher/status`; the host stops that
guest and returns to the shelf with `GAME CLOSED - BACK TO THE SHELF`. `Esc`
during a silent boot also returns to the shelf. The shelf's second tile,
**Expose full firmware** (persisted `play_expose_firmware`, default off),
shows the guest's own boot screens.

A Play launch also seeds RepriseOS USB Debug on by default for that boot
(`Reprise/Data/Extensions/usb-debug/.settings` `0003` = on, `0002` = off, the
guest extension's own setting store) so a Play build keeps USB debug on.

## Store build: bundle check

`make stage` ends with `tools/check-bundle.py --target linux --variant
<direct|store> --path .stage` (override `CHECK_BUNDLE`, `BUNDLE_POLICY`; the
check is skipped with `BUNDLE_CHECK=0`). Both variants stage the same firmware
payload set; a `STORE_BUILD=1` stage adds `store-copy.json` and ships no
click-wheel catalog or game archives. `tools/bundle-policy.json` has no linux
store variant yet (comms note to the bundling owner), so a store stage is
checked by the host's own store rules — store-copy present, no catalog, no
`.ipg` — and the build says so; once the policy gains the store class the
checker enforces it.

## Verification

- Wave 1 (VPOD-106, 2027-01-01): `make -C platform/linux test` PASS on this
  Mac (clang, `-Wall -Wextra`): self-test in default, light, dark and Store
  modes with new checks for Gaming Extras (gx.cmd lines, gx.state parsing,
  labels, slot verbs, default OFF in vPod and ON in vPod Play), the MPRIS
  server against a stand-in session bus (auth, Hello, RequestName, Get →
  `Stopped`, PlayPause → key log), ID3v2 title/artist/album, the sleep lock
  starting and stopping a real child, the numeric progress card at 45%, the
  Play silent boot / game window / Expose full firmware frames, the
  usb-debug seed bytes and the launcher `exit` note returning the shelf;
  `sh test-get-more.sh` PASS; `sh test-wave1.sh` PASS (install-ctl progress
  file reaching `100 DONE`, direct stage passing `tools/check-bundle.py`,
  store stage carrying `store-copy.json` and no catalog, and the store check
  refusing a leaked catalog). The SDL2 build (`-DVPOD_USE_SDL2`) also compiles
  clean on this Mac. Renders: `renders/VPOD-106/` (`linux-gaming.png`,
  `linux-quickmenu-gaming.png`, `linux-install-progress.png`,
  `linux-play-boot.png` plus the existing toolbar/get-more frames). Built, not
  verified: a live SDL2 window on a Linux desktop, a real D-Bus session bus
  (only the stand-in socketpair bus), systemd-inhibit against a real logind,
  a real guest answering gx.cmd/gx.state, and a real play-launcher status note
  — all of those need the runner merge and a Linux machine.
- Sparse worktree (2027-01-01): `make -C platform/linux` builds without
  `firmware/poc/vpod-calendar.c` (the Makefile defines `VPOD_NO_CALENDAR` and
  the CALENDAR row says the helper is not in this build), so a sparse
  platform checkout builds and tests.

- Edited under the 2026-12-30 low-disk limit: a single-file host compile with
  `-Wall -Wextra -Werror` and `vpod-host --self-test` pass; the full
  `make all` (runner + host) built once in Docker `vpod-build:latest` before
  the limit and passed `--self-test`.
- Battery passthrough (2026-12-30): host compiles clean with `-Wall -Wextra
  -Werror` on macOS `clang`, Debian `gcc` in Docker `vpod-build:latest`
  (`-Wno-format-truncation` for pre-existing warnings) and Alpine `musl gcc`;
  `--self-test` passes in default, light, dark and Store modes. Headless run
  with a capture runner shows `PODIUM_POWER_JSON` / `PODIUM_POWER_SUPPLY_DIR`
  set and the contract JSON for charging 63 %, on-battery 63 %, full 100 %,
  not-charging 80 %, 99 %/100 % charging, no battery, toggle off; each JSON
  parses through VPOD-8's `firmware/runner/host_battery.h` to `c 63`, `u 63`,
  `f 100`, `r 80`, `c 99`, `f 100`, `u 100`, `u 100`. Needs the shared
  runner battery change (`host_battery.h` + `s5l8702.c` battery lines) synced
  into this branch before the guest shows the bolt/Charged; the host has not
  been run against a live Linux laptop battery or an SDL2 window.
- Trackpad wheel mode, touch screens and toolbar parity (2026-12-30): host
  compiles clean with `-Wall -Wextra -Werror` on macOS `clang` (headless and
  Homebrew SDL2), Debian `gcc` in Docker `vpod-build:latest` (headless and
  SDL2, `-Wno-format-truncation` for pre-existing warnings) and Alpine 3.20
  `musl gcc`; `--self-test` passes in default, light, dark and Store modes
  with new checks for toolbar order and `+` gating, `iPod Classic · Acc`,
  battery labels, volume slider/mute/persistence, Quick Menu rows, touch
  taps/drags, Get More overlay (`list`/`get`), wire-position bijection,
  trackpad contacts and mouse lock. Self-test renders:
  `renders/VPOD-13/` (`linux-toolbar.png`, `linux-accurate.png`,
  `linux-quickmenu.png`, `linux-getmore.png`). Built, not verified on
  hardware: real `/dev/input` touchpad classification and reading, a real
  touch screen via SDL finger events, live pointer confinement/hidden cursor,
  and live PipeWire/ALSA output through the host volume slider.
- vPod Play shelf + self-update (2027-01-01): host compiles clean with
  `make -C platform/linux vpod-host` (`-Wall -Wextra`); `--self-test` passes
  in default/light/dark/Store and checks the Play row, shelf metadata rows,
  selection, launch request, `play-launcher.rvx` copy and Add More behavior;
  `test-get-more.sh` covers `--update-all`, `--play-list`, `--update-reprise`
  with a fake RepriseOS release/body (extension/body/backup/version/own update
  apply) and Store refusal. Built, not verified: a live SDL window, real
  icon decode on a Linux desktop, live GitHub download, and guest gameplay
  after a Play launch.
- Calendar import (2027-01-01): Quick Menu **CALENDAR: IMPORT** uses the
  shared `firmware/poc/vpod-calendar.c` helper. Verified on this Mac: host
  compiles with `-Wall -Wextra` and `make -C platform/linux test` passes
  (self-test in default/light/dark/Store and `test-get-more.sh`). Built, not
  verified: the live SDL window and zenity/kdialog picker on a Linux desktop.
- Get More groups + Install from File (VPOD-65, 2027-01-01): the "+" card now
  has the four catalog groups and one group's items, with the shared host
  catalog tool (`vpod-install-ctl`, same states and acceptance rules as the
  Mac host: RepriseOS homebrew package zip and unencrypted click-wheel .ipg,
  encrypted `.sinf`/DRM/p7b bundles refused before staging). Choosing an item
  shows the ask, Enter stops the guest, stages, applies and restarts, Esc
  cancels. `--self-test` checks the groups, hidden Y2-only rows, ask/cancel,
  install/update/remove, Install from File and refusal codes 82-86, 107-113,
  131-147; `test-get-more.sh` checks the tool end to end. Verified on this Mac
  with clang `-Wall -Wextra -Werror` and the self-test; built, not verified:
  the live SDL window, zenity/kdialog picker and guest restart on a Linux
  desktop.
- Not run in this round: a Linux boot of RepriseOS from a fresh folder drive,
  MP3/AAC playback, Python-free import against a built `podium-library`, live
  SDL2 window materials and PipeWire/ALSA output. Treat the boot path as
  **built, not verified**.
- Unified storage (2026-12-30; root-drive layout updated 2027-01-01): host
  compiles clean with `-Wall -Wextra -Werror` on macOS `clang` headless;
  `--self-test` passes with the new STORAGE-row label checks (codes 91-92);
  `test-storage.sh` passes (unit claim/reuse/refusal/preservation + headless
  host with a fake runner: `VDISK=<location>` from `VPOD_DRIVE_LOCATION` and
  the saved `storage_location` setting, legacy `.vpod-store/drive` kept,
  refused-store fallback with a stderr explanation, absent-card fallback,
  foreign and guest files intact across a restart). `firmware/runner/vpod-store.h` synced into this branch verbatim
  from the master working tree (the shared store header; uncommitted there —
  its owner still owns the merge). Built, not verified: a live Linux desktop
  (zenity/kdialog picker, real SD card on FAT/exFAT, SDL2 window row, guest
  boot onto the store drive).
