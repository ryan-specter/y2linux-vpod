# vPod on the web and vPod Play: the no-download experience

Status: 2027-01-01. This page says what the browser target is, what exists
today, and what is planned. Checked against the trees at this date:
`platform/web/` in the platform/macos worktree (the web lane) and the game
archive now in `games/clickwheel-games/`.

## Why

The owner's aim: the web-based vPod and vPod Play experience must give the full
experience without the visitor downloading anything. The page opens, the iPod
runs in the tab, and the games come from the project's own GitHub repository.

## What the repository now provides (landed)

`tools/games-assets` reads every click-wheel package (52 zips in this tree plus
the 14 packages only the public GitHub repository carries, read from their
unpacked copies with the LFS pointer as the hash) and writes beside the zips:

- `games/clickwheel-games/assets/manifests/<slug>.Manifest.plist` — untouched
  manifest of each package.
- `games/clickwheel-games/assets/icons/<slug>.jpg` — untouched `iTunesArtwork`.
- `games/clickwheel-games/assets/splashes/<slug>.png` — 320x216 565L
  launching artwork converted to PNG.
- `games/clickwheel-games/metadata.json` — one record per package: name,
  version, GUID, publisher/developer, genre, release date, a description
  derived from the package fields, platforms (1 = iPod 5G, 2 = nano,
  3 = classic), the zip's SHA-256 and size, its direct download URL
  (`media.githubusercontent.com/media/ryan-specter/y2linux-vpod/main/games/clickwheel-games/<zip>`)
  and the paths of its manifest, icon and splash.
- `www/assets/games/{icons,splashes}` — the same images for the static site.

`tools/site/clickwheel.py` turns `metadata.json` into the GitHub Pages page
`/games/clickwheel/` (the Click Wheel Games Preservation Project archive), and
`tools/games-assets --check` verifies the assets are in sync with the zips.

## What the browser target has today (the web lane: platform/web)

Landed in the worktree, not yet published:

- `firmware/runner` compiled to WebAssembly (Emscripten, interpreter path,
  512 MB fixed linear memory). `worker.js` runs it in a worker; `app.js` paints
  frames, sends click-wheel and button bytes, and streams audio.
- Two experiences in one shell: **vPod** (the whole iPod) and **vPod Play** (the
  game shelf), switched with the `xp-switch` buttons.
- vPod Play scans `Reprise/Games` on the assigned drive, reads each game's
  `Manifest.plist`, `iTunesMetaData` and `iTunesArtwork`, merges the built-in
  catalogue, shows icon, name, publisher/developer, version, release date,
  description and splash, and launches a game by staging `play-launcher.rvx`
  and its request file (the same contract as the native hosts).
- `platform/web/build.sh` gathers everything the page needs into the build:
  the firmware bodies (`reprise.bin`, `osos.bin`, …) and extensions for a
  direct build, the RepriseOS homebrew zips, `games/catalog.json` built from
  `catalog-clickwheel.tsv` plus `games/clickwheel-games/metadata.json`, and the
  icons/splashes copied under `games/clickwheel-assets/`.
- `serve-demo.mjs` is a local demo server (range requests, `/games/` from the
  build or the repo, firmware from the repo).
- `VPOD_STORE_BUILD=1` produces the store flavour: no firmware, no catalog, no
  online downloads; manual import only.

## The no-download plan

1. **One static host.** The site's `/vpod/web/` page serves the contents of
   `platform/web/build`. GitHub Pages publishes `www/` on every `main` push
   (`.github/workflows/pages.yml`); `wrangler.toml` stays as the Cloudflare
   alternative for the Captain. `WEB_PORT_URL` in `tools/site/gen.py` switches
   the "Use On Web" button from "soon" to the live URL once it is deployed.
2. **Games come from the repository, not from a download.** `catalog.json`
   points every click-wheel game at its zip in
   `ryan-specter/y2linux-vpod` (GitHub LFS media URL). The page fetches a zip
   only when the visitor picks that game, unpacks it into the drive's
   `Reprise/Games/<GUID>/`, and stages the launcher.
3. **No firmware to supply.** The direct build already bundles the firmware
   bodies and extensions the guest needs; the store flavour keeps manual
   import.
4. **A drive that needs nothing on disk.** vPod Play should be able to run on a
   workspace it creates in browser storage (IndexedDB/OPFS) seeded from the
   catalogue, so a visitor who has not attached a folder can still play. The
   local-folder drive stays for vPod with the visitor's own library.
5. **Publish and verify.** Publish the build with the next release, point
   `WEB_PORT_URL` at it, and verify the page in a browser: main menu, wheel,
   a click-wheel game launched from the archive, return to the shelf.

## Plan versus landed

| Piece | State on 2027-01-01 |
| --- | --- |
| Manifests, icons, splashes, `metadata.json` in the repo | landed (`tools/games-assets`, `--check` passes) |
| GitHub Pages archive `/games/clickwheel/` | landed, linked from `/games/` and the footer |
| Web shell with vPod and vPod Play, WASM runner boots | landed in the web worktree; not yet published |
| `build.sh` merges `metadata.json` into `catalog.json` and copies icons/splashes | landed in the web worktree; picks up `metadata.json` once the worktree includes the archive |
| Click-wheel zip fetched from the repository on pick | landed in `app.js`/`build.sh` |
| Browser-created drive seeded from the catalogue | plan |
| Public web URL, `WEB_PORT_URL` set | plan; release owner VPOD-71 |
| Gameplay of every click-wheel title in the browser | not verified; each title needs a live run and a frame capture |
