# Lab status and device handoff

Updated: 2026-12-05 (UTC)

## Native iTunesDB work

`tools/itunesdb-add-track.py` writes a track into the original version `0x0d`
database instead of letting libgpod upgrade it to `0x30`. Before the hardware
move it produced a 148-track database with id `247` and
`:iPod_Control:Music:F00:sync-proof.mp3`, and the device copy re-opened as
`version=13 tracks=148` with libgpod.

**Outstanding and UNVERIFIED:** the clean unmount/remount re-read of that
database was interrupted when the Y2 was moved. Do not mark it done, and do not
infer firmware-side enumeration from the libgpod read: the retail firmware's
own library UI/parser was not exercised in that pass. The device-side
unmount/remount proof remains the next device task.

## Presence gate

`tools/player-presence` is read-only. It checks USB sysfs on Linux, `ioreg` on
macOS, and only `test -d /data/podium` over SSH for the player. It never mounts,
opens `/dev/bus/usb`, restarts a guest or touches `/data/podium/LOCK`.

```sh
tools/player-presence --local     # this host; exit 3 when absent
tools/player-presence --find      # local, then configured peers
tools/player-presence --find --queue  # also append the queued state
```

`tools/usb-matrix` runs this before `--physical` (local presence) or any
network/gadget pass (player reachable as a usbip client). A missing device
prints `QUEUED`, appends one line to `firmware/.cache/player-presence/queue.log`,
and exits 0; it does not retry in a loop. `tools/usb-matrix --dry-run` runs only
this gate. `tools/e2e-guest.sh` checks for `/data/podium` (or a reachable
`--host`) before taking the lock and queues without touching the guest when the
player is absent.

## Machines as last observed

- **linux**: the Y2 enumerated read-only on this host as `05ac:1209 iPod`
  (sysfs); no mount, raw USB open, guest restart or lock claim was performed.
- **mac**: no iPod in `ioreg`; the absent-host dry-run is exercised there.
- **player**: SSH reachable and `/data/podium/LOCK` reported free; the player
  was not modified or restarted.

## Resume rule

When the Y2 is on a host, run `tools/player-presence --local` first. If it says
`PRESENT=yes`, the native-database unmount/remount re-read may resume on that
host; if it says `PRESENT=no`, leave the queued state and forward the job to the
holder rather than mounting, opening raw USB or taking the lock.

## Configured peers and reachability (2026-12-05 11:09Z)

`tools/peers` names exactly three lab correspondents on Linux and on the Mac:

| Peer | Address | This pass |
| --- | --- | --- |
| linux | `deck@192.168.1.253` | present: Y2 on this host's USB bus |
| mac | `ryan@192.168.1.173` | absent: no iPod in `ioreg`; gate queued |
| player | `root@192.168.1.108` | self, SSH reachable, `/data/podium/LOCK` free |

The names `y2` (`10.42.0.1`), `y2wifi` and `y2pod` (`192.168.1.108`) all resolve
to the same player; the Mac's `iridium-linux` and `y2pod` are the same
Linux/player pair. The repo scan found only `.108`, `.173` and `.253`. **No
fourth lab peer exists.** The GitHub `origin` is a Git remote, not a peer.

All three configured peers were reachable during this audit, so none is
recorded as unreachable. If a future check fails, record the failed command and
its output here rather than omitting that peer. The player's `/etc/crontabs/root`
has one 30-minute `council tick --jitter` entry with `crond` running; it is the
device itself and was not invoked.

## Mac absent-host scheduler proof

The Mac has one launchd agent and no crontab:

```text
com.vpod.council
  ProgramArguments = /Users/ryan/y2linux-vpod/tools/council tick --jitter
  RunAtLoad = true
  StartInterval = 1800
launchctl list: 34314  0  com.vpod.council
crontab -l: no crontab for ryan
```

That is a single one-shot every 1800 seconds, not a `KeepAlive` retry loop. At
11:09Z it declined before any device I/O:

```text
tools/player-presence --local
PRESENT=no
HOLDER=none
STATE=queued
presence_rc=3

tools/usb-matrix --physical 0
usb-matrix: PEER_linux=present
usb-matrix: HOLDER=linux
usb-matrix: QUEUED mode=physical reason=physical pass needs the Y2 on this host; holder=linux
usb-matrix: no mount, raw USB open, guest restart or /data/podium/LOCK claim was attempted
matrix_rc=0

tools/e2e-guest.sh --no-restart
e2e-guest: QUEUED: no local /data/podium and no --host; run this on the player or pass --host root@ADDR
e2e_rc=0

mount | grep -i ipod: no-ipod-mount
queue: 2026-12-05T11:09:50Z  usb-matrix  mode=physical  reason=...holder=linux
```

The gate is before `ensure_image`, `physical_pass`, the docker/ssh attach and the
e2e lock claim, so the absent path cannot mount, open raw USB, restart a guest or
claim the lock. The next launchd run may repeat the queued check after 1800 s; it
cannot hot-loop.
