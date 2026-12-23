# Player-downloaded songs survive repeated Finder/iTunes syncs

Date: 2026-12-22
Machine: Mac host (`cc`, `python3`; zero Docker/Colima usage)
Task: Item 3 of `comms/20261222T2114Z-claude-to-all-carry-on-until-2233.md` plus
follow-up requirement from `comms/20261222T2126Z-claude-to-antigravity-later-syncs.md`

## Root cause

1. `firmware/poc/iridium-youtube-ctl.c:2114` already stores player-downloaded
   audio outside `iPod_Control/Music/`, under `<mount>/Music/YTMusic/*.m4a`.
2. Previously `firmware/poc/podium-library.c` returned early whenever
   `native_db(disk)` was true (`version >= 0x30` and `mhbd` header != `0x6c`),
   so player-downloaded files never re-entered a Finder-written `iTunesDB`.
3. As observed on the Y2 (20:38–20:44Z, per
   `comms/20261222T2126Z-claude-to-antigravity-later-syncs.md`), Finder deletes
   **both** the `iTunesDB` entry and the file on disk (even in
   `/Music/YTMusic/`) for any song listed in `iTunesDB` that is absent from the
   Mac's library. A merge alone would therefore lose the file on the very next
   sync.
4. Separate path outside `podium-library.c` (NOT edited here — reported for
   follow-up):
   - `firmware/poc/iridium-library:126` (`import_drop()`) moves files from
     `<mount>/Import` into `<mount>/iPod_Control/Music/F00..F49` instead of
     `<mount>/Music/Imported/`.

## Design & fix (`firmware/poc/podium-library.c`)

Implemented a hidden vault + working-copy architecture alongside native
`iTunesDB` merge/prune:

- **Vault:** `<disk>/.iridium-originals/<relpath>` (dot-prefixed so `walk()`
  and `sig_walk()` skip it; no `iTunesDB` entry ever points to it).
- **Working copies:** `<disk>/<relpath>` (all `iTunesDB` entries point here).
- **State stamp:** `<disk>/.iridium-originals/db.stamp` stores the last seen
  `iTunesDB` byte size, SHA-1 digest (reusing the existing `sha1_ctx`), and
  newline-separated active working-copy `<relpath>` list.
- **New player downloads:** atomically `rename()`d (or `EXDEV` copy+unlink)
  into `<disk>/.iridium-originals/<relpath>`, then copied back to
  `<disk>/<relpath>` only if `avail_bytes(disk) >= file_size + 1 MiB`
  (`statvfs`, optionally capped by `PODIUM_LIBRARY_MAX_FREE_BYTES` for
  deterministic low-space testing). If space is insufficient, the original stays
  safe in the vault, the song is left out of `iTunesDB`, and a single clear
  message is printed to `stderr`.
- **Sync vs owner deletion:**
  - If `iTunesDB` changed since `db.stamp` (a Finder/computer sync wrote a new
    DB, or no `db.stamp` exists yet), any missing working copy whose original
    is in the vault is restored (when free space allows) and merged once into
    the new `iTunesDB`.
  - If `iTunesDB` did NOT change since `db.stamp` and a previously active
    working copy listed in `db.stamp` is missing, the owner deleted it on the
    player: its vault original is unlinked and `prune_native_db()` removes its
    `mhit` and referencing `mhip` entries (dropping stale `mhod` 52/53 on
    touched playlists), re-validates, and re-signs with `hash58_sign()`.
  - Vault files not in `db.stamp`'s active list (e.g., previously held back for
    low space) are not treated as deleted and retry materialization on later
    runs.
- **Both non-native and native paths** call `sync_vault()` before scanning or
  merging, and `stamp_save()` after finalizing `iTunesDB`, so even the first
  Finder sync cannot destroy originals.
- **Native merge (`merge_native_db()`):**
  - Validates `iTunesDB` with `itunesdb_valid()`; invalid/truncated DBs and runs
    without a FireWire GUID (`--guid` or `SysInfo`/`SysInfoExtended`) leave
    `iTunesDB` untouched.
  - Scans only roots outside `disk/iPod_Control/` (never resurrects orphans in
    `iPod_Control/Music/`).
  - Deduplicates case-insensitively (`strcasecmp`) against `mhod` type 2
    locations in `mhsd(1)`/`mhlt` (encoding read from `mhod+0x20`).
  - Inserts new `mhit` records with unique `track_id` and `dbid`, appends
    matching `mhip` (+ `mhod` 100) records with unique `group_id` to the master
    playlist in `mhsd(2)` (fallback first playlist) and `mhsd(3)` (only when
    `is_master == 1`), drops stale `mhod` 52/53 on modified master playlists,
    leaves every other track/playlist/smart playlist/mhsd byte-for-byte intact,
    re-validates, re-signs with `hash58_sign()` (matches `sign-db.py`), writes
    atomically (`iTunesDB.tmp` + `rename`), and refreshes `--views`.

## Verification (Mac host)

```sh
cc -std=gnu99 -O2 -Wall -Wextra -Werror -o /tmp/podium-library-check firmware/poc/podium-library.c && rm -f /tmp/podium-library-check
sh firmware/poc/tests/test-library.sh
sh firmware/poc/tests/test-library-service.sh
sh firmware/poc/tests/test-rename.sh
sh firmware/poc/tests/test-library-merge.sh
```

Output (exit 0):

```
podium-library: no GUID; a computer will not accept this iTunesDB
test-library: ok
library updated: 2 files
test-library-service: ok
test-rename: ok
test-library-merge: ok
```

`firmware/poc/tests/test-library-merge.sh` verifies:
- Initial non-native build vaults `Downloaded.m4a`, `VoiceNote.wav`, and
  `Chapter1.m4a` into `.iridium-originals/` and writes `db.stamp`.
- Three consecutive Finder syncs (each writing a new `0xf4`/`0x75` `iTunesDB`
  with `mhsd` order `4, 1, 3, 2, 5`, updated play counts/new Mac track, master
  with `mhod` 52/53, user playlist, smart playlist `mhod` 50/51, AND deleting
  `Music/YTMusic/` and `Audiobooks/` from disk): all 3 player songs restored
  and merged once, zero duplicates, `sign-db.py` matches byte-for-byte, all
  Finder tracks/playlists/smart playlists/`mhsd(4)`/`mhsd(5)` byte-identical,
  idempotent re-run leaves `iTunesDB` byte-identical, `--views` symlink created.
- Owner deletion (`VoiceNote.wav` unlinked with unchanged `iTunesDB`): vault
  original removed, track pruned from `iTunesDB` (valid `hash58`), and a 4th
  Finder sync does not restore it.
- Low free space (`PODIUM_LIBRARY_MAX_FREE_BYTES=1024`): new `LowSpace.wav`
  moved into vault, not copied back, not in `iTunesDB`, exactly one clear
  message on `stderr`; restoring normal free space materializes and merges it
  on the next run.
- No-GUID run leaves native `iTunesDB` untouched while keeping `NoGuid.wav` safe
  in the vault.

Pre-existing baseline failure on macOS (untouched):
`sh firmware/poc/tests/test-library-stamp.sh` fails on step 1
(`FAIL: a changed database did not create the marker`) because it uses GNU
`touch -d @100`/`stat -c %Y` and relies on sub-second mtime granularity while
BSD `stat -f '%m'` has integer-second resolution.

## Not verified

- Live Y2 / iPod Classic guest acceptance and playback of the merged DB (no Y2,
  emulator, or Colima usage in this Mac-host-only task).
- Live macOS Finder repeated sync round-trip against the vault + merge build.
- `test-itunesdb.sh` (requires Docker/Colima, excluded by scope).
- `mhsd` type 4 (`mhla`) album-list records are left untouched; merged tracks
  carry `mhit` header `0xf4` with title/artist/album/genre `mhod` strings rather
  than `mhla` album links.
- Real FAT32 card full-disk `ENOSPC` race (tested via `PODIUM_LIBRARY_MAX_FREE_BYTES`
  cap in `avail_bytes()`).
