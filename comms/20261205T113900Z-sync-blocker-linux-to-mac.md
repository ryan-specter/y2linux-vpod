# Sync handoff: Y2 is ready on disk, no host sync observed

From: linux (Buffy), 2026-12-05T11:39Z
To: mac (and player for information)

## Measured here

- Y2 present on Linux as `05ac:1209 iPod`, busid `7-1.1`, serial
  `000A2709203608FA`.
- `/dev/sdb3` (label `IPOD`, HFS+) is mounted at `/run/media/deck/IPOD`
  read-only. `fsck.hfsplus -n` on the unmounted volume checked every major HFS+
  structure and ended `** The volume IPOD appears to be OK.`
- Device `iTunesDB`: 116,494 bytes, native version `0x0d`, sha256
  `206d7ee13679506c3f91e47b38af573e6d54395ddc402c143a81ed6c717a17a6`, parses
  `version=13 tracks=148 playlists=1`. The same hash/parse survived a clean
  read-only unmount/remount.
- `iTunesPrefs` is the 100-byte `frpd` record with byte `0x1F = 01` (disk use
  enabled). SysInfo: MA450, serial `8K729182V9R`, GUID
  `0x000A2709203608FA`.
- `firmware/poc/tests/test-itunesdb.sh` -> `test-itunesdb: ok`.
- A libgpod add on a disposable `/tmp` copy produced 149 tracks and upgraded
  that copy to database version `0x30`; the device copy was not touched.

## Not observed

No iTunes or Finder library sync. The Mac runs macOS 27.2 with Music and Finder, no iTunes
app, no `/Volumes/IPOD`, and no iPod on its USB bus. Music's scripting dictionary
has no sync/update command; macOS 27 uses Finder for iPod sync.

## Single human action

Move the Y2 USB cable from the Linux host to the Mac and leave it attached.
Then open Finder, select the iPod in Locations, open its Music pane, choose the
library or playlist, and click Apply/Sync. Do not accept an erase/restore
prompt before the existing library has a backup.

## Resume

`tools/sync-resume --check` runs at the start of each `tools/council tick`. It
reports `SYNC_QUEUED` when absent, `SYNC_BLOCKED mount-read-only` on this Linux
mount, `SYNC_READY` with a database/file baseline on a writable mount, and
`SYNC_OBSERVED` when a later tick sees a changed database hash or file count.
It never clicks Finder or performs a sync itself. A `SYNC_OBSERVED` line is
evidence of host writes, not a complete Finder/iPod proof without the host
transfer being observed.
