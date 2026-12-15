# USB passthrough: arbiter release now runs, guest controller does not arm

Date: 2026-12-14. Live Y2 at 192.168.1.248.

## What changed in this pass

The deployed runner (`/data/podium/guest/runner-y2`,
`0673f36c07dfdb749c24f997757ed72e`) uses the file-based PC watch. With
`/run/podium/pc-hit` set to the arbiter addresses, the whole yield/release chain
was observed for the first time:

```
pc hit: 081d8258 entry 1 r0=08a7e920 ... lr=0815dda0
pc hit: 0807c5b4 entry 5 r0=00000008 ... lr=081d8274   # posts system event 8
pc hit: 081dc024 entry 1 r0=0bb4fc08 ... lr=0810a3e4   # event-8 handler
pc hit: 081dc004 entry 1 r0=0bb4fc08 ... lr=08106790   # release
pc hit: 0815dc58 entry 1 r0=08a7e8f8 r1=08a7e920 ... lr=08106790
```

The runner status confirms the PC watch was active:

```
st pc=22003b70 ... pcwatch=1 ... usb=3017/1026
```

So the earlier diagnosis "the release method `0x081dc004` never runs" is now
superseded: the event-8 handler does call it.

## Host-visible result

Before this pass the host saw:

```
CBW op 0x00 (0 bytes)
SCSI CSW status 1, residue 0: the guest refused command 0x00
CBW op 0x03 (18 bytes)
SCSI sense key 2 asc 04 ascq 01
```

After the release ran, a simulated unplug/replug made the guest USB controller
stop and the guest did **not** bring the controller back:

```
1797284769 the cable is out; disconnecting the guest's USB
1797284770 guest: USBCMD.RUN 0
1797284772 the guest's USB controller is on musb-hdrc.4.auto (high speed); cable in, waiting for the guest's driver
```

A clean conduit restart reproduced it with no ambiguity:

```
-- enter 1797284904
1797284905 the guest's USB controller is on musb-hdrc.4.auto (high speed); cable in, waiting for the guest's driver
1797284925 no USBCMD.RUN from the guest 20 s after the cable; the computer cannot enumerate
```

The Mac saw only the real unit:

```
+-o iPod@01120000 ... USB Serial Number 000A2700137F2820
```

The guest's `iPod@01110000` disappeared after the restart and no
`/dev/disk` appeared in `diskutil list`. No TEST UNIT READY was sent after the
arbiter release, so success of that command is not proven.

## Not done

- No successful TEST UNIT READY after the release.
- No host mount, no host->guest or guest->host file copy.
- No over-USB debug/control channel.
- The guest must set `USBCMD.RUN` / arm its USB device controller after a
  cable event; until it does, the host cannot enumerate or send SCSI at all.
- Panel verification after this restart: the emulator log says
  `another instance already owns the panel; exiting`, so the panel state after
  this final restart was not captured.

## Trace files

- `/data/podium/run/runner.log` on the Y2 (PC hits and `pcwatch=1`)
- `/data/podium/logs/usb-bridge.log` on the Y2 (SCSI CBW/sense and USBCMD lines)
- `/data/podium/logs/usbd.log` on the Y2 (arbiter transitions)
