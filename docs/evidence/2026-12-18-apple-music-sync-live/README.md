# Live Finder copy and Apple Music sync while the Mac was locked (2026-12-18)

## What was tested

The Mac stayed screen-locked for the whole session
(`ioreg -n Root -d1` -> `CGSSessionScreenIsLocked"=Yes`,
`tools/sync-resume --check` -> `SYNC_BLOCKED screen-locked`). That check is
only a pre-check: scriptable Finder access still worked.

The sync was driven with Finder's own device-page URL while locked:

```sh
osascript -e 'tell application "Finder" to open location "x-finder-iTunes:000A2700137F2820"'
```

This opened the Finder device page ("Ryan’s Y2") and launched
`AMPDevicesAgent` (pid 2012). Apple's sync ran from 00:32:24 to 00:33:08 UTC,
copied four new tracks, and wrote a new `iTunesDB` at 00:33:04 UTC. The full
window log is `sync-window.log`; the key lines are in `sync-excerpt.txt`.

## Result

**Apple Music sync (new, post-fix):**

- Copied into `iPod_Control/Music/`:
  - `Financial Audit’s Most Toxic Wife` — Caleb Hammer, `F16/ZFES.mp3`
  - `Intergalactic Underground` — Starjunk95, `F47/VYXJ.mp3`
  - `Funk Dust Soul (Original Mix)` — Starjunk95, `F32/AQTV.mp3`
  - `Beat Keep Rockin_` — Starjunk95, `F27/LMRR.mp3`
- New Apple-written `iTunesDB`: 45,151 bytes, sha256
  `244179f249add0fb44c95e78ccca3ad1cb6e2ed7979303b3efbe8ddc4e97ed44`,
  `mhbd` version `0x75`, 5 children, 9 tracks (4 existing audio + 1 existing
  video + 4 new audio). Header and hash details are in
  `apple-itunesdb-header.txt`; all tracks are in `db-tracks.txt`.
- The stored hash58 at `mhbd+0x58`
  (`2543437f7960fe824982ba8f1476aa940614d627`) matches the computed hash58
  with GUID `000A2700137F2820` and the fixed `firmware/poc/sign-db.py`.
- Log milestones: `didStartSyncForDeviceWithIdentifier` at 00:32:27,
  four `copy> completed track` entries, `sync> device is synchronized` and
  `sync> done updating device` at 00:33:05, and Finder
  `completedOperationForDevice 000A2700137F2820` at 00:33:07.

**Guest loaded and played the new tracks:**

- Ejected `/Volumes/IPOD` with `diskutil eject /Volumes/IPOD`; the guest
  returned to its UI. The screen had dimmed after idle, so the temporary
  keep-awake override `/data/podium/keep-awake` and
  `/data/podium/flags/manual/keep_awake_usb` was set to keep the panel active
  for the captures.
- Music > Songs lists the four new tracks at the top (`panel-songs-list.png`):
  `Beat Keep Rockin_`, `Financial Audit’s Most Toxic Wife`,
  `Funk Dust Soul (Original Mix)`, `Intergalactic Underground`, followed by
  `Money For Nothing (Remastered 1996)`.
- Selecting `Beat Keep Rockin_` opened Now Playing (`panel-now-playing.png`):
  `Beat Keep Rockin_`, `Starjunk95`, `1 of 8`, `0:01 / -3:02`, with the play
  progress bar moving. The runner log recorded
  `audio: guest now playing (first non-silent samples)` (see
  `runner-log-excerpt.txt`; the log was rotated to `runner.log.1` when the
  guest restarted, line 11976).

**Fresh Finder-level copy on the fixed runner:**

- The guest was restarted under the podium lock with
  `/etc/init.d/S90conduit stop` and a detached
  `setsid /etc/init.d/S90conduit start </dev/null >/dev/null 2>&1 &` so the USB
  volume was exposed again; `/Volumes/IPOD` mounted ~40 s later.
- A real Finder copy used:

  ```sh
  osascript -e 'tell application "Finder" to duplicate (POSIX file "/tmp/vpod-finder-verify-20261218/finder-verify-20261218.bin" as alias) to disk "IPOD"'
  ```

  The 2,097,152-byte copy at `/Volumes/IPOD/finder-verify-20261218.bin` had
  SHA-256 `aed91ba79431942d993e3bababfecd6573a270f65a1aca3312afdebcb34b05ed`,
  identical to the source. The guest stayed alive with `podium-emulator`,
  `runner-y2` and `aplay` running, and the panel showed `Connected / Eject
  before disconnecting.` (`panel-usb-connected.png`).
- The test file and its AppleDouble were removed, the volume synced, and a
  final scan found no `finder-verify`, `freebuff`, `sync-test` or `.vpod-test`
  entries. Stale test artifacts left on the volume from earlier sessions
  (`.vpod-test/classic-4k.img`, `.freebuff-clean-test.txt`,
  `.freebuff-eject-proof.txt`, `.sync-test.bin` and their AppleDouble files)
  were removed too.

## Final state

`volume-final-state.txt` records the final state: `/Volumes/IPOD` mounted
read-write, `iTunesDB` unchanged at sha256 `244179f2...`, guest processes
running (pids 7831, 8174, 8173), keep-awake override removed, and the podium
lock released. The volume was left mounted.

## Limits

- The Mac screen remained locked throughout; no unlock or password entry was
  attempted. `tools/sync-resume --check` still by design reports
  `SYNC_BLOCKED screen-locked` while locked.
- No camera frame or paired real iPod Classic observation was captured; these
  are `/dev/fb0` panel captures only. Audio output was not recorded.
- libgpod was not re-run for this new database: the existing libgpod cross-check
  and hash58 reconciliation are in `../2026-12-17-apple-music-sync/`, and the new
  Apple database matches the same hash58 calculation and was accepted by the
  guest.

## Files

| File | Shows |
| --- | --- |
| `panel-songs-list.png` | Guest Music > Songs listing all four new Apple-synced tracks |
| `panel-now-playing.png` | Guest playing `Beat Keep Rockin_` (1 of 8, 0:01 / -3:02) |
| `panel-main-menu.png` | Guest main menu with Music selected while the track plays |
| `panel-usb-connected.png` | Guest USB screen after the guest restart and Finder copy |
| `sync-window.log` | Full host log for the Apple sync window (00:32:24–00:33:10 UTC) |
| `sync-excerpt.txt` | Key sync, copy and completion lines from that log |
| `apple-itunesdb-header.txt` | New database size, sha256, header fields and matching hash58 |
| `db-tracks.txt` | All 9 tracks in the new Apple database |
| `runner-log-excerpt.txt` | Runner log around `audio: guest now playing` |
| `volume-final-state.txt` | Final mount, database hash, new track sizes, processes and lock state |
