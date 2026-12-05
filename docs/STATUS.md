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
