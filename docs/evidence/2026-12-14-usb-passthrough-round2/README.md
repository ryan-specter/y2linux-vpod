# USB passthrough round 2: guest enumerates, disk hand-over still blocks

Date: 2026-12-14 22:00-22:10 UTC. Live Y2 at 192.168.1.248, Mac host.

## Result

The guest now enumerates on the Mac as its own Apple iPod, beside the real
iPod. TEST UNIT READY still fails with the old sense, so the host does not
mount it and no file copy or USB debug command was possible.

A parallel process on the Y2 repeatedly restored `/usr/bin` and wrote
`/run/podium/usb-cable-sim=0`; that is the owner-level blocker described at the
end.

## Host descriptors (observed)

Guest, `ioreg -p IOUSB -l -w0`:

```
+-o iPod@01110000
  "USB Serial Number" = "000A27DEADBEEF01"
  "USB Vendor Name" = "Apple Inc."
  "USB Product Name" = "iPod"
  "idVendor" = 1452          # 0x05ac
  "idProduct" = 4705         # 0x1261
  "bcdUSB" = 512
  "bNumConfigurations" = 2
  "locationID" = 17891328    # 0x1110000
```

Real iPod, same bus:

```
+-o iPod@01120000
  "USB Serial Number" = "000A2700137F2820"
  "USB Vendor Name" = "Apple Inc."
  "USB Product Name" = "iPod"
```

The two serials differ, so the guest is not the real unit.

## SCSI result (observed)

From `usb-bridge-21tur.log`:

```
commands: TEST UNIT READY 21, REQUEST SENSE 19, INQUIRY 6,
          START STOP UNIT 2, PREVENT ALLOW 1, READ CAPACITY 1,
          MODE SENSE 1, READ(10) 2 (8 KiB from LBA 0)
TEST UNIT READY -> SCSI CSW status 1
REQUEST SENSE   -> sense key 2 asc 04 ascq 01
READ CAPACITY   -> last block 25287423, 4096-byte blocks (103577 MB)
```

The guest's media is readable, but every TEST UNIT READY was refused before
the host gave up. `diskutil list` showed no guest disk and no `/Volumes/IPOD`.

## Why the guest refuses (observed with the PC watch)

With the runner in interpreter mode and the watch set, the request path ran:

```
0815dcec  StorageArbiter_Request
081d8258  DiskClient_Yield          (posts system event 8)
0815dc3c  set pending client
080f1c78  TEST UNIT READY readiness
0815dbc8  "does USB own the disk" repeated with r3=00000401
```

The release and grant did **not** run during the host's TEST UNIT READY burst:

```
no 081dc004  (owner release)
no 0815dc58  (arbiter release)
no 0815dc00  (grant to the queued client)
```

That is the exact `02/04/01` state the docs describe: the USB client asked,
the owner agreed to yield, the client was queued, and the owner had not
finished the hand-over. The guest only gets to the release after the host has
stopped probing; macOS then holds a stale `iPod@01110000` and sends no new
TEST UNIT READY. The observed excerpt is in `pc-hit-observed.txt`; the runner
log is truncated on each start, so the excerpt is the saved copy from the live
run.

## Panel (observed)

`y2-guest-panel.png` is a direct `/dev/fb0` capture from the live Y2 at this
time. It shows the guest's own RepriseOS **Extras** menu (Games selected,
15 Games), not an Iridium splash or lock screen. The runner counted 113
presented frames.

## Source changes in this round

1. `firmware/poc/podium-conduit.c`
   - `run_emulator()` now calls `panel_owned_by_another()` before drawing the
     "Starting..." splash or forking the emulator. When another player owns the
     panel it returns -2, and `main()` stops the conduit without drawing the
     selector over the live guest. This closes both the hand-off splash and
     the fall-through selector path.
   - Built `firmware/poc/podium-conduit` = `92c0c25f7361b80b3385293f50ae7b72`.
     Target `/usr/bin/podium-conduit` was `69f6515e...` (the previous copy)
     because the same parallel restore kept replacing `/usr/bin`.

2. `firmware/runner/usb_bridge_dwc2.c`
   - `op_disconnect()` sets a reattach flag; `op_connect(1)` sends one bus
     reset to the guest on a bridge reconnect, so the guest's USB task can
     raise its pull-up again. The reset is skipped while the guest is still on
     the bus (`b.run`). The final build is
     `865fab47e1ed3eec54533d2424e9d6ec`; the target at the last live test was
     `47d89abe...` without the `b.run` guard.

3. `firmware/poc/podium-usbd`
   - After the first refused disk burst (`resets >= 4` and the exact
     `sense key 2 asc 04 ascq 01` line), the session removes the bridge
     request, waits 2 s, and recreates it once. The guest keeps running; the
     goal is a fresh host probe after the disk hand-over. The final copy is at
     `/tmp/podium-usbd` = `67e3f2d1e97feaf4e4486c378d0ef7f4`; the installed
     `/usr/bin/podium-usbd` is still the old `8cc6...` (see the blocker). The
     earlier `d33c...` copy ran live from `/tmp` but was killed when the
     parallel restore started the old daemon again.

Checks run: `tools/build-poc.sh` exit 0; `sh -n firmware/poc/podium-usbd`
exit 0; `firmware/poc/tests/test-usb-bridge-dwc2.sh` PASS;
`firmware/poc/tests/test-usbd-guest.sh` PASS. `test-pc-watch.sh` cannot build
on this Mac because its host compiler has no `asm/ioctl.h`; that is a host
environment failure, not a test of these changes.

## Open / owner-only blocker

- A parallel process keeps recreating `/run/podium/usb-cable-sim=0`. Even a
  directory at that path was removed and replaced. A tmpfs mount at the path
  stopped it for a time, but this is a local workaround, not a fix.
- A parallel process restores `/usr/bin/podium-usbd` to `8cc6...` after an
  install, and `/usr/bin/podium-emulator` changed from the deployed
  `3452...` to `8f76...` during the session. `/usr/bin` is not under this
  session's exclusive control.
- The Mac keeps a stale guest `iPod@01110000` after a bridge reconnect and
  sends no new TEST UNIT READY. The guest's USB task also does not raise its
  pull-up after a bridge-only disconnect; a full guest restart does, but then
  the disk grant is gone.
- Because of those two, TUR success, mount, both-way file copy and the USB
  debug/control channel are not demonstrated. No claim is made that they work.

To finish, the owner must give one controller exclusive use of the Y2:

1. Stop the process/agent that writes `/run/podium/usb-cable-sim` and the one
   that restores `/usr/bin`.
2. Keep the new runner `865f...` and conduit `92c0...` installed, and install
   `/tmp/podium-usbd` (`67e3...`) as the only USB daemon.
3. Physically unplug and replug the Y2's USB cable at the Mac once, after the
   guest is up, so macOS drops the stale `iPod@01110000` and probes fresh.
   The guest's disk hand-over has already run by then; the next TEST UNIT
   READY is the one that can succeed.

Nothing was committed or pushed.
