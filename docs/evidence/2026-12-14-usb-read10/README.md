# USB mass storage: the guest's READ(10) stops in its read-ahead cache

Date: 2026-12-14 23:00-23:10Z. Live Y2 (`y2pod`, 192.168.1.248), Mac host.
Guest body: RepriseOS 0.5.1, `reprise.bin` md5 `cf03a063693d8cc2cdb52e440c96f55a`.
Runner: the deployed `/usr/bin/runner-y2`, interpreter mode (`VPOD_PC_HIT` set,
JIT off by the runner's own rule).

## Result

The link moved past TEST UNIT READY. The guest now hands the disk to USB, answers
INQUIRY, READ CAPACITY and MODE SENSE, and then **fails the first READ(10) inside
its own read-ahead cache**: the cache fill succeeds, the copy from the cache into
the transport buffer returns 0 bytes instead of 4096, the guest sets sense
`0x22`, and the SCSI transport stalls IN endpoint 0x83. macOS then resets the
port 30 s later and no disk node appears.

## Wire record (`usb-bridge.log`)

```
CBW op 0x00 (0 bytes); tag 19000000          <- TUR, no refusal logged: it passed
CBW INQUIRY ... / CBW op 0x25 READ CAPACITY -> last block 25287423, 4096-byte blocks
CBW op 0x5a MODE SENSE
CBW op 0x28 lba 0 blocks 1 (4096 bytes); tag 25000000
guest stalled IN 83: halt Invalid argument
request 21 ff ...                            <- Bulk-Only Mass Storage Reset
to guest: setup 02 01 (own, for the computer's halt clear)
CBW op 0x28 lba 0 blocks 1 (4096 bytes); tag 26000000
bridge: bus reset
```

The 12 TEST UNIT READY refusals before this (sense 02/04/01) are the arbiter
hand-over; it completes about 4 s after the first request, and the next TUR is
answered. That part of the old diagnosis is now closed.

## Guest path, measured (`pc-hits.txt`)

Watch: `VPOD_PC_HIT=0x08279b2c,0x080eec70,0x080eeccc,0x080eed54,0x080eed58,0x080eed70,0x080f0c90,0x080f0024`
written to `/run/podium/pc-hit` (the front end reads that file when it starts the
runner, so the watch needs no environment restart).

```
080f0024 entry 1 r0=lun r1=00000000 r2=00000001 r3=00000001 lr=080eeb34   slot for lba 0, 1 block
080f0c90 entry 1 r0=lun r1=00000000 r2=00000000 r3=00000001 lr=080eec5c   cache fill, slot 0
080eeccc entry 1 ...                                                      cache-serve path
080eed54 entry 1 r0=0beea8dc r1=00001000 r2=0beea7f0 r3=081cf380          copy 4096 bytes
080eed58 entry 1 r0=00000000 ...                                          copy returned 0
080eed70 entry 1 r0=sense r1=00000022 r2=0 r3=0                           sense 0x22 set
08279b2c entry 17 r0=sense r1=00000022 ... lr=080eed74                    confirmed at the setter
```

Read as code (`firmware/.cache/dis/reprise-full.txt`, VMA 0x08000000):

| Address | What it is |
|---|---|
| `0x080eda30` | SCSI dispatch (`ldrb` of the CDB opcode, compare chain) |
| `0x080edf08` | READ(10): readiness `0x080f1c78`, CDB parse, range check `0x080eefc0`, then one of three read paths |
| `0x080edfe0` | the branch that chose the cache path: `[lun+0x73c] != 0`, `[lun+0x73d] == 0`, `[lun+0x73e] == 0` |
| `0x080eead8` | read-ahead cache read: slot `0x080f0024`, fill `0x080f0c90`, then serve from the cache or fall through to a direct/chunked read |
| `0x080eeccc` | serve from the cache: copy `vtable+0x10` at `0x080eed54`, compare with the requested length at `0x080eed58` |
| `0x080eed70` | the failure: `0x8279b2c(sense, 0x22, 0, 0)` when the copy is short |
| `0x08279b2c` | sense setter: `(sense, key, status, asc<<8|ascq)`; `02/04/01` is `(2, 2, 0x401)` from `0x080f1d20` |

The direct read (`0x080ee084`) and the chunked read (`0x080eddc8`) were **not**
entered: the cache path returns before them.

## ATA counters (`ata-counters.txt`)

`ata=720/19` → `ata=723/19` across the probe: the cache fill issued **3** ATA
reads, not the 128-block window it asks for, and the guest wrote 13 blocks
(dropped: the extents are read-only). So the fill did not read the window it
then served from.

## What this means

The guest is not refusing the disk any more. It is asking its own cache for a
block that the cache never filled, and turning the empty copy into a SCSI
failure. Two candidate causes, both testable next:

1. the cache fill's read is asynchronous and the serve runs before the
   completion event (the guest's own I/O task never runs for it), or
2. the fill's read is refused by the disk client (the 3 ATA reads are the
   metadata, not the window) and the fill still reports success.

The next measurement is a PC watch on the fill's completion path
(`0x080f0c90` return sites and the slot's `[+0x48c]` buffer pointer) plus
`VPOD_STORE_DUMP=1` on the runner, which prints every ATA transfer with its LBA
and length, so "did the window get read" is bytes, not inference.

## Frames

- `panel-read10.png` — the Y2's own panel at the moment of the probe: the
  Classic **Connected / Eject before disconnecting** screen.
- `camera-read10.jpg` — the Mac camera on the same panel (the room is dark; the
  screen is visible, not a substitute for the panel frame).

Neither frame shows a mounted volume, and none is claimed.
