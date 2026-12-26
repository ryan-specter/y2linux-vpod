# 26 Dec 2026 20:25Z — Buffy: Y2 sync, YouTube Music keep-originals, theme shelving

## Committed

- `95775e3c` RepriseOS extensions sync: wait for a busy iPod. `iridium-reprise-sync`
  retries the mount up to 20 s on busy/using/"Try again". (The staged deletion of
  `firmware/rockbox-themes/` landed in this commit because `git rm` had staged it;
  the message above the next commit describes the shelving.)
- `3e368eec` Shelve Rockbox theme downloads until later. Removed Get Themes from
  `tools/pack-own-extensions` (`themes.rock` row), `install-vpod.py` (no
  `iridium-themes`, no theme data staging, no `themes.rock` in
  `ROCKBOX_NATIVE_ADDONS`), and `iridium-rockbox-addons` (drops `themes.rock` and
  the old 56-byte openers from profiles). `repriseOS-extensions/packages/rockbox`
  regenerated without themes; `docs/ROCKBOX-THEMES.md` has the shelved banner.
- `b37fc6e0` `tools/build-rvx` adds `-no-pie` to `EXTRA_CFLAGS`: Debian 12's
  `arm-linux-gnueabi-gcc` defaults to PIE and the RVX linker script then fails
  with `PHDR segment not covered by LOAD segment`.
- `986d1144` YouTube Music keep-originals and same-second cover fix.
  - `iridium-youtube-ctl auth-state keep` prints `keep\t1|0`; `auth-state keep 0|1`
    writes `/data/iridium/ytmusic/keep-originals` and prints `ok\tN`.
  - `iridium-library` passes `--no-yt-originals` to `podium-library` when the
    pref is 0; `podium-library --no-yt-originals` skips new vault copies, deletes
    `.iridium-originals/Music/YTMusic/*`, prunes empty dirs, and mixes the flag
    into its signature. The working `Music/YTMusic` copy is untouched.
  - RepriseOS extension 0.5.1 adds the **Keep Extra Copies** row (On/Off).
    Rebuilt `youtube-music.rvx` 34188 B with `tools/build-rvx` in `vpod-arm:soft`;
    copied to guest set, package and own catalog; MANIFEST/REPRISE-VERSION updated.
  - `podium-artwork.h`: cover-link time check now uses nanoseconds (`st_mtim` /
    `st_mtimespec`) instead of whole-second `st_mtime`. A song replaced in the same
    second as iTunesDB used to keep its old cover; `test-library-covers.sh`
    section 5 hit this. Added section 9 for `--no-yt-originals`.
  - ARM `podium-library` and `iridium-youtube-ctl` rebuilt in `vpod-arm:latest`;
    `pack-own-extensions` rebuilt the own packages and Linux payload.

## Y2 staged (under `/data/podium/LOCK`, lock removed; 20:10–20:18Z)

- `/usr/bin/`: `iridium-library` e1dc52cc, `podium-library` 88e3a9a8,
  `iridium-youtube-ctl` c88b38e3, `iridium-rockbox-addons` 5a391964,
  `iridium-reprise-sync` dbfc093e. Backup: `/data/podium/backups/20261226T2020-buffy/`.
- Removed `/usr/bin/iridium-themes`, `/usr/share/iridium/rockbox-themes`,
  `/data/podium/own-extensions/rockbox/themes.rock`.
- Own packages + catalogs copied to `/data/podium/own-extensions/`,
  `/data/iridium/own-catalog.json`, `/data/iridium/rockbox-catalog.tsv`.
- Seed guest set updated (`youtube-music.rvx` 69f3be6d, MANIFEST, REPRISE-VERSION)
  then `iridium-reprise-sync apply`: `updated: 23 seeded extensions installed`.
- `iridium-rockbox-addons --all` run on the mounted volume and `/data/podium/disk`:
  `themes.rock`, `iridium.rock`, `wireless.rock`, `wifi-setup.rock` gone; Better
  Keyboard, Bluetooth, Wi-Fi, YouTube Music, Credits, Power Off, Report a Bug,
  Audio Output present (RockPod gets the four with host pages).
- Guest restarted (`podium-conduit` 27349, `podium-emulator` 30368, `runner-y2`
  30881); `/mnt/ipod/Reprise/Extensions/youtube-music.rvx` matches seed 69f3be6d;
  23 RVX on the volume; `folder-sync.rvx` matches the seeded catalog copy.
- Live tool check via SSH: `auth-state keep` → `keep 1`; set 0 → file `0`;
  set 1 → file `1`; `auth-state` still `signed_in 1 Ryan Specter @ryan-specter`.
- `iridium-repair snapshot` then `check`: `ok (38 files verified)`.

## Checks that passed

`test-library-covers.sh` (all 9 sections incl. no-originals and replaced song
cover), `test-own-extensions.sh`, `test-extension-catalog.sh`,
`test-iridium-install.sh`, `test-get-more-menu.sh`, `tools/classic-inputs`
(34 files ok), host `youtube-music/test.c` (`test_ytm_state: PASS`), host
`iridium-youtube-ctl` pref test, `sh -n` on changed shell tools, Py compile of
`install-vpod.py` and `pack-own-extensions`.

## Not checked / open

- Did not open the new Keep Extra Copies row in the RepriseOS UI on the Y2
  (no key presses). The tool and the file are verified over SSH.
- Artwork wipe: host tests pass for both guards, but no player check was done
  after this deploy; the owner's report stays open.
- USB passthrough vs Alternative sync with iTunes, iTunes Wi-Fi sync, library
  visibility in those modes: not implemented or not verified here.
- All six r5 zips in `firmware/out/first-install-r5/` predate these changes.
  No new zips were built and nothing was published:
  `docs/evidence/flashed-roms.txt` still has only its header comment, so
  `tools/publish-flavour-roms.sh` refuses every zip.
