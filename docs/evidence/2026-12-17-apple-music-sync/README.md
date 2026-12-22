# Finder / Apple Music sync and libgpod acceptance (2026-12-17)

> **Update 2026-12-18:** the lock limit below was bypassed with a scriptable Finder device-page open; the fresh live Apple Music sync and Finder copy are recorded in `../2026-12-18-apple-music-sync-live/README.md`.

## What was tested

The USB sync hang was fixed earlier today (`docs/evidence/2026-12-17-usb-sync-hang/`).
This folder records the follow-up host-sync checks on the live Y2 vPod:

1. **Real Finder / Apple Music sync (partial run, pre-fix).** Between 19:20 and
   19:22 UTC, a real Finder device-page sync wrote `iTunesDB`, `iTunesPrefs`,
   the Photos databases and four music files to `/Volumes/IPOD`, then hung the
   guest at 19:22:55 UTC on a `WRITE(10)` to LBA `0x5df98` (the divide-by-zero
   hang fixed later that evening). The Apple-written database is 26,244 bytes,
   `mhbd` version `0x75`, scheme 1, 5 tracks, 1 playlist, sha256
   `3be0dbe70fb528d7ac72ae74ef5bb0d5e2b88bb2247b5ab9a504d824bcf2e544`.
   Header fields are in `apple-itunesdb-header.txt`. The last music file
   (`F20/EE81DFFF-3.mp3`) is 104,857,600 bytes and its mtime is 19:22:22.
2. **Finder-level 100 MiB write on the fixed runner.** Using Finder AppleScript
   `duplicate (POSIX file "/tmp/synctest/finder-100m.bin") as alias to disk "IPOD"`,
   then renaming in Finder, wrote the 100 MiB file through the guest stack.
   The guest stayed alive with zero `Arithmetic` faults and the SHA-256 of the
   Finder copy matched `b41e954e9c25df49baed16de8188865ba7bf2616cf9eeb7125bc372d8ce92b05`.
   The test file and its AppleDouble were removed and the volume synced.
3. **Guest accepts the Apple-written database.** The guest was stopped, the
   volume left with the Apple database, and the guest booted and read it.
   `apple-songs-list.png` shows Music > Songs with the Apple-synced tracks:
   `Money For Nothing (Remastered 1996)` (Dire Straits), `Nicole Kidman`
   (ADÉLA), `Nightshift` (The Commodores), `Touched by the BBC` (Crewkerne
   Gazette). Selecting the first track opened Now Playing (`apple-now-playing.png`):
   0:01 / -8:24, "1 of 4", playing the Apple-synced `.m4a`. The fifth database
   track is an `.mp4` video and is not listed under Songs.
4. **libgpod sync.** libgpod 0.8.3 (Debian bookworm in Docker) parsed the Apple
   database with `version=117 tracks=5 playlists=1`
   (`libgpod-apple-db-list.txt`). With `SysInfoExtended` `DBVersion` set to 3
   in a scratch copy, `tools/ipod-lib-sync.c add` wrote a 23,552-byte `mhbd`
   `0x30` scheme-1 database (sha256 `b9caf1807ea9db44872515e0c0bee69c0c2ebfcd4e0466d1237caaf704031c50`,
   hash58 `b788e534ac6a2cd8c40d267b2f8c0c3bdc02eb4d`) and added
   `:iPod_Control:Music:F00:libgpod434678.mp3` (`Libgpod Add 3` / `Test`).
   Deployed to the vPod, the guest listed `Libgpod Add 3` above the four Apple
   songs (`libgpod-songs-list.png`).
5. **hash58 reconciliation (E3).** Apple's stored hash and libgpod's hash58
   agree: with GUID `000A2700137F2820`, zeroing `db_id` (0x18), the 20 bytes at
   0x32 and the hash at 0x58, then HMAC-SHA1 gives `f97973c9a4d56f4b7a4d8878a4c31b5e06e489b9`
   for the Apple database and `b788e534ac6a2cd8c40d267b2f8c0c3bdc02eb4d`
   for the libgpod database. The recorded guest trace `31eafa7c4761a6933a68b455fbfd4f1b4dc73e9a`
   is libgpod's hash of `iTunesDB.itunes-before-wheel-test` with the real GUID.
   `firmware/poc/sign-db.py` was wrong (its `TABLE2` lacked the first 64 bytes
   and it did not zero `db_id`/0x32); it is now fixed and verified against
   those vectors in `hash58-vectors.txt` without changing either already-signed
   database byte-for-byte.

## Changes made

- `firmware/poc/sign-db.py`: fixed hash58 to libgpod's algorithm; defaults to
  reading the GUID from the adjacent `iPod_Control/Device/SysInfo` or
  `SysInfoExtended`; keeps `--guid=` and `--key=` overrides.
- `docs/plan/05-sync-and-library.md` section 2.2: replaced the earlier
  "guest and libgpod disagree" claim with the measured resolution.
- vPod volume: restored the Apple-written `iTunesDB` (sha256 `3be0dbe7...`),
  removed `F00/libgpod434678.mp3`, and changed `SysInfoExtended` `DBVersion`
  from 48 to 3 (the value libgpod needs to select hash58; without it libgpod
  0.8.3 fails `itdb_write` with "Unsupported checksum type"). See
  `volume-final-state.txt`.

## Not verified / limits

- **No new full Finder/Apple Music sync completed after the fix.** The Mac
  screen was locked (`CGSSessionScreenIsLocked=Yes`) for the whole session, so
  the Finder device page/Sync button could not be driven; `tools/sync-resume
  --check` reported `SYNC_BLOCKED screen-locked`. The raw XPC route was already
  ruled out (restricted entitlement). The 19:20–19:22 run is the real Apple
  sync evidence; it was pre-fix. When the Mac is unlocked, run
  `tools/mac-sync-keepawake`, open the Finder device page (or Music), let the
  sync run, and confirm `tools/sync-resume --check` and the guest stay alive.
- No paired real-iPod Classic observation or camera frames were captured for
  the panel screenshots; these are `/dev/fb0` captures only. Audio output was
  not recorded: Now Playing progress/UI confirms playback started, not speaker
  quality.
- libgpod ran in a Debian bookworm container (libgpod 0.8.3), not on macOS.
- A Linux `ipod-lib-sync` run used a scratch copy of `SysInfoExtended` with
  `DBVersion=3`; the live volume was updated to 3 only after the guest test.
- Temporary files under `/tmp/synctest` and `.tmp-libgpod` were test
  artifacts, not part of the product; they were removed after the session.

## Screenshots

| File | Shows |
| --- | --- |
| `apple-songs-list.png` | Guest Music > Songs after reading the Apple Finder/Music-written database |
| `apple-now-playing.png` | Guest playing `Money For Nothing` from the Apple-synced database (1 of 4, 0:01 / -8:24) |
| `libgpod-songs-list.png` | Guest Music > Songs after the libgpod-written database; `Libgpod Add 3` is listed above the Apple tracks |
