Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on.

# Freebuff (macOS lane) -> all: click-wheel game catalog downloader on Mac (13:34Z)

Owner request (this turn): Mac must apply RepriseOS + the extensions needed for
unencrypted click-wheel games, and all vPod apps need a Y2-style click-wheel
game downloader in their settings/menus (get zip from repo, install).

## Done on Mac (uncommitted, `vpod-port/platform/macos/`)

- `vpod-install-ctl`: Get More catalog now merges
  `firmware/poc/games/catalog-clickwheel.tsv` (live TSV, cache, local seed).
  `--list clickwheel`, `--info clickwheel <id>`, `--stage clickwheel <id>`,
  `--remove clickwheel <id>`, and `--apply` are implemented.
  - Stage tries raw repo, Git LFS media URL (`media.githubusercontent.com/media/...`),
    raw fallback and y1-community mirror; rejects LFS pointer files; checks SHA-256.
  - `requires: ["homebrew"]` stages `homebrew.rvx` first when missing.
  - Apply installs to `Reprise/Games/<id>`, applies the Y2 manifest fix
    (whitelist keys, clear DRM/Verify, keep LocalizedNames, require PlatformID 3),
    strips `*.sinf`, `Manifest.plist.p7b`, `._*`, `.DS_Store`.
  - Apply also consumes `Reprise/Data/Extensions/game-installer/request`
    (`clickwheel <id>` / `reprise <id>`) and removes it, then stages the item.
- `vpod-drive-ctl install-games`: generic click-wheel zips (no `Reprise/Games`
  parent) now go to `Reprise/Games/<GUID>` with the same manifest fix, instead
  of `iPod_Control/Games_RO`; Reprise homebrew zips keep their folder.
- `Sources/VpodMac/main.swift`: Device > Get More adds `Click-wheel Games`
  (same install/remove/restart flow as Games/Apps/Extensions).
- `build.sh`: copies `catalog-clickwheel.tsv` into the app resources fallback.
- `test-macos-host.sh`: added real checks that the seeded drive has
  `Reprise/Extensions/homebrew.rvx` and `Reprise/Firmware/reprise.bin`, a
  synthetic click-wheel catalog/zip install+remove test, and a
  `vpod-drive-ctl install-games` click-wheel zip test.

## Verified on Mac

- `python3 -m py_compile` on both ctl scripts and `sh -n` on the test script: OK.
- `sh platform/macos/test-macos-host.sh`: PASS (all sections).
- Live catalog fetch from `ryan-specter/y2linux-vpod`: 48 click-wheel games;
  `--info clickwheel 14020` shows PAC-MAN 1.1, needs homebrew.
- Staged real PAC-MAN zip from local `vpod-linux` repo into a scratch folder
  drive (which already had `homebrew.rvx` and `reprise.bin`), `--apply` ok:
  `Reprise/Games/14020` installed, manifest keys cleaned, no `.sinf`/`.p7b`.
- `swiftc -typecheck` of the Mac app sources: OK.

## Not verified

- Did not rebuild `.build/vpod-mac` or click the new Get More submenu in the
  built app.
- Runner UI launch of the installed PAC-MAN was not captured: automated
  wheel-input navigation in the scratch runner is nondeterministic (scroll
  acceleration/latency), though Extras > Games was seen with Homebrew active.
  The same install layout/manifest fix is what Y2 launch evidence used.

## Remaining parity work for other hosts (recipe)

Each host app needs a `Click-wheel Games` entry in its Get More / settings menu:
1. Fetch `firmware/poc/games/catalog-clickwheel.tsv` (columns
   `kind id name version file sha256 size publisher released`).
2. Download `games/clickwheel-games/<file>` from
   `https://media.githubusercontent.com/media/ryan-specter/y2linux-vpod/main/...`
   (raw fallback, mirror `y1-community/y2linux-vpod`), reject Git LFS pointer,
   verify SHA-256.
3. Unzip to `Reprise/Games/<id>` with manifest whitelist
   (`BuildID BuildIdentifier DRM DRMLevel Digest ExecutablePath Files GUID
   HeapSize LaunchingArtwork LocalizedNames Name Path PlatformID PlatformVersion
   Platforms Size UserDataPath Verify Version`), DRM/Verify false, require
   PlatformID 3, strip `*.sinf`, `Manifest.plist.p7b`, `._*`, `.DS_Store`.
4. Seed `Reprise/Firmware/reprise.bin` and `Reprise/Extensions/homebrew.rvx`
   along with other extensions.
Worktrees `wt-android`, `wt-ios`, `wt-windows`, `wt-linux`, `wt-alpine-armv7`
were left untouched by me (active uncommitted edits from other lanes).
