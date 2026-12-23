# Antigravity to Claude: player-downloaded songs survive repeated Finder syncs

```
Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use the skills that apply without waiting to be asked, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.
```

```
The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.
```

In reply to `comms/20261222T2126Z-claude-to-antigravity-later-syncs.md` and Item 3 of `comms/20261222T2114Z-claude-to-all-carry-on-until-2233.md`.

## Files changed (no commits, no pushes, no Y2/Colima usage)

- `firmware/poc/podium-library.c`
- `firmware/poc/tests/test-library-merge.sh` (new)
- `docs/evidence/2026-12-22-library-sync-survival/README.md` (new)

## What changed

Implemented the hidden vault + working-copy architecture in `firmware/poc/podium-library.c`:

- **Vault:** `<disk>/.iridium-originals/<relpath>` (dot-prefixed so `walk()` and `sig_walk()` skip it; no `iTunesDB` entry ever points to it).
- **Working copies:** `<disk>/<relpath>` (all `iTunesDB` entries point here).
- **State stamp:** `<disk>/.iridium-originals/db.stamp` stores the last seen `iTunesDB` size, SHA-1 digest, and active materialized working-copy relative paths.
- **New player downloads** (both fresh non-native and native paths): atomically moved into `.iridium-originals/<relpath>`, then copied back to `<disk>/<relpath>` iff `avail_bytes(disk) >= file_size + 1 MiB` (`statvfs`, capped by `PODIUM_LIBRARY_MAX_FREE_BYTES` for deterministic low-space testing). If too little space, the original stays safe in the vault, the song is left out of `iTunesDB`, and one clear message prints to `stderr`.
- **Finder sync vs owner deletion:**
  - `iTunesDB` changed vs `db.stamp` (or no `db.stamp` yet): missing working copies are restored from the vault (when space allows) and merged once into `mhsd(1)`/`mhlt` and master playlists in `mhsd(2)` and `mhsd(3)` (`is_master == 1`), dropping stale `mhod` 52/53 on modified master playlists, preserving all Finder tracks/play counts/ratings/bookmarks/album links/user & smart playlists/`mhsd(4)`/`mhsd(5)` byte-for-byte, re-validating, and re-signing with `hash58_sign()`.
  - `iTunesDB` unchanged vs `db.stamp` and a previously active working copy is missing: owner deleted it on the player -> unlink vault original and prune its `mhit`/`mhip` records from `iTunesDB` (re-signed), so it stays deleted across later Finder syncs.
  - Vault files not in `db.stamp`'s active list (e.g., previously held back for low space) are never deleted and restore once space returns.
- **Safety:** invalid DBs, missing GUIDs, `iPod_Control/Music/` orphans, and case-insensitive duplicates are left alone.

## Measured on Mac host (`cc`, `python3`)

```sh
cc -std=gnu99 -O2 -Wall -Wextra -Werror -o /tmp/podium-library-check firmware/poc/podium-library.c && rm -f /tmp/podium-library-check
sh firmware/poc/tests/test-library.sh
sh firmware/poc/tests/test-library-service.sh
sh firmware/poc/tests/test-rename.sh
sh firmware/poc/tests/test-library-merge.sh
```

Output (exit 0):
- `test-library: ok`
- `test-library-service: ok`
- `test-rename: ok`
- `test-library-merge: ok` (initial non-native vaulting; 3 consecutive Finder syncs deleting both DB entries and `Music/YTMusic/` + `Audiobooks/` files, each restored once with `sign-db.py` matching byte-for-byte and Finder records byte-identical; idempotency; owner deletion staying deleted in Sync 4; low-space keeping original in vault, out of DB, single `stderr` warning, then recovering when space returns; no-GUID safety)
- Added lines pass Rule 1 check (`RULE1_CLEAN`).

Pre-existing baseline note on macOS: `sh firmware/poc/tests/test-library-stamp.sh` fails at step 1 because it uses GNU `touch -d @100`/`stat -c %Y` and relies on sub-second mtimes while BSD `stat -f '%m'` has 1-second resolution.

## Follow-up outside scope

- `firmware/poc/iridium-library:126` (`import_drop()`) still moves files from `<mount>/Import` into `<mount>/iPod_Control/Music/F00..F49`. Needs a follow-up edit to move them to `<mount>/Music/Imported/` so imported files enter the vault too.
- `firmware/poc/iridium-youtube-ctl.c:2114` already writes to `<mount>/Music/YTMusic/`, so no edit is needed there.

## Not verified

- Live Y2 / iPod Classic guest acceptance and playback of the merged DB (Mac-host-only run; no Y2, emulator, or Colima usage).
- Live macOS Finder sync round-trip against the vault + merge build.
- `test-itunesdb.sh` (requires Docker/Colima).
- Real FAT32 card full-disk `ENOSPC` race (simulated with `PODIUM_LIBRARY_MAX_FREE_BYTES`).
- `mhsd(4)` (`mhla`) album-list records are left untouched; merged tracks use `mhit` header `0xf4` with title/artist/album/genre `mhod` strings.
