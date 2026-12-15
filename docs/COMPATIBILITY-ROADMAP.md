> **Superseded.** This log/roadmap from 2026-12-11 is superseded by [`docs/plan/01-implementation-plan.md`](plan/01-implementation-plan.md).

## 2026-12-11 (this pass) - the boot panic is the guest disk's partition table, and the repair is proved

**The cause, in the disk's own bytes.** The image the player boots
(`/media/sd/.vpod/classic-disk.img`, the layout of
`firmware/.cache/classic/classic-disk.img`) names no firmware image. Its table
reads `entry 0 type 0x0c start 16510 size 72406` and
`entry 1 type 0x3f start 63 size 16384`; the OS takes the first type-`0x00` or
`0x3F` entry and counts its start in 4096-byte blocks, so it reads byte
**258048**, where the image holds `0xbc030008` filler instead of the `]ih[`
header at `+0x100` that `find_image` (`0x806ec1c`) requires. The parse returns
32 before the directory is read, the volume-4 mount (`0x80585a0`) fails, the
font registry stays `flag 1, head 0`, the `Helv` lookup returns NULL, and the
guest calls through that null object and data-aborts at `0x0817b444` - the
`OS PANIC / DATA ABORT` screen the owner photographed.

**Why earlier host boots did not show it.** Every host boot that reached the UI
used a disk built by `tools/make-firmware-disk.py`, which writes the table the
parse accepts. The device boots the old image, so the same guest panics there
and only there.

**The repair, `tools/classic-disk-repair`.** It finds the data volume from the
volume's own FAT boot sector (the table's value is the thing being fixed),
keeps the firmware where it already sits when that block holds the header and
leaves room, otherwise writes the image at the lowest 4096-byte block that
leaves it wholly before the volume, sets the firmware entry to `type 0x3F` at
that block and the volume entry to the volume's real block, and refuses an Apple
Partition Map, a missing `0xAA55`, no volume that reaches the end of the disk, a
firmware file without `]ih[`, and a disk with no room. It hashes every byte of the data volume
before and after the write and fails if one changed.

**Measured on the image layout the player uses:**

| command | result |
| --- | --- |
| `tools/classic-disk-repair classic-disk.img --check` | `needs repair`, rc 1 |
| `tools/classic-disk-repair /tmp/fix2.img` | `repaired: firmware at block 1, volume at block 23381, volume bytes unchanged (76d86f5af19472b8)` |
| the same command again | `ok: the disk already names a firmware image and the volume`; the image's md5 does not change |
| boot of the repaired image, production machine, `VPOD_EXIT_AFTER_FRAME=1` | `first frame presented at 834048096`; `peek 0x089d4f2c = 1`, `peek 0x089d4f34 = 0x09857a18` (registry populated) |
| the same boot, frame capture | 320x240, 406 colours, the Classic language chooser over the main menu with fonts drawn - `evidence/classic-disk-repair-20261211/booting.png` |
| the new runner guard on the broken image | one line: `disk: no partition carries a firmware image header (']ih[' at +0x100); ... repair the disk with tools/classic-disk-repair` |
| the same guard on the repaired image | zero such lines |

The guard is `firmware_partition_report()` in `machine.c`, called once at disk
open: it says on the device, where none of this tooling runs, that the guest
is about to panic and why, instead of leaving the next session to read the
screen. `firmware/poc/tests/test-classic-disk-repair.sh` drives the tool on a
small disk built to the same broken shape and asserts the repair is exact,
idempotent and leaves the volume's bytes alone.

**Now measured on the player (same day, later).** The player is reached over
Wi-Fi SSH at **192.168.1.83**; the USB address `10.42.0.1` answered ping but
refused port 22, and `~/.ssh/config` still named the stale Wi-Fi lease `.229`.
With the address that works, the repair ran on the player's own image and the
guest boots to the language menu:

- the image before the repair (`classic-disk.img.panic-backup`, restored to the
  boot path first) read md5 `70ec4878cbb4b1d38399ff910f1f1c8b`; the tool
  repaired it to `579ad80284ba75817a7ff3da14c2a1b1` and the file on the card is
  the same md5;
- the data volume (sector 187048, 524288 sectors) read
  `b38f9269b9249c5d852661b5cc494ea0` before and after the repair, and the tool
  printed `volume bytes unchanged (922c94bd7a9da89e)` (its SHA-256);
- a second run printed `ok: the disk already names a firmware image and the
  volume` and wrote nothing (the image's md5 did not change);
- the table on the card now reads `entry 0 type 0x0c start 23381 size 65536`,
  `entry 1 type 0x3f start 1 size 23373`, and block 1 holds `]ih[` at `+0x100`;
- the runner was replaced with the build that carries the guard (md5
  `bd0233908947efd202ec07ac874c9071`), the guest was started from the front end
  and the panel shows the language menu with fonts drawn
  (`evidence/classic-device-repair-20261211/language-menu.png`);
- after 100 s of guest time `grep -c -E "no partition carries|PANIC|panic|data
  abort" /data/podium/run/runner.log` printed **0**: the guard did not fire on
  the repaired image and no panic is in the log. The guest painted 8 frames and
  then slept with a static screen, which is its own idle.

**One state to know about:** the image on the card before this pass had been
rebuilt at 05:18 by another session (364,429,312 bytes, its data volume at block
23436, md5 `1492e1db…`), so it was not the player's own image and its data
volume differed from the player's (`217a8cea…` against `b38f9269…`). It is kept
as `classic-disk.img.rebuilt-20261211` beside the repaired player image and the
pre-work backup. `/data` was 100% full, so the runner could not be written until
logs, library backups and the 683 MB `linux.undo` split record were moved to the
card under `/media/sd/.vpod/rescue-20261211/`; `/data` is now 14% used.

Pass the IPSW firmware image, not `/data/podium/guest/firmware.bin`: that file's
image directory is rewritten for the 512-byte-sector layout
(`make-firmware-bin.py`), and the Classic's parse counts 4096-byte blocks.

## 2026-12-11 (final) - the refusal is not about descriptors: SET_ADDRESS is stalled too

**The probe.** The first request in `usb_host_poll` was changed from
GET_DESCRIPTOR(device) to `SET_ADDRESS(1)` (`00 05 0001 0000 0000`) and the run
was repeated. The guest's answer is the same: `ep0 in stalled from pc 0x080fd808`
on every attempt, nine setups delivered, zero answered. SET_ADDRESS is the one
request every device must answer, so the refusal is not "no descriptor table".
Nothing is registered behind endpoint 0 at all.

**More time does not help.** The retry limit was raised from 8 to 4000 for one
run (then reverted). At 400 polls the host reported `waiting for EP0 data after
400 polls, pending 0, ready 0, setups delivered 11 acked 20`, and the run ended
at 900 M instructions with the host still waiting and the device still silent.
So the answer is not late; it never comes, and the guest keeps acknowledging and
stalling every setup it is given.

**The stall is one helper, called from the control-transfer completion.**
The stall log records `lr 0x080fd7d0`, which is inside the helper itself (its inner
`bl 0x080fc5d8`); the two stores are `DOEPCTL0`/`DIEPCTL0 <- 0x00200000` at
`0x080fd808`, made by the pair of calls at `0x0828a4bc`/`0x0828a4cc` in
`0x0828a4b0`, a stall-both-directions helper with no direct `bl` caller - it is
reached from a jump-table arm or a tail branch in the protocol layer.

**What this rules out.** Descriptor content, request type, request length and
retry timing. What it leaves is the one thing left: the OS never installs a
device function, so the request dispatcher has nothing to hand the setup to and
answers with a stall. That is the same shape as the empty service tables met
elsewhere in this firmware, and it is a serial port that cannot be probed from
the device side: the model gives the guest everything the core owes it (claim,
setups, endpoint 0 armed, DMA buffer written, correct bytes in memory, interrupt
line), and the guest still declines.

**Where the next pass starts.** `0x0828a4b0` and its reachable arms, then the
registration that fills the handler object the dispatcher reads
(`[handler + 0x1000] -> [+0x24]`). Until that runs, no host sequence can be
answered, so a WRITE(10) step in `usb_host_poll` stays unreachable: the host
never gets past its first request (`0 of N answered`, N = 1).

## 2026-12-11 (last) - the refusal measured: the retail stack reads the request and stalls endpoint 0

**The stack is live and the request reaches it.** With `VPOD_USB_REG_TRACE=2` the
whole port is 3,106 accesses, and the sequence repeats once per setup:

1. the interrupt routine at `0x0807685c` reads `GINTSTS`, then `DOEPINT0`
   (`0xb08`) = `0x8` (SETUP) at `0x08076938`, acknowledges it at `0x0807694c`,
   reads `DOEPTSIZ0` (`0xb10`) = `0x40000008` (8 bytes received) at `0x08076950`,
   and re-arms endpoint 0 at `0x080e4d74` (`DOEPTSIZ0 0x60080040`,
   `DOEPDMA0 0x0bee88a0`, `DOEPCTL0 0x88000000`);
2. `VPOD_PEEK` of that buffer at the end of the run shows `0x8bee88a0 =
   0x01000680` and `0x8bee88a4 = 0x00400000`, in both the cached and the
   `0x0b…` mirror: the eight bytes in guest memory are exactly
   `80 06 00 01 00 00 40 00`, i.e. GET_DESCRIPTOR(device), 64 bytes;
3. the protocol layer then **stalls endpoint 0 on purpose**: `DOEPCTL0 <- 0x00200000`
   and `DIEPCTL0 <- 0x00200000` (STALL, no EPENA) at `0x080fd808`, inside the
   endpoint-stall helper `0x080fd7b0`, whose callers are all in the USB protocol
   layer at `0x08289xxx`.

So the guest is not deaf and not idle: it takes the setup, it has the bytes, and
it refuses the request. The host now says exactly that: "the device stalled the
request after 8 retries, session summary: 1 requests issued, 0 answered, 9 setups
delivered".

**Correction to the previous entry.** The flag block at `0x08a125d1..d8` is not
where the decision happens. The interrupt routine does set a byte at
`0x08a125d3` (`strb r7,[r8]` at `0x08076948`), but a watch on
`0x08a125d0..0xdf` saw no access at all in a 900 M instruction run and the whole
block reads zero at the end: the guest writes DRAM through the JIT's direct
table, so the bus-level watch could not see it, and the block is not the gate
either way. The gate is the protocol layer's request dispatch: its
feature-request lookup at `0x0828abb4` answers only requests 0..4
(`cmp r1,#4` / `bhi` to "return NULL") and the standard dispatcher is the switch
at `0x0828abf0`; a request with no handler there leaves the endpoint stalled.

**What this changes for the next pass.** The remaining work is not in the core
model any more. The guest's stack must be given a reason to answer: a
registered device function (the same service-registration wall this workstream
has hit before) or the configuration step that installs one. The evidence to
follow is the standard dispatcher at `0x0828abf0` and the handler object it
looks up (`[handler + 0x1000] -> [+0x24]`, context at `[usb + 0x90]`).

**Instrument.** `dev_dwc2.c` now logs an endpoint-0 stall with the pc that made
it (`VPOD_USB_REG_TRACE=1`), because "the stack refused" and "the stack never
saw the request" looked the same in a run's output before.

## 2026-12-11 (later) - the acknowledge path traced: the stack takes the setup and builds nothing

**Where the setup goes once the stack has it.** The interrupt routine at
`0x08076938` reads `DOEPINT0` (`0xb08`, value `0x8` = SETUP), acknowledges it at
`0x0807694c`, then reads `DOEPTSIZ0` (`0xb10`) and compares the transfer size with
the 64 bytes it armed (`and r1,r1,#0x7f` / `sub r1,r1,#0x40`, `0x08076950` and
`0x08076964`), setting the driver's own flag bytes in the block at
`0x08a125d1..0x08a125d8`. It then re-arms endpoint 0 at `0x080e4d74`:
`DOEPTSIZ0 0x60080040`, `DOEPDMA0` from the pointer at `0x08a125e4` (masked with
`bic #0x102`), `DOEPCTL0 |= 0x88000000` (EPENA|CNAK). That is the whole of the
driver's setup path, and it is a notification: the request itself is answered by
whatever the flags wake up.

**What never happens.** No `DIEP0` arm, no `DIEPDMA0` write, no FIFO write and no
endpoint beyond 0 in a 900 M instruction run, so no data stage is ever built: the
host's IN token has nothing to take. The host retries its control transfer eight
times, the stack takes and acknowledges every one (`9 setups delivered`), and the
session ends `1 requests issued, 0 answered`.

**One negative result, recorded so it is not repeated.** The model's
`DOEPTSIZ0.XFERSIZE` for a SETUP was changed from the 8 received bytes to the 0x40
the driver had programmed; the session was unchanged (1 request, 0 answered) and
the change was reverted. The size bookkeeping is not the gate.

**New test.** `firmware/poc/tests/test-classic-usb.sh` builds the production
machine and the firmware disk, runs it with `VPOD_USB_HOST=1` for 900 M
instructions, and fails if the host sees more or fewer than one attach, if
GET_DESCRIPTOR(device) is never issued, if the guest leaves the bus, or if no
setup reaches guest memory. It passes with `attach 1, device-descriptor SETUP 1,
teardowns 0, setups delivered 9` and prints the session summary. It does not
assert the 11-request session, because the stack does not answer any of it; the
enumeration and both bulk directions stay proven against the model by `test-dwc2`.

**Next probe:** the flag block at `0x08a125d1..0x08a125d8` and whoever consumes
it. The driver has signalled a received setup; the task that turns it into a reply
is the one that never runs, and that is the same shape as the service tables this
workstream has found empty before.

## 2026-12-11 - the retail stack stays on the port: the gate was the PHY's VBUS bit

**The gate, found and closed.** With a host on the cable the retail stack used to
NAK everything and then disconnect. The reason is a two-part test the stack runs
before it will keep the port up:

```
0x08364b98: mov r0,#0x3C400000      ; the USB PHY block
0x08364b9c: ldr r0,[r0,#0x28]       ; PHY status
0x08364ba0: and r0,r0,#1            ; VBUS present?
0x08364ba4: bx  lr
```

and its caller, `0x08364b7c`, is `if (!(GOTGCTL & BSESVLD)) return 0; return
phy_vbus();` - GOTGCTL's bit 19 (`tst r0,#0x80000`; the immediate encodes as
`e3100702`) and the PHY's bit 0 together decide "the session is valid". Six sites
in the body call it (`0x08289990`, `0x08289b98`, `0x0828b008`, `0x0828b030`,
`0x0828b33c`, `0x0828b5b8`), the last being the stack's own start method. The
machine held `0x3C400028` as written, the guest never writes it, so it always
read 0 and the start method returned "no session", and the caller stopped the
controller (`DCTL 0x804 <- 2` at `0x080fd470`). Measured with
`VPOD_OTG_TRACE=1`: `otg phy rd 028 = 00000000 pc 08364b9c`. The PHY now reports
VBUS from the cable (`firmware/runner/s5l8702.c`, `o == 0x28u / 4u`), and the
core's GOTGCTL reports B-session-valid when the device connects.

**A second defect, from the first fix.** Once the stack stayed up it looped:
connect, reset, re-initialise, connect. The model raised USBRST|ENUMDNE inside the
guest's own connect write, so every connect was answered with a reset, and the
guest re-initialises on a reset. 2,800 register accesses, one SETUP delivered into
a buffer the next re-init retired. The reset is the host's: `dwc2_host_bus_reset()`
raises it once, when the host finds a device. The model now only latches
GOTGCTL.BSESVLD on connect.

**Where it stands now: the port stays up and the stack refuses the requests.**
One connect, no teardown, and the stack arms endpoint 0 for each setup
(`DOEPTSIZ0 0x60080040`, `DOEPDMA0 0x0bee88a0`, `DOEPCTL0 0x88000000`), takes the
setup (`DOEPINT0 = 0x8`, acknowledged), and then answers it with a stall:

```
wr 0xb00 <- 0x00200000     ; DOEPCTL0 = STALL
wr 0x900 <- 0x00200000     ; DIEPCTL0 = STALL
```

and no bulk endpoint is ever configured - the only endpoint writes in a 900 M
instruction run are endpoint 0's. So the stack is running, its control endpoint is
answering, and no device function (the mass-storage interface) is registered
behind it. The host's session ends with `no data stage after 8 retries, session
summary: 1 requests issued, 0 answered`: a control transfer whose data stage never
comes is retried as a real host retries it on its timeout (`hst_wait_in`, counted
as retries, not as new requests), and after the last retry the host says the
transfer failed instead of waiting for ever.

**Explicit: the WRITE(10) step is not in `usb_host_poll`.** It was left out of the
last pass as dead code, and it is still unreachable, because the guest stalls the
first request: no command block is ever accepted, so a write step would never run.
The bulk path is proven against the DWC2 model instead - `test-dwc2` writes a
`0x5a` block with WRITE(10) and compares the readback with the backing image - and
that is stated as a model-level proof, not as the retail stack's.

**Next probe:** who registers the interface. The stall is written by
`0x080fd808` (the endpoint configure helper's stall branch), reached from the
interrupt routine whose SETUP path acknowledges at `0x0807694c` and dispatches
through `0x0810d684`. That dispatch is where a function driver is looked up, and a
lookup that finds nothing stalls the control endpoint rather than answering.

## 2026-12-11 - the Classic USB join, measured: the host exists, the device stops

**What was already there, and what the tree proves today.** Two halves of the
join exist and one of them is proven. `firmware/poc/tests/test-dwc2.c` (run by
`firmware/poc/tests/test-dwc2.sh`, part of `tools/test-all`) drives the DWC2
model from a simulated host: device descriptor, SET_ADDRESS, configuration and
string descriptors, SET_CONFIGURATION, Get Max LUN, then TUR, INQUIRY, READ
CAPACITY, READ(10) of the boot sector compared byte for byte with the volume,
and WRITE(10) of a 0x5a block read back and compared with the backing image —
all through the guest's own endpoint FIFOs. The production machine has the other
half: `s5l8702.c`'s `usb_host_poll()` issues real SETUP tokens through
`dwc2_host_send_setup()` and takes the guest's answer with
`dwc2_host_in_take()`, which is what `VPOD_USB_HOST=1` turns on.

**What does not happen: the retail guest's stack stays on the bus.** Measured on
2026-12-11 with a host on the cable, the tracked RepriseOS body and a disk from
`tools/make-firmware-disk.py`, 900 M instructions:

```
usb host: device attached at address 0, bus reset done
usb host: SETUP 80 06 0100 0000 0040
usb host: guest dropped off the bus (DCTL 0x804 = 2), re-enumerating, pass 1
```

One request issued, none answered, and the guest never returns to the bus inside
the run. `VPOD_USB_REG_TRACE=1` (new, in `dev_dwc2.c`) names the instructions:

```
usb reg: DCTL <- 0x00000d00 from pc 0x080fd438 (was_off 1, setups 0 acked 5)
usb reg: DCTL <- 0x00000002 from pc 0x080fd470
usb reg: GRSTCTL <- 0x00000001 from pc 0x080fd71c
```

`0x080fd438` stores `0xd00` — SGNPINNAK|SGOUTNAK, which NAKs both directions
while the device reconfigures; it is **not** a connect, and reading DCTL bit 1
alone as "on the bus" was wrong. The disconnect itself is
`str r6, [r4, #0x804]` with `r6 = 2`, SDIS, at `0x080fd470`; the body has
exactly one call site for that routine, `bl 0x080fd460` at `0x0828b374`, inside
the USB-stop function whose body begins `push {r4, lr}`, `str r1, [r0, #0xc4]`,
`ldr r0, [r0, #0x34]`, `bl 0x080fd460` at `0x0828b364`. So the guest is not
failing to answer a request it received: its own code is stopping the
controller, before a data stage exists to answer.

Two variants, both run: with the core reset raising only USBRST instead of
USBRST|ENUMDNE, and with the host waiting for EP0 to be armed before it treats
the device as attached, the same three lines appear — so neither the reset
event set nor the host's timing is the cause. With the cable out at boot and
plugged 4 s in (`VPOD_USB_VBUS=0`, `VPOD_USB_PLUG_AFTER_MS=4000`) the guest
never attaches at all within 900 M.

**Next probe, in order:** who calls `0x0828b364` and what condition selects the
stop (the only remaining unknown in this chain), then whether that condition is
a device fact the model is missing or a service the guest starts only on an
event the machine does not raise. `VPOD_USB_REG_TRACE=1` and
`VPOD_USB_XFER_TRACE=1` are the instruments; both are env-gated and cost
nothing when unset.

**Not verified:** any answer from the retail guest's own stack, a host session
longer than one SETUP, and the player.

## 2026-12-11 - interpreter throughput, measured, and the order to a working layer

**The interpreter now builds at `-O3`, and the win is measured.** The workload is
the production Classic machine (`s5l8702.c` + `machine.c` + `interp.c`) booting
the tracked RepriseOS body on a disk built by `tools/make-firmware-disk.py`, held
at exactly 150 M guest instructions so the work is the same in every run:

| build | run 1 | run 2 | guest instructions/s |
| --- | --- | --- | --- |
| `-O2` (was) | 1281 ms | 1317 ms | ~103 M |
| `-O3` | 1137 ms | 1176 ms | ~117 M |
| `-O3 -flto` | 1154 ms | 1124 ms | ~118 M |

Link-time optimisation added nothing beyond `-O3`, so only the one flag changed:
`tools/build-poc.sh`'s `ARCH` (the binary the player runs) and the host builds in
`tools/test-classic-ui` and `tools/classic-ui-cadence`, so the gates measure the
same code generation that ships.

**Gates after the change:** `tools/test-classic-ui` PASS with the first frame at
834,297,958 instructions and 339 sampled colours (834,589,472 at `-O2`, so the
guest does the same work); `tools/classic-ui-cadence` PASS with 8 frames at
65.5 fps, p95 15.4 ms; `tools/test-all --device off` 68 passed, 0 failed; ARM
link PASS (36.9 s). **Not verified:** the win is measured on this x86-64 host.
The player's runner is the ARM binary and its speedup there is unmeasured until a
`TICK_PROF` run on the Y2.

### The order to a working layer

Each step names the check that decides it. The first is the one that matters:
without it the Classic has no host-facing USB at all.

1. **Join the DWC2 device model to the real port.** `usb_bridge.c` drives only
   the Video controller: it calls `arc_connect`, `arc_reset`, `arc_setup` and
   `arc_ep_done` directly, and `dev_dwc2.c` calls nothing in it, so on the player
   the Classic guest's USB stack has no host on the other side (`0 of 11`
   requests answered is the model's own device function, not a transfer). The
   smallest correct shape is a controller-agnostic entry point in
   `usb_bridge.h`, implemented by both `dev_arc.c` and `dev_dwc2.c`.
   *Check:* a host test that plays the computer against the DWC2 model and
   reaches 11 of 11 requests with a mass-storage tree, then the same over the
   Y2's port with a Mac.
2. **HID and iAP on the same join**, once the port carries MSC: descriptor sets
   the guest declares, not a disguised identity.
   *Check:* `tools/test-usb-presentation.sh` extended to the Classic device, and
   a host that sees the interface the guest declared.
3. **Boot cost:** 834 M instructions to the first frame is the product's start-up
   time. `interp.c`'s direct-memory path and `cpu.c`'s run-ahead are the levers;
   the `-O3` change above is the cheap zero-risk one and is now in.
   *Check:* `tools/test-classic-ui`'s instruction count, which is deterministic
   to a few hundred instructions between runs.

## 2026-12-11 - the USB enumeration wall, re-recorded unchanged

The pass that made the RepriseOS update write into a disk image did not touch
USB, VIC or `[r4+0x5C]`. Measured state, unchanged: one SETUP
`80 06 0100 0000 0040`, `setups delivered 1`, **0 of 1 answered**, the driver's
stop path still taken on `[r4+0x5C]`, VIC0 source 19 never unmasked
(`vic0 en 21a7010f`), and no budget or re-enumeration cap raised. The 25 stores
into `+0x5C` in `0x08280000`-`0x082a0000` remain unexamined, which is where the
next session starts.

# The RepriseOS boot panic on the player, and the road to a compatibility layer

Status, 2026-12-10. This page records what was measured on the attached Y2, what
that rules out, and the order of work that gets RepriseOS to a screen a tester
can use. It separates the three questions the request mixes together: why the
guest panics, why the panel is slow, and how the layer becomes more than an
emulator.


## The Classic's USB wall, measured on the production machine (2026-12-11)

The recorded state was "usb window accesses 0, 0 of 11 host requests". That
number came from the standalone `classic.c` model, which no longer exists, and
it is not true of the machine the player runs. The production machine touches
its device controller, and the missing part is on our side of the cable.

**The guest's stack runs.** A 900 M-instruction boot of the production machine
now prints its DWC2 window traffic in the status line (`usb=reads/writes`):

```
s5l8702 ... usb=278/45      irqs: L8=1804 L16=165 L21=208      presents 11
cpu: instruction limit 900004491 reached
```

278 reads and 45 writes to `0x38400000` (`USB_OTG_BASE`, `s5l8702.c`) mean the
guest configured its core: it wrote the control registers and polled them. A
guest that had never started its USB stack would read 0/0 there.

**What is missing is the computer.** The host-side model exists in
`dev_dwc2.c` - `dwc2_host_control()`, `dwc2_host_bulk_out()`,
`dwc2_host_bulk_in()`, `dwc2_host_configured()` and the `dwc2_setups_*`
counters - and at this head **no file outside `dev_dwc2.c` calls any of them**:

```
$ grep -rn "dwc2_host_control\|dwc2_host_bulk_in\|dwc2_host_bulk_out" firmware/runner/*.c     | grep -v dev_dwc2.c
(no output)
```

`usb_classic.c` still carries the device-side function (`usb_classic_service()`,
line 421, which serves the body's declared descriptors and the SCSI disk), but
its only caller was the removed `classic.c` runner, so nothing schedules it
either. On the player the computer is the real host through the USB gadget
bridge; in a host harness there is no computer at all, so the guest's controller
is never addressed and 0 enumeration requests is the expected result of that
absence rather than evidence about the guest.

**The host attach now exists and addresses the guest (2026-12-11, later the
same day).** `VPOD_USB_HOST=1` runs a computer on the cable inside
`s5l8702.c`: it waits for `dwc2_device_attached()`, then issues real SETUP
packets through `dwc2_host_send_setup()` and takes the guest's data stage with
`dwc2_host_in_take()`, one step per poll so the guest's handler runs between
tokens. A 900 M run:

```
usb host: device attached at address 0
usb host: SETUP 80 06 0100 0000 0040        ; GET_DESCRIPTOR(device), 64 bytes
```

The guest reacts: the device-controller write count rose from 45 to **144** in
the same window, so the token reached the guest's stack and it programmed its
endpoints. What has not been observed yet is the guest's data stage coming
back: the host then waits on `dwc2_host_in_pending(0x80)` and the run above
never printed the descriptor bytes, so **no SET_ADDRESS, no configuration
descriptor, no SET_CONFIGURATION and no mass-storage transfer were completed**,
and the answered-request count is still zero. A wait diagnostic now reports
`pending`, `ready` and the `dwc2_setups_delivered()/acked()` pair so the next
pass can tell "the guest never armed EP0 for the data stage" from "it armed it
and the core owes the copy". At a 300 M window the machine is still early
(`usb=1/0`), so that probe needs a 900 M run.

**The DMA master was missing from the production machine (2026-12-11).** The
Classic's core describes itself as one with internal DMA (`GHWCFG2` at 0x048 =
`0x00002010`), and its driver believes that: at boot it writes
`GAHBCFG` (0x008) = `0x0000002b` (bit 5, DMAEN), `DOEPDMA0` (0xb14) =
`0x0dee88a0`, `DOEPTSIZ0` (0xb10) = `0x60080040` (three setup packets, 64
bytes) and `DOEPCTL0` (0xb00) = `0x88000000` (EPENA|CNAK). It never touches
`DFIFO`, so a SETUP placed in the packet FIFO is a SETUP it cannot read.

`dwc2_set_dma()` had no caller in the runner: the classic model registered the
master and the production machine did not, so `dma_enabled()` was false for the
whole run and every token fell back to the FIFO. That is the silence recorded
at `0c7b66f`: `SETUP 80 06 0100 0000 0040` issued, 0 bytes answered.

`s5l8702.c` now carries `otg_dma()`, which moves a transfer through
`s5l8702_ram_ptr()` at the address the guest programmed, and installs it on
every core access (`dwc2_reset()` clears the callback with the rest of the
core, and this machine resets the core more than once per boot).

What changed, measured: the guest's next `GINTSTS` read after the SETUP is
`0x00083000` where every earlier read in the same run was `0x00081000` -- the
packet arrived. It then writes `GINTSTS` = `0x2000`, then `0`, and polls
`GINTSTS` = `0x00081000` (bit 19, OEPINT) and `GOTGINT` (0x004) = `0` for the
rest of the runway without ever reading `DOEPINT0` (0xb08) or arming
`DIEPCTL0` (0x900). So the SETUP reaches the guest's buffer and the guest does
not take it, and no descriptor bytes come back: **0 of 11 host requests
answered** is unchanged. The `dwc2_setups_delivered()` counter still reads 0 at
the wait diagnostic, so the evidence for arrival is the `GINTSTS` difference,
not that counter.

The next lead, measured and put back: the core's IRQ line is a level,
`GINTSTS & GINTMSK`, and VIC0 source 19 (`IRQ_USB_OTG`, defined and unused) was
never raised, which is why the guest polls the summary register at all. Wiring
it (`vic_raise(0, 19, dwc2_irq_pending() != 0)` on every core access) changed
the guest's whole path: core accesses fell from 278 read / 45 write to 94 / 47
and it stopped arming EP0 entirely (`dwc2_device_attached()` never became
true). That is not an improvement, so the change was taken back out and stays
here as the next thing to explain: either the level is right and the guest's
handler needs `DOEPINT0` to be latched at the moment it is entered, or the
line's polarity/clear path is not what this core's driver expects.

The model contract is now covered by a test rather than by a run:
`firmware/poc/tests/test-dwc2.c` ends with a DMA-mode case that arms
`DOEPCTL0`/`DOEPDMA0` as the guest does, shows that a core with no master
leaves the guest's buffer untouched, installs a master, and gets the same
SETUP into guest memory at 0x08100000 plus 18 bytes back through
`dwc2_host_in_take(0x80, ...)`. It fails on the pre-fix core.

**The guest answers the first SETUP by taking the controller down (2026-12-11,
later the same day).** With the DMA master in place the SETUP reaches the
guest's buffer, and the guest's own driver is then visible instruction by
instruction. `VPOD_OTG_TRACE=1` now stamps the guest pc on every core access, so
each write below is attributed to the code that made it:

```
otg wr b10 = 60080040 pc 080e4d7c      ; DOEPTSIZ0: SUPCNT 3, 64 bytes
otg wr b14 = 0dee88a0 pc 080e4d8c      ; DOEPDMA0
otg wr b00 = 88000000 pc 080e4d98      ; DOEPCTL0: EPENA|CNAK
otg wr 014 = 00002000 pc 080fc368      ; GINTSTS: clear bit 13 -- the event it got
otg wr 014 = 00000000 pc 080fc370
otg wr 804 = 00000002 pc 080fd470      ; DCTL: soft disconnect -- the stack leaves
otg wr 018 = 00000000 pc 080fd4b8      ; GINTMSK: 0 -- every source masked
```

Its poll loop reads `GOTGINT` (0x004) at pc `0x080fc2fc` and `GINTSTS` (0x014) at
`0x080fc30c`; before the SETUP every read is `0x00081000`, and the one read after
it is `0x00083000`. The driver's own snapshot mask, loaded from `0x08107324`, is
`0x5320e45f`: it carries bit 13 (0x2000) and bit 6 (0x40), and it does **not**
carry bit 12 (0x1000, the model's USBRST) or bit 19 (0x80000, the model's
OEPINT). So the two bits this core has been raising for the whole boot are
invisible to it, the single bit it does act on arrives once per connect, and its
answer to that bit is to clear it and disconnect.

Two changes from this pass, both kept:

- The host now drives the bus the way a computer does: `dwc2_host_connect(1)`
  and `dwc2_host_bus_reset()` before the first request, eight polls of slack for
  the guest's reset path, and only then `GET_DESCRIPTOR`. The SETUP no longer
  races the reset event.
- `DOEPTSIZ0` SUPCNT (bits 30:29) now falls by one for every setup packet the
  core delivers, which is what the hardware does and what a driver reads back to
  know the setup stage completed. `test-dwc2.c` asserts 3 -> 2 on the same
  transfer that proves the DMA delivery.

What is still missing is the event the guest needs after the setup stage. It
acts on bit 13 and on bit 6; the model raises bit 13 only at connect and at a
bus reset, never when a setup completes. Until the core raises the bit this
driver watches for a completed setup, it will keep clearing it and leaving the
port. No descriptor bytes came back, so **0 of 11 host requests answered**, and
there are still no mass-storage byte counts. `dwc2_setups_delivered()` also
reads 0 at the wait diagnostic even though the guest's status word changes at
the token, so the evidence for arrival is the `GINTSTS` change, not that
counter; that counter is the next thing to make honest.

**Four port-state gaps closed, and the guest still does not answer (2026-12-11,
later still).** Each change below is a state the core owns that the model left at
zero, and each was found from the guest's own register reads and writes. None of
them produced an EP0 IN payload yet.

- **The endpoint event is summarised in bit 6.** The guest's interrupt routine
  (`0x081072b4`: `tst r4, #64`) services the endpoints when `GINTSTS` bit 6 is
  set, and its two call targets walk the OUT block at `0xb00` and the IN block at
  `0x900`. With `DIEPMSK` 0x810 = 9, `DOEPMSK` 0x814 = 9 and `DAINTMSK` 0x81c =
  0x00010001 -- the values its driver writes -- a pending endpoint interrupt now
  also sets bit 6. Measured: the guest reads `0x00081040` 88 times and clears
  bit 6 88 times, so it is servicing the event.
- **`DSTS` (0x808) reports the speed.** `0x0810807c` reads `0x38400808` and tests
  bits 2:1; a core that leaves them at zero tells its driver the bus is at high
  speed. The port is full speed, so a reset now leaves `ENUMSPD = 1` (value 2).
- **`GOTGCTL` (0x000) reports the session.** `0x080fcb84` reads it; a core with a
  host on the port drives `BSESVLD` (bit 19) only, because a peripheral sits in the B session (ASESVLD bit 16 must stay clear: the firmware reads GOTGCTL, and 0x00090000 sends it down its host path), and now does.
- **`DOEPTSIZ0` SUPCNT (bits 30:29) falls per setup packet**, as the hardware
  does, and `dwc2_setups_delivered()` survives a core reset because it measures
  the port, not the core: the wait diagnostic now prints `delivered 1`.

Where it stops, unchanged: after the SETUP the guest clears bit 13 once and then
writes `DCTL` (0x804) = `0x00000002` (soft disconnect) and `GINTMSK` (0x018) = 0.
It never writes `DIEPCTL0` (0x900), `DIEPDMA0` (0x914) or reads `DOEPINT0`
(0xb08). The host's request counter is still **0 of 11**, there are no descriptor
bytes, no `READ CAPACITY`, and no mass-storage read at 40 M, 100 M or 200 M.

**Correction to the previous entry:** the pc stamped on a trace line is the pc of
the last instruction the interpreter retired before the access, so a write's pc
is within a few instructions of the access, not the access itself. The
attribution to `0x080fd470` for `DCTL = 2` is therefore approximate, and the
decoded routine there is a generic driver function, not a USB teardown.

**The teardown has a caller, and it is the driver's own stop path (2026-12-11,
last pass of the day).** The pc on a trace line is the last retired address, so
the trace now also prints the link register and stack pointer for every control
write (0x000, 0x010, 0x018, 0x800, 0x804). With that, the write that ends
enumeration is named:

```
otg wr 804 = 00000002 pc 080fd470 lr 0828b378 sp 0def58f0
otg wr 018 = 00000000 pc 080fd4b8 lr 22001f94 sp 0def58f0
```

`0x0828b378` is inside the driver's own state machine: `0x0828b36c` is
`ldrb r0, [r4, #92]`, then `cmp r0, #0` / `beq`; when that byte is not zero it
calls the vtable slot at +24 of the chip object, which is the routine at
`0x080fd3f8`-`0x080fd4bc` that writes `DCTL` (0x804) = 2, `GINTMSK` (0x018) = 0
and `GAHBCFG` (0x008) `0x2b -> 0x2a`. So the shutdown is the firmware's "stop the
controller" path, taken on its own state byte, not a crash and not a stall.

Four model corrections landed with it, each from a register the firmware reads or
writes itself:

- **GOTGCTL reports the B session only (`0x00080000`).** Last pass reported
  `0x00090000`, which is an A session: the core claiming it is the host. The
  firmware read GOTGCTL twice immediately before the stop path. It now gets
  `00080000`, and still stops, so this was a real error but not the trigger.
- **EPENA is the driver's bit.** A delivered setup no longer clears
  `DOEPCTL0.EPENA` (0xb00 bit 31): the firmware scans that bit to find work, and
  a core that shuts the endpoint behind its back is a core with nothing to do.
- **GINTSTS bit 6 is the endpoint event and is a level summary**, derived from
  the pending endpoint interrupts under `DIEPMSK` 0x810 = 9, `DOEPMSK` 0x814 = 9
  and `DAINTMSK` 0x81c = 0x00010001. The firmware's dispatch mask
  `0x5320e45f` (`0x08107324`) carries bit 6, and its handler tests 0x40 and then
  reads both endpoint blocks. Measured: 88 services in a 900 M run.
- **The harness follows the guest off the bus.** `dwc2_device_off_bus()` reads
  `DCTL` bit 1, the guest's own soft disconnect; when it is set the host
  re-enumerates (connect, reset, wait, request) instead of waiting on a device
  that left the cable. It stops after eight passes and says so.

Still unchanged: one SETUP issued (`80 06 0100 0000 0040`), `setup delivered 1`,
no descriptor bytes, no `SET_ADDRESS`, no `READ CAPACITY`, **0 of 1 requests
answered** and 0 of the 11 steps of a full enumeration. The next probe is the
byte at `[r4 + 0x5C]` in the driver's state object: what set it, and which
register read makes the firmware conclude the port is not usable.

**The state byte has a setter, and it is a global, not a register (2026-12-11).**
`[r4 + 0x5C]` is not written by the USB driver itself. Two functions copy it from
one global byte, `0x089d359e`:

```
0x0828b294  ldr r0, [pc, #16]     ; 0x0828b2ac -> 0x089d359e
0x0828b298  ldrb r0, [r0]
0x0828b29c  cmp r0, #0
0x0828b2a0  movne r0, #1
0x0828b2a4  strb r0, [r4, #92]    ; the byte 0x0828b36c later tests
```

and the same at `0x0828b3b0`-`0x0828b3c0`. The word `0x089d359e` at `0x089d359c`
reads **zero** at the end of a 300 M run (`peek 0x089d359c = 0x00000000`), so the
global itself is clear; the object the driver stops must therefore carry a
non-zero byte from a writer that reaches `+0x5C` through another base register.
A scan of the image finds 25 stores to offset `0x5C` in `0x08280000`-`0x082a0000`
(`0x08282ed0` `strb r8,[r5,#0x5c]`, `0x08283b78`/`0x08283d98`/`0x0828436c`, and so
on); the next probe is a budgeted run with `VPOD_WATCH` on the object once its
address is taken from `r4` at `0x0828b36c`.

**The controller's interrupt now exists, and the guest never unmasks the line
we number for it (2026-12-11).** The production machine defined `IRQ_USB_OTG 19`
and never drove it, so a firmware whose `GINTMSK` is `0xA01C1806` - OEPINT
`0x80000` and USBRST `0x1000` enabled - polled for an interrupt the core never
asked for. The line is now driven from `dwc2_irq_pending()`, the one view of
status-under-mask that a `GINTSTS` read also returns, so it is a level and it
follows the guest's own acknowledgement down.

Measured on a 900 M run: behaviour is unchanged, and the status line names why.

```
irqs: L8=3580 L16=170 L21=73  vic0 en 21a7010f raw 00000000 vic1 en 00000002
usb host: SETUP 80 06 0100 0000 0040
usb host: guest dropped off the bus (DCTL 0x804 = 2), re-enumerating, pass 1
```

`vic0 en 21a7010f` is bits 0-3, 8, 16-18, 21, 23, 24 and 29. **Source 19 is not
unmasked**, so driving it can do nothing, and `L19` never appears in the
serviced list. The firmware's USB interrupt on this machine is therefore not
source 19 as this tree numbers it; which of the enabled sources it is has not
been established, and no line is being moved to fit a guess. The device-side
state that matters still stands: one SETUP issued, `setups delivered 1`,
**0 of 1 answered**.

**What this means for the mission.** The wall is no longer "the guest never
starts its USB stack"; it is "the harness has no computer to start it". The next
step is a host attach that drives `dwc2_host_control()` through
GET_DESCRIPTOR(device), SET_ADDRESS, GET_DESCRIPTOR(config),
SET_CONFIGURATION(1) and then a bulk-only SCSI READ(10), quoting each SETUP and
the guest's returned byte counts. That attach is **not** implemented, so no
enumeration, no disk mode and no byte counts at 40 M, 100 M or 200 M are claimed
here, and the **0 of 11** statement stands unchanged.

**Coverage restored where the contract now lives.** The removed
`tools/test-vpod-classic.sh` covered the ATA sector-boundary interrupt, the live
sector comparison and the disk shape. All three are present in the surviving
model and asserted by the current tests:

```
firmware/runner/s5l8702.c:2597   s5l.ata_irq |= 0x04u;   /* read sector boundary */
firmware/runner/s5l8702.c:2598   ata_update_irq();
firmware/runner/s5l8702.c:2764   s5l.ata_irq |= 0x04u;   /* write sector boundary */
```

`tools/test-classic-disk` and `tools/test-classic-ui` exercise that path in
`tools/test-all`, and the new counter is asserted by
`firmware/poc/tests/test-s5l8702.c` (a write and a read of `0x38400000` each
move `s5l8702_usb_window_accesses()` by one). That test cannot run on this host
(`mmap IRAM0_HI: Operation not permitted`, the documented `vm.mmap_min_addr`
limit), so the assertion is compiled but unexecuted here; the boot line above is
the measurement that exercised it in practice.


## 1. The panic: what is known, and what it is not

The player ran `runner-y2 /data/podium/guest/classic/reprise.bin` and the panel
showed the guest's own `OS PANIC / DATA ABORT` screen: PC `0817B444`,
EXLR `0817B44C`, DFAR `00000000`, DFSR `00000000`, CPSR `60000013`. The capture
is `evidence/reprise-panic-20261210/panic.png`, taken over Wi-Fi SSH from
`/dev/fb0` without a device lock.

Measured facts:

- **The device image is our body behind a container header.** The player's
  `reprise.bin` is 10,721,092 bytes and md5 `f544f524…`; its bytes from offset
  `0x800` are byte-identical to the workstation's `qemu/reprise.body`
  (10,719,044 bytes, md5 `cf03a063…`). The 0x800 bytes are the same header the
  model already documents for this container, so the guest code under test on
  the player and on the workstation is the same code.
- **The faulting instruction is a genuine guest instruction, not a bad load
  model.** `VPOD_STORE_WATCH=0x0817b444` shows the guest's own loader writing
  the word there (from the IRAM block-copy routine at pc `0x22000198`), and the
  image's own post-relocation copy of that site is
  `ldr r1, [r1, #0x28]` followed by `bx r1`: an indirect call through a
  structure field at `+0x28`. The `−0xaf98` relocation the guest performs at
  boot lands the site on body `0x1863dc`, which holds exactly that pair.
- **The pointer is code.** With the model's fault switch on
  (`VPOD_ABORT=1`) the same body on the workstation raises one data abort:
  `DFAR 0xea00002a`, `DFSR 0x00000005`, instruction `0xe5911028`, r1
  `0xea000002`. `0xea000002` is an ARM `b` instruction word with bit 1 set, so
  the guest read a code word where it expected an object pointer.
- **The panel's numbers are the model's, not the guest's.** The device runner
  that produced this screen does not fill `DFAR`/`DFSR`, which is why the panic
  prints zeros. The model fix for that is in the tree
  (`VPOD_ABORT`, section "The data abort names its fault"); it is off by
  default because a hole in this machine's window map would then become a guest
  crash.

What this rules out: a load-model fault (same code both sides), a device window
we do not serve (the run takes no other abort in 400 M instructions), and a
model-side abort that invented the fault (the guest instruction itself loads
from the address).

### The lookup chain, decompiled (same day)

The faulting sequence is a registry lookup followed by a virtual call through its
result:

```
817b42c: mov  r0, sp            ; out: a pair of words
817b430: mov  r1, r9            ; key: r9 = 0x087f4310 at the fault
817b434: bl   0x826c0f4         ; resolve(key) -> {object, tag}
817b438: ldr  r0, [sp]          ; object = 0
817b440: ldr  r1, [r0]          ; "vtable" = word at address 0 = 0xea000002
817b444: ldr  r1, [r1, #0x28]   ; the abort
817b448: blx  r1
```

The resolver is four instructions of bookkeeping and one call:

```
826c0f4: push {r2,r3,r4,lr}; mov r4,r0; mov r0,#0
826c100: cmp r1,#0; str r0,[sp]; str r0,[sp,#4]   ; the pair starts at {0,0}
826c10c: movne r0,sp; blne 0x826ba3c               ; only if the key is non-zero
826c114: ldrd r0,[sp]; stm r4,{r0,r1}              ; hand the pair back
```

`0x826ba3c` initialises the pair, takes a context from `0x814ef2c`, and asks
`0x82928b0` whether the key resolves; if that returns 0 it never calls the fill
at `0x826be88`, and the caller receives `{0,0}`. So the guest dereferences a
null object and the "vtable" it reads is the **first word of the exception
vector table**, whose opcode is a branch: `0xea000002 + 0x28 = 0xea00002a`.
That is why the fault address looks like code: it is code, read through a null
pointer.

The registry itself is lazily built once (a flag byte at `0x089d4f2c`, init at
`0x826bcbc`), so the question the next pass must answer is **why the registry
has no entry for key `0x087f4310`**: either the guest never registered it
(because an earlier boot step, driven by a device reply this layer gives, did
not happen) or the key is not one the registry serves in this build.

Two measurements answer more than the decompile did:

- **The key is a name, not an object.** `VPOD_STORE_WATCH=0x087f4310` fires
  once: the guest's block-copy routine stores `0x766c6548` (ASCII `Helv`) into
  it, over a word that was `0x00000080`. So the key is a font-name buffer, and
  the failing call is a lookup of a font by name whose answer is null.
- **It is not RepriseOS's payload.** The stock retail body
  `qemu/osos-2.0.5.body`, run with the same flags, aborts at the *same* pc with
  the *same* `DFAR 0xea00002a`, the same `DFSR` and the same `r4 0873d290`.
  The fault is in the shared OS path, so no patch to the CFW payload can be the
  fix, and a guest patch would be covering a layer problem.

### Four measurements that narrow it further (same day)

- **The player never receives an abort from us.** The deployed runner
  (`runner-y2`, md5 `258eaa00d98c29e38b17d33d20d09e04`, 2026-12-08) contains no
  `VPOD_ABORT` string: `data_abort` enters the tree only in commit `c00542a`, two
  days later. So the `OS PANIC / DATA ABORT` screen on the panel is the guest's
  own decision, and the abort the workstation shows with `VPOD_ABORT=1` only
  names the same fault; it does not create it.
- **The workstation reproduces the player's end state with the switch off.**
  With aborts off (the device's behaviour) the same body ends at pc
  `0x08b3d750` with `presents 42`, exactly the pc and present count in
  `/data/podium/run/runner.log`; no abort appears in either log. The guest turns
  the null font into a panic on both machines, then sits in its own idle loop.
- **The registry is empty in the guest's own memory.** At the end of such a run
  (`VPOD_DUMP_MEM`, global `0x089d4f2c`) the flag byte is `1` and the list head
  at `+8` is `0`, while `+0x18` holds `0x089b109c`. The initialiser ran; the list
  it should have built is empty.
- **The font table does not come from NAND.** The populate routine `0x826bbd0`
  is entered at instruction 96,080,572 (`VPOD_BT`), and the whole 300 M run
  performs **no flash reads** (`VPOD_FLASH_TRACE`: `printed 0`), so the names are
  not fetched from the firmware part.
- **The drive's partition table is wrong, and fixing it changes nothing.** The
  disk image's MBR describes a `0x0c` partition at LBA 16510, while its only
  FAT32 volume begins at LBA 187048 (`mkfs.fat`, with `IPOD_C~1` and `REPRISE`
  in its root). Rebuilding the MBR to point at 187048 left the boot identical:
  the same 12 ATA commands and the same 3 panel commands and 8 pixel writes at
  200 M instructions. The drive is not what stops the registry from filling.

- **The populate loop never runs a single iteration.** With
  `VPOD_BT=0x826bc54` (the body of `0x826bbd0`'s walk, the first call inside the
  loop) no hit is logged in 200 M instructions, while a breakpoint on
  `0x826bbd0` itself fires at 96,080,572. So the routine is entered and its
  iterator hands back nothing: the list it walks is empty before the walk
  starts, and the font names are not fetched from NAND, the drive or the panel.

The next experiment is therefore on the populate routine itself: step
`0x826bbd0` (`VPOD_BT=0x826bc54` for the loop body, done: no hit) to see which
entries it visits and where it gives up, and read the table it walks (the image
holds a run of `Helvetica` names near `0x873d590`, so the source data is in the
image). A layer bug is named when a lookup that needs no device still fails; a
guest bug is named when the same lookup fails on the image's own terms with the
layer serving everything it asks for.

## The missing resource volume (measured the same day)

The firmware's font loader does not read a font table in its own image. It
mounts **resource volume 4** and walks `Resources/Fonts` on it. That volume is a
FAT16 volume labelled `IPODRESOURC` that lives in the `rsrc` section of the
firmware image, and the mount reads the firmware-directory entry `rsrc`. The
layer never gives the guest that directory, so the walk finds no files and the
lookup returns the NULL that the panic then calls through.

Measured, on the workstation disk image and on the player's drive alike:

- With `VPOD_ATA_TRACE` now printing the issuing pc, every disk command in the
  boot comes from the single ATA issue routine at `0x080b9d84`; the guest reads
  only LBA 0 (three times) and LBA 131576 (twice). It never reads the firmware
  partition at LBA 63, so a firmware image placed there is not what it is
  looking for.
- Writing the real 95,735,808-byte firmware image (`Firmware-38.9.0.5`, which
  holds the `]ih[` header, the image directory at `0x5000` with `osos`/`aupd`
  entries, and the `IPODRESOURC` FAT16 boot sector at `0x7e00`) into LBA 63 and
  setting the MBR entry to `type 0 start 63 size 186984` changed nothing: the
  same 12 ATA commands at the same LBAs, the same 3 panel commands, and the
  registry global still `flag 1, head 0`. The guest does not look there.
- The boot is flat: the runner loads the OSOS body at `0x08000000` and supplies
  only the SysInfo block (`--bootinfo`). On a real player the bootloader reads
  the firmware image, validates the image directory and hands the OS the record
  that names `rsrc`. That handoff is the piece this layer does not model.

The volume itself is available to build with: `Firmware-38.9.0.5` carries the
`IPODRESOURC` FAT16 volume with `Resources/Fonts` (`HELVET~1.TTF`,
`HELVET~2.TTF`, `CJK16.TTF`, `CJK11.TTF`, `MONOHO*.SBI`) plus `Games/`,
`Trainers/` and `Voices/`. The next step is to model the loader handoff: name
volume 4 at the address the OS reads, backed by that FAT16 volume, and check it
with `VPOD_DUMP_MEM` on the registry global afterwards. Nothing was patched in
the firmware to do this, and nothing was deployed.

## The directory handoff, three attempts (2026-12-10)

The firmware will not use a font table from its own image, and it does not look
for the firmware partition where the MBR says it is. Three placements were tried
on copies of the disk image, each measured with the disk trace (which now prints
both the issuing pc and the first eight bytes of every sector written):

| placement | what the guest did | registry |
| --- | --- | --- |
| firmware image written at LBA 63, MBR entry `type 0 start 63 size 186984`, data volume at 187048 | 12 commands, reads LBA 0 (x3) and 131576 (x2), never LBA 63; 3 panel commands, 8 pixel writes at 120 M | `flag 0` |
| the same 95,735,808-byte image written at **LBA 0** | 18 commands; reads 64 and 8 sectors at LBA 0, then **writes zeros to LBA 0..7 and 132080..**; no panel output at all | `flag 0` |
| a valid FAT32 volume copied to LBA 131576 as well as 187048 | reads 8 and 64 sectors at 131576, writes nothing, boot otherwise unchanged | `flag 0` |

The second row is a hazard, not progress: a flat-booted guest that finds
something other than a partition table at LBA 0 does not report an error, it
erases sectors 0..7. The player's drive must not be exposed to that path until
the directory handoff is correct. Nothing was deployed.

The third row answers the owner's storage question from the guest's side: the
guest probes LBA 131576 for a volume, and the media volume this project builds
lives at 187048, so the guest reports no storage even when the volume is
present and valid.

A fourth run pins that address down: with the same content on a disk image
doubled to 1,422,672 sectors, the guest still reads LBA 131576. The address is
therefore parsed out of the disk's first 64 sectors (the region it reads before
anything else) and not computed from the drive's size, and the only non-zero
data in that region is this image's partition table. That also explains the
second row: with no partition table there, the same parser gets nonsense and the
guest's response is to erase.

## The handoff, decompiled (2026-12-10, later)

The two open questions above — which field names the volume address, and where
the firmware-directory record lives — are answered. The whole path is four
routines in the OS body, read out of the runtime disassembly (`dis.txt`, based
at `0x07ff5068` so its addresses are the guest's own):

**1. The mount call, `0x80585a0`.** A leaf that tail-calls the image mount with
its arguments as immediates, which is why the roadmap could name volume 4
before the format was known:

```
80585a8: bl  0x80e4694          ; media check
80585b8: ldr r1, =0x72737263    ; 'crsr' — "rsrc" as a reversed four-char code
80585c0: mov r3, #2
80585c4: mov r2, #0
80585c8: mov r0, #4             ; volume 4
80585cc: b   0x80bb9b8          ; mount_image_volume(4, 'rsrc', 0, 2)
```

**2. The firmware partition, `0x80a91b0`.** Reads sector 0, requires `0xAA55`
at offset `0x1FE` (the literal `0x1fe` sits at `0x80a9394`), then walks the four
MBR entries in order and takes the **first** whose type byte at `0x1C2 + 16i` is
`0x00` **or** `0x3F`; the partition start is the 32-bit value at `0x1C6 + 16i`
and its size the one at `0x1CA + 16i`. If sector 0 begins `ER` instead it parses
an Apple Partition Map (`PM` entries, big-endian through the swap helpers at
`0x8026268`/`0x8052d74`) and matches the partition whose uppercased type name is
`APPLE_MDFW` — the string at `0x80a9398`. No match returns **31**.

**3. The image lookup, `0x806ec1c`.** This is the gate everything else was
failing behind:

```
806ec78: blx ip                 ; dev->read(dev, lba = partition_start, buf, 1)
806ec84: ldr r1, [r0, #0x100]
806ec88: ldr r2, =0x5b68695d    ; ']ih['
806ec90: cmp r1, r2
806ec94: bne 0x806ed60          ; -> return 32
806ec98: ldr r0, [r0, #0x104]   ; directory byte offset, relative to the start
806eca0: bl  0x802c03c          ; / sector size; a remainder returns 32
806ecd0: blx ip                 ; read(lba = start + offset/512 + 1)
```

The directory holds up to 12 entries (`cmp r0, #12` at `0x806edac`) of 40 bytes
(`lr = 5i`, indexed `lsl #3`): `+0x00` device tag, `!ATA` or `NAND` (the
literals at `0x806edc8`/`0x806edcc`); `+0x04` the reversed type code; `+0x08`
the id as a halfword; `+0x0C` the image's byte offset relative to the partition
start; `+0x10` its length in bytes; `+0x18` a size the caller takes `>> 9`. The
start LBA handed back is `partition_start + offset/512 + 1` — the same
one-sector bias as the directory. A type that is never found returns **7**.

**4. The task file, for the record.** Every command goes through
`ata_write_taskfile` at `0x8363198`, which validates the device tag `Ide1` and
the ready flag at `+0x44`, then writes 12 bytes to `[dev+0x3c] + 4*n` — the
LBA48 double-write order, features/count/LBA-low/mid/high twice then device and
command. The byte store the traces name as the issuing pc, `0x080b9d84`, is the
leaf that waits on `+0x78` bit 1 before each `strb`.

### Why all three placements failed, and what the parse requires

`find_image` reads **one sector at the partition start** and needs `]ih[` at
`+0x100` of it *before* the directory is consulted. Two rules follow, and all
three attempts above broke at least one:

- **The firmware partition must not start at sector 0.** Sector 0 is the MBR, so
  a partition based there has the MBR's bytes where `]ih[` must be, and the
  lookup returns 32 without reading the directory. `tools/make-firmware-disk.py`
  described exactly this in its own note ("sector 0 is the MBR, so the `]ih[`
  bytes at 0x100 do NOT survive") and treated it as acceptable; it is the whole
  failure.
- **The firmware entry must be MBR slot 0.** An *unused* slot also has type
  `0x00` with start `0`, and the scan takes the first match, so a firmware entry
  in a later slot is shadowed by any empty earlier one — which reports the
  firmware partition as starting at sector 0 and lands on the same error. This
  also explains the measurement that the guest "never reads LBA 63" even in the
  run that put a firmware image there.
- **The image must be written verbatim and in full at the partition start**,
  because the header's `0x104` and every entry's `+0x0C` are offsets relative to
  that sector. Relocating the resource volume and rewriting the entries cannot
  be made self-consistent by hand.

`tools/make-firmware-disk.py` now writes that layout: MBR slot 0 as type `0x00`
at LBA 63, `Firmware-38.9.0.5` verbatim from there, the data volume after it,
and a refusal if the image's own `0x100`/`0x104` fields do not satisfy the
parse. **Not verified:** no guest has been run against it — this session had no
ability to execute anything (see "Execution gap" below), so the layout is
derived from the decompile and is not yet a measurement. The check that decides
it is the `--disk` run named in that script's docstring, with the registry
global `0x089d4f2c` expected to stop reading `flag 1, head 0`.

## The disk image's own partition table does not describe its volume

Checked byte by byte on `classic-disk.img` (711,336 sectors):

- MBR entry 0: bootable, type `0x0c`, CHS start `(cyl 1, head 7, sector 5)`,
  LBA **16510**, 72,406 sectors. Its CHS and LBA fields agree with each other.
- MBR entry 1: type `0x3f` (extended), LBA 63, 16,384 sectors.
- The only FAT32 volume in the file starts at **LBA 187048** (`mkfs.fat`, label
  `IPOD`, 524,288 sectors), and no entry points there. The volume was written
  into the file with an offset that the partition table never learned.

So a guest that follows the partition table reads LBA 16510 and finds no file
system. That is a real, fixable cause of "the guest shows no storage",
independent of the font problem, and it also tells the next pass where the
media volume must actually live.

Two related facts from the same pass, both from the decompiled image:

- The MBR signature check lives at `0x080d2534` (`0x0000aa55` at `0x080d2574`),
  and the routine that writes a fresh partition table is `0x080d24ac`: it fills
  a sector, stores `0xaa55` at `+0x1fe`, copies 128 bytes of partition entries
  from its stack to `+0x1be`, and writes the sector. That is the code path the
  guest takes when it rejects the disk, and it is what makes an unknown header
  at LBA 0 dangerous rather than merely useless.
- A 12-byte command block is written to the ATA task file by `0x083630fc` and
  `0x08363198`, through the register helper at `0x080b9d74`; the LBA is bytes
  5..7 of that block. That is where the address 131576 is injected, and it is
  the place to put a breakpoint next.

## A real directory block moves the read, but not to the volume

Measured on the host, 2026-12-10 (`docs/evidence/reprise-boot-20261210/host-20261210-e/`):

- Stock disk: the guest's second read is LBA **131576**, 8 sectors, and the font
  registry head `0x089d4f2c` stays 1 (empty) after 200 M instructions.
- With the first 32 KiB replaced by the real `]ih[` header and the 40-byte
  directory from `Firmware-38.9.0.5` — `rsrc` pointed at the real FAT16
  `IPODRESOURC` volume (LBA 65600), `osos`/`aupd`/`hash` zeroed — the same guest
  reads LBA **1311232** twice, and `0x089d4f2c` is still 1.
- Changing `rsrc`'s devOffset to `0x00040000` leaves the address at 1311232, so
  the address does not come from that field.

### The address is identified: those two runs are the MBR fields times eight

Neither read needed a new field. Both are the partition the scan at `0x80a91b0`
selects, in the guest's own block unit, multiplied by eight:

| run | matching MBR entry | start + size | x8 | observed ATA LBA |
| --- | --- | --- | --- | --- |
| stock disk | entry 1, type `0x3F`, start 63, size 16384 | 16447 | 131576 | **131576** |
| `g1` | entry 0, type `0x00`, start 0, size 163904 | 163904 | 1311232 | **1311232** |
| `m1` | entry 0, type `0x00`, start 64, size 8136 | 8200 | 65600 | **65600** |

Three runs, three exact matches, and `l1` (entry 0 retyped `0x00` -> `0x0c`,
leaving no entry of type `0x00` or `0x3F`) produces **no second read at all** —
which is the type gate in the decompiled scan, behaving as the instructions say.

Every one of those reads is **8 ATA sectors**, which is one 4096-byte block, and
the media volume's own FAT32 boot sector at ATA LBA 187048 is block 23381 — the
same factor. So the guest's block layer uses **4096-byte blocks** and reads the
MBR's start and size fields as block numbers. `[entry+0x18] >> 9` is not
involved.

### The conflict in `host-20261210-parse/FINDINGS.md` is two different reads

That note records the sum-versus-start disagreement and says one of the two
readings must be wrong. Neither is: they describe different reads, and the factor
of eight is the block unit above.

`find_image` reads the partition's **start** (`0x806ec78`, `r1 = r5`, the base it
was handed). The observed second read is at the partition's **end**, so it is not
`find_image`'s read — it is the consumer that looks for a volume in the block
immediately after the firmware partition, which is where an iPod's data
partition begins. That also explains why no field of the firmware directory
steers it: the directory is on the other path entirely.

So what is still open is not which field, but **whether `find_image` runs at
all**. On the stock disk its read would be at block 63, ATA LBA 504, and no run
has ever reported a read there. Two breakpoints settle it in one pass:
`0x80bba90` (the call into `find_image`) and `0x806ec78` (its own read), with the
return value at `0x80bba94` saying which of 31, 32, 7 or 0 came back.

Three things follow for the layout, and the first is what unblocks the boot:

- The `]ih[` check cannot have passed in any run so far. `g1`'s partition starts
  at block 0, which is the MBR; the stock disk's starts at block 63, where the
  image has zeros. Both give `0x806ec94` something other than `]ih[` and return
  32 before the directory is consulted, which is why varying `rsrc`'s devOffset,
  its length and the directory offset all changed nothing.
- A partition table written in 512-byte sectors puts every partition eight times
  too far in. The earlier version of `tools/make-firmware-disk.py` did that.
- It is also the storage answer the owner reported: the media volume is missing
  because no MBR entry names block 23381, where the volume actually is.

### The libraries the firmware carries, and why FreeType closes the font chain

Marker counts in `qemu/reprise.body`, from a case-insensitive scan of the image
(so these are strings present in the shipped body, not observed calls):

| marker | occurrences |
| --- | --- |
| `sqlite` / `SQLite` / `SQLITE` | 80 / 22 / 3 |
| `ft_` / `FT_` / `freetype` / `FreeType` / `FREETYPE` | 29 / 19 / 14 / 5 / 2 |
| `zlib` / `ZLIB` | 4 / 1 |
| `jpeg` / `JPEG` | 2 / 1 |
| `OpenGL` | 2 |

**FreeType is the font engine, and that completes the panic chain.** The lookup
that returns NULL is a lookup by font *name* (the key buffer holds `Helv`), the
resource volume's `Resources/Fonts` holds `HELVET~1.TTF`, `HELVET~2.TTF`,
`CJK16.TTF` and `CJK11.TTF`, and TrueType is FreeType's format. So the empty
registry is a FreeType face list with no files to open, which is consistent with
every other measurement: the initialiser ran, the walker found nothing, and no
flash or drive read happened near it because the volume was never mounted.

For the owner's graphics question: the three libraries worth reading the sources
of are **FreeType** (text, and the blocker today), **SQLite** (the library
database, which is where library-size limits will live) and **zlib**. `OpenGL`
appears only twice, which is far too sparse to be a renderer — it should be read
as a string or a capability name, **not** as evidence that the firmware links an
OpenGL ES implementation, and no claim about how CoverFlow renders can rest on
it. Naming the actual draw path is a separate decompile, starting from the panel
command writer rather than from a string.

`tools/make-firmware-disk.py` rebuilds that image from the two cached ones.

## The image's own bytes confirm the parse, and name the real mistake

Read straight out of `qemu/Firmware-38.9.0.5` and `classic-disk.img` with `od`,
so these are the shipped bytes rather than an inference. Every number the
decompile predicted is present, and the block size is confirmed a third
independent way.

**The volume header** at image offset `0x100`:

```
000100 5b68695d 00004000 ...
```

`0x5B68695D` is `]ih[`, the word compared at `0x806ec88`. The next word, the
directory offset the parse divides, is **`0x4000`**. With a 4096-byte block,
`0x4000 / 4096 + 1 = 5` blocks, which puts the directory at image offset
**`0x5000`** — exactly where it is. With 512-byte sectors the same arithmetic
gives `0x4200`, where there is nothing. The image's own two fields therefore
prove the block size without any device run.

**The directory** at `0x5000`, 40-byte entries, all tagged `!ATA`:

| entry | type bytes | `+0x0C` offset | `+0x10` length | `+0x14` | `+0x18` |
| --- | --- | --- | --- | --- | --- |
| 0 | `crsr` (`rsrc`) | `0x6000` | `0x5000000` | 0 | `0xE00` |
| 1 | `soso` (`osos`) | `0x5007000` | `0xA24163` | `0x08000000` | 0 |
| 2 | `dpua` (`aupd`) | `0x5A2D000` | `0x11C8B3` | `0x08000000` | 0 |
| 3 | `hsah` (`hash`) | `0x5B4B000` | `0x1000` | 0 | 0 |

`osos`'s `+0x14` is `0x08000000`, the DRAM base this guest actually runs at, and
its length `0xA24163` matches the 10,632,448-byte `osos-2.0.5.body` in the cache.

**The `+0x18` field is the within-block sector offset, and it lands exactly on
the volume.** For `rsrc` the parse gives `63 + 0x6000/4096 + 1 = 70`, i.e. disk
byte `70 * 4096 = 286720`, which is image offset `0x7000` — where the image holds
zeros. Adding the third out-parameter the decompile found, `[entry+0x18] >> 9`
= `0xE00 >> 9` = **7** sectors of 512, gives image offset **`0x7E00`**, and that
is the FAT16 boot sector:

```
007e00 eb 3c 90 4d 54 4f 4f 4c 33 39 39 ...  >.<.MTOOL399....<
007e20 ... 49 50 4f 44 52 45 53 4f 55 52 43  >...IPODRESOURC<
```

Its own BPB declares 512-byte sectors and `0x28000` = 163,840 of them —
83,886,080 bytes, the same as the entry's `0x5000000` length. So the mount is
handed a block address plus a 7-sector bias, and a verbatim copy of the image
satisfies all of it. This is why the image must not be relocated or edited.

**The stock disk's partition table, byte for byte** (offset 446):

```
80 07 05 01 0c 88 17 05 7e 40 00 00 d6 1a 01 00   entry 0
00 01 01 00 3f 06 04 01 3f 00 00 00 00 40 00 00   entry 1
```

Entry 0 is type `0x0c`, start 16510, size 72406. Entry 1 is type **`0x3F`**,
start **63**, size **16384**. So the scan skips entry 0 and matches entry 1, and
the firmware partition base is already **block 63** on the stock disk — the
partition table was never the problem.

### The mistake, finally named: block 63 is ATA LBA 504

Base 63 is a *block* number. The firmware image therefore has to sit at disk byte
`63 * 4096 = 258048`, which is **ATA LBA 504** — not ATA LBA 63. The earlier
attempt wrote the image at ATA LBA 63, eight times too low, which is why the
guest "never read LBA 63": it was never going to. Nothing has ever been present
where `find_image` looks, so the `]ih[` test at `0x806ec94` has never once had a
chance to pass, which is consistent with every run recorded above and with the
registry staying `flag 1, head 0` in all of them.

`tools/make-firmware-disk.py` writes the image at block 63 and
`tools/check-firmware-disk` asserts a read at the LBA the builder prints.

**Still open, and the one thing a run must answer:** no trace has ever shown a
command at ATA LBA 504, not even in the stock run where the scan should select
block 63. Either `find_firmware_partition` returns non-zero before `find_image`
is called, or the volume-4 mount is not reached in the traced window. Two
breakpoints settle it: `0x80bba90` (the call into `find_image`) with the return
value at `0x80bba94`, which is 31 for no partition, 32 for a bad header, 7 for a
missing type and 0 for success.

## The guest's disk is a file, and another session's run got further

Two facts from the player, both measured while a different session held the
device lock (this session therefore ran nothing on it):

- The runner's disk is a **file**, not the raw partition:
  `/data/podium/guest/runner-y2 /data/podium/guest/classic/reprise.bin
  /media/sd/.vpod/classic-disk.img`, and that file is 364,204,032 bytes — the
  same size as the workstation's `classic-disk.img`. So the layout that matters
  can be built and tested on the workstation without touching the owner's
  partition, and the erase hazard is confined to that file.
- That session's runner (`runner-y2` md5 `c2bd412d…`, not this session's build)
  reached `interp 437843510` with `presents 163` and a log of 187 lines that
  contains **no** `0x817b444`, no `data abort` and no panic. The panel at that
  moment showed the front end's Wi-Fi page, so it is not proof of a guest home
  screen, but it is proof that the player can carry this guest far beyond the
  point where this workstation's run stops.

That is the state the next session starts from: a guest that runs on the player,
a disk that is a file, a partition table that does not describe its volume, and
a font lookup whose resource volume still has to be named by a directory the
guest actually reads.

## What blocks the pass, 2026-12-10

The boot cannot be fixed from the outside in this pass, and no build was
deployed. The exact wall: the font registry is filled from a list that is empty
at instruction 96 M, the routine that walks it never iterates, no device, flash
or drive read happens around it, and the same code path fails in the unmodified
retail body. That last fact puts the fault in shared guest code that expects a
list some earlier guest step should have built, and neither the walker's source
nor the step that should build it has been identified yet.

What was tried, in order: the abort switch (rules out our fault injection as the
cause of the panel screen); the registry's populated state (`VPOD_DUMP_MEM`, empty
list after its initialiser ran); flash reads (`VPOD_FLASH_TRACE`, none); the drive
partition table (rebuilt to point at the real FAT32 volume, no change); the
populate loop (breakpoint never hits). Not tried: a store watch on the list head
for the whole run to catch a *clear* after the fill, and a decompile of
`0x81e5888`/`0x81e5520`, the iterator the walker uses.

That paragraph is superseded in one respect by the decompile above: the step
that should build the list **is** identified. It is the mount of resource
volume 4 (`0x80585a0`), which cannot succeed because `find_image` rejects the
disk at `0x806ec94` before reading a directory. The walker's empty list is the
symptom; the firmware partition the layer never presents correctly is the cause.
The decompile of the iterator is no longer on the critical path.

## Execution gap, 2026-12-10 (this pass)

This pass could read the tree and the disassembly but could not **run**
anything: no compiler, no `tools/test-all`, no host runner, no SSH to the
player, no panel capture. A sandbox policy in the session blocked process
execution after the first few read-only commands.

So everything in "The handoff, decompiled" and "The address is identified" is
static evidence from `firmware/.cache/classic/dis.txt` (an objdump of
`qemu/reprise.body` based at `0x07ff5068`, so its addresses are the guest's own
post-relocation ones) plus arithmetic over measurements other sessions recorded.
None of it was observed executing in this pass, and the rewritten
`tools/make-firmware-disk.py` has **never been run**. Treat its output as a
hypothesis with a named check, not as a fix:

```sh
python3 tools/make-firmware-disk.py /tmp/disk-f.img
```

It prints the firmware partition's block and ATA LBA, the directory block it
derives from the image's own `0x104`, and the data volume's block; a mismatch
with the image's real fields makes it exit with the reason instead of writing a
disk. Then, from `firmware/.cache/classic`, run the guest against it and read
two things: a disk trace showing a read at ATA LBA 504 (block 63) followed by
one at the printed directory LBA, and the registry global `0x089d4f2c` no longer
reporting `flag 1, head 0`. If the first read still lands at
`(start + size) * 8` instead, the scan matched a different MBR slot and that is
what to print next.

## 2. Why the panel is slow: measured, with the cause named

From `/data/podium/run/runner.log` on the player (Linux 6.18.56, armv7l, four
cores, CPU at 1.04 GHz):

```
interp=520949486  gt=183409ms  jit=1152698/26154/10/0/116  native 0  presents 42
```

- The guest runs **520 M interpreted instructions in 183 s**, about
  **2.8 M guest instructions per second**, while the panel has presented 42
  frames in that time.
- A 100 MHz iPod Classic executes in the tens of millions of instructions per
  second, so the layer is roughly 20-30x short of the device's own feel.

### Correction: "the JIT is not running" was a misread of the status line

An earlier revision of this section concluded that `jit.c` emits x86-64 only, so
`jit_init()` declines on the Y2 and everything falls back to the interpreter, and
that the fix was therefore to write an ARMv7 JIT. **That is wrong on three
counts**, and the owner's question ("do we even need a JIT if those instructions
are natively compatible with our ARMv7 SoC") is the right one.

Read against `cpu.c`'s own format string (the second `fprintf` at `cpu.c:652`):

- **`native` is not a native-execution flag.** It prints `g_n_native_cop`,
  declared at `cpu.c:357` as "switches to the native COP" — how often the second
  core ran natively while the CPU was parked. `native 0` says the COP never took
  over; it says nothing about the CPU.
- **The JIT is live on the device.** `jit=` prints
  `jit_n_blocks/jit_n_translated/jit_n_flushes/jit_n_stale/jit_n_collide`, so the
  recorded `1152698/26154/10/0/116` is 26,154 blocks translated and 1.15 M block
  entries. Those are not frozen counters.
- **`jit.c` is compiled into the device runner.** `tools/build-poc.sh` builds
  `runner-y2` from `... cpu.c ... interp.c jit.c machine.c main.c ... pv.c ...
  s5l8702.c ... vcpu.c ...` with `-mcpu=cortex-a7 -marm`. The host-only
  `classic.c` model is built separately, from just `interp.c`, `vcpu.c`,
  `armemu.c` and `privtrap.c` — that one *is* an interpreter, and it is the
  analysis model, not what the player runs.

**The guest already executes natively on the Cortex-A7, by design.** `cpu.c:3`:
"The guest (ARMv4T/ARMv5 firmware) runs natively in this user-mode process."
`vcpu.h:3` says the same. The pieces that make it possible are all in the tree:

- `privtrap.c` rewrites the instructions a user-mode process cannot execute —
  `mrs`, `msr`, the exception returns (`ldm sp!, {..., pc}^`, `movs pc, lr`,
  `subs pc, lr, #4/#8`) and the semihosting `svc` — into `UDF #imm16` words, so
  they raise an undefined-instruction signal the handler services.
- `vcpu.c` holds the privileged state those traps need: CPSR mode and control
  bits, the banked registers for usr/fiq/irq/svc/abt/und, and the exception
  vectors.
- `pv.c` is the optimisation that follows from measuring it: "In native code each
  MRS and MSR is a trap of about 24 us", so MRS/MSR pairs are replaced by native
  stubs over a shadow word instead of trapping.

So an ARMv7 JIT does not need writing, and writing one would have been weeks
spent on a component that already exists in two forms.

### What the number actually says, and the measurement that follows

`interp=520949486` counts instructions that went through `g_n_interp` — neither
run natively nor executed from a translated block. The open question is therefore
**why so much execution lands in the interpreter instead of running natively**,
and that is a measurement with instruments already in the tree, not a rewrite.

Two candidates are already written down from earlier passes, both pointing at the
cost of leaving and re-entering native code rather than at translation:

- The guest interleaves device polling with its work, so a native run is cut
  short constantly. `cpu.c:45` sets `RUNAHEAD_IDLE 1024`, "stop after this many
  instructions that would run natively", and an earlier Rockbox measurement found
  the guest "never takes RUNAHEAD_IDLE fast instructions in a row".
- The per-check cost was profiled at roughly **2 us per 64-instruction check**,
  split between the guest-clock read, `timers_tick`, `cop_slice` and
  `deliver_irq`, with `cop_slice` the largest single item and the audio path never
  using the COP at all.

### The JIT emits ARM, from its own register plan

`jit.c`'s header comment names its host register use: `r11` the guest
`struct arm_cpu`, `r10` the context, `r9` the guest flags, `r8` the budget, `r7`
the chained count, `r4`-`r6` the address path, `r0`-`r3` and `r12` scratch, with
"the host APSR holds them only where the translator knows it". Those are ARM
registers and the ARM APSR. It is an ARM template JIT with block chaining, an
epoch check per block and an indirect-branch cache — exactly the structure the
earlier revision proposed writing from scratch. It did not need writing.

`interp=` is also a misnomer worth remembering when reading a log: at
`cpu.c:926` the handler runs `g_jit_on ? jit_run(...) : interp_run(...)` and adds
the result to `g_n_interp` either way, so with the JIT on those instructions were
**translated and executed**, not interpreted.

### The 2.8 M figure was measured on a guest that had already panicked

This is the one that matters, and it invalidates the premise rather than
refining it. Section 1 records that with aborts off — the device's own behaviour
— the body "ends at pc `0x08b3d750` with `presents 42`, exactly the pc and
present count in `/data/podium/run/runner.log`", and that the guest "turns the
null font into a panic on both machines, then sits in its own idle loop".

The 183-second log is that state. `presents 42` over 183 s is **0.23 frames per
second**, which is not a slow UI; it is a guest that stopped drawing. So
`interp=520949486 / gt=183409ms` measures a **post-panic idle loop**, and
"2.8 M guest instructions per second" is a property of that loop, not of
RepriseOS doing work. No throughput conclusion about this firmware can rest on
it, and tuning against it would be tuning against a crash.

**RepriseOS performance is therefore not measurable until it boots**, which is
the disk-layout work in section 1. The owner's navigation complaint about
RevisionOS, Rockbox and PodBox is a separate and valid report: those guests do
boot, so they are the firmwares to profile now.

### The structural limit that is real, and tunable without a rebuild

Two constants in `cpu.c` bound throughput whatever the JIT does:

- `run_ahead()` returns to native code only when it has seen `g_idle_limit`
  **consecutive** instructions that could have run natively —
  `if (run.idle >= g_idle_limit && ...) break;` at `cpu.c:983`, with
  `RUNAHEAD_IDLE` 1024 at `cpu.c:45`. Otherwise the loop at `cpu.c:924` runs to
  `RUNAHEAD_MAX`, **200,000 instructions**. A guest that touches a device register
  more often than every 1024 instructions can therefore never return to native
  code and pays the whole 200,000-instruction budget on every trap. An earlier
  Rockbox pass measured exactly that: the guest "never takes RUNAHEAD_IDLE fast
  instructions in a row".
- `TIMER_CHECK_INSNS` is 64 (`cpu.c:47`) and a check was profiled at about
  **2 us**, which caps throughput near 32 M instructions per second before the
  guest's own work is counted.

`g_idle_limit` is read from the environment at `cpu.c:1306`
(`if (getenv("RUNAHEAD_IDLE")) ...`), so the first experiment needs no rebuild
and no deploy: sweep it on a guest that boots and watch `g_n_interp`,
`g_n_trap`, `jit_n_blocks` and the `prof:` line together.

```sh
RUNAHEAD_IDLE=128 TICK_PROF=1   # then 256, 512, 1024 for comparison
```

Lower is not automatically better: a native round trip has a cost (`pv.c:8`
measures an MRS/MSR trap at about 24 us), so too low a limit buys a few hundred
native instructions for a trap that costs more than they save. The sweep is what
finds the knee, and it is cheap.

**Not verified in this pass:** nothing was executed here. This correction rests
on the build file, the format string, `jit.c`'s register plan and the source
comments cited above, plus the status line recorded in the journal — not on a
run. The `RUNAHEAD_IDLE` sweep has not been performed.

### Why the Video guest is quick and the Classic guests are not

The owner's point is right: the guest's instructions are ARMv5 user-mode code
and the Cortex-A7 executes them natively, so a Classic firmware *should* be
quick. The reason it is not is specific and fixable, and it is not the JIT.

`pv.c` is the file that makes native execution pay. Its own header explains the
cost it removes: the retailOS masks interrupts through two small leaf functions
"thousands of times per second (the drawing code and the kernel's locks)", and
"in native code each MRS and MSR is a trap of about 24 us. The traps also kept
the CPU's drawing code in the handler, at JIT speed." The loader therefore
redirects those two functions to host stubs that work on a shadow word, so the
hot path stops trapping.

**Those two addresses are the iPod Video's**: `IRQ_RESTORE 0x289eb8`,
`IRQ_DISABLE 0x289ec0`, `MASK_SAVE 0x084644`. A Classic body contains neither,
so it gets no stubs, every `mrs`/`msr` in its kernel locks and drawing code is a
~24 us trap, and each trap drags up to `RUNAHEAD_MAX` instructions of handler
execution behind it. That is the mechanism behind "navigation is slow in
RevisionOS, Rockbox and PodBox": the acceleration exists and the Classic path is
not wired into it.

**The Classic body's equivalents are located.** Two adjacent leaf functions in
the runtime disassembly (`dis.txt`, guest addresses), the same contract as the
Video pair:

```
83924d8: e121f000   msr CPSR_c, r0        ; irq_restore(old)
83924dc: e1a0f00e   mov pc, lr

83924e0: e10f0000   mrs r0, CPSR          ; irq_disable() -> old CPSR in r0
83924e4: e321f093   msr CPSR_c, #0x93     ; SVC mode (0x13) + I bit (0x80)
83924e8: e1a0f00e   mov pc, lr
```

Two details matter for the stubs. The Classic writes `CPSR_c` only — the control
byte, mode plus A, I and F — which is exactly the field set `pv.c`'s shadow word
V already tracks, so no new state is needed. And `irq_disable` stores a constant
`0x93` rather than OR-ing the old value, so it forces SVC mode with IRQs masked
and FIQs left enabled; the stub must write that constant into V, not a computed
mask. Both exits are `mov pc, lr`, the form the existing loader redirect
(`ldr pc, [pc, #-4]` plus an address) already handles.

Two further restore-shaped leaves sit at `0x8a1ac50` (`msr CPSR_c, r1; bx lr`)
and `0x8a1ac58` (`msr CPSR_c, r0; bx lr`). Those are past the OS image's end
(`0x08a182c0`), so they belong to the CFW payload rather than the shared OS, and
they are candidates to check after the pair above is working — not before.

**The design this has to take, so it stays firmware-neutral.** `pv.c`'s
addresses are constants today, which is why only one firmware benefits. The
rule in `AGENTS.md` forbids branching on a firmware name, and the fix does not
need to: a paravirt site should be selected by **matching the instruction words
at a candidate address and verifying them before patching**, the way
`image_patch.c` already verifies an ORIGINAL before applying a replacement. Then
any body carrying that exact leaf is accelerated, a body that does not carry it
runs unpatched, and nothing anywhere tests for "reprise" or "classic". That is
the same "optional by construction" rule as the guest-additions item below, and
it keeps the check honest: a guest with no stubs must still boot.

The whole change — the two stubs with their instruction encodings, the five-word
backward anchor that makes the two-word `irq_restore` safe to patch, the seven
integration points in `pv.h`/`pv.c`, and the comparison run that decides it —
is written up in **`PV-CLASSIC.md`**.

**Not verified:** no stub has been applied, nothing was compiled, and no stub
has executed. The two addresses and the anchor are static evidence from the
disassembly; what they are worth in frames per second is unmeasured, and the
measurement needs a guest that boots.

### Resolved root causes from live `/data/podium/run/runner.log` (2026-12-10)

Inspection of the live `runner.log` and disassembly established why both Classic
firmwares stayed in the handler instead of running natively (`handlers 1954–2044 ms`
per `2000 ms` wall interval while `read` and `step` climbed by millions per
period):

1. **`s5l8702_update_direct()` left `direct[0]` = `0` when page 0 was unmapped**
   (`firmware/runner/s5l8702.c`): unlike PP502x (`machine.c`), which marks
   `0x2000..0xFFFF` direct while leaving `PAGE0_END` (`< 0x2000`) guarded by
   `jit.c` and `interp.c`, `s5l8702_update_direct()` started `mark_direct()` at
   `0x10000`, forcing every instruction fetch and every data access inside the
   mapped 56 KiB IRAM window `0x2000..0xFFFF` through `h_read`/`h_write` and the
   single-step fallback, resetting `idle = 0` on every iteration.
2. **Missing ARMv5TE / interwork templates in `firmware/runner/jit.c`**:
   `reprise.body` uses `SMULxy`/`SMLAxy`/`SMULWy`/`SMLAWy` (3,678 sites, also hot
   in Rockbox MP3 IMDCT), `BLX <imm>` (1,797 sites) and `QADD`/`QSUB` (1,337 sites)
   that fell back to `h_step()`, while Thumb code ran with `one.budget = 1`.
3. **Unconditional `jit_new_epoch()` and 4 MiB static text cap**: `cpu.c`
   incremented the JIT epoch on every handler entry even when no native code had
   run between sequential handlers, and `s5l8702.c` capped `jit_static_code()` at
   `4 MiB` of a `10.2 MiB` Classic body.

**The owner's reports stay firmware-neutral either way.** Navigation is slow in
RevisionOS, Rockbox *and* PodBox, which share nothing but this layer, so no
per-firmware explanation survives. Whatever is forcing interpretation is in the
shared path, which is also why fixing it is felt in every guest.

The pane backdrop flicker is a separate, smaller problem, and the owner's second
report sharpens it: it flickers **white and black**, during navigation, in the
right-hand pane. Two full-pane extremes alternating with the content is the
signature of a clear-then-draw that is being presented between the two steps,
not of guest throughput — so it is the front end's compositing order, and the
fix is to present only completed frames. It is worth doing independently of the
JIT because it is cheap and it is what the eye notices first.

**What the pane actually draws, measured 2026-12-10.** Five captures of a
RevisionOS run navigated over the real evdev path are in
`evidence/revision-20261210/`: the pane redraws per selection (music note on
Music, a blank white pane on Photos, the shuffle arrows with their caption, the
iPod status with the free-space bar on Settings), and every present in that run
cost `avg_latency_us=16067`, `avg_cpu_us=8517`, `gpu=0`. So the pane content is
the guest's own per-selection drawing, and the presenter is CPU-scaled. That
narrows the flicker to the hand-over between two guest frames, and it does not
change the fix above; no presenter code was touched in that pass.

### Also reported by the owner, measured on the player 2026-12-10

- **The lock (Hold) status does not display correctly.** Both ends of the path are
  in the tree and the byte arrives: Power returns `'L'`/`'U'`
  (`podium-emulator.c`, `hal_power_pressed()`) and `runner_key()` writes it to the
  runner, whose key path reaches `s5l8702_set_hold()` through
  `s5l8702_wheel_key()`. The model sets PMU `0x85` bit 1 (INT6), EIC pin 123,
  GPIO `+0x1c4` bit 7, and answers `0x87` bit 1 active-low from `s5l.hold_on`.
  **Measured on the player (Rockbox 6G guest, one `L` written to
  `/data/podium/run/keys.fifo`): the guest still turned its wheel.**
  Panel captures before and after show the selection moving with hold set
  (`Shortcuts` → `Playlists` without `L`, `Playlists` → `Resume Playback` with
  it), so the switch state does not reach the guest's input handling today.
  `VPOD_TRACE=1` shows the guest reads `0x87` (and gets `0x02`, unheld) once at
  boot, but the trace stops after 80 reads, so whether it polls again is not yet
  known. The first hypothesis to test is the INT6 mask gate in
  `s5l8702_set_hold()`: it raises the EIC pin only when PMU `0x86` bit 1 is clear,
  so a guest that masks INT6 in the PMU gets no edge at all and can cache the old
  state it read at boot.
- **The presenter is a measured second speed limit.** With the Rockbox 6G guest
  running, the front end logged `present: frames=120 gpu=0 avg_latency_us=15652
  avg_cpu_us=8544`: every frame goes through the CPU scaler (a 15.7 ms floor,
  8.5 ms of it CPU) and `gpu: CPU scaler default; PODIUM_GPU=1 selects the Lima
  presenter` says the GPU path was never selected. A 64 fps ceiling is imposed by
  our own compositor, on top of anything the guest does, and a full-frame copy
  per present is also a candidate for the white/black pane flicker.
- **Reuse the firmware's own on-screen keyboard for Wi-Fi passwords.** The retail
  and RevisionOS search screens already have a text entry the wheel drives; the
  ask is for the menus this project adds to those firmwares to call it instead of
  carrying a second keyboard. That needs its entry point and its result
  convention named by decompile before any menu work, and it must stay optional:
  a firmware without that screen has to keep working.

## The layout is right and the block device refuses the read (2026-12-10, measured)

This is the first pass that **ran** the corrected disk instead of deriving it. It
answers the open question above, and it moves the wall off the partition table.

**The builder's output is what the parse asks for.**
`python3 tools/make-firmware-disk.py /tmp/disk-f.img` writes 711,776 sectors and
prints: firmware partition **block 63** (ATA LBA **504**), image directory block
68 (ATA LBA 544), data volume block 23,436 (ATA LBA **187,488**). Read back with
`od`, MBR slot 0 is `80 00 00 00 … 3f 00 00 00 4d 5b 00 00` — type byte **0x00**,
start 63, size 23,373 — and slot 1 is type `0x0b`, start 23,436, size 65,536.
That is exactly the shape `0x80a91b0` selects and `0x806ec1c` needs, so for the
first time no run can fail for a layout reason.

**What the guest did with it** (`qemu/reprise.body`, `--flat --bootinfo --disk
/tmp/disk-f.img`, 200,000,000 instructions):

| observable | value |
| --- | --- |
| code pages executed | 615 |
| guest ATA commands | 12 |
| sectors read | LBA 0 three times (8 and 64 sectors), then **LBA 187,488 twice** |
| reads at LBA 504 (the firmware partition) | **none** |
| panel commands / pixel writes | 3 / 8 |
| USB window accesses | 0 |
| font registry `0x089d4f2c` / head `0x089d4f34` | `1` / `0` (empty) |

Two facts follow. The **data volume is now found where the table names it**: the
stock image had the FAT32 volume at LBA 187,048 with no MBR entry pointing there
and the guest probed 131,576; this run's volume sits at 187,488 and the guest
reads 187,488. The storage half of the layout is therefore correct and measured,
and the remaining reason a volume may not mount is not its address.

**Why `find_image` still never runs — it is not the MBR walk.** `VPOD_COUNT_PC`
over the same 200 M instructions:

- `0x80585a0`, the volume-4 mount: **entered once**;
- `0x80bba90`, its call into `find_image`: **0 entries**;
- `0x806ec78`, `find_image`'s own read: **0 entries**;
- so the branch at `0x80bba68` is taken: the partition scan returned an error.

`VPOD_SAMPLE` names it. At `0x80bba68`, instruction 87,426,063, `r0 =
0xfffffff5` (**-11**), the return of `0x80a91b0`. Sampling inside that function
shows where the -11 is made: at `0x80a921c`, immediately after its first
`dev->read(dev, lba 0, buf, 1)` (`0x80a921c`, `r0 = 0xfffffff5`, `lr =
0x2200434c`), so the MBR walk at `0x80a923c` never executes and the `]ih[` test
at `0x806ec94` is never reached.

**So the correction to the earlier note is this: the disk is no longer the
suspect, the block device is.** The layout the builder writes satisfies the
decompiled parse; the scan fails on its own sector-0 read, before it looks at a
single partition entry. The scan is entered (it is the only caller of that read,
and its return value is what the mount sees), which is what no earlier run had
shown.

### The chain, followed to the device object (2026-12-10, measured)

A later pass followed the -11 down, and it is **not** the disk and not a missing
command. The read is refused two layers above the drive.

**The retries.** The mount is attempted **three times**, at instructions
39.6 M, 57.3 M and 78.5 M (cache-read entry `0x8143424`), and each attempt's
device read returns **8** at 48.4 M, 66.1 M and 87.4 M. The mount call itself is
entered once, so the three attempts are the layer below retrying.

**The object.** The device the mount was handed is `0x0be59108`. Its
`+0x00` is a static operations table at `0x0898e4f8`, whose entries are:
`+0x0c` = `0x080fa64c` (read), `+0x14` = `0x08143710` (the read it forwards to),
`+0x2c` = `0x081432b4`, `+0x74` = `0x0815aa2c` (status, a bare `bx lr`).
`0x080fa64c` forwards to `[[dev]]+0x14`, so the real work is in `0x08143710`,
which splits the request into cache-sized chunks and calls `0x8143400`.

**The refusal, read out of the code itself** (`0x81434a0..0x8143510`, a plain
switch on the device read's result): `3 -> mvn r0,#28` (-29), `10 -> mvn
r0,#32` (-33), `8 -> ask the device for its status through ops +0x74`, and of
that status byte `0x40` -> `mvn r0,#10` (**-11**), `0x80` -> retry, `0x10` ->
`mvn r0,#9` (-10). At `0x8143488`, the instruction after the device read,
`r0 = 8` — an error code, not data — and sampling `0x81434e8` shows `0x40` in
`r0` with `0x08270634` in `r1`.

**What 0x40 actually is.** `0x08270634` is three instructions: `ldr r0,[r0,#4]`,
return 0 if that is null, else `ldrb r0,[r0,#0x49]` and return. So the status is
not an I/O code but **one state byte of the device's inner object, at +0x49**,
and bit 6 of it says "not ready". The block cache turns "not ready" into -11.
The writers of that byte are in the `0x0811xxxx` module (the same one that owns
the status getter at `0x81165fc`), which is the volume/media layer, not the ATA
driver at `0x080b9xxx`.

**What that rules out.** `VPOD_ATA_TRACE` shows **12 ATA commands in the whole
200 M run**, all of them during the boot: IDENTIFY, three SET FEATURES, seven
READs and one `0xE7` FLUSH CACHE. **No ATA command is issued at 48 M, 66 M or
87 M**, so the refusal happens before the drive is touched: this is not an ATA
completion the model got wrong, and not the partition table either. The device
object's read refuses at its own level with code 8, and the layer above reports
that as -11.

### One more layer down, and an instrument that cannot see it

Pushing further found the object graph and the field, and also found that the
field's writer cannot be caught with the watch instrument as it stands.

The device `0x0be590d8` is a **file object whose vtable is code**, `0x089adff4`:
`0x08270124, 0x08271b94 (read), 0x08270b74, 0x08270e4c, 0x08270d14, 0x0826fec4,
0x0826ff5c, 0x08271ca0`. Its `[+4]` is the thing it reads from, and in a run at
200 M instructions with the corrected disk that object is `0x0be51010`:

| field | value |
| --- | --- |
| `+0x00` | `0x0898fb64` — a table of accessors into `0x0815b95c`, `0x0815b9cc`, … |
| `+0x18` | `0x00250000` |
| `+0x30`, `+0x34` | `0x1000`, `0x1000` — a **4096-byte block** |
| `+0x40` | `8` (its setter is `0x0815b9dc`, `str r1,[r0,#0x40]`) |
| `+0x48` | `0x4051`, so the byte at **`+0x49` is `0x40`** — the value the status
  getter returns and the cache maps to -11 |

A second object of the same class, `0x0bee81c8` (inner `0x0be5a1c8`), carries
`+0x34 = 0x200` and `+0x48 = 0x0050`, i.e. **512-byte blocks and a state byte of
zero**. So the class holds both a working volume and the one that reports
`0x40`, and the difference between them includes the block size.

### The writer, captured (2026-12-10, calibrated instrument)

`VPOD_WATCH` does see every access when guest DRAM is **not** host-mapped, so
the instrument was calibrated before it was trusted:

| run | watch on `0x08000018` (the IRQ vector the guest must read) |
| --- | --- |
| default (DRAM mapped at guest addresses) | **0 hits** |
| `VPOD_NO_DIRECT=1` (DRAM on the heap, every access through the bus) | **1 hit**, `watch rd pc 0x080000bc … -> 0xe59ff014` |

The same address reports zero in the default run, so the earlier zero was an
instrument fault, exactly as suspected. The watch init now **prints that
warning by itself** when the direct mapping is active, and the self-test
calibrates the matching and counting path (`watch: a store to a watched word is
counted`, `watch: a store outside the range is not counted`).

With that run configuration (`VPOD_NO_DIRECT=1`, `--flat --bootinfo`, corrected
disk, 100 M instructions) the store is caught:

```
watch wr pc 0x081165c0 addr 0x0be51040 size 4 -> 0x00001000
watch wr pc 0x08116700 addr 0x0be51044 size 4 -> 0x00001000
watch wr pc 0x081165c8 addr 0x0be51058 size 1 -> 0x00000051
watch wr pc 0x081165cc addr 0x0be51059 size 1 -> 0x00000040
watch wr pc 0x0815b9dc addr 0x0be51050 size 4 -> 0x00000008
```

`0x0be51058` is `+0x48` and `0x0be51059` is `+0x49` of the volume object
`0x0be51010`. Both bytes are written together by the pair setter
`0x081165c8`/`0x081165cc` (`strb r1,[r0,#0x48]`, `strb r2,[r0,#0x49]`), so
`+0x49` is not a lone flag: it is the second byte of a two-byte state the mount
sets in one go.

**The condition, read at the only caller** (`0x827a1e8`, reached from six
sites, all in the volume module):

```
827a220: bl 0x82b3820            ; read the volume's first block, returns an error
827a224: cmp r0, #31            ; 31 -> state (0x80,0x80), r5 = 3  (retry)
827a23c: cmp r0, #0             ; 0  -> state (0x50,0x00)          (ready)
827a248: mov r2,#0x40; mov r1,#0x51 ; anything else -> (0x51,0x40), r5 = 8
```

So `0x40` is not "the disk is absent": it is the mount writing **"the volume's
first block read failed"** into the volume object. The sibling object
`0x0bee81c8` that sat at `+0x48 = 0x0050` is simply a volume whose read
succeeded — the pair is a state, not a geometry field.

**What the read returned, measured** (`VPOD_SAMPLE`, five attempts at 21.7 M,
30.7 M, 39.6 M, 48.4 M and 57.3 M instructions): `r0 = 0x00000059` at
`0x827a224` every time, never 0 and never 31. The call itself is
`0x82b3820(slot, block, count)` → it resolves the slot, converts
`block * 4096 / sector_size` to a byte offset and calls the device's read:
`r0 = 0x089d8aa4` (the handle whose first word is `"Ide1"`), `r1 = 0` or
`0x0002dc60`, `r2 = 8` or `0x40` (512 or 4096 bytes). The method is
`[0x089d313c + 0x0c] = 0x08362f1c`: it returns **7** for a null or wrong handle
and refuses when `[handle+0x44]` is zero, so the 0x59 comes from further in.

### Where `0x59` is produced, and the register the model did not have (2026-12-10)

`0x59` is **89**, an error code, not a status byte. The only `mov r0,#89` on
this path is `0x80b9d18`, at the end of `0x80b9cc0(handle, buf, sectors)` -- the
PIO sector loop:

```
80b9ce0: mov r1,#5 ; bl 0x83638b4        ; arm the drive
80b9cf4: bl 0x80ccd48 (r1 = 0x1388)     ; wait up to 5000 units for the sector
80b9cf8: cmp r0,#4 ; bne 0x80b9d18      ; not "ready with data" -> 89
80b9d0c: bl 0x809ea60 (r2 = 0x100)      ; take the 512 bytes
80b9d18: mov r0,#89                      ; "no data for this sector"
80b9d30: mov r0,#0                       ; all sectors read
```

and the wait is a **status word read from `[handle+0x3c] + 0x1c`**, decoded in
the caller (`0x80ccd54`..`0x80ccd98`): bit 0 -> 2, bit 7 (BSY) -> keep waiting,
bit 3 (DRQ) -> 4, anything else -> 3. The guest's five attempts return 89, so
that read answered *not 4*.

**Correction to the earlier note above: the guest does issue the ATA command.**
With `VPOD_ATA_TRACE=1` the first-block read at `0x82b3820` (entry sampled at
insn 21,758,996) is followed, inside the same call, by

```
ata: wr +0x10 = 0x00000001          ; clear the pending command-complete bit
ata: wr +0x6c = 0x00000040
ata: wr +0x58 = 0x00000000
ata: wr +0x5c = 0x00000008          ; 8 sectors = the 4096-byte block
ata: wr +0x60/0x64/0x68 = 0         ; lba 0
ata: wr +0x70 = 0x00000020          ; READ SECTORS
ata: wr +0x18 = 0x00000042            ; transfer control
ata: wr +0x14 = 0x00000005          ; interrupt mask: complete + error
```

so the read is issued, the model executes it (`ata: command 20 lba 0 count 8`),
DRQ is set, and the driver then waits on the status word.

**The gap: `0x3870001c` was not modelled.** The poll returned zero
(`VPOD_SAMPLE=0x80ccd70` -> `r0 00000000`) while the task file reported
`ata: rd status = 0x48 (drq 1)` for the same transfer, so the model was
answering two different words for one drive state. The register is now the same
word the task file reports (`ATA_STATUS 0x1c`, from `ata_status()`); the
self-test asserts it in both states (`ata: +0x1c carries the task-file status
word`, `ata: +0x1c reports DRQ once a read is armed`).

**The wait does not read `+0x1c` at all.** Resolving `[handle+0x3c]` at
runtime settles it: `VPOD_REGS_AT=0x80ccd70@30000000` prints
`r4 0x38700054`, so `[handle+0x3c] + 0x1c` is `0x38700070` -- the task file's
own status register. The reader it uses (`0x80b07e4`) performs a byte cycle
(two `+0x78` handshakes) and then **takes the answer from `+0x7c`**, so the
value the wait decodes is the answer port's, not the address's. The `+0x1c`
register is therefore not on this path; the model now publishes its status cycle
there as well (`+0x1c` is a task-file cycle like any other), which is correct but
was not the blocker.

**The cause was the model ending the transfer mid-command.** `ata_next_word`
cleared DRQ at every fourth sector of one command ("burst boundary: ... it looks
for the transfer to have retired"), so an 8-sector read lost DRQ after four
sectors. The trace shows the consequence exactly: the status word drops from
`0x48` (drq 1) to `0x40` (drq 0) while the driver still has sectors to ask for,
its decode maps "no DRQ and no BSY" to 3, and `0x80b9d18` returns 89 -- with the
data already delivered, `disk live 5 of 5 sectors matched guest memory`.

That pause is not something a task file does: a READ SECTORS command keeps DRQ
asserted between its sectors and drops it only when the command's count is
exhausted. The pause is removed; DRQ is held for the whole command.

**After the fix, quoted from the traces** (`firmware/guest/classic-2.0.5/
reprise.bin`, `--flat --bootinfo`, corrected disk):

```
sample pc 0x082b3820 insn 21758996 r0 8be59140 r1 00000000 r2 00000001  ; the read
ata: wr +0x5c=8 +0x60/64/68=0 +0x70=0x20                                 ; READ SECTORS
ata: command 20 lba 0 count 8 pc 0x080b9d84                              ; on the wire
sample pc 0x0827a224 insn 45359307 r0 00000000 r2 00000040               ; success
regs at pc 0x081165c8 r0 0x0be5a1c8 r1 0x00000050 r2 0x00000000 lr 0x0827a268
```

i.e. the first-block read returns **0**, and the mount's ready branch
(`0x827a25c`: `mov r2,#0; mov r1,#0x50`) calls the pair setter `0x81165c8` with
`0x50`/`0x00`, so the volume object `0x0be5a1c8` gets `+0x48 = 0x50` and
`+0x49 = 0x00` -- the ready state. The same run then reads on: `disk live 61 of
61 sectors matched guest memory as they landed` at a 200 M budget, where the
same body used to stop at 0x59 and read nothing.

**The next wall, stated as measured:** `find_image` (`0x806ec1c`) is **not**
reached in 200 M instructions after the mount succeeds, and the panel still
shows `0 panel commands, 0 pixel writes`. The font registry head is therefore
not exercised yet. That is the next session's start, not a claim of progress
past it.

### After the mount: the guest idles, and the reads never leave block 0 (2026-12-10)

The mount fix stands: `sample pc 0x0827a224 insn 45359307 r0 00000000` (success)
and the setter `0x81165c8` runs with `r1 = 0x50`, `r2 = 0`. What follows is
measured, not inferred.

**The partition scan is never entered.** `0x80a91b0` is called from two sites,
`0x806b5e8` and `0x80bba64`; sampling the instructions after both
(`VPOD_SAMPLE=0x806b5ec,0x80bba68`) gives **0 hits in 200 M instructions**. So
there is no return value to quote: the guest does not call the scan at all, and
the earlier `-11` is gone because nothing asks.

**`find_image` is not reached either** (`VPOD_SAMPLE=0x806ec1c`: 0 hits), and
after the mount the guest reads only the first 64 sectors of the disk:

```
ata: command ec lba 0 count 256     ; IDENTIFY
ata: command ef lba 0 ...           ; three SET FEATURES
ata: command 20 lba 0 count 8       ; the volume's first block (4096 bytes)
ata: command 20 lba 0 count 64      ; its first 32 KB
disk witness 0: cmd 0x20 lba 0 sectors 8  .. 55aa -> guest dram 0x0be51080 match
disk witness 1: cmd 0x20 lba 0 sectors 64 .. 55aa -> guest dram 0x0be51080 match
```

No read ever names LBA 504 (the firmware partition) or 544 (the directory) or
187488 (the data volume). The read entry carries `r1 = 0` (block 0), so the
volume the boot mounts starts at disk offset 0, and its first 8 blocks are the
MBR area: the 32 KB read returns the partition table, not a directory.

**Then it idles, and the model refuses it nothing.** The last code page reached
is `0x080c8000` at insn 45,470,108 (coverage 345 of 4096 pages); after that the
hottest code is the IRAM timer-dispatch loop:

```
pc 0x220026d0 .. 0x2200275c   1,017,224 passes each
regs at pc 0x220026d0: r5 0x3c700020  r6 0x3c700040  lr 0x22002678
literal at 0x22002790 = 0x3c700020, + 0xf8 = 0x3c700118 (timer TSTAT)
```

The loop tests bit 24, 25 and 26 of each channel's control register and the same
bits in `TSTAT`, then calls the handler and clears the bit. The model sets those
bits (`c->tstat |= 1u << (24u - 8u * (uint32_t)(i - 4))`), IRQ 8 is serviced
16,932 times per 10 M instructions, and `VPOD_UNSERVED_TRACE=1` reports **zero
unserved accesses** over 60 M. So the wait is not on an unmodelled register, and
no interrupt is missing.

**What that means.** The boot mounts a volume whose block 0 is disk LBA 0, reads
its first 32 KB, finds no firmware directory there, and stops; it never asks for
the firmware partition or the directory the corrected shape provides. Changing
entry 0's type byte on a scratch copy (`0x00` -> `0x0b`, offsets untouched) did
not change the read (`disk witness 0: ... lba 0`), so the type is not what
selects the offset. This is a disk-content/layout question, not a host-side
defect: the ATA model serves every read the guest issues, the timer contract its
idle loop depends on is modelled, and nothing goes unserved. The corrected shape
(firmware LBA 504, directory LBA 544, data volume LBA 187,488) is unchanged.

**Instruments added:** `VPOD_PEEK` and `VPOD_PC_DUMP` now read IRAM as well as
DRAM (`dbg_word()`), because the boot relocates code there and a DRAM-only probe
cannot see it; the self-test asserts the probe (`probe: the memory probe reads
IRAM, not only DRAM`, floor 107 checks with a disk). `VPOD_REGS_AT` takes an
`@insn` gate, which is how `[handle+0x3c]` and this loop were resolved.

### The drive interrupts once per sector, and that was the door (2026-12-10)

The earlier section ends with the boot parked after one sector of a 64-sector
read. That is the whole defect: a PATA drive in PIO mode raises its interrupt at
every DRQ assertion, so a driver that sleeps between sectors gets woken. This
model latched one interrupt when the command was issued and nothing at the
sector boundaries, so the second wait had nothing to wake it.

The driver, decoded:

```
0x80b9cc0 read_sectors(dev r0, buf r1, count r2)   ; r1 = 0x8be51080, r2 = 0x40
  loop, once per sector:
    0x83638b4(dev, 5)      ; str 5 -> 0x38700014, then b 0x804bab0 (wait for the IRQ)
    0x80ccd48(dev, 5000)   ; read 0x38700070, return 4 when DRQ (0x08) is set
    0x809ea60(dev, buf, 256 words)   ; 8 words per pass through 0x80b9d3c
    buf += 512
```

`ata_next_word` now re-arms the interrupt latch when a sector's last word is
handed over and another sector follows, and the write path does the same when a
sector's last word is stored. The words, the status word, DRQ and the sector
count are unchanged; only the latch is raised where the drive raises INTRQ.

Before -> after, reprise 2.0.5, `--flat --bootinfo`, 200 M instructions, same
disk image:

| measurement | before | after |
|---|---|---|
| ATA commands | 6 | 254 (144 READ, 105 WRITE) |
| sectors verified against the image | 264 of 264 | 968 of 968 |
| the 64-sector read of the volume | 1 sector, then parked | all 64 |
| `0x80a91b0` (partition scan) | never entered | entered at insn 47,634,048, returns 0 at `0x080bba68` |
| `0x806ec1c` (`find_image`) | never reached | reached at insn 47,637,457, returns 0 at `0x080bba94` |
| font registry head `0x089d4f2c` | 0 | 1 |
| panel | 0 commands, 0 pixels | 3 commands, 8 pixels |
| code coverage | 345 of 4096 pages | 628 of 4096 |

The guest now reads the firmware partition and the data volume and writes back:
`20 lba 187488 count 64`, `20 lba 195584 count 64`, `30 lba 195592 count 8`. Its
first two reads at disk LBA 0 are the media probe, not a wrong volume start: the
mount probe `0x827a1e8` receives its start and count as ABI leftovers from its
caller `0x8279f20` (`blx [vtbl+0xb0]` with no argument setup) and treats only the
return code, which is 0.

Still open after this: the panel takes 3 commands and 8 pixel writes and the
application stage does not appear; the mass-storage walk is still 0 of 11 host
requests on the retail body; nothing is booted past `find_image` that draws a UI.

The LUN's own volume lookup is fine: the walk reports `volume LBA 187048 tag
FAT32` on the image this project builds. It had failed only against an
Apple-style extracted volume that appeared in the cache (first entry type 0x05,
no FAT32 volume), which says nothing about the model, so the walk now names the
image it asserts about.

**Instrument note:** `VPOD_ATA_TRACE` now prints the guest pc, the caller and the
instruction count for every command and every register read, which is how
`read_sectors`' count was read out of the driver instead of guessed.

### After find_image: the display initialises, and no pixel arrives (2026-12-10)

The call chain past `find_image` is measured, not assumed. `find_image` returns 0
at `0x080bba94` (insn 47,637,457) and the boot immediately does:

```
0x080bba9c  r0 = [sp+0x14]                  ; the record find_image filled in
0x080bbaac  strd r2,#1 ; strd ...           ; r2 = 1, [sp+0x0c] = 0
0x080bbac0  bl 0x80718e8(r0 = volume 0x0be59108, r1 = 2, r2 = 0x46, r3 = 0x5000)
0x080bbac4  cmp r0, #0 ; moveq r0, r6       ; r6 = 4
0x080bbad0  r5 = r0
```

`0x80718e8` is entered at insn 50,893,032 and returns **0**; the boot then calls
`0x80e4694(r0 = 4)`, which returns **0x10**, and the loader sleeps 1000 ticks
and returns. So the image the scan found is loaded and started without error.

The guest then runs on: 254 ATA commands, DMA line 16 serviced, and new code
pages up to insn 181,948,407 (`0x08137000`), after which only the tick fires.

The display comes up at insn **109,410,943**: `0x8144e04` calls the method at
`[0x089d2a98]+0x0c`, which is `0x80db3a0`, with `(0, 0, 0, 320, 240)`. That
method is the whole of the panel traffic in a 200 M run:

```
0x080bebdc  +0x04 = 0x2A   +0x40 = 0x00 0x00 0x01 0x3F   ; columns 0..319
0x080bebdc  +0x04 = 0x2B   +0x40 = 0x00 0x00 0x00 0xEF   ; pages 0..239
0x080bebdc  +0x04 = 0x2C                                 ; memory write
0x080d1014  +0x00 = 0x80100DB1                           ; control, after +0x1C bit 1
0x08144e7c  +0x74 = 0x014000F0                           ; 320 and 240 as two halfwords
0x08144e84  +0x70 = 0x00000001                           ; enable
```

The eight data writes are those four plus four address bytes: **the guest never
sends a pixel**. It also never touches the controller's other two blocks:
`VPOD_WATCH=0x38200000,0x39200000,0x38300040` reports the writes at `+0x40` and
nothing at either `0x38200000` or `0x39200000` over 200 M.

What the guest does after that is not a device wait. `VPOD_HOT=1
VPOD_HOT_AFTER=150000000` puts the hottest pcs in leaf helpers
(`0x082924b4` `ldr r0,[r0,#8]` then the error comparison, 538,568 times;
`0x0829b3d8` `mov r0,#4; bx lr`, 547,197 times), and the interrupt window holds
only the tick, so the OS is working in its file layer, not polling a register.

**The frame goes to the display pipeline, not the command port.** The same
display init programs the pipeline block at `0x38900000`, and those six words
are the whole of its traffic in a 200 M run:

```
0x08144190  +0x004 = 0x00000001
0x08144300  +0x20C = 0x00000002
0x08144308  +0x210 = 0x00010110
0x08144310  +0x214 = 0x013F00EF      ; 319 and 239: the layer is 320x240
0x08144318  +0x208 = 0x00000000
0x08144338  +0x000 = 0x00000001      ; str r7,[r6] with r6 = 0x38900000
```

**What this means.** The guest describes a 320x240 layer to the display
pipeline and enables it, and supplies no buffer address and no pixel stream
anywhere: not through the panel's data port (`+0x40` holds only the eight
window bytes), not through `0x38200000` or `0x39200000` (`VPOD_WATCH`, zero
hits), and not through the pipeline (six geometry words). vPod keeps that block
as a register file (`m.disp_reg`), which is what a guest that composes its own
frame through the command port needs (the Rockbox guest still paints 359
commands and 952 pixel writes that way). Turning six geometry words into a
frame would mean inventing the pipeline's layer-descriptor fetch: where it
reads a descriptor from and what that descriptor holds is not established by
anything in this tree, and no source address appears in the guest's traffic.

So the missing piece is inside vPod's display model, not in the retail
environment: the panel's own composition path (the controller that fills or
scans a window from its control words) and the display pipeline's descriptor
fetch are both unimplemented, and the guest's trace shows neither address nor
data to build them from. The next probe is that descriptor's layout or a live
capture of the same six writes on the unit.

**Instrument:** `VPOD_LCD_TRACE` now stamps each write with its instruction
count, so this timeline can be reproduced without guessing the order.

### The post-display-init window: no file lookup, an idle dispatch loop and one
### unsignalled wait (2026-12-10)

The window after insn 109 M is now measured rather than described. Every number
below is from `reprise.bin --flat --bootinfo` on `classic-disk.img`.

**It is not a file-layer retry.** `VPOD_COUNT_PC=<pc>:109000000` over a 200 M
run counts zero entries at every file-layer point the boot uses:

```
entries at pc 0x0806ec1c after 109000000: 0    ; find_image
entries at pc 0x080bba60 after 109000000: 0    ; the volume scan that calls it
entries at pc 0x082718e8 after 109000000: 0    ; the image load
entries at pc 0x08271b94 after 109000000: 0    ; the file read method
```

So no name is requested, no lookup fails, and no name is worth logging: the
guest asks for no file at all after the display comes up.

**It is not a poll of the display either.** `VPOD_SERVICEMAP_AFTER=109000000
--servicemap` lists every device register the machine served in the window.
The panel appears with zero writes (the run still reports `panel commands 3,
pixel writes 8`), the display pipeline with zero, and the only registers the
guest touches in the display path are none at all. The ATA host carries all the
traffic, and it belongs to two transfers:

```
0x38700054  2B write  2048  first pc 0x080bec28     ; data out
0x38700054  2B read   1239  first pc 0x080b9d4c     ; data in
0x38700078  4B read   4582  first pc 0x080b9d54     ; PIO_READY, one per word
0x3870007c  2B read   1240  first pc 0x080b9d60     ; answer latch, one per word
0x3870006c/0x58/0x5c/0x60/0x64/0x68/0x70  1B write 1 each  pc 0x080b9d84
0x38700010  4B read 15 / write 15                    ; IRQ latch
```

`guest ata commands` reads **253 at 109 M, 254 at 120 M and 254 at 200 M**, so
the whole window carries one new command, and the trace ends with it:

```
ata: write lba 210303 bytes 2e 20 20 20 20 20 20 20
ata: rd +0x10 (4) pc 0x08362d04 lr 0x08362d00
ata: wr +0x10 = 0x00000001
ata: wr +0x14 = 0x00000005
```

A sector labelled `.` (0x2E then spaces) written at LBA 210303: the OS saving a
directory entry, acknowledged through the IRQ latch. The transfer completes and
the interrupt is taken, so the block layer is healthy in this window.

**What the rest of the window is.** Two instruments, one per question:

```
entries at pc 0x0814b238 after 109000000: 477642
```

`0x0814b238` is the generic container iterator (`0x829247c` is its state read:
`[obj+8]` compared against -1 and 5; `0x0814b238` walks `count [vtable+4]`
against `cursor [obj+0xc]`, vtable `0x0898e70c`). `VPOD_SAMPLE=0x0814b238
@110000000` names the instance (`r0 0beddcb4`, `lr 0814b410`), and the hottest
pcs of the window are that walk's leaf helpers (`0x082924b4` 538,568 times,
`0x0829b3d8` 547,197 times, `0x0829b5a4` with `r1` counting 0x17, 0x18, 0x19,
0x1a).

```
VPOD_EVENT_TRACE=0x0802CFC8:0x0802CFA8:109000000
  event S id 0x3d from 0x00004e68 x435
  event W id 0x81 from 0x0804bac0 x1
  event W id 0x46 from 0x0804ba88 x19   frame 000002c2 089d2950 089d293c 080a9cbc
```

Event 0x46 is waited for 19 times and **never signalled** in 90 M instructions.
The waiter is `0x080a9cb0` (`ldr r0,[r0]; bl 0x0804ba58`), and `0x0804ba88` is
the RTXC wait's return check (`cmp r0,#5` — a timeout — before waiting again),
so this is a task retrying a semaphore no producer posts, not a device poll.

**The cause, stated plainly.** After the display comes up the guest asks for no
file, polls no display register, and spends the window in an idle dispatch loop
while one task retries a wait on event 0x46. Nothing is missing from
`classic-disk.img` in this window: the OS never asks it for anything.

**Note, 2026-12-11:** the standalone `classic.c` model this section measures was
removed from the tree, so these numbers are a record of that model and not a
description of the runner the player uses. The ATA contract they depend on
survives in `s5l8702.c`, which re-arms the sector interrupt on both the read and
the write path (`s5l.ata_irq |= 0x04u; ata_update_irq();`) and raises the line
through `vic_raise(0, IRQ_ATA, ...)`.

**Correction, 2026-12-11: event 0x46 is posted, and the poster is the kernel.**
The paragraph above reads a wait with no matching signal at the user-level
signal thunk as a semaphore nothing posts. That reading is wrong, and the
return code says so. `VPOD_SAMPLE=0x0804ba88@120000000` samples the
instruction after the wait thunk inside the wrapper, so `r0` there is the
wait's own result:

```
sample pc 0x0804ba88 insn 145458928 r0 00000005 r1 000002c1
sample pc 0x0804ba88 insn 149084337 r0 00000000 r1 00000169
sample pc 0x0804ba88 insn 149106223 r0 00000000 r1 00000129
sample pc 0x0804ba88 insn 160984111 r0 00000005 r1 00000129
```

`r0 = 5` is the wrapper's own timeout code (`cmp r0,#5` after the thunk) and
`r0 = 0` is a posted wait. So event 0x46 is both posted and timed out, and
`VPOD_COUNT_PC=0x80a9cb0:109000000` counts **21** entries of the waiter after
the display init: the task runs, waits and runs again; it is not parked.

The post does not pass through `0x0802CFA8`. `VPOD_EVENT_TRACE` watches that
one thunk, so a release made inside the kernel's timer-expiry path - the IRAM
timer dispatch that the same window services 2,398 times - is invisible to it.
A wait that ends in `r0 = 0` is the proof that a producer ran; the missing
signal row is an instrument limit, not a guest defect.

**Scope of this section: the standalone `classic.c` model.** The product path
is a different machine, and it does paint: `tools/test-classic-ui` (production
`s5l8702.c` plus `machine.c`, host build, firmware disk) reports a real first
frame, not a blank one:

```
test-classic-ui: frame-capture: event 3 = 13
test-classic-ui: first frame at 843071637 instructions, 339 sampled colours
test-classic-ui: 406 exact colours; first 20: #ffffff #525d62 #5a656a ...
test-classic-ui: PASS
```

### The production cadence, measured: 8 frames at 53-61 fps (2026-12-11)

The "1 frames, 0.0 fps" in the report above is the harness, not the machine.
`tools/test-classic-ui` passes `--frames 1` to `tools/frame-capture` and sets
`VPOD_EXIT_AFTER_FRAME=1`, so the capture stops at the first frame and the
rate is `(frames-1)/sum(gaps)` = 0 over no gaps. Two frames were never asked
for, so nothing was ever measured.

`tools/classic-ui-cadence` boots the same production machine, publishes into
the same pipe and asks for 240 frames with an 8 s idle timeout, with no
stop-after-frame. Two runs:

```
frame-capture: 8 frames, 61.3 fps, p95 16.6 ms, max 19.5 ms   ("min_colours": 329)
frame-capture: 8 frames, 53.3 fps, p95 18.9 ms, max 19.0 ms   (332 colours)
classic-ui-cadence: PASS
```

Same machine line, both runs: `presents 8`, `interp=1031105471`, and then
`of it asleep 1889 ms` of a 2 s window with `wfi` set and `runner:
hibernated`. So the guest draws a burst of eight 320x240 frames at 53-61 fps,
then has a static screen with no input and sleeps in WFI - which is the
correct behaviour of a menu that is not animating, and the reason a longer
capture ends with an idle stream rather than a stall.

**The instrument fix that made the difference:** `tools/frame-capture` no
longer prints `0.0 fps` for a one-frame stream. It prints `fps n/a (one
frame)` and writes `"fps": null`, because one frame has no interval and
therefore no rate; `firmware/poc/tests/test-frame-capture-fps.sh` proves both
cases on a synthetic pipe (one frame -> null, two frames -> a positive rate),
and `tools/classic-ui-cadence` fails only when fewer than two frames arrive.

So the pipeline layer does produce 320x240 pixels once the frame path is
modelled on the machine the product boots, and the six geometry words are
enough after all - the descriptor fetch the earlier section called missing is
implemented there. What the `classic.c` measurements above prove is only that
its own 200 M window never reaches that point: that model has no frame path at
all, it idles instead. Any further frame work belongs to `s5l8702.c` and to the
cadence (`1 frames, 0.0 fps` in the same report), not to this runner.

**Why an earlier reading of this field was wrong.** The
address was watched with `VPOD_WATCH=0xbe51048-0xbe5104c` (and the `0x8`/`0x4`
DRAM aliases) for 200 M instructions: 0 hits. That looks like proof the field is
never written. It is not. **`VPOD_WATCH` only sees accesses that go through the
bus**, and guest DRAM is mapped into the host at `0x08000000`, so the
interpreter reads and stores it directly. The instrument misses every DRAM
access, which was confirmed by watching `0x08000018` (the IRQ vector, which the
guest must read) and getting 0 hits too. A DRAM write trace needs a page-level
instrument (a write-protected mapping and a fault handler), not `VPOD_WATCH`.

**Still open, and it needs one more pointer.** The device the cache reads from
(`0x0be590d8`, vtable `0x089adff4`, read `+0x04` = `0x08271b94`, status `+0x74`
= `0x08270634`) is **not** the ATA disk: its methods live in the `0x0827…`
region, which is the same block of code the cache consults for its own
housekeeping (`0x8270b4c`), and its status returns `0x40`. So the guest is
scanning a media device that is **present but not ready** and never falls back
to the drive that did answer at boot. The next probe is `0x08270634` and
`0x08271b94` with `VPOD_SAMPLE`, to name what `0x40` means to that driver and
what makes it ready: if it is a media-present flag the guest sets from a device
the layer never describes, that is a host-side honesty bug and the fix belongs
in the model; if it is a state the firmware expects from its own power path,
the fix belongs there. Neither is yet measured, and no fix has been invented to
cover it.

**Correction to the earlier note in this file:** the volume-4 mount does run,
the disk layout it needs is correct, and the failure is a media device that
reports not-ready. The partition table is no longer a suspect at all.

`tools/check-firmware-disk` is now executable and its failing verdict names this
measurement instead of sending the next session back to the partition table.

## After the fix: the app starts, and the USB driver still does not (2026-12-10, measured)

This supersedes the `find_image` paragraph above. With the sector-boundary ATA
interrupt (commit `9c6ca7b`), the retail body gets past the storage wall: on
`osos-2.0.5.body --flat --bootinfo --disk classic-disk.img`, 200 M instructions:

```
mount method 0x0827A224 returns 0      first at insn 24,726,774 (then four more volumes)
partition scan 0x080A91B0 entered      insn 33,114,705, returns 0
find_image 0x0806EC1C entered          insn 33,118,114, returns 0
panel commands / pixel writes          3 / 8
ATA commands                           11
usb window accesses                    0
core claimed 0, host requests 0 of 11
```

So the guest now draws its first frame, and the USB stall is not a missing
event that keeps the app from being created: the app exists and runs. The
remaining gap is narrower and at a different layer — the guest never touches
the OTG window at all, so its USB driver is not started in this boot.

**The cable edge is not enough.** The machine already reports Vbus from reset
(`PMU_OOCSTAT` EXT2ON2), which is the edge the power task would see on a real
plug-in. Delaying it with `VPOD_USB_INSERT_AFTER=45000000` and running to
300 M still gives `usb window accesses 0`, `core claimed 0`, `0 of 11`, with
the budget ending at `0x0829B66C`. A late insertion therefore does not start
the driver either; the boot is not waiting for the cable.

**Next experiment (revised 2026-12-11, fourth time).** The producer question is
answered and the park is **not** the USB gate. The resume's only caller is the
firmware's own **debug console**: `0x082b64ac` reads a line through
`0x082cd140` and switches on its first character (`!` `#` `$` `C` `G` `H` `K`
`M`-`U` `X`); `$` calls `0x0838a730`, a second-level interpreter where `R`
(`0x0838a8cc`) parses a task id and calls the resume and `S` calls the suspend.
The `0x24` byte is the ASCII letter, not an opcode; the earlier reading came from
a hand-written decoder, and this one is read with `llvm-objdump` over an ELF
wrapper of the dump. Exhaustively: 47 state-word stores in both IRAM halves, one
bit-0 clear (inside op 0x1a), and the ready-queue push `0x22001a44` referenced
once in all of IRAM by `b 0x22001a44` inside op 0x1a. **No task and no interrupt
handler in the image can re-queue a suspended task**, so nothing the model can
raise resumes it, and typing `R` from the harness would be hand-set guest state.
Measured: `0x082cd140` and `0x082b6510` 0 entries in 60 M, `0x0838a8d4` 0 in
200 M, against `0x0802cfc0` = 2 as the self-check. **The task that must be
followed is USBRoleManager `0x08060b60`**, which starts at insn 4,903,021 -
2,938 instructions after the power task parks - while every other task entry of
the same module (`0x0838a47c`, `0x0838a328`, `0x0838a2cc`, `0x0838a1ac`,
`0x0838a3e4`) also starts. And it is blocked, measured: its init ends with
`mov r0,#60; bl 0x0802cfd0`, the op-1 wait wrapper, so it waits on **event 60
with no timeout**; `sample pc 0x08060bb4 insn 4913462 r0 0000003c ...` records the
wait, and `VPOD_SAMPLE=0x08060bb8,0x08060bd4,0x08060be4,0x08060c00,0x08060bf0,
0x08060c18@0` prints nothing in 60 M, so `0x08060bb8` - the instruction after the
wait - is never reached.

**Resolved to a decision, with the target task measured on both sides.**
`VPOD_EVENT_TRACE` now records the task a call is for as well as its id, because
op 0x14 takes the target task in r0 (0 = "the caller") while a wait always
carries the waiter's own id from its control block at +0x20:

```
event W id 0x3c task 0x13 from 0x08060bb8 x1    (the role manager, insn 4,913,462)
event S id 0x3c task 0x00 from 0x0838a4a8 x1    (the only signal, insn 7,290,096)
```

The waiter is task **0x13**, the role manager's own kernel id; the end-of-run dump
has `slot 60 (0x3c) = 0x00000013` at `0x08a2c760`, so it is armed and still
blocked. The only signal of that id targets **0x00**, "the caller itself", so it
writes its own control block and never 0x13's. It is not early (2.38 M
instructions late), it cannot be another event slot (op 0x14 never writes the
event table), and the slot is sticky, not level. The handler does implement the
cross-task release - it unlinks the target, clears bit 2 and re-queues it at
`0x22000e48`-`0x22000e5c` - and **nothing calls it that way**: all 21 `bl` sites
of the signal thunk `0x0802cfb0` set `r0 = 0`, every signal id in the run (0x01,
0x0a, 0x32, 0x3c, 0x64, 0x7d0) carries `task 0x00`, and signals targeting 0x13
number **0**.

**Decision: the USB investigation closes here as a measured negative.** Only
`signal(task 0x13, event 0x3c)` would move the role manager and no such call
exists in DRAM or either IRAM half; typing it in would be hand-set guest state.
The mount/read check is **not** added and no enumeration is claimed. **The next
open item is the frame content pipeline**, not USB. Detail in
`docs/RETAIL-CABLE-PATH.md`.

**The four channels outside the signal thunk, each measured (same pass).** The
`sweep above covered callers of `0x0802cfb0` only, so every other way to set slot
60 was measured in one 60 M run:

- **Direct store.** No word in DRAM or either IRAM half holds `0x08a2c850`;
Nine sites compute the base `0x08a2c760` and four of them are id-indexed writers
  (`0x082dd398` posts `-1`, `0x082dd4f4`/`0x082dd564` arm a task id, `0x0838cff0`
  conditionally). Two execute, with ids 0x3d/0x07/0x60 and slots 6/7/70 -
  never 0x3c. The bus watch (`VPOD_NO_DIRECT=1`, every access visible, per-address
  hit counts) shows slot 60 has **four accesses in the whole run**: zero fill,
  per-slot init, one read, and the wait arming `0x13`. Nothing after.
- **Interrupts.** MMU on, TTB `0x2200c000`, descriptor 0 = `0x22000c12` = section
  to `0x22000000`, so the live vector table is IRAM0 `0x22000000`: undef
  `0x22003428`, swi `0x22003430`, pabt `0x22003438`, dabt `0x22003440`, res
  `0x22003448`, **IRQ `0x22003080`**, fiq `0x22003450`. The IRQ handler calls the
  dispatcher `0x22008150`. The page is live (`pc 0x18` sampled 407 times), and
  no handler wrote slot 60 - the watch covers them all.
- **Emulated USB.** The core drives VIC0 source 19 while `GINTSTS & GINTMSK` is
  non-zero, and both are guest-programmed. `usb window accesses 0` in 60 M, and
  the lines taken are 3, 8, 16, 21, 23, 29 - **never 19**. The model cannot
  assert a condition the guest never armed.
- **Other waits and non-image code.** Task 0x13 has one wait (0x3c); every other
  task has its own single id, none of them 0x3c. Extensions never load
  (`find_image` = 0); the CFW payload at `0x08b3c000` runs inside the same watch
  and never wrote the slot.

**Conclusion: only harness-typed guest state would move the role manager.** The
mount/read check stays out of the script.

**Superseded form of this experiment, kept for the record.** The RTXC resume is now
named and measured, and it is a dead end for a hardware fix. The op table read
from the image (`0x22000664 + 4 N`) makes op 0x19 the suspend at `0x220008ec` -
which ORs bit 0 into the current task's state word and unlinks its block - and op
0x1a the resume at `0x22000938`, which clears bit 0 and re-links the block through
`0x22001a44`. The resume's only thunk, `0x0802d3b8`, has **one** `bl` in the whole
image, at `0x0838a8d4`, and the ready-queue link has one `bl`, inside that
handler. That site is a case in the message handler `0x0838a730`, entered only
from `0x082b6510` on command `0x24` of a 0x28-byte message. Measured:
`entries at pc 0x0838a8d4 after 0: 0` in 200 M, `0x082b6510` and the kernel's
message receive `0x082cd140` both 0 in 60 M, against `0x0802cfc0` = 2 as the
instrument's self-check. **The gate is a software message that nothing sends, so
no device register the model can raise makes the task resume**; injecting the
message would be hand-set guest state. The next probe is therefore the producer of
that message - who writes a 0x28-byte message whose first byte is `0x24` into the
queue behind `0x22008af8`, and what device condition it acts on. Detail in
`docs/RETAIL-CABLE-PATH.md`. USB is not the next open item until that producer is
found; the frame content pipeline is.

**Superseded form of this experiment, kept for the record.** The task table is decoded
(`docs/RETAIL-CABLE-PATH.md`): `USBPowerSense` is entry `0x0838a4e4`, and the
address earlier passes called the power task (`0x08389a04`) is
`AudioOutStateTask`. The thunk table at `0x0802cfa8` is `ldr pc,[pc,#-4]`, so the
call at `0x0838a500` is RTXC op 0x19 (25), a suspend, not a wait on event 0; the
signal trace's event id is r1, and no site signals event 0. `VPOD_SYSCALL_TRACE`
shows the task's whole sequence - two op-0x0d calls, then the suspend at insn
4,900,083 - and a watch over its control block at `0x08a2ce78` shows the saved sp
written for the last time at insn 4,900,688 and never again. So the next probe is
the RTXC resume handler (the one that clears the `0xc01` state and re-queues the
block) and its callers, and what gates them - not another look at `0x089d2fa8`,
which belongs to the audio task's post.

The older form of this experiment, kept because it still applies to the driver
entry itself: name the driver entry the boot never reaches: sample the
first writes the USB stack makes when it powers up (the core-claim write in
`dev_dwc2.c` and the clock/power gate writes around it) on a body that does
boot USB (Rockbox 6G), then find that call path's retail counterpart at
`0x0829B66C` and the task that owns it. If the path exists only in the app's
power task and requires a state the model never sets, the model or the boot
info is the owner of the fix; if the path is absent from this boot entirely,
the next probe is the RTXC task table at 200 M, not another device register.

## 3. From emulator to compatibility layer: the order of work

The layer already does more than execute instructions: disk, USB device stack,
panel, PMU/I2C, timers, DMA and the watchdog are modelled well enough that a
retail body paints and a Rockbox build enumerates and reads its disk. The next
steps, in the order that unlocks the most:

1. **Find out why execution leaves native code.** Not a new JIT: native ARMv7
   execution and a translator both already exist and both run on the device (see
   the correction above). The work is to measure where the 520 M interpreted
   instructions come from — trap cost, `RUNAHEAD_IDLE` being cut short by device
   polling, or blocks the translator refuses — and to lengthen the native runs.
   The interpreter stays the correctness reference, and a differential run (same
   image, same budget, compare guest memory hashes) stays the gate. This is still
   the single biggest win and everything else is felt through it.
2. **A guest-additions channel that is optional by construction.** A block of
   service calls the guest can discover and use, and never needs: firmware that
   ignores it behaves exactly as on hardware. This is where a patch set for
   RepriseOS or a retail body plugs in audio mixing, artwork decode, library
   indexing and video decode, all of which the SoC cannot do at speed.
3. **The patch format, versioned per guest image.** Hooks are installed by the
   guest's own loader or by our loader, always recorded as a named patch set
   with the image md5 it was built for, and always removable. A guest without
   its patch set must still boot: that is the test that keeps the layer honest.
4. **Threads where the guest already has them.** The Classic OS runs its own
   RTOS threads; multi-core use belongs to the *host* side of each service (disk
   I/O, decode, network), never to reordering guest instructions. A guest
   thread's observable behaviour must not change because its I/O completed on
   another core.
5. **Firmware families as data, not branches.** The front end already chooses
   which image to boot. Everything below that choice must branch on hardware and
   protocol state only: iPod Video retail, Classic retail, Rockbox and its
   forks, RepriseOS, and a nano 3G body all rely on the same contracts.
6. **The tester gate.** A build is offered to testers when a named list of
   screens is captured from the player in one session, with the run's own
   counters beside them: boot to main menu, a menu traversal, playback with
   audible output verified by microphone, video, a game, and a clean shutdown.

Items 3 to 6 are the framework the request asks for; item 1 is what makes any
of them worth having on a 100 MHz guest.

## The USB gate is a poll this firmware never makes (2026-12-10, measured)

This supersedes the "next experiment" paragraph above. The driver entry is not
missing from the boot: the boot never asks the power controller about the
cable.

Measured with two report lines added to `firmware/runner/classic.c` (`cable`,
`enabled but never raised`), 200 M instructions, `--flat --bootinfo --disk
classic-disk.img`; for comparison the Rockbox 6G guest on the same machine at
40 M.

| observable | retail 2.0.5 | Rockbox 6G |
|---|---|---|
| PMU reads of INT1 `0x02` (USBINS) | 0 | 0 |
| PMU reads of OOCSTAT `0x12` (EXT2ON2 = Vbus) | **0** | **1** |
| PMU reads of MBCS1 `0x4B` (USBPRES/USBOK) | **0** | **1** |
| USB window accesses | 0 | 718 |
| core claimed / host requests answered | 0 / 0 of 11 | 1 / 11 of 11 |

The retail body does talk to the power controller at device `0x73` — 1741 I2C
bytes in the run — but every transfer names a register in `0x67..0x6C` or
`0xE6..0xF4`, and those are written and read back repeatedly. No transfer names
a cable status register. On the same bus, Rockbox uses the power controller's
real map (`0x07`, `0x1E`, `0x29`-`0x2B`, `0x52`-`0x58`, `0x85`-`0x87`) plus the two
cable registers, and its stack comes up against the same model.

So the wall is one level above the registers: **the retail OS does not sample
the cable in this window.** The machine is not refusing a read; there is no
read.

Ruled out this pass by measurement, not argument:

- **A missing interrupt.** Retail leaves VIC0 lines 0-3, 17, 18 and 24 enabled
  and this machine never raises them. Raising 17, 18 or 24 once at 40 M adds no
  paint and no USB access.
- **A GPIO-wired power interrupt.** The retail body leaves GPIO groups 0-3
  PCON and INT at zero, so it arms no pin interrupt; a pin edge cannot be the
  event either.
- **A memory-size effect.** 64 MB and 96 MB boot identically: budget ends at
  `0x0814B290`, 628 pages of code, 3 panel commands, 11 ATA commands, 0 USB
  window accesses.

What is left is scheduler state: a power task that was created and never
released. The body names `USBPowerSense` in its task table (name record at
`0x2AEA90`), but the word paired with that name (`0x08389A04`) is not a code
entry — executing there shows a register pattern, not a prologue — so the real
entry still has to be found. The next probe is that task's control block and
its wait object, not a register.

The `vpod-classic: cable int1 ... oocstat ... mbcs1 ...` line is the instrument
for it: it stays at 0/0/0 until the OS asks, and it is the check that says this
wall moved.

## Correction: those were address bytes, not registers

The table above says retail's I2C traffic names registers `0x67..0x6C` and
`0xE6..0xF4`. The second half of that is wrong. The delivery trace prints
`i2c_dev` and `i2c_reg` at the moment a byte is handed over, which for an
address byte is still the previous transfer's state, so the `0xE6`/`0xE7` in
those lines are the chip's I2C address in its 8-bit form — `0xE6` write,
`0xE7` read — and not register numbers.

A byte-phase trace (`VPOD_I2C_STATE`) settles the framing. Every retail
transfer is address, register index, data, and the registers it names are the
chip's memory bytes (`0x67..0x6E`) and a block starting at `0xE6`. The second
block is outside the register map the 6G power driver uses; what retail keeps
there is written 13 times and read back 5 times, which is state storage, not a
status register. So the conclusion — retail never asks the power controller
about the cable — stands, and the reason is not a decode fault in this machine.

## The interrupt controller was a hole, and the PMU pin now reaches the guest

Retail does not poll: it arms the PMU's interrupt output. That pin is EIC group
3 bit 3 (GPIO 123, level, active low), which is what retail programs
(`+0xEC = 0x08` type, `+0x8C = 0` level) and what a working firmware on this
hardware uses for the same chip. The machine had the external interrupt
controller as a plain register file, so the pin could never be driven.

Modelled now, all of it generic rather than firmware-specific:

- `EICINTLEVEL` `+0x80`, `EICINTSTAT` `+0xA0`, `EICINTEN` `+0xC0`,
  `EICINTTYPE` `+0xE0`, seven words each, word *g* for group *g*'s 32 pins;
- group *g* reaches VIC0 line `6-g`, which is why retail's never-raised list
  was exactly VIC0 lines 0-3 — the four external lines;
- `INTSTAT` is write-1-to-clear, and a level source re-asserts until the source
  itself is cleared (the controller is wire state, not a latch);
- the PMU's interrupt output is the OR of its unmasked status bits, latched when
  the cable is reported and released by the read that acknowledges it.

Measured after the change: `vic0.3 raised 20 times`, where before it was never
raised at all, and the guest's own dispatcher at IRAM `0x22002f08` reads
`INTSTAT` group 3 (`0x08`) and `INTEN` group 3 (`0x4008`). The handler runs.

It still does not ask the PMU anything. After the first interrupt the guest
clears `INTEN` bit 3 itself (the register ends at `0x4000`) and no status read
appears at any point. Moving the cable later (`VPOD_USB_INSERT_AFTER` at 20 M
and 40 M) changes the count (33 and 40) and nothing else.

The retail power path does poll two pins, 33 times in a 60 M run: GPIO group 11
PDAT bit 4 (the charger's status output) and group 12 PDAT bit 3 (its USB
inserted input). Both are modelled now and follow the cable. It made no
difference to the run.

**What is still missing:** the identity of retail's handler for that line. The
machine now supplies the event the firmware armed for, and the firmware
services it, so the gate is no longer on the device side.

## The memory setting never applied to this runner

`firmware/runner/classic.c` hardcoded 64 MiB: its DRAM was a compile-time size,
its bounds checks stopped at `0x09000000`, and the boot information block told
the firmware 64 MiB whatever the environment said. The 96 MiB work in
`s5l8702.c` is not part of this binary, which is why 64 MB and 96 MB produced
the same numbers in the previous section: the second run was 64 MB too.

The window is now a setting (32 to 96 MiB, capped at 96 below the host page at
`0x0F000000`), every bound is derived from it, and SysInfo `+0xE0` carries the
same value. The run reports the region table it produced, by reading the guest's
DRAM back one megabyte at a time:

| | 64 MiB | 96 MiB |
|---|---|---|
| low region | `0x08000000..0x08C00000` (12 MiB) | same |
| untouched gap | `0x08C00000..0x09600000` (10 MiB) | same |
| high region | `0x09600000..0x0BF00000` (41 MiB) | `0x09600000..0x0DF00000` (73 MiB) |
| touched | 53 of 64 MiB | 85 of 96 MiB |
| first disk buffer | `0x0BE59140` | `0x0DE59140` |

The high region grows by exactly the 32 MiB that was added, and the firmware's
first disk read moves up by 32 MiB with it: the extra memory is taken and used,
not merely offered.

## The media is now checked, and the cached disk was wrong (2026-12-10, measured)

Everything below was measured on this workstation. Nothing was deployed and the
player's guest was not stopped; the only player contact was a read-only panel
capture over Wi-Fi.

**The disk a correct build produces is right, byte for byte.** For the shipped
`Firmware-38.9.0.5` image, the volume header's word at image offset `0x100` is
`5d 69 68 5b` in file order, which is `0x5b68695d` to the little-endian load the
parse at `0x806ec88` performs. A disk built by `tools/make-firmware-disk.py`
today carries the same four bytes at ATA LBA 504, and the first image-directory
entry (`rsrc`, byte offset `0x6000`, `+0x18 = 0xE00`) puts the FAT16 resource
volume at block 70, ATA LBA 567, where the boot sector is labelled
`IPODRESOURC` with a valid `0xAA55`. Those two facts are what the mount needs
before it can ask the drive for anything.

**One cached disk was not that.** `firmware/.cache/classic/disk-f.img` holds the
readable spelling `5b 68 69 5d` at the same place, i.e. the word byte-swapped,
so the compare at `0x806ec94` cannot pass on it and the parse returns 32 before
it reads the directory. Any earlier conclusion drawn from a run against that
file describes media the firmware must refuse. Rebuild the disk before
measuring; do not read that cache entry as the layout.

`tools/check-firmware-disk` now asserts both facts about the bytes on the disk
it just built, and its verdict separates the three states that used to look
alike: the partition block was never read, it was read and refused, or it was
accepted and the resource volume was still never read.

**The wall on correct media, re-measured.** `reprise.body`, `--flat --bootinfo`,
a freshly built disk, 200,000,000 instructions:

| measurement | value |
|---|---|
| code coverage | 628 of 4096 pages, highest `0x08b3e000` |
| font registry `0x089d4f2c` | `1` (the initialiser ran) |
| font list head `0x089d4f34` | `0` — still empty |
| panel | 3 commands, 8 pixel writes |
| ATA commands | 253 |
| VIC0 line 29 (ATA) serviced | 13,091 |
| budget ended at pc | `0x0814b418` |
| USB core claimed, requests answered | 0, 0 of 11 |

So the media is not why the registry stays empty, and the recorded wall stands
on media that satisfies the parse. The one number that does not fit the story is
the ATA line count: 253 commands against 13,091 serviced interrupts, with no
command issued after instruction 27 M in the same run. A drive interrupts per
sector during a transfer and once at completion; an average of fifty-one
interrupts per command, continuing long after the last command, is either the
guest's own polling through the same line or a latch this model re-arms without
a transfer. That is the next thing to measure, and it needs the interrupted pcs
from `VPOD_IRQ_TRACE` against a run whose disk trace is on.

**Where the resource volume is read.** In a 50 M run on the same fresh disk the
guest issues 102 disk commands and one read of LBA 504 at instruction
46,986,175, and no read of LBA 544 (the directory) or 567 (the volume). The
check script reports exactly that now, and it is the difference between "the
firmware partition is never found" (the old verdict) and "the partition's first
block is read and refused" (today's).

## The plan from the verified baseline (2026-12-11)

The committed tree at `577558c` is the baseline: it builds, `test-vpod-classic`
passes, `hwmap check` passes, and one documented Rockbox run at 40 M with
`VPOD_SP=0x22020000` on `qemu/E.img` answers READ CAPACITY with 711,335 blocks of
512 bytes, status 0, after enumerating 11 of 11 requests with 172 descriptor
bytes. Two runs of it are byte-identical.

What is not working is the retail path: `0 of 11` host requests, 0 USB window
accesses, 11 ATA commands at 300 M. The measured chain says why, and the plan
follows it rather than guessing.

**The one blocking gate.** The firmware's dispatch reads the object pointer at
`0x089d2fa8` and it is zero (`peek 0x089d2fa8 = 0`, and `0x080ccce4` is
`ldr r3,=0x089d2fa8; ldr r3,[r3]; mov r2,#17; cmp r3,#0; beq ...`). Everything
downstream - the storage task, the USB stack, mass storage - sits behind that
missing object. No model change can supply it: the model serves the registers
the firmware reads, and the firmware never asks for the one it needs to build
that object.

**Ordered steps, each with its own check.**

1. Find the constructor of the object type at `0x089d2fa8` and its registration
   call. Evidence: the object's vtable literal and the store that fills it, at
   file/offset. Check: the store exists and its caller is named with an
   instruction.
2. Find why that registration never runs in a 300 M run: the task that owns it,
   its creation call, and the entry count of that entry point (`VPOD_COUNT_PC`,
   one address per run). Check: entry count is 0 and the task-table entry that
   should run it is quoted.
3. If the task exists but is never scheduled, name the scheduling primitive and
   the state it waits on. This is where the peer's event trace becomes useful:
   the target task field (`ev_tab.tgt`) makes a wait attributable to a task id.
   Check: a wait with no matching signal, by task id.
4. Only then touch the model, and only in the contract that is failing - a
   register, a timing window, a queue primitive - never a firmware name. Check:
   retail improves AND Rockbox keeps 11 of 11 / 172 bytes in the same build.
5. Media and sync after that: the SCSI path already answers for Rockbox, so the
   retail check is `host requests answered 11 of 11` in one 300 M run.

**Explicitly out of scope until step 3 lands.** Game key extraction (the key
belongs to the player's secure identity, and playback is gated by the same
retail boot wall), radio-remote iAP work, 196 MB heap mapping, and any change
that widens a wait or raises the instruction budget.

## The dispatch gate cannot be closed from the host side (measured)

The plan's step 1 asked for the constructor of the object at `0x089d2fa8`.
It has none in the image, and that is now read out of the image rather than
assumed.

**No instruction anywhere stores to it.** A byte scan of the 64 MiB image for
the literal `1c 35 9d 08` finds six occurrences; five are literal-pool copies of
the address (`0x0807cb34`, `0x0809cd30`, `0x0809fdec`, `0x080b3d6c`, `0x080bd538`)
and the sixth is the dispatch table itself (`0x0838a518`, the stub's own word).
All twelve PC-relative loads that build the address are readers; there is no
`movw`/`movt` pair and no `str` through the literal. The only runtime write ever
seen is the zero store in the 32-byte IRAM copy loop at `0x22000198`: `wr pc
0x22000198 -> 0` at instruction 1,942,826, preceded by its read at 1,934,400.

**What it sits in.** The slot is the first word of a six-entry table of
service pointers whose neighbours are filled by ordinary init code:
`0x0838a2e8` writes `[0x089d2fac + 4]` with a stack address
(`0x838a2e4: add r0, sp, #8` / `0x838a2e8: str r0, [r1, #4]`), `0x082db5f0`
clears `[0x089d2fac + 12]` (`0x82db5f0: str r0, [r1, #12]`, `r0 = 0`), and
`0x0804d9cc` stores a function pointer with a two-literal pair
(`0x804d9c4: ldr r0, [pc, #312]` = `0x08063640`, `0x804d9c8: ldr r1, [pc, #312]`
= `0x089d2fbc`, `0x804d9cc: str r0, [r1]`). So the table is reached by four
different initialisers and the first entry is not touched by any of them.

**Why the host cannot supply it.** The dispatch reads the pointer, tests it and
branches (`0x080ccce4: ldr r3, [r3]; mov r2, #17; cmp r3, #0; beq 0x080ccd04`),
so the only thing that could satisfy it is firmware code storing a pointer. The
device model has no register, interrupt or timing input in that path: the guest
never asks the hardware anything between the null load and the branch. A value
written into that word by the model would be an invented object, and every
method call after it (`+0x10`, `+0x14`) would run against memory the firmware
never built. That is not a model fix; it is fabricating guest state.

**The named next target.** The producer is not missing code: the task that owns
it does run. `0x08060b60` (the role-manager entry) builds three objects on its
stack and publishes one of them - `0x8060b78: str r0, [r4]` with `r4 =
0x089d2f08`, `r0 = sp + 0x2c` - then enters its loop at `0x8060bf4`
(`bl 0x809cd04`, `bne 0x8060bf0`). It stores `0x089d2f08`, not `0x089d2fa8`.
The next measurement is therefore concrete and bounded: find the sub-object
registrations that hang off that stack object (`0x8156b5c`, `0x81568ec`,
`0x8156920` are the three calls that index it) and check whether one of them is
supposed to publish into `0x089d2fa8` through a pointer rather than a literal.
That is a register-offset store, which the literal scan by construction cannot
see, and it is the one class of writer still unexamined.

**One more reader, and what it shows.** `0x0807cb08` loads the slot
(`0x807cb08: ldr r0, [pc, #36]` = `0x089d2fa8`, `0x807cb10: ldr r0, [r0]`,
`0x807cb14: cmp r0, #0`, `0x807cb18: beq 0x807cb2c`) and only tears the object
down when it is non-null (`0x807cb1c: bl 0x813e6e4`). So the firmware is written
for a service that is alive only while something activates it: this is its
release path, and the activation half is the half that never runs. That is the
shape of a service whose owner task is created but never reaches its publish
step - which points back at the role-manager loop and its three object lookups,
not at the device model.

### The indirect-store class, closed by observation

The literal scan could not see a store whose address is computed at run time, so
the address was watched on the machine instead. A DRAM watch only works with DRAM
off the direct host mapping - with `VPOD_NO_DIRECT=1` the interpreter calls the
bus for every access, and the runner's own self-test says so - so the earlier
zero without it meant nothing.

**Retail, 300 M, `VPOD_NO_DIRECT=1 VPOD_WATCH=0x089d2fa8`, 12 accesses:**

```
watch rd pc 0x2200019c addr 0x089d2fa8 size 4 -> 0x5000746e at insn 1934400
watch wr pc 0x22000198 addr 0x089d2fa8 size 4 -> 0x00000000 at insn 1942826
watch rd pc 0x080cccdc addr 0x089d2fa8 size 4 -> 0x00000000 at insn 4897982
watch rd pc 0x080cccdc addr 0x089d2fa8 size 4 -> 0x00000000 at insn 4930884
watch rd pc 0x080ccd0c addr 0x089d2fa8 size 4 -> 0x00000000 at insn 37362126
watch rd pc 0x080c3264 addr 0x089d2fa8 size 4 -> 0x00000000 at insn 37362211
watch rd pc 0x08091c40 addr 0x089d2fa8 size 4 -> 0x00000000 at insn 42685889
watch rd pc 0x080a6c04 addr 0x089d2fa8 size 4 -> 0x00000000 at insn 42688201
watch rd pc 0x080b0648 addr 0x089d2fa8 size 4 -> 0x00000000 at insn 42688201
watch rd pc 0x080beb18 addr 0x089d2fa8 size 4 -> 0x00000000 at insn 42688201
watch rd pc 0x08091c40 addr 0x089d2fa8 size 4 -> 0x00000000 at insn 42691716
watch rd pc 0x080cccdc addr 0x089d2fa8 size 4 -> 0x00000000 at insn 42976862
watch range 0x089d2fa8..0x089d2fab: 12 hits
```

This closes the indirect class for the run, because the watch is not a scan: it
fires on the final address of every access, whatever instruction or copy loop
formed it, and it is calibrated by a self-test that proves it counts a store in
range and stays quiet out of range. Eleven accesses are loads of zero from six
different readers (`0x080cccdc`, `0x080ccd0c`, `0x080c3264`, `0x08091c40`,
`0x080a6c04`, `0x080b0648`, `0x080beb18`). There is exactly one write, at
instruction 1,942,826, by IRAM code at `0x22000198`, and it writes zero - a clear,
immediately after a load of `0x5000746e` from the same address by `0x2200019c`.

**The un-synthesizable sequence.** The dispatch is
`0x080cccdc: ldr r3, [pc, ...]` -> `0x080ccce4: ldr r3, [r3]`,
`mov r2, #17`, `cmp r3, #0`, `beq 0x080ccd04`. Between the load and the branch
the guest performs no hardware access at all - the watch shows the read at
`0x080cccdc/0x080ccce4` and nothing else in between - so there is no register,
interrupt or timing value the model could change to make `r3` non-zero. The only
honest ways to satisfy it are to write a pointer into guest memory that the guest
never built, or to intercept the call. Both fabricate guest state, and every
later use (`+0x10`, `+0x14`) would run against invented memory. A model change
cannot produce this object.

**The named next target.** The single zero write is IRAM code at `0x22000198`,
and its source is the 20-byte block copied at `0x22000188`. That block is the
only place the value could come from, so the next measurement is to disassemble
`0x22000188..0x220001ac` from a `VPOD_DUMP_MEM` image and name the source field
it copies. If that source is a boot parameter the model already writes, the fix
is a model contract after all and this is where it will show. If the source is
zero in the image itself, the service is data the firmware expects the loader to
supply and the gate is outside this layer.

### Final verdict: the zero at 0x089d2fa8 is the firmware's own image copy

The fill is not an initialization of one field. It is a bulk 32-byte block copy,
and the slot is inside the copied block.

**The routine.** IRAM `0x22000188` is
`22000188: subs r2, r2, #32` / `2200018c: push {r4, lr}` / `22000194: ldmcs r1!, {r3, r4, ip, lr}` /
`22000198: stmiacs r0!, {r3, r4, ip, lr}` / `220001a4: subscs r2, r2, #32` /
`220001a8: bcs 0x22000194` - a 32-byte-per-iteration memory move. The store the
watch caught at instruction 1,942,826 is the `stmia` in that loop.

**Its registers at that moment**, read with `VPOD_NO_DIRECT=1 VPOD_SAMPLE=0x22000198@1942790`:

```
sample pc 0x22000198 insn 1942790 r0 089d2ee0 r1 089dde88 r2 000453e0 r3 4c4b4a49 lr 00000000
sample pc 0x22000198 insn 1942796 r0 089d2f00 r1 089ddea8 r2 000453c0 r3 00000000 lr 089b0f57
sample pc 0x22000198 insn 1942802 r0 089d2f20 r1 089ddec8 r2 000453a0 r3 00000000
sample pc 0x22000198 insn 1942808 r0 089d2f40 r1 089ddee8 r2 00045380 r3 00000000
```

So the move is `0x089dde88 -> 0x089d2ee0`, `0x453e0` = 283,616 bytes, and it ends
at `0x089d2ee0 + 0x453e0 = 0x08a182c0` - exactly the end of the loaded OS image.
`0x089d2fa8` is `0xc8` bytes into the destination (`0x089d2ee0 + 0xc8`), which is
the seventh 32-byte block, matching the store at instruction 1,942,826
(`0x2200019c` load, `0x22000198` store, five instructions per block).

**Its provenance.** The block is copied out of DRAM into the image's own address
range by the firmware itself, at instruction 1.94 M, before any service starts.
The source word that lands at the slot is zero in that block, and the destination
is zero at the end of a 300 M run (dump word `0x089d2fa8 = 0`). Nothing else ever
writes the address: the same watch recorded 12 accesses in 300 M, of which this
one store is the only write.

**Why no model input reaches it.** The value is produced by a register-to-register
block move between two DRAM addresses that the firmware chooses. A store in that
loop is invisible to the model by construction: `VPOD_NO_DIRECT=1` puts the store
on the bus, but the address and the data both come from guest registers the guest
loaded from guest memory. There is no device register, interrupt line, timing
window or bus response between `0x22000194: ldmcs r1!` and `0x22000198: stmiacs
r0!`. The only thing the layer could do is change the DRAM contents of a block
the guest copies into itself - that is fabricating guest memory, not modelling a
device, and it would put a pointer in a table the firmware never filled.

**Next target.** The value is zero in the image's own copied block, so the
service table entry is unpopulated in the shipped data. The next target is
therefore not in the layer: it is to find which firmware module publishes into
that table (the four initialisers that fill its neighbours are
`0x0838a2e8`, `0x082db5f0`, `0x0804d9cc` and the stub at `0x0838a4e0`) and
whether this image expects one more module from its firmware partition. That is
a boot-content question for the delivered image, and no model change can stand in
for it.

### Amendment: the copy's source is guest-written staging, not skipped file content

The verdict above is only sound if the source range holds image bytes and the
loader is complete. Both were checked against the delivered file, not a scan of
memory after the fact.

**The file declares no segment map, and the model places all of it.** The retail
body is 10,632,448 bytes (`0xa23d00`). Loaded flat at `0x08000000` its last byte
lands at `0x08a23d00`, and the run's dump ends exactly there: the mapped region
is `0x08000000..0x08a23d00`, which is the whole file. There is no gap and no
skipped region; a raw body has no segment table to consult, so "declared
structure" is the file's extent, and the extent is fully placed.

**The copy's source is not that file content.** The move reads
`0x089dde88`, which is file offset `0x9dde88` - inside the body. If the loader
were skipping or misplacing content, memory there would equal the file. It does
not:

```
0x089dde88  file 0x00000000  memory 0x94feb9f5
0x089ddec8  file 0x00000000  memory 0x8dce60aa
0x089ddf08  file 0x00000000  memory 0xc286093a
```

The file holds zeros across the whole staging range; memory holds values the
guest wrote there itself. So the source bytes are guest-built data - the staging
copy the boot makes of its own image before moving it into place - and the loader
is complete. Nothing file-backed is missing from the range.

**Where the zero comes from.** The slot's source is file offset `0x9ddf48`,
which is zero in the body and inside the guest's staging buffer. The 32-byte move
therefore writes zero into `0x089d2fa8`, and this is a value the guest produced
from its own memory, not one the model placed or withheld.

**Conclusion for this branch.** Path (b): the source of the block move is
genuinely zero in the delivered data and the loader places everything the file
declares. The service-table entry at `0x089d2fa8` is unpopulated in this image and
is populated by no instruction; the guest state that would fill it is built by a
firmware module this body does not contain, so no device-layer input can
synthesize it. The next target is the boot-content question already named: which
module publishes into that table, and whether the delivered image expects it from
the firmware partition.

### The unserved-access walk, and why its silence is not yet a result

The step asked for is: start at the unpopulated table entry and walk the boot path
back to the first access the guest makes to an address the model does not answer.
Two retail runs were made with the trace that records those accesses:

```
VPOD_NO_DIRECT=1 VPOD_UNSERVED_TRACE=1 ... --max-insns 300000000
VPOD_NO_DIRECT=1 VPOD_UNSERVED_TRACE=1 ... --max-insns  20000000
```

Both ended at their instruction limit (`stopped: instruction limit`,
`host requests answered 0 of 11`) and neither printed one `unserved rd` record.
**That silence cannot be read as "zero unserved accesses" yet.** The trace arms
its exit summary on its first hit (`if (on && !registered) { registered = 1;
atexit(trace_summary); }`), so a run with no hits prints no summary line at all -
the very ambiguity `trace_summary()`'s own comment warns about. A missing
`unserved trace: printed 0, dropped 0` and a trace that never fired are
indistinguishable in these logs.

**What is established.** The run reaches the instruction limit, serves the disk
(`disk live 328 of 328`), answers every window the guest touches well enough to
run 300 M instructions, and still reports `0 of 11`. Whatever stops the dispatch
is not a fault the guest takes: there is no abort, no parked access, and no
stall in these logs.

**Next target, small and concrete.** Register the summary unconditionally when
`VPOD_UNSERVED_TRACE` is set, so a zero prints as `printed 0, dropped 0`. Then
re-run the documented invocation and read the first `unserved rd` if any exists.
Only that makes the "no missing window" statement a measurement instead of an
inference, and only then is it worth asking whether the address falls in a
NOR or firmware-partition window.

### The unserved trace reports zero now (and the gate is not a missing window)

The summary is armed when the run starts, not on the first hit
(`firmware/runner/classic.c`, next to `watch_on`), so a run with no unserved
access prints its counters. Measured:

```
$ VPOD_NO_DIRECT=1 VPOD_UNSERVED_TRACE=1 /tmp/vpc31 qemu/osos-2.0.5.body \
    --flat --bootinfo --disk classic-disk.img --max-insns 20000000
unserved trace: printed 0, dropped 0
unserved trace: printed 0, dropped 0
```

The line appears twice because `trace_summary` is also reached from the exit
path; harmless, but it is the reason the count is quoted rather than the line.

**The positive direction is not yet observed.** The self-test drives
`dev_read` directly and does not pass through the bus hook that calls
`unserved_trace`, so `--selftest` with the variable set also prints
`printed 0`. The instrument's printing path is therefore unproven for a non-zero
count, and that gap is stated rather than papered over. What the zero does
establish is weaker but real: in 20 M instructions the retail body reaches its
instruction limit, serves the disk, and records no unserved read through the one
call site that reports them.

**The next candidate at the gate, carried forward.** The guest makes zero
accesses to the USB window (`usb window accesses 0`) across the run, so it never
polls the controller at all - there is no register readback to fix. The last
thing it does before that silence is post event 4 to the object at `0x089d2fa8`
(`0x080cccd4`: `ldr r3,=0x089d2fa8; ldr r3,[r3]; mov r2,#17; cmp r3,#0; beq`),
and the object is null, measured 12 times. So the gate is not a window, not a
register value, and not an interrupt: it is the empty service table, and the
firmware proceeds without a subscriber by design.

### The unserved trace works now, and retail makes no unserved access

The guard was unreachable. `bus_read` called `unserved_trace` only when
`dev_read` failed, and `dev_read` serves every block through its register
fallback, so no address could ever fail it. Every earlier "printed 0" was
therefore the instrument's silence, not a measurement. The trace now fires on the
one condition that means a gap: the address names no modelled window
(`firmware/runner/classic.c`, `bus_read`: `if (!is_device(a)) unserved_trace(...)`).

**Non-zero, through the guest's own bus entry.** A new self-test check reads an
address with no window through `bus_read` and asserts the counter moves:

```
ok   unserved trace: a read with no window increments the counter
selftest: PASS (0 failed)
unserved trace: printed 5, dropped 0
unserved rd pc 0x00000000 addr 0x31205300 size 4 -> 0x00000000
unserved rd pc 0x00000000 addr 0x31300000 size 4 -> 0x00000000
unserved rd pc 0x00000000 addr 0x31400000 size 4 -> 0x00000000
```

**Zero, on the documented retail image.**

```
$ VPOD_NO_DIRECT=1 VPOD_UNSERVED_TRACE=1 ... --max-insns 20000000
unserved rd: 0
unserved trace: printed 0, dropped 0
host requests answered 0 of 11
```

The two cases are now visibly different. This closes the missing-window
hypothesis for real: across 20 M instructions the retail body touches no address
the model fails to answer, so no region needs to be added to the device layer.

**Where the walk goes next, and why it is not a device input.** The guest never
reaches the USB window (`usb window accesses 0`), so nothing it reads from the
controller is wrong - it never reads it. The last device-facing act before that
silence is the post at `0x080cccd4` to the object at `0x089d2fa8`, which is null
(12 observed accesses, one zero write by the guest's own block copy). The
firmware is written to proceed when no subscriber exists; there is no register,
line or window whose value would change that branch, and the delivered image
supplies no module that populates the table. That is a firmware-content limit,
not a device-model gap, and the two settled findings (95770b0 and this one) stand
on their own.

**Correction to the count.** The counter now increments whether or not printing
is enabled, because a check that asserts it must not depend on `VPOD_UNSERVED_TRACE`.
Measured with the final build: self-test `printed 5` and its assertion `ok`, the
documented retail run `printed 0` at 20 M. The two cases are distinguishable.

### Full budget: the RNG window was unmodelled, and that is all

The 20 M shortcut understated the instrument. At the documented budget the
retail body does reach a window the model did not answer:

```
$ VPOD_NO_DIRECT=1 VPOD_UNSERVED_TRACE=1 ... --max-insns 300000000 --seconds 7200
unserved trace: printed 85, dropped 0
unserved rd pc 0x08364300 addr 0x3c100000 size 4 -> 0x3c100000
unserved rd pc 0x0836430c addr 0x3c100004 size 4 -> 0xb26645ac
...
host requests answered 0 of 11
```

All 85 are the RNG at `0x3C100000`: 42 reads of `+0` from `0x08364300`, 43 reads
of `+4` from `0x0836430c`. The value returned for `+0` was the address itself,
which is the echo fallback, so `bus_read` was not routing the window to
`dev_read` even though `dev_read` models the RNG. The cause was one line:
`is_device()` listed every modelled peripheral except `RNG_BASE`, and `bus_read`
uses `is_device()` to choose the device path.

`is_device()` now includes `RNG_BASE .. RNG_BASE+0x1000`, and the same run
prints `unserved trace: printed 0, dropped 0`. So the full budget reaches no
unmodelled window, and the guest still makes `usb window accesses 0` and
`host requests answered 0 of 11`.

Facts about the artifact itself, read from it: `qemu/E.img` declares a type
`0x3f` partition at LBA 63 of 16384 sectors (8 MiB) and a type `0x0c` volume at
LBA 187048 of 524288 sectors. The retail body is `0xa23d00` bytes and carries no
CFW payload. Nothing in the boot path reads the firmware partition before the
gate: the guest issues 11 ATA commands and none of them is an LBA-63 read, so
that partition is not the missing service table either.

### The gate, pinned: the delivered data itself is null at the slot

Run at the documented budget, no shortcut:

```
$ VPOD_NO_DIRECT=1 VPOD_UNSERVED_TRACE=1 /tmp/vpc35 qemu/osos-2.0.5.body --flat --bootinfo \
    --disk classic-disk.img --max-insns 300000000 --seconds 7200
unserved trace: printed 0, dropped 0
vpod-classic: stopped: instruction limit
vpod-classic: usb host 0 requests, 0 descriptor bytes; core claimed 0, 0 setups delivered,
              0 acked by the guest, host requests answered 0 of 11
vpod-classic: guest ata commands 11, usb window accesses 0, panel commands 3, pixel writes 8
```

**The read at the gate.** `0x080cccd4` is `ldr r3,=0x089d2fa8; ldr r3,[r3];
mov r2,#17; cmp r3,#0; beq`. The guest reads the slot as **one 32-bit word**
from `0x089d2fa8`, and the branch it takes writes `0x11` into `r2`, which the
sampled runs at `0x080ccce4` confirm (`r2 0x11`, `r3 0`). So the only value the
firmware needs is a non-null pointer; its object's method at `+0x10` is the
event post and `+0x14` the second entry point.

**Why the slot is null at that moment, from bytes.** The guest fills
`0x089d2ee0 .. 0x089d6cc0` (0x453e0 bytes) with the 32-byte block move at IRAM
`0x22000188`, which reads from `0x089dde88`. In the body both the source word
for this entry (`0x089ddf50`, body offset `0x9ddf50`) and the source base
(`0x089dde88`) are `00 00 00 00`, while the region around them is not: 22,231
of the next 32 KiB are non-zero. So the copy is a live table transfer, not a
zero-fill, and the entry the table carries for this slot is null.

The delivered image's own bytes at the destination are something else again:
body offset `0x9d2fa8` holds `6e 74 00 50` (`0x5000746e`) and `0x9d2ee0` holds
`73 42 61 72` ("sBar"), so the destination area is text in the file and the
boot overwrites it with the table. The null is in the transferred table.

**What the artifact declares, and what it does not.** `qemu/E.img` declares a
type `0x3f` partition at LBA 63 (16384 sectors) and a type `0x0c` volume at LBA
187048 (524288 sectors); the retail body is `0xa23d00` bytes flat at
`0x08000000`. The boot reads neither LBA 63 nor the image directory at block 68
(`4,096` bytes there are all zero) before the gate: it issues 11 ATA commands,
none addressed to LBA 63, and it makes `usb window accesses 0`. A search of the
firmware partition for the transferred 32 KiB window finds no copy of it.

**The pinned requirement, stated as the branch it is.** The slot needs, in
guest memory at `0x089d2fa8`, a **32-bit non-null pointer** to an object whose
method table provides an entry point at `+0x10` (called with the event word
`0x11` in `r2`) and one at `+0x14`. The delivered artifacts do not declare that
pointer: the value the boot transfers in is zero, the firmware's own code takes
the null branch, and no partition carries a substitute. Producing it is a
runtime registration by a module the image does not deliver — which is a fact
about the delivered software, not about any register, line or window the device
model could answer, and the model has been shown (0 unserved accesses at 300 M)
to answer everything the guest asks.

### Who installs the table: nobody in this artifact

The block mover at IRAM `0x22000188` is a forward memcpy, decoded from the dump:

```
0x22000188  e2522020  subs r2, r2, #0x20
0x2200018c  e92d4010  push {r4, lr}
0x22000190  3a000005  bcc  +0x14              ; tail for the last <32 bytes
0x22000194  28b15018  ldmia r1!, {r3,r4,r12,lr}   ; r1 = source
0x22000198  28a05018  stmia r0!, {r3,r4,r12,lr}   ; r0 = destination
0x2200019c  28b15018  ldmia r1!, ...
0x220001a0  28a05018  stmia r0!, ...
0x220001a4  22522020  subs r2, r2, #0x20
0x220001a8  2afffff9  bcs  -0x18
```

So a watch at `pc 0x2200019c` is a **source** load and one at `0x22000198` a
**destination** store. With that, the earlier trace resolves exactly:

```
watch rd pc 0x2200019c addr 0x089d2fa8 size 4 -> 0x5000746e at insn 1934400
watch rd pc 0x2200019c addr 0x089dde88 size 4 -> 0x00000000 at insn 1942794
watch rd pc 0x2200019c addr 0x089ddf50 size 4 -> 0x00000000 at insn 1942830
```

The transfer destination is `0x089d2ee0` and the source `0x089dde88`, so the
word that lands in the slot is `0x089d2fa8 + 0xc8 = 0x089ddf50`, and the guest
reads `0x00000000` from it. The body itself holds zero there: file offset
`0x9ddf50` is `00 00 00 00`, as is the source base `0x9dde88`, while 22,231 of
the following 32 KiB are non-zero, so this is a live table with one null field,
not a zero-fill.

**No instruction writes the source.** A 5 M-instruction run watching
`0x089dde88`, `0x089ddf50` and `0x089d2fa8` reports those reads and **no store**
to the source window; across 300 M the slot at `0x089d2fa8` sees eleven loads
and one zero store (the memcpy itself). So there is no installer to find: the
table is shipped with a null entry and the firmware posts event 4 into it.

**The artifact's declared structures do not supply it.** `qemu/E.img` declares a
type `0x3f` partition at LBA 63 (16384 sectors) and a type `0x0c` volume at LBA
187048 (524288 sectors); block 68, the image directory, is 4,096 zero bytes. The
boot issues 11 ATA commands and none names LBA 63, and the firmware partition
contains no copy of the transferred 32 KiB window.

**Terminal negative proof.** Address: `0x089d2fa8`. Width: one 32-bit word.
Required value: any non-null pointer whose object provides an entry point at
`+0x10` (the event post, called with `0x11` in `r2`) and one at `+0x14`.
Produced by: nothing in the delivered body (file `0x9ddf50` is zero), nothing in
`E.img` (partition, volume and image directory checked), and no executed store
in 300 M. The gate cannot be opened from the device side without a synthetic
write into guest RAM, which this project refuses.

### The retail stack now answers a host, and the setup frame was the gate

**What was wrong, measured.** The refusal was never about descriptors. The
guest receives each setup at `0x0bee88a0`, re-arms ep0, then calls the stall
helper `0x0828a4b0` (`DOEPCTL0/DIEPCTL0 <- 0x00200000`) because the request it
reads back has type byte 0. It reads that request from **`DOEPDMA0 + 0x30`**, not
from `DOEPDMA0`: the ISR at `0x08076968` stores `received + 0x28` into the driver
global, and the reader at `0x080fc954`-`0x080fc978` turns that into
`((0x38>>2)-2)` words past the DMA value. A model that deposits the setup at
`DOEPDMA0` writes exactly where the driver does *not* look, so the driver reads
zeros, decides the request is type 0, and stalls. That is the whole gate.

**The fix is one line of contract, not a responder.** `dma_take_out` now writes
the setup at `DOEPDMA + 0x28 + len`. No request is answered on the host or model
side; the guest's own `usb_get_setup` path now sees the bytes the host sent.

**What the live run answers now** (`VPOD_USB_HOST=1`, `VPOD_MACHINE=classic`,
900 M instructions): `GET_DESCRIPTOR(device)` 18 bytes with `vid 05ac pid 1261`,
`SET_ADDRESS(1)`, `GET_DESCRIPTOR(config, 9)` with `wTotalLength 32, 1
interface`, `GET_DESCRIPTOR(config, 0x20)` 32 bytes
`[09 len 2] [09 len 4] [07 len 5] [07 len 5]`, and `SET_CONFIGURATION(1)` with
its zero-length status stage. `tools/test-all` asserts those bytes, so the
enumeration cannot silently regress.

**Two model facts came out of the same run.** A packet the endpoint cannot take
is now a NAK in internal-DMA mode instead of a queue entry: this driver never
reads `GRXSTSP`, so a parked packet raised `RXFLVL` for ever and the stack spun
on `wr 0x014 <- 0x10`. Rows: `usb-core-setup-frame-offset`,
`usb-core-nak-when-not-armed`.

**Still open, with evidence.** The command block is delivered - the trace shows
`xfer: ep2 out 31 bytes -> 0x0bef4960` after `SET_CONFIGURATION`, and the guest
had armed `DOEPCTL2`/`DOEPDMA2` - but no bulk IN arrives on endpoint 1, so
READ CAPACITY, CSW and the byte-checked READ(10)/WRITE(10) payloads are not yet
issued. The endpoint pair the guest declares is `0x81` IN and `0x02` OUT, which
is what the host now addresses; the missing piece is on the guest side of that
arm, not the token.

### The command block is taken, and the transfer status was the last thing wrong

**What the guest does with the block, measured.** After `SET_CONFIGURATION` the
guest arms the pair it declares - `DOEPCTL2`/`DOEPDMA2` (OUT, address `0x02`)
and `DIEPCTL1` (IN, `0x81`) - and the host's block reaches `0x0bef4960`
(`xfer: ep2 out 31 bytes -> 0x0bef4960`). The guest's interrupt routine then
reads `DAINT` = `0x00040000` (OUT endpoint 2), reads `DOEPINT2` = 1 and clears
it (`0x08076994`, `0x08076ac8`, `0x08076ad0`), and its transfer engine reads
`DOEPTSIZ2` at `0x080fd35c` to ask how many bytes are left.

**Three model faults sat in that one status word**, and each was fixed in
`dev_dwc2.c` and measured live:

1. `DOEPTSIZ.XFERSIZE` was *assigned* the packet length instead of decremented,
   so after a 31-byte block the driver read `0x2000001f` - 31 bytes still to
   come - and re-armed the OUT endpoint waiting for data that never arrives.
   The size and `PKTCNT` now count down as each packet lands, and a completed
   transfer reads `0x00000000`.
2. `EPENA` was cleared by the core after a data OUT. It is the driver's bit; a
   completion does not touch it. Clearing it told the driver its endpoint had
   been shut.
3. An enabled endpoint with no room in its transfer accepted another packet into
   the same buffer. It now answers NAK, as the core does, so one completed
   transfer cannot keep swallowing command blocks (58 copies of one block went
   into `0x0bef4960` before this).

**Where it still stops, with evidence.** The guest takes the block and then
writes neither `DIEPTSIZ1` (`0x930`) nor `DIEPDMA1` (`0x934`) in a 900 M
instruction run: zero accesses to both. So no data stage and no CSW are queued,
and READ CAPACITY, READ(10) and WRITE(10) cannot be issued yet. The guest's only
consumer of a command block signature is at `0x08156190`-`0x0815619c` (the only
`USBC` literal in the image, at `0x08156358`, read from there), reached through
the wrapper `0x0815615c` that returns at once when its object pointer in `r0` is
null; that pointer is supplied at run time, and the table entry that names the
wrapper is `0x0898f9d8`. The function that should hand it the block is the
transfer engine's completion callback, and nothing in this boot binds it.

**The proof that landed.** `firmware/poc/tests/test-classic-usb.sh` now boots the
production machine with `VPOD_USB_HOST=1` and checks the guest's own answers
byte for byte: 18-byte device descriptor with `vid 05ac pid 1261`, SET_ADDRESS,
`SET_CONFIGURATION` with its status stage, both configuration reads, no stall,
exactly one command block delivered, and that block read back out of the guest's
own buffer (`0x0bef4960` = `USBC`, tag 1-2, length 8, `0x25` = READ CAPACITY).
New map rows: `usb-core-out-xfersize-counts-down`, `usb-core-epena-driver-owned`,
`usb-core-nak-no-room`.

### A decode tool, and what it says about the missing IN

**The decoder.** `tools/arm-disasm <start> <stop>` decodes a guest address range
one word at a time with `llvm-mc --triple=armv7-none-eabi`, printing each
instruction with its guest address. It exists because a decode quoted in a
document has to be checkable, and hand-decoding produced wrong claims in earlier
passes. `firmware/poc/tests/test-arm-disasm.sh` asserts three cited words decode
to their exact text and that an address outside the body is refused, so the tool
is covered by `tools/test-all`.

**The mass-storage consumer, decoded.** `0x081565f4` is a blocking loop:

```
0x08156620: ldr r1, [r4, #36]     ; the drive object's command block buffer
0x08156624: mov r2, #31           ; a command block is 31 bytes
0x08156628: mov r0, r4
0x0815662c: bl  0x081566c0        ; read(dev=[r4+12], channel 2, buf, 31)
0x08156630: cmp r0, #31           ; short read?
0x08156634: bne 0x08156664
0x08156638: ldr r1, [r4, #36]
0x0815663c: mov r0, r4
0x08156640: bl  0x08156174        ; cbw_parse(obj, buf)
0x08156644: cmp r0, #0
0x08156648: bne 0x08156664        ; not a command block: reset and resync
0x0815664c: ldr r0, [r4, #12]     ; the failure path resets the endpoints ...
0x08156654: mov r1, #2            ; ... OUT 2
0x08156664: mov r1, #131          ; ... and 0x83, then loops back
0x08156674: bne 0x08156620
```
`cbw_parse` (`0x08156174`) reads the only `USBC` literal in the image
(`0x08156358`) at `0x08156190`, and validates the direction byte at `+12`
(`0x081561a8`). The null-object wrapper in front of the parse is `0x0815615c`
(`cmp r0, #0` / `pop eq`), and the table slot that names it is `0x0898f9d8`.

**Measured against that loop.** After the command block lands, a 900 M
instruction run with a host attached writes **no
endpoint register at all** - no `DIEPTSIZ1` (`0x930`), no `DIEPDMA1` (`0x934`),
and also none of the resets `0x0815664c`-`0x08156668` would issue on a failed
parse. The only traffic after the block is the driver's own idle poll of
`GINTSTS` from `0x080fc2fc`/`0x080fc30c`. So the loop never ran its body: the
driver took the block and the mass-storage layer never asked for it.

**Ruled out by that measurement.** It is not a missing IN arming, an IN length
the model refuses, or a DMA read-back fault: nothing reaches the IN endpoint, in
either direction of the branch. The DWC2 path is complete up to and including
the command block; what is missing is the guest's own service start.

**The OS-side precondition, measured.** The same run reads the power-chip cable
registers `0x4b` and `0x12` **zero times** in 900 M instructions, so the firmware
never polls the cable, and a previous pass proved the object its event dispatch
needs at `0x089d2fa8` is never written by anything in the delivered image. Disk
mode is started from that service.

**Next instrument, named.** The production machine has no pc-entry counter (the
one that existed belonged to the removed duplicate model, and the JIT has no
hook), so "did `0x081566c0` run" cannot be answered today. A block-entry counter
keyed on a watched pc in `jit.c`, off by default, is the smallest thing that
answers it, and it is what the next pass should add before anything else.

### The watched-pc counter, and the loop it found

**The instrument.** `VPOD_PC_HIT=<pc>` now counts every entry at that guest pc and
prints the first eight with the caller's registers and the DWC2 endpoint state;
the total rides the status line as `pcwatch=N`. It lives in the interpreter
(`interp.c`), which every host uses, and a watch forces the interpreter on
(`cpu.c`) so a count on an ARM host is the same count. With the watch off the
loop resolves the flag on the first instruction and skips the call afterwards, so
a normal run pays one branch, once. `firmware/poc/tests/test-pc-watch.sh` runs
the machine twice - with the watch (entry printed, register dump printed,
`pcwatch` non-zero) and without it (no `pc hit:` line, `pcwatch=0`) - and
`tools/test-all` runs that test.

**What it measured, 900 M instructions, host attached.**
`0x081566c0` is entered **once**, and never again:

```
pc hit: 081566c0 entry 1 r0=0bef59c8 r1=8bef4960 r2=0000001f r3=0bef4109 lr=08156630
pc hit: DIEPCTL1=10000000 DIEPTSIZ1=00000000 DIEPDMA1=00000000 DOEPCTL2=18088040
        DOEPTSIZ2=00000000 DAINT=00000001 DIEPINT1=00000000 GINTSTS=00040040
```

So the mass-storage loop **does** run: it asks its device for 31 bytes into
`0x8bef4960` (the uncached alias of the block's buffer) with the OUT endpoint
armed (`DOEPCTL2 = 0x18088040`) and no transfer size left (`DOEPTSIZ2 = 0`).
After that one call nothing else happens: `DIEPTSIZ1` and `DIEPDMA1` stay zero,
`DIEPINT1` stays zero, and the loop is never entered again. The read is where the
guest waits, not the ISR.

**Corrected from the previous pass.** The earlier statement that the loop never
ran its body was wrong; it was made without a pc counter. It runs once and
blocks inside the device read, which is what the counter now shows.

**Open, with the instrument in place.** The next question is what the read waits
on, and it is answerable now: watch `0x0828b240` (the device read the wrapper
calls) and the driver's OUT completion to see which one is entered after the
block, and with which registers. Neither the IN arming nor the CSW exists yet, so
READ CAPACITY, READ(10), WRITE(10) and the byte-checked bulk IN stay unreached.

### The read is not starved of data: the alias hypothesis is dead

Followed the blocked read one step further this pass, with the counter from the
previous one.

**Killed: the buffer was not empty or aliased away.** The reader asks for 31
bytes at `0x8bef4960` (uncached alias) while the core's DMA wrote `0x0bef4960`
(cached alias). Both read back the command block:

```
peek 0x0bef4960 = 0x43425355   peek 0x8bef4960 = 0x43425355
peek 0x0bef4964 = 0x00000002   peek 0x8bef4964 = 0x00000002
```

So the bytes the mass-storage loop would parse are present and visible at the
address it names; the model's alias window is correct and the reader is not
reading a hole.

**Killed last pass, re-quoted:** the OUT completion is delivered and
acknowledged. The register trace shows the interrupt routine reading `DAINT` =
`0x00040000` (OUT endpoint 2) at `0x08076994`, reading `DOEPINT2` = 1 at
`0x08076ac8` and writing it back at `0x08076ad0`, with `DOEPTSIZ2` reading
`0x00000000` afterwards at `0x080fd35c`. So the controller side of the exchange
is complete.

**Where it stands.** The loop enters `0x081566c0` once, hands the read 31 bytes
at a buffer that holds them, and never returns; `DIEPTSIZ1` and `DIEPDMA1` stay
zero for the rest of the run. Neither the data nor the interrupt is missing, so
the wait is inside the driver's own device-read path, between the transfer
completion it just acknowledged and the wake-up of the task that called read.
The next step is to watch that read's own entry (`0x0828b240`, the call the
wrapper makes with `r1` = 2, `r2` = buffer, `r3` = 31) and the routine it waits
in, and to identify the wait object it sleeps on.

### The stop at `0x0806a844` is a table scan, and the poll's skip condition is `==`/`!=`, not "both nonzero"

Two facts settled by disassembly this pass, with the run that produced them.

**`0x0806a844` is ordinary code, not a halt or a fault.** Decoded from the guest
body:

```
0x0806a844: ldr r1, [r5, #1224]     ; entry count
0x0806a848: add r0, r1, r1, lsl #1
0x0806a84c: add r0, r5, r0, lsl #1  ; three-byte stride
0x0806a850: add r2, r0, #1024
0x0806a854: cmp r1, #0
0x0806a858: add r2, r2, #2
0x0806a85c: ble #40                 ; empty table -> done
0x0806a860: ldr r0, [r5, #1236]
0x0806a864: cmp r0, r6
0x0806a868: ldrsheq r3, [r2]
0x0806a86c: ldrheq r0, [r2, #2]
0x0806a870: addeq r3, r3, r0
0x0806a874: cmpeq r3, r7
0x0806a878: ldrbeq r3, [r2, #4]
0x0806a87c: cmpeq r3, r4
```

So the previous run's last pc is a lookup walking a packed table (count at
`[r5+1224]`, three bytes per entry). It is a spin that needs budget, not an
abort and not an idle loop.

**The run still stopped short of its own budget**, and that is the open defect:
`VPOD_MAX_INSNS=900000000` with the status line reporting
`interp=764467165 ... stop=0`, exit 0. A budget that stops at 85% of itself
without a stop reason cannot be used to compare runs, and it is why the
three-address watch reported `pcwatch=0` on all three addresses while the
earlier single-address run entered `0x081566c0`. The next change is to make the
runner print why it stopped, and to make that reason part of the status line, so
every measurement names its own end.

**Corrected predicate at the poll.** `0x0828b240` is `cmp r1, #0`, and the
branches around it are not what "both bytes nonzero" said:

```
0x0828b22c: add r6, r8, r0, lsl #3   ; record = r8 + r5*24
0x0828b230: ldrb r1, [r6, #17]
0x0828b234: cmp r1, #0
0x0828b238: bne #52                  ; [record+17] != 0 -> skip past the service block
0x0828b23c: ldrb r1, [r6, #20]
0x0828b240: cmp r1, #0
0x0828b244: beq #40                  ; [record+20] == 0 -> skip
0x0828b248: ldrb r1, [r8, r0, lsl #3] ; channel byte from the record base
0x0828b24c: ldr r0, [r4, #52]
0x0828b250: mov r2, sp
0x0828b254: bl #-1630300             ; the service call
0x0828b258: cmn r0, #3
0x0828b25c: strbne r9, [r6, #20]     ; clear [record+20] unless the service said 3 = retry
```

A channel is serviced when `[record+17] == 0` **and** `[record+20] != 0`. The
earlier note that both bytes must be nonzero would have made the poll reachable
only in the state where it does nothing, so the dump to take next is
`[record+17] == 0` and `[record+20] != 0` for the record the interrupt wrote.

### The run was never truncated: the stop reason is now printed, and the budget is reached

The disagreement between runs is settled. The runner ends a run in one of four
ways and only some of them said so, so a filtered log tail could show a status
line from 85% of the budget and look like an unexplained stop. Every run-ending
line now starts with `stop:`:

```
stop: instruction limit <n> reached
stop: first frame presented, VPOD_EXIT_AFTER_FRAME at <n> instructions
stop: hibernated (input asked for it)
```

Measured, same machine, same disk, stdin from `/dev/null`, `VPOD_MAX_INSNS=900000000`:

```
$ ... /tmp/usb/r3 reprise.bin peek.disk < /dev/null
st pc=0802dcac ... interp=790030291 irq=10090 ata=428/0 usb=1/0
stop: instruction limit 900003577 reached
```

and with the transfer trace on, the same budget reaches the command block:

```
xfer: ep0 out 0 bytes -> 0x0bee88a0
xfer: ep0 setup 8 bytes -> 0x0bee88d0
xfer: ep2 refused: master 1, GAHBCFG 0x0000002b, DOEPDMA 0x00000000
xfer: ep0 IN armed, 0 bytes, dma 0x0bee8620
xfer: ep2 out 31 bytes -> 0x0bef4960
stop: instruction limit 900003699 reached
```

So `interp=764467165` in the earlier three-address run was the last *periodic*
status line, not the end of the run: the limit path printed its message and my
own filter dropped it. The budget is reached every time; `0x0806a844` was simply
where a shorter run stopped, in the packed-table lookup described above.

**One new seam is visible in that trace and is not yet explained:** an ep2
transfer is refused with `master 1, GAHBCFG 0x0000002b, DOEPDMA 0x00000000` — a
device-OUT packet offered while the endpoint's DMA address is still zero. The
command block arrives afterwards, so this is an earlier attempt, and whether the
guest ever learns that it was refused is the next question to measure.

### The refused ep2 transfer is a single early attempt, not a retry loop

The `ep2 refused` line was the strongest unmeasured candidate: a device-OUT
packet offered while `DOEPDMA` was still zero could have been a transfer the
driver waits on. Measured at the fixed 900 M budget, with the transfer trace on:

```
xfer: ep2 refused: master 1, GAHBCFG 0x0000002b, DOEPDMA 0x00000000
xfer: ep2 out 31 bytes -> 0x0bef4960
stop: instruction limit 900001978 reached
```

It happens **once** in the whole run, before the command block is delivered, and
never again. There is no retry loop and no repeated refusal, so nothing in the
guest is waiting on that refused transfer: the driver sets `DOEPDMA` afterwards
and the same endpoint takes the 31-byte block. That removes the "driver waits on
a refused transfer" form of the block and leaves the wait downstream of the
delivery, where the poll and its two flag bytes live.

The stop reason is stable across runs (`900001978` and `900003577` and
`900003699` instructions on three runs, always the limit, always after the
command block).

### The watch counter's final value was never printed, and the read is entered exactly once

`pcwatch` appeared only in the periodic status line, which prints every two
seconds of guest time. The last one lands around 750 M instructions, so a hit in
the last 150 M was invisible and every per-address count read `0`. The stop line
now carries the counter too:

```
stop: instruction limit 900002124 reached, pcwatch=1        (VPOD_PC_HIT=0x081566c0)
```

That is the measurement the earlier passes could not take: the mass-storage
loop's read entry `0x081566c0` is entered **exactly once** in a 900 M run, so it
never comes back. Six separate runs, one address each, all reached the command
block (`xfer: ep2 out 31 bytes -> 0x0bef4960` exactly once per run), so the
budget is reproducible at that point and the `ep2` refusal remains a single
early attempt.

What this rules out and what it leaves:

- **"deferred-work path never runs" is out**: the interrupt routine, the poll
  entry and the read entry are all in the run's reachable set.
- **"poll never runs again after the first entry"** cannot be settled by this
  counter alone, because a hit count of one at `0x081566c0` is the *caller*, and
  the poll's own count has not been read from a stop line yet. That is the next
  single number to take: `VPOD_PC_HIT=0x0828b240` and read `pcwatch` on the stop
  line, with `0x0828b238` in a separate run.

### The six counts, read off the stop line

One address per run, `VPOD_MAX_INSNS=900000000`, stdin from `/dev/null`, each run
reaching the command block (`xfer: ep2 out 31 bytes` = 1 in every run):

```
0x0828b240  the poll's [record+20] test       hits=24   cbw=1
0x0828b238  the poll's [record+17] test       hits=24   cbw=1
0x081566c0  the mass-storage read entry       hits=1    cbw=1
0x08076a94  IRQ strb into the record base     hits=1    cbw=1
0x08076ad8  IRQ strbne, second flag store     hits=2    cbw=1
0x08076adc  IRQ strbne, [r11,r1] index store  hits=2    cbw=1
```

What these settle:

- **The poll runs, and it runs its whole four-record sweep**: 24 entries at both
  tests is six full passes over four records. "Poll never runs again after the
  first entry" and "deferred-work path never runs" are both out.
- **The interrupt writes its flags once and twice**, in the same run that
  delivers the command block, so the completion callback *is* scheduled and the
  store sites are reached.
- **The read entry is entered once** and never returns, so the caller is the
  thing that never comes back: the poll's 24 passes all happen while the read is
  already blocked.

"The completion callback is never scheduled" is out on the same evidence. What
is left is a mismatch between the record the interrupt stamps and the record the
poll tests, or a wake-up that is raised on an object the caller is not waiting
on. That needs the four `[record+17]`/`[record+20]` pairs and the `r8`/`r5` of
the interrupt's store, which are not yet captured: the poll keeps its record base
in `r8`, and the runner has no probe that prints a register at a pc, only the
first eight sampled `r0`-`r3`/`lr` with the pc. Adding that probe (a register dump
on the watch hit) is the next instrument change.

### The interrupt's flag bytes and the poll's records are two different arrays

The watch probe now prints `r5`, `r8`, `r11` and the computed record
`r8 + r5*24` on each entry, so the identity of the record is measurable:

```
0x08076adc  (IRQ flag store)  entry 1  r8=08a125d3 r11=08aedb61 r5=0  rec=08a125d3
0x08076adc  (IRQ flag store)  entry 2  r8=08a125d3 r11=08aedb61 r5=0  rec=08a125d3
0x0828b238  (poll's [rec+17]) entry 1  r8=089d8b1c r5=0  rec=089d8b1c
0x0828b238  (poll's [rec+17]) entry 2  r8=089d8b1c r5=1  rec=089d8b34
```

The poll walks records based at `0x089d8b1c`, 24 bytes apart
(`0x089d8b1c`, `0x089d8b34`, …, 24 entries in the run). The interrupt's two
`strb`s land on `0x08a125d3` and on `0x08aedb61 + r1`, which are not in that
array and are 1.5 MiB away from it.

**One fault is named: the interrupt does not write the flag bytes the poll
tests.** The other five candidates are out on the counts already taken — the
poll runs 24 times, the interrupt stores twice, and both are reached in the run
that delivers the command block — so this is "the poll visits a different record
than the IRQ writes" in its exact measured form: not a wrong index inside one
array, but two separate arrays, so `[record+17] == 0` and `[record+20] != 0` can
never both hold for the record the completion marked.

What that means for the machine: the completion path the guest's controller
provides must raise the signal the poll's own record array carries. The model's
job is to deliver the endpoint's transfer-complete event the way the device does,
not to write the driver's private bytes; the two stores above are the firmware's
own bookkeeping in its ISR context, and the poll's array is filled by the layer
that owns it. The next step is to find who writes `0x089d8b1c + 17` and
`+ 20` (`VPOD_WATCH` on those two bytes), because that writer is the completion
path the endpoint must actually trigger.

### Correction: the store at `0x08076adc` is `[lr, r1]`, not `[r11, r1]` — the previous fault was a phantom

The named fault from the last pass does not survive its own decode. The window
around both store sites, taken from the guest body:

```
0x08076a80: ldr  r0, [r2, r4, lsl #5]     ; DWC2 per-endpoint register, 0x20 stride
0x08076a8c: orreq r0, r0, #134217728
0x08076a90: streq r0, [r2, r4, lsl #5]
0x08076a94: strb r7, [r8]                 ; one byte: "some endpoint fired"
0x08076a98: strb r7, [r11, r4]            ; per-endpoint bytes, index r4
0x08076aac: ldr  r3, [pc, #200]
0x08076ab0: ldr  lr, [pc, #160]           ; the base used by the store below
0x08076ac4: tst  r0, r2
0x08076ac8: ldrne r12, [r3, r1, lsl #5]   ; read the endpoint's interrupt word
0x08076acc: bicne r2, r2, r0
0x08076ad0: strne r12, [r3, r1, lsl #5]   ; write it back: acknowledge
0x08076ad4: tstne r12, #1
0x08076ad8: strbne r7, [r8]               ; one byte, again
0x08076adc: strbne r7, [lr, r1]           ; per-endpoint bytes, index r1
```

The second per-endpoint store is indexed by **`lr`**, which the routine loads
two instructions above (`ldr lr, [pc, #160]`), and the probe printed
`lr = 0x08aedb58` with index `r1` = 1 then 2. The previous pass reported the
base as `r11 = 0x08aedb61`; `r11` belongs to the *other* store (`0x08076a98`,
index `r4`). So "the interrupt writes `0x08a125d3` and `0x08aedb61 + r1`" was
wrong in its base register, and the fault built on it — "two different arrays" —
is not established and is withdrawn here.

Also visible in the same window: this loop indexes DWC2 endpoint registers as
`[r3 + ep*32]` with `r3 = 0x38400b08` (`DIEPINT0`), reading, clearing and
writing back per endpoint, and the model's per-endpoint blocks are 0x20 bytes
apart, which matches.

What stands from the measurement: the poll walks records at `0x089d8b1c` with a
24-byte stride, in the same run that delivers the command block, 24 times. What
does not stand is any claim about which bytes the interrupt stamps, until the
store base is re-measured with `lr` printed. That is the next number, and the
probe needs `lr` in its stamp at the store sites (`r0`–`r3`, `r5`, `r8`, `r11`
and `lr` are now printed; `r4`/`r1`, the indices, are not).

### Corrected stamp: each store site printed with its own base and index

The probe now prints `r1`, `r4`, `lr` and, at the two store sites, the base and
index the decoded instruction actually uses (`lr`/`r1` at `0x08076adc`,
`r11`/`r4` at `0x08076a98`). Measured at the fixed 900 M budget:

```
0x08076adc  entry 1  storebase=08aedb58 storeidx=00000001  (r8=08a125d3)
0x08076adc  entry 2  storebase=08aedb58 storeidx=00000002
0x08076a98  entry 1  storebase=08aedb61 storeidx=00000000  (r4=0)
stop: instruction limit 900003854 reached, pcwatch=2
stop: instruction limit 900003244 reached, pcwatch=1
```

So the interrupt stamps **two byte arrays in one object**: one at `0x08aedb58`
(`lr`, earlier loop, index `r4`), one at `0x08aedb61` (`r11`, the endpoint loop,
index `r1`) — the second is exactly nine bytes above the first, which is why
`r11` looked like a stray pointer. Both are far from the poll's record array at
`0x089d8b1c`, and the poll's records at `+17`/`+20` are therefore not these
bytes.

The corrected measurement settles the register lane, and it still says the
poll's two flag bytes have a different writer than either store here. The next
number is the one that was owed two passes ago and is still owed: `VPOD_WATCH`
on `0x089d8b1c + 17` and `+ 20` across the array, to name that writer. Nothing
in the machine has been changed on the strength of an unmeasured root cause.

### `VPOD_WATCH` does not exist on the production machine, so the silence was the instrument

The watch on `0x089d8b2d`/`0x089d8b30` printed nothing at all. The cause is in the
source, not the guest: `VPOD_WATCH` is parsed only by `classic.c`
(`watch_load()`, `VPOD_WATCH=0xADDR[,0xADDR...]`, up to eight addresses, logging
the pc, width and value of every read and write). The production runner that
boots the retail firmware — `s5l8702.c` and `machine.c` — has no such probe, so
the variable is **silently ignored** there and a run with it set is identical to
a run without it.

That is why the value form did not help: no form works on this machine. The
measured absence of output was therefore an absence of instrument, not of
accesses, and no conclusion about the poll's flag bytes follows from it.

Stop pc and counts for the repeat runs at `VPOD_MAX_INSNS=900000000`, stdin from
`/dev/null`, for the record: `st pc=0802dcac` and `stop: instruction limit
900003202 reached` on the watch run, `900003854`/`pcwatch=2` and
`900003244`/`pcwatch=1` on the store-site runs — the same pc and the same counts
as the previous pass.

The next step needs a decision, because a read-watch on the production machine is
an instrument change, which this pass closed: either add a minimal read/write
watch to the production runner (same eight-address form as `classic.c`, zero cost
when unset), or keep the machine unchanged and leave the flag-byte writer
unmeasured.

### The writer is found statically and it never executes: `pcwatch=0` at `0x08289dc8`

All six sites that reference the literal `0x089d8b1c` are now read. Five share a
pool word; the informative one is the function whose pool word sits at
`0x08289de8`:

```
0x08289db8: ldr   r1, [pc, #40]    ; = 0x089d8b1c, the record array base, no index
0x08289dc4: strb  r0, [r1, #19]    ; record[0]+19
0x08289dc8: strb  r0, [r1, #20]    ; record[0]+20  <- the poll's second flag byte
0x08289dcc: str   r0, [r1, #8]     ; record[0]+8
0x08289dd4: strb  r0, [r1, #16]    ; record[0]+16
```

So the code that writes `[0x089d8b1c+20]` exists at **`0x08289dc8`**, with the
base taken straight from the literal (record 0, no index) and the value in `r0`.
A second writer of the same byte family is `0x08289d58: strb r1, [r0, #19]`.

**Measured, same fixed budget, one address per run:**

```
0x08289dc8  stop: instruction limit 900003357 reached, pcwatch=0
0x08289dc4  stop: instruction limit 900000254 reached, pcwatch=0
```

Both runs reach the limit, so the probe is live and the zero is a real count:
**this initialiser never runs in the 900 M boot.** The record array is therefore
written by no executed instruction, `[record+20]` stays 0, and the poll's service
condition `[record+17] == 0 && [record+20] != 0` can never be satisfied - not
because the completion is missed, but because the object the completion would be
recorded in is never set up.

That is a different fault from the six: not a lost signal, but a missing
initialiser. The next question is what the guest waits for before it calls
`0x08289db8` and whether the machine leaves that unmet.

### Correction: `0x08289dc8` is an indexed clear, not the setter

The function containing `0x08289dc8` starts at **`0x08289d90`**, and its body
shows the store is indexed and writes zero:

```
0x08289d90: push  {r4, r5, r6, lr}
0x08289da0: bl    #-1627336        ; setup on [r0,#52]
0x08289dac: bl    #-864            ; = 0x08289a54, returns the record index in r0
0x08289db0: mov   r1, r0
0x08289db4: add   r2, r1, r1, lsl #1
0x08289db8: ldr   r1, [pc, #40]    ; = 0x089d8b1c
0x08289dbc: mov   r0, #0           ; value = 0
0x08289dc0: add   r1, r1, r2, lsl #3   ; base + index*24
0x08289dc4: strb  r0, [r1, #19]
0x08289dc8: strb  r0, [r1, #20]
```

So the previous entry in this file was wrong on one point: the base is **not**
unindexed record 0. The index comes from `0x08289a54`, and the value written is
`r0 = 0`. This function therefore **clears** `[record+20]`; it cannot be the
writer that makes the poll's `[record+20] != 0` true. The setter is still
unlocated, and the `pcwatch=0` measurement stands as the count for the clear
path only.

Two facts are now fixed and usable: the record index for a device object comes
from `0x08289a54(r0=object)`, and the array is `0x089d8b1c + index*24`. The
next search is the setter: a store into `+20` whose value register is not
constant zero, reached from the completion path.

### The setter is found and it does run: `0x08289d58` writes 1 to `[record+19]`, twice

Exhaustive scan of the body for every `str`/`strb`/`strb!` word with a
literal offset of 17 or 20 gives **2092** sites, almost all stack (`rn=r13`)
or other structures. Filtering to the six sites that load the literal
`0x089d8b1c` leaves one that writes a non-zero value, and its body is:

```
0x08289d28: push {r4, r5, r6, lr}
0x08289d34: bl   #-744            ; = 0x08289a54 -> record index in r0
0x08289d38: mov  r6, r0
0x08289d3c: ldr  r0, [r4, #52]
0x08289d44: bl   #-1627308
0x08289d48: ldr  r2, [pc, #16]    ; = 0x089d8b1c
0x08289d4c: add  r0, r6, r6, lsl #1
0x08289d50: add  r0, r2, r0, lsl #3   ; base + index*24
0x08289d54: mov  r1, #1           ; value = 1
0x08289d58: strb r1, [r0, #19]    ; [record+19] = 1
0x08289d5c: pop  {r4, r5, r6, pc}
```

Measured on the fixed budget, one address per run:

```
0x08289d58  entry 1 r0=089d8b64 r1=00000001 r2=089d8b1c r5=00000083 lr=08289d48  pcwatch=2  stop 900003308
0x08289d28  entry 1 r0=0bee87c8 r1=00000083 r3=00000000 lr=08156534               pcwatch=2  stop 900002875
peek 0x089d8b1c = 0x00000002 (record 0, field 0 = 2)
```

`r0 = 0x089d8b64` is `0x089d8b1c + 0x48` = **record 3**, and `r1 = 1` is the
value. So the flag byte the completion sets is **`+19`**, not `+20`, and the
setter runs twice per boot. The clear at `0x08289dc4`/`0x08289dc8` clears `+19`
and `+20` together, which fits a record whose state byte is `+19` and whose
`+20` field is something else.

This corrects the poll predicate as recorded earlier: the pair to read is
`+19` and `+20`, and the "+17" in this file is not supported by any store in
the image. `+20` still has no non-zero writer in the scan, and the guest still
does not leave `0x0828b240`.

### The poll, read from its own instructions: `0x0828b240` is a compare, not a block

```
0x0828b228: add  r0, r5, r5, lsl #1     ; index * 3
0x0828b22c: add  r6, r8, r0, lsl #3     ; r6 = record base + index*24
0x0828b230: ldrb r1, [r6, #17]          ; +17
0x0828b234: cmp  r1, #0
0x0828b238: bne  #52                    ; +17 != 0 -> next record (0x0828b270)
0x0828b23c: ldrb r1, [r6, #20]          ; +20
0x0828b240: cmp  r1, #0                 ; <-- this is the "blocked" pc
0x0828b244: beq  #40                    ; +20 == 0 -> next record
0x0828b248: ldrb r1, [r8, r0, lsl #3]   ; endpoint byte at base + index*24 + 0
0x0828b254: bl   #-1630300              ; the 31-byte OUT transfer
0x0828b258: cmn  r0, #3
0x0828b25c: strbne r9, [r6, #20]        ; on success: [record+20] = r9
0x0828b264: strne  r1, [r6, #8]
0x0828b268: strbne r0, [r6, #16]
```

Read from the instructions, the offsets are **+17** and **+20** after all, and
`0x0828b240` is `cmp r1, #0` on the `+20` byte. The guest is not blocked there:
it is looping over the array and skipping every record whose `+20` is zero. The
earlier statement that the stack "stays at `0x0828b240`" describes the skip
branch, and the poll is the consumer, not the waiter.

The poll also **writes** `+20` itself, at `0x08289d58`'s sibling `0x0828b25c`
(`strbne r9, [r6, #20]`) once a transfer returns something other than `-3`. So
`+20` is a queue byte the poll consumes, and its non-zero producer is on the
requesting side, not the completion side.

Still unlocated: the store that puts a non-zero byte at `+20` before the poll
runs. The literal-offset scan cannot see it, so it is reached through a computed
pointer (add to `record+20`) rather than an immediate offset. That is the next
search, and it is a scan for `add rX, rX, #20` followed by `strb`, not for
`strb [rX, #20]`.

### The enqueue store is not an immediate-offset store: the scan's boundary, in numbers

The corrected poll reads `+17` and `+20` of `base + index*24`, and writes
`+16` and `+20` itself after a transfer. Re-scanning the body for `strb` with
an immediate offset of 17 or 20 gives exactly two sites for `+17`:

```
0x07ffa93c: ldrb r3, [r1, #21]
0x07ffa940: strb r3, [r5, #17]     ; r5 is a copy target, no 0x089d8b1c nearby
0x083de350: strb r0, [r4, #17]     ; r4 is a C++ object, called through [r0,#16]
```

Both belong to unrelated structures: `0x07ffa93c` is a field-by-field copy of
one object into another, and `0x083de350` stores a virtual call's result into a
method receiver. Neither computes `base + index*24`, and neither loads the
literal.

So on the evidence gathered, the only immediate-offset stores that can touch
`+17` or `+20` of the record array are the three known ones - `0x08289d58`
(`+19 = 1`), `0x08289dc8` (`+20 = 0`), and the poll's own `0x0828b25c`
(`+20 = r9`). The store that makes `+20` non-zero for the poll to act on is
therefore a **computed-address** store (`add rX, rX, #20` then `strb`, or a
register-indexed form), and it is still unlocated.

Consequence, stated plainly: with `+20` written only by the poll's own
post-transfer store and the constant-zero clear, the `+20 != 0` gate at
`0x0828b244` can never be satisfied in the shipped path that runs. That is a
property of the guest's own code as measured, not of the machine, and no
device-side repair can make it true without writing the flag - which the rules
forbid. The remaining honest step is to find the computed-address store and
show whether the caller that would reach it executes.

### The enqueue side is found: `0x0828a1cc` submits a record and marks its direction

The computed-address search closed through the getter instead of the offsets.
Scanning the body for every `b`/`bl` whose destination is `0x08289a54` (the
record-index getter) gives **9** call sites, and one of them is the submit
path, which also holds a **seventh** literal site at `0x0828a278` that the
earlier six-site scan missed:

```
0x0828a1cc: push {r3-r11, lr}
0x0828a1e8: bl   #-1948            ; = 0x08289a54 -> record index
0x0828a1ec: cmn  r0, #1
0x0828a1f0: beq  #120              ; index == -1 -> return -1
0x0828a1f4: add  r1, r0, r0, lsl #1
0x0828a1f8: ldr  r0, [pc, #120]    ; = 0x089d8b1c   (pool word at 0x0828a278)
0x0828a1fc: mov  r8, #0
0x0828a200: add  r4, r0, r1, lsl #3 ; record
0x0828a204: strb r8, [r4, #17]     ; +17 = 0
0x0828a208: strb r8, [r4, #18]     ; +18 = 0
0x0828a20c: cmp  r7, #1
0x0828a210: mov  r0, #1
0x0828a214: strbeq r0, [r4, #17]   ; direction 1 -> +17 = 1
0x0828a21c: cmp  r7, #3
0x0828a220: strbeq r0, [r4, #18]   ; direction 3 -> +18 = 1
0x0828a250: bl   #-1629836         ; hand the request down
0x0828a25c: str  r0, [r4, #12]     ; +12 = result
```

So the record's flag bytes are a **direction pair**, not a single pending byte:
`+17` means "this record is busy with direction 1" and `+18` means direction 3.
The poll skips `+17 != 0`, which is exactly the correct behaviour for a record
that the submit path has claimed for the other direction.

That settles which gate is unreal: `+17` is satisfied by *absence* (0 means
free), so the poll's first gate is normal and reachable. The second gate,
`+20 != 0` at `0x0828b244`, has **no writer anywhere in the image** that this
session could find: not an immediate offset, not through the getter, not in the
submit path. `0x0828b25c` writes it only *after* a transfer, and
`0x08289dc8` writes it to zero. On this evidence `+20` is a field the poll
reads but the shipped code never fills, so the 31-byte transfer at
`0x0828b254` cannot be reached and no device-side repair can open it.

### Overturned premise: `0x089d8b1c` is not a 24-byte record array, it holds USB descriptors

The one check that could overturn the report was run: read the shipped image at
the array, guest to file `- 0x08000000 + 0xAF98`, so `0x089d8b1c` is file
offset `0x9e3ab4`. The image is 10,719,044 bytes and its last guest address is
`0x08a2dfac`, so the whole region is loaded content, not `.bss`.

```
rec0 0x089d8b1c f0x9e3ab4 0200000000000000...  +17=00 +19=00 +20=00
rec1 0x089d8b34 f0x9e3acc 0400000000000000...  +17=00 +19=00 +20=00
rec2 0x089d8b4c f0x9e3ae4 8100000000000000...  +17=00 +19=00 +20=00
rec3 0x089d8b64 f0x9e3afc 8300000000000000...  +17=00 +19=00 +20=00
rec4 0x089d8b7c f0x9e3b14 09020000000100c0fa0a06000200000040ff001201000200
rec5 0x089d8b94 f0x9e3b2c 000040ac0500120012010203ff0004040401020304000000
```

Records 0 to 3 hold the words **2, 4, 0x81, 0x83** and nothing else. From
record 4 the bytes are a USB descriptor set: `09 02` is a 9-byte configuration
descriptor, `12 01 00 02` is an 18-byte device descriptor with `bcdUSB 0x0200`,
and `12 01 02 03` in record 5 is a further descriptor.

So `0x089d8b1c` is **not** the poll's record array. It is USB descriptor and
enumeration data that happens to sit where the literal pointed. The 24-byte
stride and the record semantics were an inference built on that literal, and
they are withdrawn.

The poll's base is `r8`, a **runtime** value read into the loop at
`0x0828b22c` (`add r6, r8, r0, lsl #3`); nothing in the loop loads a literal for
it. That is why every scan of `0x089d8b1c` found only readers of unrelated
data, and why no producer for `+20` appeared: the bytes the poll tests live at
`r8 + index*24`, wherever `r8` points at that moment, and an earlier probe in
this file measured `r8 = 0x08a125d3` at a different site.

Consequence: all statements in this file that name `0x089d8b1c + index*24` as
the poll's record array, and the `+17`/`+19`/`+20` flag-byte story built on it,
are withdrawn. The next pass must establish `r8` at `0x0828b228` from a run, not
from a literal.

### The array is confirmed and the waiter is found: four endpoint records, `+19` set, `+20` zero

`VPOD_SAMPLE` is not the instrument for this machine: it is parsed only in
`classic.c`, which is not part of the production build, so it is **silently
dropped** - a sample at `0x08076adc`, a pc that `VPOD_PC_HIT` counts twice,
printed nothing. `VPOD_PC_HIT` is parsed (`cpu.c`, `interp.c`, `s5l8702.c`) and
it stamps `r8`, so it is the instrument that answers this.

**Measured at the poll head, one address per run, fixed budget:**

```
0x0828b228  r4=0bee87c8 r5=00000000 r8=089d8b1c lr=00000000  pcwatch=24  stop 900001688
0x0828b22c  r4=0bee87c8 r5=00000000 r8=089d8b1c              pcwatch=24  stop 900002020
0x0828b230  r4=0bee87c8 r5=00000000 r8=089d8b1c              pcwatch=24  stop 900000028
```

So `r8 = 0x089d8b1c` **is** the base, `r5 = 0` is the index, and the 24-byte
stride holds. The previous pass's "not a record array" is withdrawn: the array
is exactly **4 records**, `0x089d8b1c` to `0x089d8b7c` (4 x 24 = 0x60), and the
descriptor bytes start at `0x089d8b7c` because the array ends there. Byte 0 of
records 0..3 is **0x02, 0x04, 0x81, 0x83** - the four endpoint addresses, which
is what the poll loads at `0x0828b248` to pick the endpoint.

**The real waiter is `0x0828ab6c`, not `0x0828b240`:**

```
0x0828ab70: ldr  r0, [pc, #56]     ; = 0x089d8b1c
0x0828ab78: add  r4, r0, r1, lsl #3
0x0828ab84: ldr  r0, [r4, #4]
0x0828ab88: bl   #-2127644
0x0828ab8c: ldrb r0, [r4, #19]     ; +19  <- the byte 0x08289d58 sets
0x0828ab90: cmp  r0, #0
0x0828ab94: ldrbne r0, [r4, #20]   ; +20
0x0828ab98: cmpne r0, #0
0x0828ab9c: bne  #-32              ; retry while both are non-zero
0x0828aba0: ldr  r0, [r4, #8]
0x0828aba4: str  r0, [r5]          ; out-parameter
```

**Measured, and it is the 31-byte request:**

```
0x0828ab8c  r0=089d8b1c r2=0beea8c0 r3=0000001f r4=089d8b1c r5=0beea8c0 lr=08289eec  pcwatch=2  stop 900001080
peek 0x089d8b74 = 0x01000000   -> record 0, +19 = 0x01
peek 0x089d8b78 = 0x00000000   -> record 0, +20 = 0x00
peek 0x089d8b1c = 0x00000002   -> record 0, byte 0 = endpoint 0x02 (EP2 OUT)
peek 0x089d8b64 = 0x00000083   -> record 3, byte 0 = endpoint 0x83 (EP3 IN)
```

`r3 = 0x1f` is 31, `r4 = 0x089d8b1c` is record 0 (endpoint `0x02`), and
`lr = 0x08289eec` is the caller. So the 31-byte transfer belongs to **record 0,
EP2 OUT**, and its `+19` is already **1** at the end of the run while `+20` is
**0**. The retry condition `+19 != 0 && +20 != 0` is therefore false on the
first test, the loop exits at once, and the wait was never a wait.

That reframes the fault again, and this time with the record named: `+19 = 1`
means the record is marked, `+20 = 0` is the byte the poll needs non-zero before
it will call the transfer at `0x0828b254`, and only record 3's `+19` is written
by `0x08289d58`. No writer of any record's `+20` exists in the image after the
exhaustive literal scan of all **16** pool words that hold `0x089d8b1c`.

### Record ownership: `+19` is written through pointers, `+20` is not written at all

Exit state of the four records, from `VPOD_PEEK` after a 900 M run:

```
rec0 0x089d8b1c  word@+16 = 0x01000000  -> +19 = 0x01   word@+20 = 0x00000000 -> +20 = 0
rec1 0x089d8b34  word@+16 = 0x00000000  -> +19 = 0x00   word@+20 = 0x00000000 -> +20 = 0
rec2 0x089d8b4c  word@+16 = 0x00000000  -> +19 = 0x00   word@+20 = 0x00000000 -> +20 = 0
rec3 0x089d8b64  word@+16 = 0x01000000  -> +19 = 0x01   word@+20 = 0x00000000 -> +20 = 0
```

`0x08289d58` fires twice (`pcwatch=2`) and only ever with `r0 = 0x089d8b64`,
which is record 3. So record 0's `+19 = 1` has **no writer among the sites that
load the literal**, yet it is set. That is direct evidence that record bytes are
written **through a pointer passed in**, which a literal scan cannot see. The
"external producer" question therefore has a real channel, and the earlier
"no writer exists" statement is withdrawn as an artifact of the scan.

**The computed-base check, done properly.** My first `add #20` scan used a mask
that could only match `add r0,r0,#20`, so its "0" was an artifact. With the
correct encoding there are **2478** `add rD,rN,#20` in the image and exactly
**three** in the USB range:

```
0x08289364: add r1, sp, #20      ; stack
0x08289e54: add sp, sp, #20      ; stack epilogue
0x0828af54: add sp, sp, #20      ; stack epilogue
```

All three are stack adjustments, so no `record + 20` base is formed that way.

**Endpoint identity, settled by observation.** At `0x0828ab8c` the 31-byte
request runs with `r3 = 0x0000001f` (31), `r4 = 0x089d8b1c` (record 0) and
`r5 = 0x0beea8c0` (buffer). Record 0's byte 0 is `0x02`. So **the 31-byte
transfer is EP2 OUT, record 0**. Record 3's byte 0 is `0x83`, and record 3 is
the one `0x08289d58` marks with `+19 = 1`, so **EP3 IN is record 3** - the bulk
in record, distinct from the one that carries the 31-byte CBW.

Also worth recording: `0x08289e20` scans the array for a record with
`+19 != 0 && +12 != 0` (`ldrbne r0,[r8,#19]; cmpne r0,#0; ldrne r5,[r8,#12];
cmpne r5,#0; beq`), so `+19` is the "record in use" byte and `+12` its data
pointer. `+20` remains unaccounted for by any store found.

### The transfer does execute, and the gate was never the blocker

A store watch was added to the production build - `VPOD_STORE_WATCH=addr[,...]`
in `interp.c`, printed by `mem_write` so it sees every store, direct or slow,
with the pc that issued it. It replaces the watch that lived only in the model
that is not compiled here.

**Proven to fire before it was trusted**, on an address already known to be
written:

```
VPOD_STORE_WATCH=0x08aedb58
store pc 080fc700 addr 08aedb58 size 1 val 00000000
store pc 0807696c addr 08aedb58 size 1 val 00000001
```

**Pointed at the record bytes** (`+19` and `+20` of records 0 and 3):

```
store pc 08289d58 addr 089d8b2f size 1 val 00000001   ; record 0, +19 = 1
store pc 08289d58 addr 089d8b77 size 1 val 00000001   ; record 3, +19 = 1
store pc 08289e9c addr 089d8b30 size 1 val 00000001   ; record 0, +20 = 1
store pc 0828b25c addr 089d8b30 size 1 val 00000000   ; record 0, +20 = 0
```

So `+20` **is** produced: `0x08289e9c` fills record 0's queue byte with 1, and
the poll consumes it at `0x0828b25c`. And `0x08289d58` writes both records -
its two hits are `r0 = 0x089d8b1c` (record 0) and `r0 = 0x089d8b64` (record 3).
The earlier "no producer exists" conclusion is **withdrawn**; it was a scan
artifact, exactly as suspected.

**And the transfer runs:**

```
0x0828b254  r0=0bef5920 r1=00000002 r2=0bef58f8 r3=20080000 lr=0828b224 r5=00000000 r8=089d8b1c  pcwatch=2
0x0828b25c  r0=fffffffd r1=00000002 r2=00000002                             r8=089d8b1c  pcwatch=2
```

`r1 = 2` is the endpoint byte, `r2 = 0x0bef58f8` the buffer, `r0 = 0x0bef5920`
the handle. The call executes **twice** in 900 M and returns **`r0 = 0xfffffffd`
(-3)**, so the poll takes its retry path and the request never completes.

That moves the fault from the queue to the transfer result: EP2 OUT is issued
and answered `-3`. The next target is the routine at `0x0828b254`'s callee and
what `-3` means there - busy, NAK or no room - and whether the model's DWC2
endpoint state is what makes it say so.
