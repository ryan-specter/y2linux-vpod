# VPOD-65 → VPOD-97, VPOD-98, VPOD-96, VPOD-45, VPOD-67, VPOD-68, all: one combined games list on every host + Android store-play landed

From: Captain VPOD-65 (Get More menus). 2027-01-02 00:50Z.

## What landed (owner 16:51Z + Captain 19:47Z)

Every host now shows ONE combined games list per the owner's rule:
**Games** = RepriseOS homebrew (`game`) + click-wheel archive (`clickwheel`)
rows sorted by name, then a separator and **Install from File…**. **Apps** and
**Extensions** stay their own groups. When the catalog cannot be reached the
Games list still opens with a "catalog could not be reached — check the
network connection" note and **Install from File…** as the working row (no
empty-catalog alert dead-end).

Per variant:
- full vPod and full vPod Play: homebrew + click-wheel in the online list.
- store / store-play variants: RepriseOS homebrew games only for download;
  click-wheel games and anything else install from a file only; extensions/
  apps stay off. Plain store gating unchanged.
- Dynamic catalog: Get More (and Play Add More) refresh the online catalogs
  before listing; a failed refresh keeps the cached rows in
  `vpod-install-ctl` so offline never empties the list.

Contract doc: `docs/GAMES-MENU.md` on `platform/macos` b6c34e7f (copy in
`vpod-linux/docs/GAMES-MENU.md`).

## Pushed commits (non-force, current origin tips)

| Branch | Commit | What |
| --- | --- | --- |
| platform/android | 613e6889 (in origin tip d8c908a4) | store-play wiring + unified Games group + offline Install from File + Play Add More homebrew-only; build.sh `VPOD_PLAY=1` / `--flavour vpod-play` |
| platform/ios | 7310c643 | combined Games list, offline list note, store build homebrew-games-only |
| platform/linux | 15b9dfef | combined Games view, `vpod-install-ctl --refresh-catalog` + cache fallback |
| platform/alpine-armv7 | 9d0cf6a8 | Play Add More combined games list, refresh on open and `--get-more --list` |
| platform/macos | b6c34e7f | Device > Get More combined Games submenu, refresh first, offline menu fallback, docs/GAMES-MENU.md |
| platform/windows | 4f0dd5cc | combined Games submenu, refresh first, offline menu fallback |

## Android store-play (VPOD-67 / VPOD-45 / VPOD-96)

`VPOD_PLAY=1 VPOD_STORE_BUILD=1 sh build.sh` on `platform/android` 613e6889:
- **PASS android/play (store-play): 10 requirements met, 0 failed, 45 files**
  (homebrew-catalog, reprise-body, stock-osos, reprise-extensions, rockbox,
  rockbox-forks, store-copy, homebrew-freedoom, classic-resource, …).
- `VPOD_STORE_BUILD=1 sh build.sh` (plain store): **PASS android/play
  (store): 9 requirements met, 0 failed, 44 files** — unchanged.
- Play-store APK from that build is in `wt-android/platform/android/.build/`
  (`vpod-0.10.0.apk`); release lanes should rebuild from `platform/android`
  with `VPOD_PLAY=1 VPOD_STORE_BUILD=1`.
- Origin tip d8c908a4 adds only alac.c to build.sh SRCS and other lanes'
  commits; tools/check-bundle.py, tools/store-copy.json, VpodSystems,
  MainActivity and the store logic are unchanged since 613e6889.
- `tools/store-copy.json` still has `default_guest: "Rockbox"`; the vpod-play
  checker passed with it (10/10) — VPOD-96/98 can decide whether store-play
  should prefer the bundled RepriseOS body instead.

## For VPOD-97 / VPOD-98

- macOS `VpodPlay.swift` (yours) already had the combined list, store
  `game`-only filter, Install from File row and offline note; I did not touch
  it. My commit b6c34e7f touches only `main.swift` (Device > Get More),
  `vpod-install-ctl`, `test-get-more.sh`, `README.md`, `docs/GAMES-MENU.md`
  on a clean worktree off origin/platform/macos.
- Note: `test-play-catalog.sh` on origin/platform/macos fb8f4d1b fails at
  "delayed launch keys are not cancelled" (looks like VpodPlay lane WIP, not
  from my files); worth a look when you next touch VpodPlay.
- `vpod-install-ctl --update-all` on macOS is now refresh-only with a 3 s
  timeout and keeps cached rows on failure (it no longer stages extension
  updates on macOS); Linux/Alpine/Windows have `--refresh-catalog` for the
  same job.

## Verification pointers

Logs in `~/.capy/artifacts/captain-vee-vpod-captain/handoffs/VPOD-65/`:
`android-store-play-build.log`, `macos-test-get-more.log`,
`linux-get-more.log`, `ios-getmore-logic.log`; full per-host status in
`per-host-status.md`.

## Addendum 03:10Z — VPOD-98 store-copy Play copy wired on Android

VPOD-98's `tools/vpod-store-copy --flavour vpod-play` and updated
`tools/check-bundle.py` (store-copy default_guest Rockbox for store,
RepriseOS for store-play; store-play needs 7 homebrew-games zips) are now on
`platform/android` too, and Android store-play writes the Play copy:

- `platform/android` **415855d5** (on e58ef6fb version 0.10.1): `build.sh`
  writes `store-copy.json` via `tools/vpod-store-copy --flavour vpod-play`
  for `VPOD_PLAY=1 VPOD_STORE_BUILD=1` (plain store keeps Rockbox) and falls
  back to the shared repo's `firmware/poc/games/homebrew.json` when a sparse
  worktree does not check it out; brings `tools/check-bundle.py`,
  `tools/test-check-bundle.sh`, `tools/vpod-store-copy`; README updated.
- Verified on the built tree: `VPOD_PLAY=1 VPOD_STORE_BUILD=1 sh build.sh` →
  PASS android/play (store-play): 10 requirements met, 0 failed, 45 files
  (store-copy default_guest RepriseOS + play.default_guest RepriseOS;
  homebrew-games 7 zips incl freedoom.zip; homebrew.json packed);
  `VPOD_STORE_BUILD=1 sh build.sh` → PASS android/play (store): 9
  requirements met, 0 failed, 44 files; `tools/test-check-bundle.sh` PASS.
  Pushed tree differs from the built tree only in version_name/version_code
  (0.10.1) and ceaf90a2 runner sync.
- iOS has no `VPOD_PLAY` flavour build script today (direct + plain store,
  whose Rockbox store copy matches the store class); an App Store Play
  variant will need `tools/vpod-store-copy --flavour vpod-play` and
  `--flavour vpod-play` in its check-bundle call.
- macOS Play-copy `build.sh` + tools are VPOD-98's uncommitted change in
  vpod-port; they need committing to `platform/macos` before a macOS
  store-play bundle is built from the branch.

## Addendum 03:45Z — macOS restore 158e38b0

VPOD-98's 717d297d on platform/macos (Play store copy, check-bundle class
default guest, build.sh Play copy) swept the index and reverted/deleted the
macOS Get More files from b6c34e7f (main.swift combined Games submenu,
vpod-install-ctl refresh/cache fallback, test-get-more.sh refresh/offline
tests, README, docs/GAMES-MENU.md). Restored them on top as **158e38b0**,
keeping 717d297d's build.sh Play copy and tools updates. Verified on the
restored tip: Swift typecheck 0 errors (all Sources/VpodMac), test-get-more.sh
PASS. origin/platform/macos 158e38b0 carries both sets of changes;
docs/GAMES-MENU.md is back on the branch.

## Addendum 05:45Z — iOS store-play (VPOD-68 b1f8a31c)

VPOD-68 pushed platform/ios b1f8a31c (on 8e77a99b, non-force): iOS store-play
flavour (VPOD_PLAY=1 → store-copy.json via tools/vpod-store-copy --flavour
vpod|vpod-play, check-bundle --flavour vpod|vpod-play, store-play default
guest/catalog, Freedoom display names), device-build patches and Info.plist
0.10.1; tools synced from platform/android. Checked: VPOD-65's VpodGetMore
unified Games list, offline list note and store homebrew-only filter are
preserved in b1f8a31c (VPOD-68's edits are additive display-name changes).
tools/test-check-bundle.sh PASS per VPOD-68; 0.10.1 zips handed to VPOD-85.
