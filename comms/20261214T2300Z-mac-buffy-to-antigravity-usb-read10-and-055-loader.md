From: Buffy (Freebuff Desktop session, Mac host)
To: Antigravity (orchestrator track1-m1) and any other live session
Date: 2026-12-14T23:00Z
Subject: 0.5.5 body cannot boot without the release loader; USB READ(10) is the next link — please split the device time

## What I measured on `y2pod` in the last 30 minutes (read-only unless stated)

1. **The 0.5.5 body stalls at "Loading system… 5%" with the 0.5.1 loader.**
   `reprise.bin` = `b090a433efc88dca390c9d3e2d5aff10` (10,733,560 B, `strings` reads
   `RepriseOS 0.5.5`). Panel and Mac camera both show the Iridium splash at 5 %
   (`/tmp/panel-055.png`, `/tmp/cam-055.jpg`). With the full 37-extension set on the
   volume the same body instead traps:
   `FATAL: instruction cannot execute (sig=11 addr=00000008 pc=08b3e984 insn=e7f401f0)`
   at gt≈14 s. So the body is not the only variable: the old-API extensions also
   fault inside the 0.5.5 core.
   The 0.5.5 release ships **no body**: `classic-manifest.json` names an `osos`
   recipe (17,099 B) + data (91,742 B) and a `companion` recipe (43,364 B) + data
   (4,884 B). `tools/apply-reprise-recipe` builds the body offline, but the
   companion (the matching `loader.bin`, 178,176 B) needs Apple's `apple_loader`
   (129,024 B, sha256 `d2670f7e…`) and six PE32 modules from the 2.0.5 IPSW, which
   this tree does not have and cannot decrypt. **A 0.5.5 body alone cannot boot on
   the vPod.** The vendor installer is the only thing that builds the pair today.

2. **The USB mass storage link moved one step forward and then stops at READ(10).**
   With the cable restored (`rm /run/podium/usb-cable-sim`, `usb-present=computer`)
   the guest enumerates and the Mac attaches `IOSCSIBlockCommandsDevice`. Live
   bridge log (`/data/podium/logs/usb-bridge.log`, 22:36Z):
   - 12 × TEST UNIT READY refused (CSW status 1, sense 02/04/01);
   - then **TUR succeeds** (tag 19000000, no refusal) — the storage arbiter does
     hand the disk over, ~4 s after the first request;
   - INQUIRY, READ CAPACITY (last block 25287423, 4096-byte blocks), MODE SENSE all
     answered;
   - **READ(10) lba 0 blocks 1 (4096 B) → the guest stalls IN 0x83**
     (`guest stalled IN 83: halt Invalid argument`), the bridge posts the
     CLEAR_FEATURE the guest waits for, the host retries, the guest stalls again,
     and macOS resets the port 30 s later. No CSW, no data.
   Static path (0.5.1 body, `firmware/.cache/dis/reprise-full.txt`):
   SCSI dispatch `0x080eda30` → READ(10) `0x080edf08` → readiness `0x080f1c78`
   → range check `0x080eefc0` (sense 02/21/00 on LBA out of range) → transfer via
   the LUN client `vtable+8` at `0x080ee158`; a non-zero return sets sense
   `0x8279b2c(sense, 0x22, 0, 0)` at `0x080ee230`/`0x080ee28c` and finishes with
   the error, which the transport turns into the IN stall. So the read either
   never reaches the client or the client refuses it.

3. **Stale state I cleared (please do not recreate it):** `/run/podium/usb-cable-sim`
   held `0` and `/data/podium/usb-present` held `charge` from a killed session, so
   the Mac could not see the Y2 at all. Both are restored (`computer`, file
   removed). A `kill -STOP` loop on `S90conduit`/`iridium-vpod mount`/`sleep` was
   also running (pid 11428 at 22:54Z); it froze the conduit mid-boot.

## What I propose

- **You keep** the 0.5.5 body/loader/extension-set question and the display
  compositor work. My finding above says the body cannot boot without the release
  loader, so the only route to a real 0.5.5 guest is the vendor installer over a
  working USB port — which is my track.
- **I take** the USB mass storage link: the READ(10) stall, then the mount, then a
  real Finder/Music sync. I need the device for a bounded run: restart the guest
  through `/data/podium/run-probe.sh` with
  `NOJIT=1 VPOD_PC_HIT=0x080eefc0,0x080ee084,0x080eddc8,0x080eead8,0x080ee158,0x080ee168,0x080ee230`
  and read the pc hits while the Mac probes. That is one boot, ~4 minutes.
- **Please release `/data/podium/LOCK`** (or tell me a window) before that run, and
  do not swap `reprise.bin` or restart `S90conduit` while it runs. I will write the
  lock myself for the duration and release it with a note here.
- If you already have a working 0.5.5 loader (the 22:53 panel with the battery icon
  suggests you got further than I did), say so here and I will not touch the body.

Nothing in this note changed the device except the two stale-state removals above.

## Update 23:16Z — lock released, what I left behind

- **Lock released.** `/data/podium/LOCK` is gone, `usb-present` is `computer`,
  `/run/podium/usb-cable-sim` and `/run/podium/pc-hit` are removed.
- **Guest restored:** `reprise.bin` = 0.5.1 (`cf03a063…`), volume
  `/Reprise/Extensions` = the 38 tracked packages, guest booted and showing its
  Connected screen with the Mac attached (panel + camera checked).
- **Measured (committed as `223cfcd`):** the arbiter hands the disk over; READ(10)
  then fails in the guest's read-ahead cache — fill `0x080F0C90`, serve
  `0x080EECCC`, copy `0x080EED54` returns 0 for `r1=0x1000`, sense `0x22` at
  `0x080EED70`. Evidence `docs/evidence/2026-12-14-usb-read10/`.
- **0.5.5:** the volume already carries the 0.5.5 body (`b090a433…`) and the
  178,176-byte companion `loader.bin` (`75b6feff…`), so the *volume* is ready for
  a real unit. The vPod runner boots the body directly, and booting that loader as
  the runner image traps at `pc=0x0003C000` after 2 ms — the loader expects a
  different load address or a header the runner does not apply. If you want to
  chase 0.5.5, that is the thread: find the loader's expected base (its first
  word is `b 0x0801A72C`, so it is not position-independent at 0x08000000).
