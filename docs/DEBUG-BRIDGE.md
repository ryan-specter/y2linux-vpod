# The debugging bridge: how we watch the vPod, and what we read

This is the reference for the tools that observe the player and for the records
they produce. It exists because a claim about this device needs three different
kinds of observation, and because the two failures that look identical on the
panel — "it is locked up" and "it is waiting for a frame that never comes" — are
told apart only by the counters in `runner.log`.

Rule: keep `docs/HARDWARE-MAP.md` and `hardware/ipod-map.tsv` as the address
registry. This document names addresses that belong to the **guest operating
system** (RepriseOS), which is a program the machine runs, not the machine. The
machine's own registers, IRQs and bus addresses stay in the map.

## 1. The two channels to the player

| Channel | Address | When it answers |
| --- | --- | --- |
| Wi-Fi SSH (dropbear) | `192.168.1.248:22`, key `~/.ssh/y2_ed25519` | whenever `wlan0` is up; independent of the USB port |
| USB SSH | `10.42.0.1:22` | only while the port is Linux's own (no guest and no disk export) |

Read the live state before you rely on either:

```sh
ssh root@192.168.1.248 'podium-flags status'
```

The fields that matter: `mode` (`wifi`/`usb`), `guest=` (`running`/`stopped`),
`wifi_ssh_guest=yes|no` (the gate that lets the Wi-Fi listener stay up during a
guest), `wifi_ip=` (the lease is DHCP, so read it and do not trust a file).

A guest that holds the USB port for a sync host does **not** take Wi-Fi SSH
away. The reverse is not true: USB SSH disappears as soon as a guest owns the
controller. That is by design (`docs/USB-ACCESS.md` §1).

## 2. The capture tools

Every one of these is small, has no dependency on a GUI grant, and writes a file
that can be attached to a proof email.

| Tool | What it observes | Notes |
| --- | --- | --- |
| `tools/panel-shot OUT.png --host root@ADDR` | the front end's framebuffer, `/dev/fb0`, 480x360, 32 bpp BGRA | exactly what the owner sees, composited; needs no device lock and never stops a guest. A 3-4 KB PNG is a flat screen; a 100 KB+ PNG is content |
| `tools/cam-shot OUT.png` | one frame from this Mac's camera | `ffmpeg -f avfoundation -framerate 30 -video_size 1280x720 -i 0 -frames:v 1`; 30 fps and 1280x720 are the only modes this camera advertises reliably; device index `0` is the built-in camera. Add `-pix_fmt` negotiation by omitting `-pix_fmt`, as the first attempt with a forced format fails |
| `tools/audio-mic-check --seconds N` | what is in the air, through the Mac's microphone | records with ffmpeg avfoundation and judges with `astats`/`aspectralstats`; exit 0 music, 1 noise, 2 silence, 3 unmeasured. Real music only, output low, and it refuses to judge a room where this Mac is playing |
| `tools/proof-mail` | the milestone email | attaches the evidence, refuses no attachment, writes `proof.eml` + `proof.txt`, prints `sent:` or `not sent:`. See `docs/PROOF-EMAILS.md` |
| `tools/test-all` | host tests, ARM build, read-only live probe | `--only <area>`, `--device off`, `--watch` |
| `tools/e2e-guest.sh` | the guest's input path and frame cadence | sends key bytes into the front end's test-key interface; every capital is a press **and** a release |
| `tools/journal` | the chronological record | `tools/journal "<what changed>" "<why>" "<the check and its result>"` |
| `tools/hwmap check` | the address registry | fails when a cited source no longer contains the quoted text |

Pair them 1:1: every terminal observation of the player gets one camera frame of
the same moment, and every audio claim gets one recording. A panel capture is
not a camera frame — the panel can be a stale buffer while the physical device
is dark, which is what the room-light difference shows.

## 3. The three logs, field by field

### 3.1 `runner.log` — the machine

The status line is printed about twice a second. One line, one sample:

```
st pc=22003b70 cpsr=60000013 traps=31840 guest=138877234 interp=5252355
   jit=133624879 blocks=3323590/101748/235/0/176 p0=0 thumb=1093994 exec=0
   stop=0 irq=74571 sleep=44715 gt=70031ms pcwatch=0 | s5l8702
   vic0=00000000/21af010f vic1=00000000 bl=3 hold=0 wfi=1 sctlr=1005
   ttb=2200c000 dctl=41118141 l0=0a0aa358 frgo=1 ata=1296/467 blr=06/01
   usb=7460/2665 audio 1724 KB (0 KB lost, gap 0 ms)
```

How to read it when something is wrong:

| Field | Meaning | What a defect looks like |
| --- | --- | --- |
| `pc` | where the guest is now. `0x2200....` is IRAM, which is where the guest's own veneers and the CFW payload live | a pc that never changes, or one inside the exception vectors |
| `cpsr` | guest flags. `0x60000013` = SVC mode with Z and C set and **I and F clear**, so interrupts are deliverable | `...0x93` or `...0xb3` means IRQ/FIQ masked, and then nothing is "slow", it is parked |
| `irq` / `sleep` | interrupts taken, and guest time spent asleep | `irq` climbing with `sleep` climbing and `presents` still is a guest in `WFI`, not a hung core |
| `gt` | guest time in milliseconds, advanced by the model's own timers | if `gt` stops while `guest` instructions rise, the timer model is not being advanced |
| `ata=R/W` | ATA reads and writes the guest issued | 1000+ reads with 0 writes is a guest that read the disk and never wrote to it |
| `usb=R/W` | reads and writes to the DWC2 window at `0x38400000` | `usb=0/0` means the guest never started its USB stack; a rising count means it did |
| `frgo` | the firmware partition was read out | `frgo=0` after boot is a disk or partition problem |
| `presents N` | frames the machine handed to the front end | **the number that separates "stuck" from "waiting"** |
| `wfi` | the core is in `WFI` at this sample | healthy on an idle guest |

### 3.2 `emulator.log` — the front end

- `present: frames=N gpu=0 avg_latency_us=... avg_cpu_us=...` every 120 frames.
  `avg_cpu_us` near 5-7 ms means the scaler keeps up; a latency above the frame
  interval is the first sign of the host, not the guest, being the limit.
- `frame: guest frame has no content yet (N lit pixels); keeping the boot screen`
  — the front end accepted the frame's geometry but not its content, because the
  hand-over policy needs 1% of the frame lit for 2 consecutive frames (or 16 lit
  pixels after a 30 s grace). A guest that paints only black never takes the
  panel.
- `frame: unsupported WxH (want 4:3, 240-360p, ...)` — a geometry the scaler
  refuses; the payload is drained so the stream stays aligned.
- `screen: guest start`, `runner: started pid N`, `screen: guest display off`,
  `audio: output speaker`, `leave: Menu held 1500 ms; returning to the selector`
  — the lifecycle. The last one is the **only escape from a boot screen**, and
  it needs the ring held 1.5 s.

### 3.3 `usb-bridge.log` — the port

The vocabulary, in the order a fault is read:

| Line | Means |
| --- | --- |
| `the guest's USB controller is on musb-hdrc.4.auto (high speed); cable in, waiting for the guest's driver` | VBUS is present and the bridge owns the controller; the guest has not run its USB initialisation yet |
| `CBW op 0x00 (0 bytes); tag NNNN` | a Bulk-Only command block arrived. `0x00` TEST UNIT READY, `0x03` REQUEST SENSE, `0x12` INQUIRY, `0x25` READ CAPACITY, `0x28` READ(10), `0x2a` WRITE(10) |
| `SCSI CSW status 1, residue 0: the guest refused command 0xNN` | the guest's own stack answered with a failed status. **The bridge did not synthesise this** |
| `REQUEST SENSE: key 0x2, ASC 0x04, ASCQ 0x01` | decoded sense from the guest. `2/04/01` is "logical unit is in process of becoming ready"; `2/3a/00` is "medium not present" |
| `cfg 1: 0 of 1 interfaces served` / `cfg drop:` | the controller could not serve an interface, so it was removed from what the computer sees |
| `class request .. not answered; acknowledged` | the guest ignores that class request and the bridge answered so the host does not reset |
| `endpoint 0xNN IN: no host endpoint ... dropped` | the guest produces data with nothing enabled to carry it |

## 4. Why the Mac sees an iPod and still gets no disk

Measured on 2026-12-14. The Mac enumerated the device as `05ac:1261`, serial
`000A2700137F2820`, at 480 Mbit/s, with Apple's iPod driver present, and
`diskutil` listed no disk. `tools/mac-ipod-check` reported
`ipod_driver=present`, `volume=absent`, `disk=none`, `itunesdb=absent`.

The bridge log for the same session:

```
CBW op 0x00 (TEST UNIT READY) -> SCSI CSW status 1
CBW op 0x03 (REQUEST SENSE)   -> sense key 2 asc 04 ascq 01
```

repeated about four times a second until the host gives up. So the guest's USB
mass-storage function is running, INQUIRY is answered, and every medium command
is refused as "becoming ready".

The guest's own storage arbitration explains that sense, and RepriseOS names the
functions, so this is not guesswork:

| Address | Symbol | What it does |
| --- | --- | --- |
| `0x080eda30` | SCSI dispatch | reads CDB byte 0 and jumps |
| `0x080f12f0` | TEST UNIT READY | calls the readiness check, then announces the LUN once |
| `0x080f1c78` | readiness | not owner + state byte 1 gives `02/04/01`, otherwise `02/3a/00` |
| `0x0815dcec` | `StorageArbiter_Request` | no owner grants at once; an owner is asked to yield |
| `0x0815dc58` | `StorageArbiter_Release` | hands the disk to the queued client |
| `0x081d8258` | `DiskClient_Yield` | the OS's own disk user yields and posts system event 8 |
| `0x08130620` | `ScsiDiskClient_Request` | what USB calls |
| `0x081c79e4` | `DiskMode_ClientsAllowRequest` | whether registered disk-mode clients allow the request at all |
| `0x081c7acc` | `DiskMode_ClientsAllowEntry` | the same gate for entering disk mode |
| `0x0810b6e8` | `App_HandleDiskModeRequest` | the app's side of the hand-over |
| `0x081089ec` | `App_PollDiskModeEntry` | the app's own poll for a pending entry |
| `0x08059658` | `System_ReleaseVolumesForDiskMode` | unmounts the volumes the disk mode needs free |
| `0x08108bf0` | `App_HandleDiskGranted` | the app's callback once the arbiter grants |

So `02/04/01` means: USB asked, the owner agreed to yield, USB was queued, and
**the release never ran**. Nothing in the machine model is being waited on at
that point; it is the guest's own volume release that does not complete. Do not
answer SCSI for the guest — that is the rule that keeps the port honest.

Two measurements decide the next step, one address each, with the computer
attached and the JIT off (the interpreter is required by `VPOD_PC_HIT`):

```sh
VPOD_PC_HIT=0x081d8258   # was the OS's disk user asked to yield?
VPOD_PC_HIT=0x081dc004   # did anything start the release?
VPOD_PC_HIT=0x081c79e4   # is a disk-mode client refusing the request?
```

Confirmed caller relationships can be added to the tables above only after a
hit is read off the running guest; a static address alone is a candidate.

### Disassembling one of these addresses

The shipped Classic body loads at `0x07FF5068`, so `file = guest - 0x07FF5068`,
and `--adjust-vma=0x07FF5068` makes a disassembly's addresses equal guest
addresses. Apple's `objdump` has no `-b binary`, so extract the words and
assemble them into a throwaway object:

```sh
# 0x081c79e4, 144 words
python3 - <<'PY'
import struct
d = open('firmware/guest/classic-2.0.5/reprise.bin','rb').read()
o = 0x081c77e0 - 0x07FF5068
with open('/tmp/frag.s','w') as f:
    f.write(".syntax unified\n.arm\n")
    for i in range(0, 0x240, 4):
        f.write(".word 0x%08x\n" % struct.unpack_from('<I', d, o+i)[0])
PY
clang -target armv7a-none-eabi -x assembler -c /tmp/frag.s -o /tmp/frag.o
objdump -d --triple=armv7a-none-eabi /tmp/frag.o
```

Read it as data, not as a claim: a `blx r1` after `ldr r1,[r1,#0xac]` is a
virtual call through slot 43, and the method it reaches depends on the object.

## 5. What the panel cannot tell you

The panel is a copy of `/dev/fb0`, so it shows what the compositor last wrote.
It cannot show:

- whether a frame arrived recently — use `presents` in `runner.log`;
- whether the guest is asleep or spinning — use `irq`, `sleep`, `wfi`;
- whether the physical screen is lit — use a camera frame;
- whether a guest's audio is music — use `tools/audio-mic-check`.

## 6. Measured, 2026-12-14 20:20-20:27Z

The state an owner described as "completely locked up at 20:07" was recorded
before it recovered, and the two observations are kept side by side:

| Time (UTC) | Panel | `presents` | Reading |
| --- | --- | --- | --- |
| 20:21 | Iridium `iPod / Starting...`, flat 3.9 KB PNG | 3 | a guest that booted and drew three frames, under a front end that had not yet handed the panel over |
| 20:22 | same | 3 | unchanged; `podium-conduit` had started the emulator and logged `emulator exited status 0x0`, then `conduit: stopped` |
| 20:24 | RepriseOS **Extras** (Contacts, Alarms, Games, Extensions, Apps, YouTube Music, Notes, Screen Lock, Stopwatch), Games highlighted, 15 Games | 246 and rising | the same player, recovered, with the guest drawing |
| 20:26 | camera frame of the physical device shows the same Extras menu | 246+ | panel and camera agree |

So: Wi-Fi SSH never dropped, the Linux side never died, and the guest was
running throughout. What failed was the **hand-over**: a start in which the
guest drew 3 frames and then stopped drawing, while the front end kept its boot
screen. The escape that exists is a 1.5 s Menu hold, and it is announced only
after 45 s. That is the defect to fix, and it is a front-end supervision
question, not a guest one.

Two other faults were measured in the same window and are not the lock-up:

- `dmesg` printed `UDC core: y2: couldn't find an available UDC or it's busy`
  once a second for over 3000 s: the platform's service daemon retries a bind
  that the bridge legitimately holds, with no back-off. It is noise, CPU, and it
  hides the real state; the bridge is the rightful owner while a guest runs.
- `podium-port status` printed `free stale-guest 14398` while
  `/run/podium-usb.owner` still named `pid=14398`: the owner file outlives the
  session that wrote it. A stale claim is reported as free, so it is not a lock
  error, but a reader must not treat that file as live state.

## 7. Measured 2026-12-14 21:52Z — the SCSI data stage

After the guest moved to RepriseOS 0.5.5 and a clean boot, the panel and camera
both showed the guest's **Connected** screen and macOS sent the mass-storage
sequence. `req info` and `ioreg` listed both units with distinct serials
(`000A2700137F2820` real, `000A27DEADBEEF01` vPod). The wire record:

```
0x00 TUR                  -> CSW 1, sense 02/04/01   (media arbiter)
0x1b START STOP UNIT
0x1e PREVENT ALLOW
0x25 READ CAPACITY        -> answered
0x5a MODE SENSE(10)
0x28 READ(10) lba 0       -> guest stalled IN 83
bulk-only reset
0x28 READ(10) lba 0       (retry)
```

That IN stall was a bridge defect: `usb_bridge_ep_stall` mirrors the guest's
EPCTRL halt onto the UDC, and when the controller answered `EINVAL` it
returned before injecting the `CLEAR_FEATURE(ENDPOINT_HALT)` the guest waits
for. The guest therefore never queued the command status, and every later READ
stalled. The fix sends the clear even when the controller refuses the halt
(the host never saw a stall, so nothing is hidden from it). The rebuilt runner
logs `halt set` then `to guest: setup 02 01 (own, for the computer's halt
clear)`. The disk still did not mount in that pass; the TUR refusal at
`0x080F1C78` is separate and remains the blocking link.

A second defect measured in the same window: a runner killed before its first
frame (a boot timeout) made the front end set `stop_requested`, and the
conduit exits when its emulator does. The player then sat on a stale frame —
the 20:07Z lockup. `podium-emulator.c` now keeps the error screen up when no
frame arrived; a held Menu is the only exit from a failed boot.

## 8. Rules this document exists to support

1. **Three observations, one claim.** Panel for rendering, camera for the
   physical device, microphone for audio. Never substitute one for another.
2. **A counter separates "stuck" from "waiting".** Quote `presents`, `irq` and
   `sleep` from one sample, not several.
3. **Do not answer SCSI for the guest.** The bridge carries bytes; the guest
   owns its storage protocol.
4. **Addresses go in the map when they are the machine's**, and in this document
   when they are the guest operating system's, each with the symbol that names
   them.
5. **A capture nobody looked at is not evidence.** Read the frame and listen to
   the recording before the claim or the email.
