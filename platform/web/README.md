# vPod Web (browser) target

Run the iPod Classic simulator in a browser. This is a new target alongside
`platform/macos` and `platform/android`; it does not touch them or the `y1`
branch.

## Build

```sh
# Direct/sideload build (bundles firmware, extensions and the game catalog)
sh platform/web/build.sh
python3 -m http.server -d platform/web/build 8080
# open http://127.0.0.1:8080/

# App Store / Play Store flavour (no proprietary firmware, extensions,
# games or catalog; manual firmware and game ZIP imports only)
VPOD_STORE_BUILD=1 sh platform/web/build.sh
```

`build.sh` uses Docker `emscripten/emsdk:latest` by default; set `EMCC=emcc`
(for a local Emscripten SDK), `EMCC_IMAGE=<image>` or `VPOD_WEB_OUT=<dir>` to
override. `VPOD_WEB_SKIP_RUNNER=1` reuses an existing wasm runner when only the
shell/assets changed. Output goes to `platform/web/build` (ignored by git):

- `vpod-runner.js` + `vpod-runner.wasm`: the production Classic runner compiled
  for wasm32 (interpreter path, 512 MB fixed linear memory).
- `index.html`, `styles.css`, `app.js`, `worker.js`, `web-core.js`, `config.js`:
  the iPod Classic shell with an on-screen click wheel, system selector,
  Hold switch, firmware/disk pickers, calendar import, vPod Play shelf and log.
- `assets/firmware/` (`reprise.bin`, `osos.bin`, optional Rockbox bodies),
  `assets/extensions/*.rvx` (bundled RepriseOS extensions plus
  `play-launcher.rvx`) and `assets/manifest.json` in the sideload build only.
- `games/catalog.json` and `games/clickwheel-assets/`: merged RepriseOS homebrew
  and Click Wheel Games Preservation Project catalog, with publisher, release
  date, description, icon and splash metadata when
  `games/clickwheel-games/metadata.json` provides them. RepriseOS homebrew ZIPs
  are copied under `games/`. The store build writes an empty catalog.

## What works today

- **vPod Play shelf**: installed games under `Reprise/Games/<folder>` show their
  icon/artwork, name, developer/publisher, version, release date, description
  and optional splash image. Values come from the installed `Manifest.plist`,
  `iTunesMetaData` and `iTunesArtwork`, then the built-in catalog/metadata.
  Choosing a game boots straight into it through `play-launcher.rvx` and the
  staged launch request; leaving the game stops the guest and returns to the
  shelf.
- **Add More**: one combined, searchable catalog dialog lists RepriseOS homebrew
  and click-wheel games with metadata and Install/Reinstall state. Installing
  downloads the package, rejects Git LFS pointers, verifies the ZIP path safety
  and writes `Reprise/Games/...` (click-wheel manifests are reduced to the keys
  Classic OS accepts; `.sinf`, `.p7b` and Finder droppings are skipped).
- **Local game import**: **Install game zip…** imports an unencrypted `.zip`
  into the assigned writable folder drive. Encrypted `.ipg` bundles are rejected
  with an explanation; the browser has no FairPlay decryption path.
- **Self-update**: **Update RepriseOS & Extensions** checks
  `https://api.github.com/repos/RepriseOS/repriseos/releases/latest`, downloads
  and verifies `repriseos-classic.zip` / `SHA256SUMS` when the release carries a
  core `.rvx` set, updates installed/bundled official extensions from
  `RepriseOS/extensions/catalog/catalog-v1.json` and vPod/Iridium extensions
  from `ryan-specter/y2linux-vpod/main/repriseOS-extensions/packages`, each
  checked against its SHA-256, and writes them into `Reprise/Extensions/`.
  A future release that publishes a `reprise.bin` asset updates
  `Reprise/Firmware/reprise.bin`; the current v0.5.5 release is schema 2 and
  publishes no device body or core `.rvx` bundle, so the existing body is kept
  and the release extension bundle step is skipped honestly. The feature needs
  a writable folder drive and a browser/network that permits the GitHub
  downloads; failures are logged and shown, never treated as success. Store
  builds disable online updates.
- **Firmware and store rule**: direct builds bundle RepriseOS, iPod Classic
  2.0.5 and the usable RepriseOS extensions so a fresh install can boot
  offline; store builds bundle no proprietary Apple firmware, extensions, games
  or catalogs. The page still accepts local firmware files in either build.
- **Calendar (.ics) import**: the controls card has a **Calendar (.ics)** file
  input. With an assigned folder drive it validates the file with the same
  rules as `firmware/poc/vpod-calendar.c`, sanitizes its name and writes
  `Calendars/<name>.ics` through the File System Access handle, updating the
  drive snapshot so the next Power on mounts it. The iPod Classic Calendars app
  reads `Calendars/*.ics` (see `docs/CALENDARS.md`).
- **Runner and boot**: `test-web.sh` builds the same sources for Node and checks
  the real boot lines `S5L8702 cold boot at 08000000` and
  `cpu: host interpreter (performance mode)`.

## Limits and exact blockers (not yet working in the browser)

1. **Frame output**: wired. `frameout.c` has an `__EMSCRIPTEN__` path that
   converts each present to RGB565 and calls `vpod_web_post_frame`, which posts a
   transferable `frame` message to the page; `app.js` converts RGB565 to RGBA and
   paints the `#screen` canvas.
2. **Input**: button presses from the page are posted to the worker but the
   runner does not read them yet; it needs a wasm-side event queue feeding the
   guest click-wheel/button state.
3. **Audio**: stdout DAC streaming has no browser sink yet (WebAudio hook
   needed).
4. **No host JIT in wasm32**: `jit.c` only selects host JITs for `__aarch64__`,
   `__x86_64__`/`_M_X64`; wasm uses the interpreter (Performance/Augmented and
   Accurate both do so until a wasm JIT exists).
5. **Fixed guest mappings**: the runner's `mmap(MAP_FIXED)` calls fail on
   wasm32; the S5L8702 model falls back to its backing store and the interpreter
   boots (confirmed in the Node smoke test). Code that casts guest addresses to
   host pointers (e.g. `mach_probe_hit`) would need a wasm guard if probes are
   enabled.
6. **Main loop**: the guest runs a blocking loop inside the worker, which is
   correct for the page staying responsive, but the worker is single-threaded
   and there is no SharedArrayBuffer requirement yet.
7. **Browser network/CORS**: GitHub release and raw downloads are attempted
   directly with `fetch`; a browser/network that blocks cross-origin release
   assets will show the real failure. Live install, update and File System
   Access flows were not exercised in a headed browser here.
8. **Play launcher on disk**: the staged play request/extension path matches
   the native hosts, but whether the wasm drive's `VDISK_MANIFEST_EXTRA` stage
   reaches the guest launcher in a live boot was not observed in a browser.

## Checks run

```sh
sh platform/web/build.sh                    # exit 0, writes build/vpod-runner.wasm (443 KB)
sh platform/web/test-web.sh                 # PASS: wasm runner boots guest interpreter
node --check platform/web/app.js
node --check platform/web/worker.js
node --check platform/web/web-core.js
node --check platform/web/config.js
# Focused Node checks: real Tetris Manifest.plist/iTunesMetaData, zip path safety,
# RepriseOS v0.5.5 release manifest (schema 2, zero core .rvx), synthetic schema-1
# bundle, RepriseOS/vPod catalog package selection, catalog normalization.
VPOD_WEB_OUT=/tmp/vpod-web-store-build VPOD_STORE_BUILD=1 VPOD_WEB_SKIP_RUNNER=1 \
    sh platform/web/build.sh                # store build: empty catalog, no firmware/extensions
```
