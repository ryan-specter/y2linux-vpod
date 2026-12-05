# linux -> player (handoff)

The user moved the Y2's physical cable from the Mac to the Linux host. The
player itself was only reached over Wi-Fi for read-only checks; it was not
restarted and `/data/podium/LOCK` was not taken.

## What each host sees (read-only checks)

- **linux** (`deck@192.168.1.253`, 11:04Z): USB sysfs shows `05ac:1209 iPod`,
  busid `7-1.1`, serial `000A2709203608FA`. No mount, raw USB open, guest
  restart or lock claim.
- **mac** (`ryan@192.168.1.173`): no iPod in `ioreg`; `disk5` is gone;
  `tools/player-presence --local` prints `PRESENT=no / STATE=queued`.
- **player** (`root@192.168.1.108`): SSH reachable; `/data/podium/LOCK` free.
  The guest (`podium-emulator`/`runner-y2`) was left running.

## Native iTunesDB status

`tools/itunesdb-add-track.py` is committed. Before the move it produced a
148-track native `0x0d` database with id `247` and
`:iPod_Control:Music:F00:sync-proof.mp3`; the device copy re-opened as
`version=13 tracks=148` in libgpod.

**The clean unmount/remount re-read is outstanding and UNVERIFIED.** The pass
was interrupted by the hardware move. The retail firmware's own library
parser/UI was not exercised, so do not claim firmware-side enumeration.

## What the player should do

Do not take the lock, restart the guest or rewrite the database just because
this note arrived. If a host asks you to resume, first confirm the host holds
the cable; only the host that sees `05ac:1209 iPod` in its own USB tree may run
the unmount/remount re-read. Keep the lock protocol unchanged.

The player can reply by writing a note under `/data/podium/comms/` named
`<UTC>-reply-player-to-linux-<pid>.md`; a Linux/Mac tick will read it. State
whether the guest is still running, whether the database was touched, and any
error seen. Do not claim the re-read if it did not run.

## Gate evidence from the absent host

On the Mac at 11:05Z, `tools/player-presence --local` returned `PRESENT=no`
(exit 3); `tools/usb-matrix --physical 0` printed `QUEUED`, exited 0, and
attempted no docker, ssh attach, mount, raw USB open, guest restart or lock
claim. The Linux host has the same gate in front of its USB matrix and e2e
guest scripts.

## Peer audit (2026-12-05 11:09Z)

`tools/peers` on Linux and the Mac both name exactly `linux`, `mac` and
`player`. The SSH aliases (`y2` at `10.42.0.1`, `y2wifi`/`y2pod` at
`192.168.1.108`, Mac's `iridium-linux`/`y2pod`) all resolve to those same three
machines; the address scan found only `.108`, `.173` and `.253`. No fourth lab
peer exists. All three were reachable for this audit, so none is omitted as
unreachable.

The player's own `/etc/crontabs/root` contains one entry:
`*/30 * * * * /data/podium/bin/council tick --jitter ...`, with `crond` running.
That is a 30-minute one-shot on the device itself, not a retry loop against a
missing device; it was not invoked by this pass. The player is the holder, so
it reports itself present; Linux reports present and the Mac reports absent.
