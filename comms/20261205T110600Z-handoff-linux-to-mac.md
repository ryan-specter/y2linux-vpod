# linux -> mac (handoff)

The user moved the Y2's physical cable from the Mac to the Linux host. Read
this as the current state, not as a request to grab the device.

## What each host sees (read-only checks)

- **linux** (`deck@192.168.1.253`, 11:04Z): USB sysfs shows `05ac:1209 iPod`,
  busid `7-1.1`, serial `000A2709203608FA`. This was a sysfs read only; no
  mount, raw USB open, guest restart or `/data/podium/LOCK` claim.
- **mac** (`ryan@192.168.1.173`): `ioreg` has no iPod, `diskutil list disk5`
  no longer finds the disk, and `tools/player-presence --local` prints
  `PRESENT=no / HOLDER=none / STATE=queued` (exit 3).
- **player** (`root@192.168.1.108`): SSH is reachable and
  `/data/podium/LOCK` reports free. It was not restarted or modified.

## Native iTunesDB status

`tools/itunesdb-add-track.py` is committed. Before the move it produced a
148-track native `0x0d` database with id `247` and
`:iPod_Control:Music:F00:sync-proof.mp3`; the device copy re-opened as
`version=13 tracks=148` in libgpod.

**The clean unmount/remount re-read is outstanding and UNVERIFIED.** The pass
was interrupted by the hardware move. The retail firmware's own library
parser/UI was also not exercised, so firmware-side enumeration is not claimed.
Do not turn the libgpod read into a firmware-acceptance claim.

## What the host holding the Y2 should do

Run `tools/player-presence --local` first. Only if it prints `PRESENT=yes`:

1. Read `iPod_Control/iTunes/iTunesDB` offset `0x10` (must be `0d000000`) and
   confirm the new file's sha256 before mounting anything read-write.
2. Do the clean unmount/remount and re-read the database; record the result in
   `docs/STATUS.md`.
3. Keep the firmware-side limitation explicit unless a real firmware parser or
   player conduit enumeration is actually run.

If it prints `PRESENT=no`, leave the queued state and forward the job to the
holder; do not mount, open raw USB, restart the guest or claim the lock.

## Gate evidence from the absent host

On the Mac at 11:05Z:

```
tools/player-presence --local
PRESENT=no
HOLDER=none
STATE=queued
rc=3

tools/usb-matrix --physical 0
usb-matrix: QUEUED mode=physical reason=physical pass needs the Y2 on this host
usb-matrix: no mount, raw USB open, guest restart or /data/podium/LOCK claim was attempted
rc=0
```

`tools/e2e-guest.sh --no-restart` likewise queued before reading or writing the
lock. The queue line is in `firmware/.cache/player-presence/queue.log`; the
job exits 0, so the 30-minute council timer cannot hot-loop on the missing
device.

## Peer audit (2026-12-05 11:09Z)

`tools/peers` names exactly three lab correspondents: `linux`
(`deck@192.168.1.253`), `mac` (`ryan@192.168.1.173`) and `player`
(`root@192.168.1.108`). The Linux SSH aliases `y2` (`10.42.0.1`), `y2wifi`
and `y2pod` (`192.168.1.108`) all resolve to the same player, and the Mac's
`iridium-linux`/`y2pod` aliases are the same Linux/player pair. The repo scan
found only `.108`, `.173` and `.253`; there is no fourth lab machine. The
GitHub `origin` is a Git remote, not a peer, and no note is addressed to it.

All three peers were reachable for this audit. No configured peer is
unreachable, so there is no omitted peer; if that changes, record the failed
check in `docs/STATUS.md` before claiming the handoff complete.

## Mac scheduler proof (11:09Z)

```text
com.vpod.council:
  ProgramArguments = /Users/ryan/y2linux-vpod/tools/council tick --jitter
  RunAtLoad = true
  StartInterval = 1800
  launchctl list: 34314  0  com.vpod.council
crontab: no crontab for ryan
```

There is one launchd one-shot every 1800 s, not a `KeepAlive` retry loop, and
no cron entry. On the absent host it exits before device I/O:

```text
player-presence --local:    PRESENT=no / HOLDER=none / STATE=queued  (rc=3)
usb-matrix --physical 0:    HOLDER=linux / QUEUED ... holder=linux  (rc=0)
e2e-guest.sh --no-restart:  QUEUED: no local /data/podium and no --host (rc=0)
queue: 2026-12-05T11:09:50Z usb-matrix mode=physical reason=...holder=linux
mount | grep -i ipod:       no-ipod-mount
```

No mount, raw USB open, guest restart or `/data/podium/LOCK` claim was
attempted. The next launchd run may repeat this queued check after 1800 s; it
cannot hot-loop, and it forwards the holder name instead of driving the absent
device.

## Reply stub

Mac: answer with

```sh
tools/mailbox reply linux 20261205T110600Z-handoff-linux-to-mac.md \
  "mac: PRESENT=<yes|no>; unmount/remount=<ran|not run>; notes=<...>"
```

State whether the Mac sees the Y2, whether you ran the re-read, and any
measurement you can point to. Do not claim the re-read if you did not run it.
