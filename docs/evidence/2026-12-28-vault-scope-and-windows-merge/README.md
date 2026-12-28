# Vault scope and Windows iTunesDB merge (2026-12-28)

Machine: Mac host (`cc`, `python3`; no Docker for these checks).

## 1. Rockbox `/Music` duplicated into `.iridium-originals` (Discord #y2, issue #5)

Reports: The Plan Z on Discord #y2 at 10:06Z ("when using 240p ipod rockbox,
the music in /Music/ duplicates to .iridium-originals/Music/") and GitHub #5
(every song twice in Rockbox's database, three times after a wipe). Owner
reply 10:20Z: "I'll figure out a fix that doesn't duplicate your music."

Root cause: `vault_scan_work()` in `firmware/poc/podium-library.c` treated
every supported file outside `iPod_Control/` under the roots (`Music/**`,
`Audiobooks/**`, `Music/Imported/**`, `Music/YTMusic/**`) as a player download
and moved a copy into `.iridium-originals/<rel>`. On a Rockbox card the
owner's `/Music` library was therefore copied into `.iridium-originals/Music`.
Rockbox's database scans that folder too, so it listed each song twice (and a
second copy left after a wipe/`.Trash-1000` made three). Deleting the hidden
copy made the library restore it from the vault.

Fix (Buffy, 2026-12-28):

- `rel_is_vaulted()` allows hidden originals only for `Music/YTMusic/`
  (YouTube Music downloads on the device) and `Music/Imported/` (files dropped
  on the device through `Import`, which `iridium-library` moves there so Brief
  Piece 4 keeps them across syncs). Plain `Music/**`, `Audiobooks/**` and
  `iPod_Control/Music/**` (iTunes/Finder-synced tracks) are listed where they
  stand and never duplicated.
- `vault_scan_work()` drops a legacy vault copy for a non-vaulted song when
  its working file is present, and prunes empty vault folders.
- `vault_scan_orig()` drops legacy vault copies for non-vaulted songs; when the
  working copy is also gone and `iTunesDB` is unchanged since `db.stamp` (owner
  deletion), it adds the path to the prune list. Legacy copies are never
  restored after a sync. A legacy copy is not counted as kept.
- When no vaulted original remains (`kept == 0 && active.n == 0`), the pass
  removes `db.stamp` and `rmdir`s `.iridium-originals`, so a card with only
  computer-managed music has no hidden folder. `use_vault` is recomputed from
  the state after cleanup, so `stamp_save` does not recreate it.
- `library_files()` mixes the new version tag `"vault only downloads"` so
  every card runs one cleanup pass after updating even when its library is
  unchanged.

Tests: new `firmware/poc/tests/test-library-vault-scope.sh` covers first build
(only YTMusic + Imported vaulted; Rockbox `/Music`, subfolder, Audiobooks,
`iPod_Control/Music` are not), legacy duplicates removed while working files
stay, legacy-only card loses `.iridium-originals` entirely, and owner-deleted
legacy song pruned. `test-library-merge.sh` updated (Audiobooks are no longer
vaulted; only YTMusic downloads survive syncs); `test-library-service.sh`
checks `Music/user.wav` is not vaulted while `Import/dropped.wav`
(`Music/Imported/`) still is.

## 2. Windows Store iTunes sync loses player-downloaded songs (Chloe report)

Report: "Chloe reports for songs aren't showing up on her RepriseOS vPod after
syncing in iTunes (specifically the Windows Store version) on Windows". No
Windows PC, real Windows-written DB or Chloe message is available here; the
reading "four songs" and "player-downloaded songs lost after a computer sync"
is unconfirmed.

Changes in `firmware/poc/podium-library.c` (written before the vault scope
change, committed together):

- `itunesdb_valid()` accepts a playlist section in `mhsd` type 2 or type 3
  (`mhlp` header present). libgpod and the Classic firmware read dataset 3
  first.
- `merge_master_playlist()` already handles missing datasets (`return 0`) and
  only updates master playlists (`is_master == 1`) in mhsd 2/3; Windows-only
  sections (mhsd 8 `mhli`, 6/10 `mhlt`, 9 genius, 4 `mhla`, 5 menu playlists)
  are left byte-for-byte.
- `db_unlisted()` re-reads the signed DB after a native merge and counts
  `active` vaulted songs not listed; `main` fails the pass if any are missing.
- `merge_native_db()` returns -1 when player-local songs wait and the DB is
  invalid (`itunesdb_valid` false) or its track list cannot be scanned
  (`scan_mhlt <= 0`). `main` then sets `unfinished`, unlinks `manifest.sig`
  (the watcher retries) and does not rewrite `db.stamp`, so a later pass
  cannot take working copies for owner deletions. The DB file is untouched.

Tests: new `firmware/poc/tests/test-library-windows.sh`:

1. Windows-style DB: header `0xbc`, version `0x30`, platform 2, 9 sections
   `[4,1,3,2,8,6,10,5,9]`, empty `mhli`/`mhlt` sections, 32-byte genius
   payload. Two `Music/YTMusic` songs merge once into mhsd(1) and the master
   playlists in mhsd(2)/(3); mhbd fields, section order and every other
   section stay byte-for-byte; `hash58` matches `sign-db.py`. Idempotent pass
   leaves the DB byte-identical.
2. Second Windows sync with a new Mac track and deleted working copies:
   both downloads restored and merged once.
3. Type-3-only DB `[4,1,3,5]` (no mhsd(2)): merge uses mhsd(3) master.
4. Windows DB with a corrupted `mhit` tag (valid structure, `scan_mhlt`
   fails): pass returns 1, stderr says "cannot merge into this native iTunesDB
   layout; 2 player song(s) wait", DB byte-identical, `manifest.sig` removed,
   `db.stamp` byte-identical, both vault originals kept, working copies
   restored.
5. Retry with a readable Windows DB merges both songs.

`test-library.sh` updated: a native-labelled DB whose layout cannot take the
waiting songs now returns 1 with "player song(s) wait" (was 0).

## Checks (Mac host)

```sh
cc -std=gnu99 -O2 -Wall -Wextra -Werror -o /tmp/podium-library firmware/poc/podium-library.c
sh firmware/poc/tests/test-library.sh
sh firmware/poc/tests/test-library-service.sh
sh firmware/poc/tests/test-library-merge.sh
sh firmware/poc/tests/test-library-vault-scope.sh
sh firmware/poc/tests/test-library-windows.sh
sh firmware/poc/tests/test-library-covers.sh
```

All six commands exited 0 (`test-library: ok`, `test-library-service: ok`,
`test-library-merge: ok`, `test-library-vault-scope: ok`,
`test-library-windows: ok`, `covers and playlists OK`).

## Not verified

- No Windows PC or iTunes for Windows (Store) was used; no real Windows-written
  sample DB. The Windows fixture is synthetic (structure taken from the
  verified sections/headers in `docs/evidence` and the earlier `/tmp/wintest`
  fixture), so a real iTunes for Windows DB can still differ.
- No Y2 run: the vault cleanup and Windows merge have not run on a player.
- The ARM `firmware/poc/podium-library` binary was rebuilt in the working
  tree on 28 December 10:50Z and the source is committed for the next build.
  The r15 packages were built by the other session from a clean archive of
  master `7e908531`, without this file (see `comms/20261228T1052Z-buffy-r15-published-verified.md`),
  so r15 does not carry the vault scope change or the Windows merge fix.
