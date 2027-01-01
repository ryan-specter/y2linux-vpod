# vPod and vPod Play as Y2Linux / Y2Reborn apps (Beta 10 app SDK)

`vpod/` and `vpod-play/` are two Reborn app packages built from one codebase
and one compiled program (`vpod-app`): **vPod** (full iPod Classic, RepriseOS)
and **vPod Play** (games only, feature-flagged with `"args": ["--play"]` in
its manifest; `VPOD_PLAY=1` and `Y2_PROGRAM_ID=vpod-play` are also honoured).
The older draft files (`vpod.application.json`, `iridium.app.json`,
`reprise.app.json`, `vpod-y2reborn-launch`, `vpod-y2reborn-usb-hook`,
`test-y2reborn-sdk.sh`) are untouched.

## The SDK contract this targets (Y2Linux `origin/main` 13163a08, 1.0.0-beta.10.4)

Sources: `docs/APPS.md`, `docs/developer/APP-GUIDE.md`, `docs/developer/PROGRAMS.md`,
`sdk/c/y2program.h`, `sdk/y2app`, `platform/crates/y2-platform/src/commands/session/`.

- **App = one folder** with `manifest.json`. Schema 1 fields: `schema` (1),
  `id` (lowercase letters, digits, `-`, `.`; its folder and data name), `name`
  (1-40 chars), `version` (1-32), `api` (2-4; 2 for this app), `role`
  (`app` | `home`), `exec` (a file inside the folder), `args` (optional list,
  up to 16), `description` (≤ 200), `permissions` (`sound`, `network`,
  `files` read-only, `vibration`, `music`, `full_access`), `buttons`
  (`standard` | `game`, api 4). Unknown fields are refused. `icon.png` beside
  the manifest is a square PNG 80-512 px, ≤ 256 KB. `assets/` and `LICENSE`
  travel with the app. Unknown files are allowed.
- **Install:** copy the folder to `Apps/<name>/manifest.json` on Internal
  Storage or the SD card, then on the player hold **Back** on Home, choose it,
  **Install**. From a shell: `y2-platform app install --from /media/sd/Apps/vpod`,
  `y2-platform app open --id vpod`, `app close`, `app remove --id vpod`.
  Installed to `/data/apps/<id>/app` + `/data/apps/<id>/data`; limits 128 MB
  and 2 000 files. `y2app install APP --to STORAGE` copies a built app into
  `Apps/`.
- **Launch and lifecycle:** the session daemon (`y2-platform` session) runs one
  program in front. cwd is the app folder; env `Y2_SESSION_SOCKET`,
  `Y2_PROGRAM_ID`, `Y2_PROGRAM_DATA` (also `HOME`, `TMPDIR`), `PATH`; stdin and
  stdout are `/dev/null`, stderr goes to
  `/data/logs/session/<id>/startup-last.jsonl`. Apps run isolated as their own
  user unless the manifest grants `full_access` (then as root; the player asks
  on Install). `y2_open()` connects to the session; `Y2_END` (SIGTERM) must be
  answered within 5 s; holding **Back** (~0.8 s) leaves an app with
  `"buttons": "standard"` (short Back is the app's own `Y2_BACK`); with
  `"buttons": "game"` all buttons are the app's and holding Power sends
  `Y2_MENU` and the app must offer a way out.
- **Display and input:** the app owns the 480×360 surface: `y2_pixels()`,
  `y2_fill`, `y2_text`/`y2_text_sized` (Y2_SMALL 19 px, Y2_NORMAL 32 px,
  Y2_LARGE 52 px), `y2_image` (0xAARRGGBB), `y2_shade`, `y2_line`, `y2_disc`,
  `y2_ring`, `y2_present()`. Events come from `y2_wait(p, ms)`:
  `Y2_PRESSED`/`Y2_RELEASED` with `Y2_WHEEL_ON` (down/clockwise),
  `Y2_WHEEL_BACK` (up), `Y2_SELECT`, `Y2_BACK`, `Y2_PREVIOUS`, `Y2_NEXT`,
  `Y2_PLAY`, `Y2_VOLUME_UP/DOWN`; `Y2_REDRAW`; `Y2_END`; `Y2_MENU`.
  Screen off/on and sleep are handled by the SDK; wait with `y2_wait`, never a
  busy loop.
- **Sound:** `y2_sound_open(p, rate, channels)`, `y2_sound_write()` (16-bit
  PCM, ~0.2 s buffered, returns frames taken or -1 when headphones are pulled),
  `y2_play`/`y2_play_on` for games. Permission `sound` (or `full_access`).
- **Network:** `y2_fetch`/`y2_request` (8 MB cap, 8 s connect / 20 s idle) or
  own sockets with `network`; own files with `y2_save`/`y2_load` (no
  permission); read-only storage with `y2_open_file`/`y2_list` (`files`).
- **Build and checks:** `y2app build APP` cross-compiles C/C++ with
  `arm-linux-gnueabihf-gcc` (`-mcpu=cortex-a7 -mfpu=neon-vfpv4
  -mfloat-abi=hard -mthumb`, PIE), links the SDK library, and checks the ELF
  (32-bit ARM hard-float, only player libraries, glibc ≤ 2.44), names, icon,
  manifest and 500 files / 24 MB. `y2app check APP` also prints source hints;
  `y2app sim APP` runs it on the host (SDL 2 window or `--script`/`--shots`
  headless); `y2app pack APP` writes a zip (`Apps/<id>/...`) and a store tar.gz.

## What is in this package

| File | Role |
| --- | --- |
| `vpod/manifest.json`, `vpod/icon.png`, `vpod/*.c`, `vpod/vpod.h` | full vPod app source (`id: vpod`, `api: 2`, `exec: vpod-app`, permissions `full_access`, `sound`) |
| `vpod-play/manifest.json`, `vpod-play/icon.png`, symlinked `*.c`/`vpod.h` | vPod Play (`id: vpod-play`, same `exec`, `"args": ["--play"]`), same source tree — one codebase, feature-flagged |
| `vpod/assets/` (built) | `vpod-runner` (armv7 hard-float engine, `firmware/runner` + `faad/*.o`), `reprise.bin` (RepriseOS 2.0.5), `catalog.json` |
| `vpod-play/assets/` (built) | the same plus `play-launcher.rvx` |
| `play-launcher/` | RepriseOS extension (rvx SDK 2.21): request-file gated launch |
| `tools/make-play-catalog.py` | builds `catalog.json` from the shared game catalogs |
| `tests/mock-runner.py` | mock engine for the host simulator tests |
| `build-app.sh` | cross-builds the engine, the extension and both app packages |
| `test-reborn-app.sh` | host simulator proof (flows, requests, key bytes, install) |
| `build/` and `dist/` | outputs; `dist/vPod-Reborn-app-0.10.0-preview.20270101.zip` is the release asset |

### Full vPod

`vpod-app` opens the 480×360 surface, claims the drive (the SD card store
`/media/sd/.vpod-store/drive` with its `vpod-owned` marker when `/media/sd`
is writable, else its own `Y2_PROGRAM_DATA/drive`), starts
`assets/vpod-runner` on `assets/reprise.bin` with the folder drive (`VDISK`),
reads IPF1 frames from the frames FIFO (converted RGB565 → RGB32) and draws
the 320×240 guest panel 1:1 centred with a hairline bezel, "vPod" and
"Hold Back to leave". Wheel/buttons map to the shared key bytes (the same
table as `vpod-y2reborn-input`): wheel down/up `e`/`q`, Select `\n` then `0`,
Menu/Back `M`/`m`, Previous `B`/`b`, Next `F`/`f`, Play `P`/`p`, volume
`V`/`v`/`N`/`n`. PCM from the engine's stdout goes to `y2_sound_open(rate, 2)`
(rate from the `AUDIO_RATE` event, volume from the `VOLUME` event). On
`Y2_END` (hold Back) the engine gets EOF (`HIBERNATE_ON_EOF=1`) then SIGTERM
and the app closes within the 5 s budget.

### vPod Play

Same binary with `--play`:

- **Boot:** stages `@games` in the request file and starts RepriseOS. The
  display is the guest's 320×240 frame scaled 1.5× (480×360) with nearest
  neighbour — no iPod chrome around the screen. The user is locked to the
  Games screen: while no game is running (`GAME_LIFE` 1 not seen), Back is
  intercepted by the host and returns to the picker (never forwarded, so the
  guest cannot leave the Games menu); while a game runs all keys go to it.
- **Quit:** the engine reports `FRAMEOUT_EVENT_GAME_LIFE 7` (1 = a click-wheel
  game mapped its 0x18000000 window, 0 = it dropped; the same shared change as
  VPOD-33's contract, in `firmware/runner/frameout.h` + `s5l8702.c`). On 0 the
  host stops the guest immediately and returns to the picker.
- **Picker:** native 480×360 screen: game tiles with decoded artwork
  (`iTunesArtwork` JPEG or a PNG icon; monogram tile when none), name, source
  (RepriseOS / Click-wheel), a details line (name, author, version, size,
  source) and an **Add more** tile. Games come from `Reprise/Games/*` and
  `Reprise/Apps/*` `Manifest.plist` files; details are enriched from the
  bundled catalog.
- **Choose a game:** stages the game id in
  `<drive>/Reprise/Data/Extensions/play-launcher/request`, ensures
  `Reprise/Extensions/play-launcher.rvx`, starts the engine; the extension
  launches it at boot, and the host goes straight to the game view.
- **Add more:** lists the shared catalog — the rows `vpod-install-ctl` serves
  for vPod Play (`kind id name version author bytes url media_url sha256 file`):
  RepriseOS homebrew games (`games/reprise/catalog.tsv`, kind `game`) and the
  unencrypted Apple click-wheel games (`firmware/poc/games/catalog-clickwheel.tsv`,
  kind `clickwheel`) — 55 entries in the bundled asset (7 + 48). Selecting one
  downloads with `curl` (media URL first, then raw URL), verifies SHA-256,
  unpacks with `unzip`, installs RepriseOS packages under `Reprise/Games` or
  `Reprise/Apps` as the zip lays them out, and cleans click-wheel manifests
  like `vpod-install-ctl` (drops `Digest2`, `GameMode`, `Supersede`; clears
  `DRM` and `Verify`). The picker refreshes when the install returns.

### Play Launcher extension (`play-launcher/main.c`)

VPOD-33's request-file contract with one addition: a request line that is a
game id launches that game at the first idle turn of the UI (exactly as if
selected on Extras > Games); a request line `@games` pushes the stock Games
screen (`RV_SCREEN_STOCK("games", RV_TEXT(games), RV_STOCK_SCREEN_GAMES)`);
with no request file the extension does nothing, so the same image is inert in
a full vPod. The request is spent (deleted) before acting, so it is one-shot
and a list build during the launch cannot re-read it.

## Build, install, run

```sh
# cross-build both packages (needs docker images vpod-arm:latest and
# vpod-arm:soft, ~/Documents/GitHub/y2linux with origin/main Beta 10.4+,
# and an rvx-sdk 2.21 at RVX_SDK; see build-app.sh)
sh platform/y2reborn-sdk/build-app.sh

# host proof with the SDK simulator (no player)
sh platform/y2reborn-sdk/test-reborn-app.sh
```

Install on a player: copy the `Apps` folder from
`dist/vPod-Reborn-app-0.10.0-preview.20270101.zip` to Internal Storage or the
SD card (so you have `Apps/vpod/manifest.json` and
`Apps/vpod-play/manifest.json`), then hold **Back** on Home, choose vPod or
vPod Play, **Install**, then open it with **Select**. Hold **Back** to leave
either app. Or from a shell: `y2-platform app install --from /media/sd/Apps/vpod`.

## Proven, and not proven

Proven on this Mac (SDK simulator + mock engine, `test-reborn-app.sh`):

- `y2app build`/`check` for both apps cross-compile to 32-bit ARM hard-float
  and pass the SDK checks (manifest schema 1, icon 160×160, names, ELF
  libraries and glibc, 6-7 files, ~11.6 MB each). `vpod-app` is 361 KB; the
  engine is 778 KB; the package zip is 9.18 MB.
- vPod Play: picker with icons + details + Add more; choosing a game stages
  `request=2048` and starts the engine; `GAME_LIFE 1` shows the game full
  bleed at 1.5× with no chrome; Back in game is forwarded (`M`), `GAME_LIFE 0`
  stops the engine (EOF → exit 0) and returns to the picker; default boot
  stages `@games` and Back on the Games screen is not forwarded and returns to
  the picker; Add more downloads a `file://` package with curl, checks
  SHA-256, unzips and installs it into `Reprise/Games`, and the picker shows
  it.
- Full vPod: starts the engine, draws the guest panel 1:1 centred, forwards
  wheel steps (`e`), Select (`\n`, `0`) and exits cleanly on `Y2_END`.

Not proven:

- **On Y2 hardware:** no player was reachable; the app has not been installed
  or run on Y2Linux/Reborn. Audio on device, the real engine's boot under the
  app, the SD-card store path and the 5 s exit budget are untested there.
- **RepriseOS side of the Play Launcher:** a host boot of RepriseOS 0.5.5 on
  `firmware/guest/classic-2.0.5/reprise.bin` with a disk image carrying the
  bundled extensions + `play-launcher.rvx` (rvx SDK 2.21, matching the
  bundled packages) reached the Main menu but the request file was not
  consumed and the Games screen did not open. The extension's boot path on
  the real guest is therefore unverified; debug on a player/emulator
  (Settings > Extensions shows whether it loaded, and its state).
- **Click-wheel downloads:** the shared catalog URLs point at
  `ryan-specter/y2linux-vpod/main/games/clickwheel-games/...`; those packages
  are not tracked in this tree (only `catalog.tsv`), so the download path was
  proven with a local package, not with a 25-70 MB click-wheel zip.
- **Store submission:** both manifests ask for `full_access` (Phase A,
  hand-install; the player asks on Install) and will not be accepted by the
  app store as-is. A sandboxed Phase B manifest (`sound`, `network`) needs the
  engine to run isolated and the drive in app storage, and was not built.

## Notes

- `y2app check` prints one hint: "It uses sleep." The `usleep` calls are
  polling waits inside the engine stop and download/unzip loops, where each
  loop turn calls `y2_wait(p, …)` / the progress callback; the main loop waits
  with `y2_wait`.
- The app maps SDK events to key bytes with the same table as
  `platform/y2reborn-sdk/vpod-y2reborn-input`; the shell mapper is not used at
  runtime because the app is C.
- `FRAMEOUT_EVENT_GAME_LIFE 7` is the only change to the shared runner in this
  branch (`firmware/runner/frameout.h`, `firmware/runner/s5l8702.c`), matching
  VPOD-33's diff in `vpod-port`.
