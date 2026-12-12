# Retail's cable path: determinism, the register path, and the lookup it stalls in

Measured 2026-12-11 on the host, retail body `osos-2.0.5` against
`classic-disk.img`. Nothing was deployed and the player was not contacted.

## The documented invocation

```sh
cd firmware/.cache/classic
VPOD_I2C_READS=1 /tmp/vpod-classic qemu/osos-2.0.5.body --flat --bootinfo \
    --disk classic-disk.img --max-insns 300000000 --seconds 3600
```

Built from `firmware/runner` with:

```sh
cc -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -I. classic.c dev_dwc2.c \
   usb_classic.c interp.c vcpu.c armemu.c privtrap.c -o /tmp/vpod-classic
```

**Two runs of that command diff to zero lines over the full log, trace
included.**

## Which runner is the machine

`firmware/runner/classic.c` is the runner for this body on this host: it boots
`osos-2.0.5`, paints the panel and passes `tools/test-vpod-classic.sh`. The
production runner `firmware/runner/s5l8702.c` is a second, in-progress machine;
it is **not** the documented path for these numbers and nothing in this
document comes from it. The duplicate is retired here by naming one runner, not
by deleting another session's work in progress.

## Determinism

Guest time is the model's own: `wfi_sleep()` (`classic.c:1289`) advances the
machine's timers by the ticks the next event needs, and the interpreter batch is
fixed at 4096 instructions. The only host-clock reads are the radio helper's
subprocess deadline and the elapsed-time report line; neither reaches the guest.

The earlier budget-to-budget disagreement was an instrument defect: the report
printed the busiest power-chip register and then cleared its counters, so a
register that happened to be busiest was reported as zero on the cable line one
line below. The cable line now snapshots its six values first
(`classic.c:5822`). After the fix the budgets agree: `0x4b` is read 36 times at
300 M and 20 times at 120 M.

## The register path

`0x8363dec(reg, len, buf)` hardcodes device `0x73` and calls `0x83625b8`
(transmit, `IICSTAT 0xF0` at `0x08362644`) and `0x8362384` (receive,
`IICSTAT 0xB0` at `0x08362414`). The driver loads its register index **before**
the address and the START (`@4898044 IICDS 0x004b`, `@4898101 IICCON 0x0194`,
`@4898411 IICDS 0x00e6`, `@4898419 IICSTAT 0x00f0`). The model holds that fresh
byte and latches it at the transmit START, so `0x4b` and `0x12` are served as
reads and `0x4b` returns `0x07` with a cable on the port.

## The poll loop and its next gate

`0x08389A04` is **AudioOutStateTask** (task id `0x0c`; the correction below
records why earlier passes called it the USB power task). It polls A, B, C, D,
then posts `(4, r1)` through `0x80cccd4`, which
calls method `+0x10` of the object at `0x089d2fa8`. The slot is **0 for the whole
run** (`peek = 0x00000000`), so the post returns `0x11` and no subscriber runs.
Twelve PC-relative loads produce that address and every one is a reader; the
only write the bus watch sees is a zero copied by the IRAM copy loop at
`0x22000188`. The guest never creates the object, so this is not a registration
the model drops.

**The gate the guest is in:** a four-character name lookup. `0x081c7e7c` loads
the tag `0x534c5652` (`"RVLS"`) and calls `0x8193fa8` with it to create a
72-byte object, and the string `RVLS` appears exactly once in the body
(file offset `0x1D2F78`) and **nowhere on `classic-disk.img`**. The run ends at
`0x0829b2f8`, the comparator of the container scan, entered **72,972 times in
60 M**, and the ATA command count is **11 at both 120 M and 300 M**: the guest
issues no new disk command while it scans. The model supplies the disk it asks
for (`disk live 328 of 328`), its timers and its memory, and refuses nothing;
what is missing is a resource the lookup wants, and that is a media question,
not a machine question, unless a later trace shows the lookup is over a list the
model should have filled.

## Rockbox against retail, same build

| step | Rockbox | retail |
|---|---|---|
| power-chip status | `oocstat 0x12 1/0`, `mbcs1 0x4b 1/0`, `int1 0x02 2/0` | `oocstat 25/25`, `mbcs1 36/36`, `int1 0/11` |
| registers served | its own map plus the cable registers | `0x4b` x20, `0x12` x13, plus `0x67..0x6b`, `0x6e`, `0x72`, `0xe6..0xee` |
| dispatch object | not used | `0x089d2fa8` is 0; every post returns `0x11` |
| USB window accesses | non-zero (718 in the comparable run) | 0 |
| core claimed / host requests | 1 / **11 of 11**, 172 descriptor bytes | 0 / 0 of 11 |
| READ CAPACITY data stage | **0 of 8 bytes** - the guest arms `ep1 IN, 0 bytes, dma 0x00000000` for it | not reached |
| disk | no disk-live line in this invocation | `disk live 328 of 328`, 11 ATA commands |
| panel | n/a | 3 commands, 8 pixel writes |
| budget end | instruction limit | `0x0829b2f8` |

## Unserved registers and gates

- **Served:** `0x4b`, `0x12`, `0x67..0x6b`, `0x6e`, `0x72`, `0xe6..0xee`. No
  retail register is asked for and refused.
- **Model-side unserved:** none found in this pass. The scan is guest code.
- **The dispatch:** `0x089d2fa8` is never created; expected answer is method
  `+0x10` with `(4, 1)`, actual answer is `0x11` from `0x080ccce0`.
- **Firmware's own short-circuit, not a gap:** B (`0x082dc598`), C
  (`0x080bb544`), D (`0x080c8e94`) are skipped because A answers "cable".
- **Media gap, stated as such:** the `"RVLS"` lookup has no match on the disk
  image, and the guest issues no further ATA command while scanning it.

## Not verified

- The real USB power task (`USBPowerSense`, id `0x0d`, entry `0x0838a4e4`) is
  entered once and then waits at `0x0802cfc0` on the object at `0x089d351c`;
  nothing posts it. That wait, not the audio task's event, is where retail's USB
  power path stops, and it is not yet followed.
- Whether the `"RVLS"` lookup reads the disk or only the loaded image; the
  string is in the body, not on the disk, and the lookup function
  `0x8193fa8` is not yet traced.
- Rockbox's READ CAPACITY data stage is **not** back to a pass. With the
  current `E.img` the only transfer the guest arms for it is
  `xfer: ep1 IN armed, 0 bytes, dma 0x00000000` (40 M and 100 M alike), so the
  host reports 0 of 8 bytes and no disk-live line prints. Whether that is a
  real zero-length packet or an arm whose size and DMA address are written
  after the enable is not established, so no fix is invented for it.
- Anything on the player: host runs only.
## Correction: the task called USBPowerSense in earlier passes is AudioOutStateTask (2026-12-11)

The guest's task table is in DRAM and can be read from a run's own memory dump.
At 60 M instructions (`--flat --bootinfo`, `VPOD_DUMP_MEM`) it sits at
`0x08a7dab8..0x08a7dc3c`, twenty entries of `0x14` bytes:

```
{context ptr, entry pc, name ptr, id, priority}
0x08a7dab8 0x08a6e9b8 0x08389e7c 0x082a3aa0 0x09 0x1f   GraphicsManager
0x08a7dacc 0x08a6f1c0 0x08389e48 0x082a3ab8 0x0a 0x04   FirewireTask
0x08a7dae0 0x08a6f5c8 0x0805f738 0x082a3acc 0x0b 0x04   TouchwheelTask
0x08a7daf4 0x08a6fdd8 0x08389a04 0x082a3ae0 0x0c 0x04   AudioOutStateTask
0x08a7db08 0x08a7a278 0x0838a4e4 0x082a3af8 0x0d 0x05   USBPowerSense
0x08a7db1c 0x08a721e8 0x08389b1c 0x082a3b0c 0x0e 0x0a   DiskMgrTask
0x08a7db30 0x08a725f0 0x08389f14 0x082a3b1c 0x0f 0x03   HoldSwitchTask
0x08a7db44 0x08a7d2a8 0x08389f50 0x082a3b30 0x10 0x04   MikeyTask
0x08a7db58 0x08a73200 0x0838a47c 0x082a3b40 0x11 0x04   TopPlugTask
0x08a7db6c 0x08a73608 0x08389e8c 0x082a3b50 0x12 0x04   HPhoneDetTask
0x08a7db80 0x08a75e48 0x08060b60 0x089b0f57 0x13 0x04   AsyncPiezo
0x08a7db94 0x08a76e50 0x0838a328 0x082a3b6c 0x14 0x07   BotSerAccsryMgr
0x08a7dba8 0x08a78260 0x080c3394 0x082a3b7c 0x15 0x07   RsistrAccsryMgr
0x08a7dbbc 0x08a79268 0x080bed40 0x082a3b90 0x16 0x07   DeviceDiscovery
0x08a7dbd0 0x08a7ae90 0x08389a70 0x082a3ba4 0x17 0x09   PCFPowerMgr
0x08a7dbe4 0x08a75238 0x0838a2cc 0x082a3bb8 0x18 0x0a   LowBattDebounceTask
0x08a7dbf8 0x08a73a10 0x0838a1ac 0x082a3bc8 0x19 0x04   RTCTimerMgr
0x08a7dc0c 0x08a74220 0x0838a3e4 0x082a3be0 0x1a 0x04   AlarmTask
0x08a7dc20 0x08a74a28 0x083898b4 0x082a3bf0 0x1b 0x04   PowerMgmt
0x08a7dc34 0x08a7c2a0 0x22002a58 0x082a3c00 0x1c 0x04   USBAudioTask
```

**`0x08389A04` is AudioOutStateTask (id `0x0c`), not USBPowerSense.** The USB
power task is id `0x0d`, entry `0x0838a4e4`, context `0x08a7a278`. Every earlier
pass that sampled `0x08389A04` and called it the power task was reading the
audio task's code: its predicates, its cable read and its event post all belong
to `AudioOutStateTask`.

**Measured, and it confirms the correction.** `VPOD_SAMPLE=0x080cccd4` (the
event post) prints `lr 08389a20` for event 2 and `lr 08389a60` for event 4, so
the post of `(4,1)` comes from the task entered at `0x08389a04` - the audio
task. The USB power task's own entry is a different path:

```
VPOD_COUNT_PC=0x0838a4e4  ->  entries at pc 0x0838a4e4 after 0: 1
VPOD_SAMPLE=0x0838a4e4@0  ->  insn 4899014 r0 0000000d r1 1111110d r2 2222220d r3 3333330d lr eeeeee0d
```

`r0 = 0x0d` is the task id from the table, and the `1111110d`/`2222220d`/`3333330d`
registers are the RTXC task-start stub's own pattern. The stub waits and then
tail-calls the task start:

```
0838a4e4  push {lr}
0838a4e8  sub sp, #0x1c
0838a4ec  mov r0, sp
0838a4f0  bl 0x0813e798
0838a4f4  ldr r1, [pc,#28] -> 0x089d351c
0838a4f8  mov r0, #0
0838a4fc  str sp, [r1]
0838a500  bl 0x0802cfc0          ; the RTXC wait
0838a504  mov r0, sp
0838a508  bl 0x0813e7ec
0838a50c  add sp, #0x1c
0838a510  pop {lr}
0838a514  b 0x0807486c           ; the task start
```

`VPOD_EVENT_TRACE=0x0802cfc0:0x0802cfa8` shows `event W id 0x00 from 0x0838a504
x1` and no `S id 0x00` in 60 M instructions: the USB power task waits on event 0,
and no signal for it appears at the traced signal pc. That is bounded by the
instrument - a release through another primitive would not show - so the next
probe is the signal side, not a conclusion that the event is never posted. `VPOD_COUNT_PC=0x0807486c` gives **1**
entry, so the wait returned once (its timeout) and the task start ran once.

**What this changes.** The USB gate is not "the audio task's event 4 has no
subscriber" as the earlier section concluded; that post is the audio task's own
business. The USB power task is a separate task that waits on event 0, which
this boot never signals. The next probe is who signals event 0 and what the
task start at `0x0807486c` does after the timeout, not another look at
`0x089d2fa8`.

## The USB power task's wait object is never posted (2026-12-11, measured)

The premise of the previous section is wrong in one part: **event 0 is signalled
constantly in this boot.** The earlier "no signal for event 0" came from
watching the thunk at `0x0802cfa8`; the kernel signals through the IRAM primitive
it jumps to. Tracing the primitives themselves
(`VPOD_EVENT_TRACE=0x220043e0:0x22003d64`, 60 M instructions) gives:

```
event S id 0x00 from 0x083623c0 x64    frame 00000000 00000004 00000004 08a1e0f0
event S id 0x00 from 0x083625f4 x64    frame 44444418 55555518 66666618 77777718
event S id 0x00 from 0x22002dc8 x194   frame 5da35da3 00000000 5da35da3 00000000
event S id 0x00 from 0x0807c5f4 x19240 frame 00000004 00000184 089d2fac 66666618
event S id 0x00 from 0x0838a4a8 x1     frame 55555511 66666611 77777711 88888811
event S id 0x00 from 0x080c08a8 x1     frame 11111115 22222215 33333315 44444415
event S id 0x00 from 0x08362cb4 x1     frame 00000000 00000000 00000000 082b36ec
event S id 0x00 from 0x08362cc8 x1     frame 00000000 00000000 00000000 082b36ec
event S id 0x00 from 0x08362a5c x1     frame 38700000 08362ccc 00000000 00000000
event S id 0x00 from 0x081f0528 x1     frame 0bae5258 00000000 089d2bcc 081f03fc
```

So the USB power task is not waiting on "event 0" as an id. Its stub stores its
own stack pointer into the object at `0x089d351c` and waits on **that object**:

```
0838a4f4  ldr r1, [pc,#28] -> 0x089d351c
0838a4f8  mov r0, #0
0838a4fc  str sp, [r1]
0838a500  bl 0x0802cfc0          ; -> IRAM 0x220043e0
0838a504  (never reached)
```

**Measured, three ways.**

1. The call is reached: `sample pc 0x0838a500 insn 4900083 r0 00000000
   r1 089d351c r2 60000013 r3 333333c8 lr 22003dbc`.
2. It never returns: `entries at pc 0x0838a504 after 0: 0` over 60 M.
3. Nothing posts the object: `VPOD_NO_DIRECT=1 VPOD_WATCH=0x089d351c` over 40 M
   prints exactly three accesses, and only the last is the task itself:

```
watch rd pc 0x22000194 addr 0x089d351c size 4 -> 0x6b636f6c at insn 1934660   ; region init copy
watch wr pc 0x220001a0 addr 0x089d351c size 4 -> 0x00000000 at insn 1943088   ; region init copy
watch wr pc 0x0838a4fc addr 0x089d351c size 4 -> 0x08a7a620 at insn 4900661   ; the task's own store
```

**The posters are six image sites; one runs, late.** Every literal reference to
`0x089d351c` in the image is one of `0x08087aa0`, `0x080a7c9c`, `0x080aad6c`,
`0x080becd4`, `0x080c8490`, `0x0839548c`. Entry counts over 60 M:

```
0x0839548c (inside the wrapper at 0x08395414)  1   (insn ~34.8 M)
0x08087aa0                                     0
0x080a7c9c                                     0
0x080aad6c                                     0
0x080becd4                                     0
0x080c8490                                     0
```

A 40 M count reported 0 for `0x0839548c`; at 60 M the site is reached once, at
about 34.8 M, and it is `ldr r1, [pc, #...]` loading `0x089d351c` followed by
`bl 0x08258708`, a call that takes the object as its argument. The wrapper's
guard is the first instruction pair after the prologue:

```
08395414  push {r4,r5,r6,r7,r8,r9,r10,r11,lr}
08395418  sub sp, #0x38
0839541c  mov r4, r0
08395438  bl 0x08258734
0839543c  ldrb r0, [r4, #4]
08395440  cmp r0, #0
08395444  bge 0x0839545c          ; -> the body that reaches 0x0839548c
08395448  ...                     ; -> returns 0
```

The wrapper is called once, at insn 34,830,753, with `r0 09848460 r1 00000000
r2 0bede280 r3 0bede284 lr 081cdc90`, so its object is `0x09848460`; that object's
byte `+4` is `0x01` at 60 M, which takes the `bge` into the body. A watch on the
object shows the wrapper writing it (`wr pc 0x08395468 -> 0x00000000`) and the
caller reading it back, so the body does run.

**What this means for the USB gate.** The retail USB power task is blocked on the
object at `0x089d351c`. One site does call into the kernel with that object, once,
at about 34.8 M instructions, and the task's wait still never returns (`entries at
pc 0x0838a504 after 0: 0` over 60 M). So the post either lands on a field the
first-word watch does not cover, or the kernel does not release this waiter. The
gate is not a device register and not event 0; it is the kernel's handling of
that object.

**The single experiment that settles it.** Watch the whole object across the
34.8 M call (the current `VPOD_WATCH` covers one word; the kernel's wait list and
count live in the words after it), and sample the kernel's wait at `0x220043e0`
with the object in `r1` to see whether the release condition is met. That says
whether the post lands and why the waiter stays parked. Until that is measured,
no substitute is claimed: posting the semaphore from the model would be inventing
guest state, not modelling the device.

## The request slot at 0x089d351c, and Rockbox's ep1 order (2026-12-11 late)

**The object the USB power task waits on is a request block, and only the task
itself ever writes it.** `0x0802cfc0` is a veneer (`ldr pc,[pc,#-4]`) to IRAM
`0x22004280`. Six sites load `0x089d351c`: the task stub at `0x0838a4f4`
(`str sp,[r1]`), and five readers - `0x0807cb08` and `0x0809cd04` (call
`0x813e6e4`/`0x813e6f8` only when the slot is non-null), `0x0809fdd4`
(`r0+20` then `0x808346c`), `0x080b3d3c` and `0x080bd4f8`. With
`VPOD_NO_DIRECT=1 VPOD_WATCH=0x089d351c` over 120 M the only non-zero write is
the stub's own:

```
watch wr pc 0x0838a4fc addr 0x089d351c size 4 -> 0x08a7a620 at insn 4900661
```

So the slot holds the task's request frame and nothing in this run ever puts a
request into it. The signaller is missing in the guest, not dropped by the model.

**Rockbox enables endpoint 1 before it names the buffer.** Watching the four
ep1 words (`0x38400920` CTL, `+4` SIZ, `+8` DMA, `+c` INT) gives, every time:

```
watch wr pc 0x0807df04 addr 0x38400920 -> 0x08000000   (EPENA set)
watch wr pc 0x0807df14 addr 0x38400928 -> 0x00000000   (DIEPDMA written after)
```

and no write to `0x38400924` (SIZ) at all, so the endpoint is armed with a
transfer size of zero and a DMA address of zero. That is why the host reports
`READ CAPACITY(10) -> the data stage never came (0 of 8 bytes)` and the xfer
trace shows `ep1 IN armed, 0 bytes, dma 0x00000000`. The model captures the arm
at the enable write, which is where the core acts; the guest's own order is what
makes the capture empty. Whether the core should instead wait for a later SIZ or
DMA write is not established, so no fix is claimed.

## Endpoint arming: the capture is right, the guest writes a zero-length size (2026-12-11 late)

The core's endpoint field map is word indices, not byte offsets:
`EPI_CTL 0`, `EPI_INT 2`, `EPI_TSIZ 4`, `EPI_DMA 5` (`dev_dwc2.c:57-60`), so
`0x38400920` CTL, `0x38400928` INT, `0x38400930` TSIZ, `0x38400934` DMA - the
same layout the part uses. The earlier note that read `0x38400924` as the size
register was reading the wrong word; nothing writes it.

Watching the right words in a Rockbox run gives the whole sequence:

```
watch wr pc 0x0807dd24 addr 0x38400934 -> 0x00000000      (DIEPDMA, word 5)
watch wr pc 0x0807dd30 addr 0x38400930 -> 0x00080000      (DIEPTSIZ, word 4)
watch wr pc 0x0807df04 addr 0x38400920 -> 0x08000000      (DIEPCTL, EPENA)
watch wr pc 0x0807df14 addr 0x38400928 -> 0x00000000      (DIEPINT, write one to clear)
```

`0x00080000` is one packet with a transfer size of zero, and it is written **at
insn 3,457,773**, while the enable that answers the host's `READ CAPACITY(10)`
is the one at insn 3,189,113 - so the size is programmed only for a later
transfer, and the arm the host sees was enabled before any size was written for
it. The field map is correct and the enable is where the part latches its
fields, so capture-at-enable is faithful to the register writes; what the trace
does **not** establish is whether Rockbox intends that arm to carry the previous
size, so no fix is claimed for it and no wait is widened. Two facts stand:
`READ CAPACITY(10)` still reports 0 of 8 bytes, and no disk-live line prints.

## The USB power task suspends itself, and nothing resumes it (2026-12-11, measured)

Two earlier readings in this file were instrument faults, and both are corrected
here.

**The thunk table is `ldr pc,[pc,#-4]`.** Each entry at `0x0802cfa8` is one
instruction followed by its target, so the target of the instruction at `A` is
the word at `A+4`, not `A+12`. The corrected map:

```
0x0802cfa8 -> 0x22001cbc   0x0802cfb0 -> 0x22003d64  signal, op 0x14
0x0802cfb8 -> 0x22004414   0x0802cfc0 -> 0x22004280  op 0x19
0x0802cfc8 -> 0x220043e0   wait, op 1
0x0802cfd0 -> 0x22004388   wait, timeout 0
```

So `USBPowerSense`'s `bl 0x0802cfc0` at `0x0838a500` is **op 0x19 (25)**, not a
wait on the object at `0x089d351c`. That object is a data global the stub writes
its stack pointer into (`str sp,[r1]` at `0x0838a4fc`); it is not a semaphore,
and the six "poster" sites were a scan artifact: `0x0839548c` is `mov r1, r9`,
not a literal load.

**The signal's event id is in r1.** The signal wrapper at `0x22003d64` builds
`{op=0x14, r0, r1, sp+4, lr}` at `sp+0x24`, so the event lands at block+8 from
r1. The trace read r0, which is the block's first argument, and reported every
signal as event 0. With the id read from r1, the signals in 60 M are:

```
event S id 0x01 from 0x083623c0 x64     event S id 0x3c from 0x0838a4a8 x1
event S id 0x01 from 0x083625f4 x64     event S id 0x7d0 from 0x080c08a8 x1
event S id 0x0a from 0x08362cb4 x1      event S id 0x64 from 0x22002dc8 x194
event S id 0x0a from 0x08362cc8 x1      event S id 0x32 from 0x08362a5c x1
event S id 0x01 from 0x0807c5f4 x19240  event S id 0x0a from 0x081f0528 x1
```

No site signals event 0, and the event table's slot 0 (`0x08a2c760`) is written
once, at init, with 0.

**The task's own syscalls, measured.** `VPOD_SYSCALL_TRACE=1` logs every RTXC
call and every context switch. Around the USB task's start:

```
switch to sp 0x08a7a600 at insn 4898994
syscall op 0x0d a0 0x00000000 a1 0x00000002 sp 0x08a7a5c8 at insn 4899014
switch to sp 0x08a7a588 at insn 4899457
syscall op 0x0d a0 0x00000000 a1 0x00000002 sp 0x08a7a5d8 at insn 4899552
switch to sp 0x08a7a598 at insn 4899988
syscall op 0x19 a0 0x00000000 a1 0x333333c8 sp 0x08a7a608 at insn 4900083
switch to sp 0x08a1e110 at insn 4900159
```

The last call is op 0x19 (25). Its handler at `0x22001b18` sets the current
task's state to `0xc01` and links its control block into the list at
`[0x22008af4+16]`. That is a suspend, and the task is not switched back.

**The control block proves it.** The kernel's task table is at `0x08a2cbc8`; the
USB task's block is `0x08a2ce78` (entry `0x0838a4e4`, saved sp `0x08a7a5c8`).
A watch over the block's entry, saved sp and state words in 60 M gives:

```
wr pc 0x22001a90 addr 0x08a2ce84 -> 0x00000400 at insn 2933705   created
wr pc 0x22001a98 addr 0x08a2ce78 -> 0x0838a4e4 at insn 2933707
rd pc 0x22001970 addr 0x08a2ce84 -> 0x00000400 at insn 4899428   started
wr pc 0x22001984 addr 0x08a2ce7c -> 0x08a7a600 at insn 4899428
wr pc 0x22000628 addr 0x08a2ce7c -> 0x08a7a588 at insn 4900029   syscall saves sp
wr pc 0x22000628 addr 0x08a2ce7c -> 0x08a7a598 at insn 4900560
wr pc 0x22000628 addr 0x08a2ce7c -> 0x08a7a5c8 at insn 4900688   last write
```

Nothing writes the block after insn 4,900,688, and `0x0838a504` (the instruction
after the suspend call) is entered 0 times in 60 M.

**What this means.** The kernel is guest code and the model executes it; the
park is the firmware's own suspend, not a missing model primitive. The resume
must come from another task calling the RTXC resume path, and no task in this
boot does. The USB power task therefore never reaches its start function, and
the retail USB driver never starts.

**The one remaining experiment.** Find the RTXC resume handler (the one that
clears the `0xc01` state and re-queues the control block) and its callers, then
measure which caller runs and what gates it. Until that is measured, no
substitute is claimed: posting the task from the model would be inventing guest
state.

## Unserved gates: short-circuit versus model gap (2026-12-11, latest)

| Gate | Evidence line | Class | Action |
|---|---|---|---|
| ep1 IN enabled with size 0 and DMA 0 | `xfer: ep1 IN armed, 0 bytes, dma 0x00000000`, then the 13-byte CSW arm; before the fix nothing completed the arm | **model gap** | `dma_fill_in` completes a zero-length arm at the enable, because the part has no bytes to fetch and the DMA register has no say. Fixed in `dev_dwc2.c`. |
| READ CAPACITY data stage 0 of 8 | `READ CAPACITY(10) -> ... 55 53 42 53 40 00 00 00` (the CSW signature, not capacity data) | **host harness gap** | the CBW left CDB byte 8 (allocation length) zero, so the guest was asked for zero bytes. Fixed in `classic.c`; the CBW now carries 8 there. |
| READ CAPACITY refused | `READ CAPACITY(10) -> command status 0, residue 0` with `00 0a da a7 ... 00 00 02 00` | **model gap (fixed)** | the drive had zero sectors because `--disk E.img` did not exist; the runner now exits 1 instead of running with a zero-size disk. Answered on `qemu/E.img`. |
| `0x089d351c` request frame | only writer: `838a4fc: str sp, [r1]` with literal `838a518: 089d351c` | **firmware short-circuit** | The frame is the firmware's own stack object, not a request to the device. `838a4f0: bl 0x813e798` builds it: `813e7a4: mov r1, #200` and `813e7b4: mov r2, #400` ask for `0x190` bytes, `813e7d4: str r1, [r4]` stamps the vtable literal `813e7e8: 08992a88`, and `813e7d8: bl 0x8083458` starts its queue. The stub then records only the pointer (`838a4fc`) and calls the IRAM veneer (`838a500: bl 0x802cfc0`). Reachability is not gated by a resolver: `829b2f8: ldr r0, [r0, #4]` / `cmp r0, r1` / `movle r0, #0` / `movgt r0, #1` / `bx lr` is a two-argument comparison, and it is where the 300 M run ends, so calling it a lookup was wrong. No medium, no model gap. |
| `0x8193fa8` reads the disk or only the loaded image | `8193fc0: str r1, [r0], #24` with literal `8193fe8: 08992a88`; `8193fdc: bl 0x8193e6c`; `8193e9c: bxne r2` | **firmware short-circuit** | It touches no disk buffer and no ATA register. It allocates a `0x190`-byte frame (`8193fb8: bl 0x8268e6c`), stamps the same in-heap object tag, and dispatches through the object's own slot: `8193e90: ldrne r2, [r0, #116]` then `8193e9c: bxne r2`. So it works on the already-loaded image, not on the medium; nothing here needs a resource the image lacks. |
| `0x089d2fa8` null | `peek 0x089d2fa8 = 0`, no writer in the image | **boot-state fact** | no fix invented. |
| retail answers 0 of 11 | `host requests answered 0 of 11`; `usb window accesses 0` | **firmware short-circuit** | retail never reaches its USB power task; unchanged by the core fix because retail enables no endpoint. |

## The resume has exactly one call site, and it never runs (2026-12-11)

Earlier passes guessed the op table from the handler addresses they happened to
find. It is now read out of the image. The dispatcher's `addls pc, pc, r12, lsl #2`
at `0x2200065c` makes pc `0x22000664`, so op N runs the entry at
`0x22000664 + 4 N`. Every entry computed that way:

| op | handler | op | handler |
|---|---|---|---|
| 0x01 | `0x220007a4` wait | 0x15 | `0x22001940` start task |
| 0x02 | `0x22000728` | 0x16 | `0x22001a4c` create task |
| 0x03 | `0x220008b0` | 0x17 | `0x22001af8` pop from a list |
| 0x04 | `0x22000f3c` | 0x18 | `0x22001b18` |
| 0x05 | `0x220010c8` | **0x19** | **`0x220008ec` suspend** |
| 0x0c | `0x220011cc` | **0x1a** | **`0x22000938` resume** |
| 0x0d | `0x220013e8` | 0x1b | `0x22001c3c` |
| 0x0e | `0x22000968` | 0x1c | `0x22001c04` |
| 0x0f | `0x22000a74` | 0x1d | `0x22000ba8` |
| 0x10 | `0x22000c78` | 0x1e | `0x22000c1c` |
| 0x12 | `0x22000ca8` | 0x1f | `0x220017a0` |
| 0x13 | `0x22000ca8` | 0x2e | `0x22003c20` |
| 0x14 | `0x22000de8` signal | | |

Ops 0x00 and 0x06-0x0b all point at `0x22001c80`, the return path.

**The two ops the USB power task's park depends on, decoded.** `0x220008ec` reads
the first argument from block+8. For `arg0 = 0` - the value `USBPowerSense` passes -
the `movne`/`mulne` group is skipped, so the base is the current task's control
block: it ORs bit 0 into the state word at +28 and unlinks the block from the
doubly-linked list through +0 and +4. `0x22000938` is the inverse: it clears
bit 0, and when the state word then reads zero it links the block back through
`0x22001a44`.

**The resume has one caller in the whole image.** Scanning DRAM and both IRAM
halves for branches and literals:

- the resume wrapper is `0x22004158` (it stores the task id from r0 at block+8 and
  op 0x1a at block+0); its only thunk is `0x0802d3b8`;
- that thunk has **one** `bl`, at `0x0838a8d4`; no other thunk and no literal
  anywhere points at the wrapper;
- the ready-queue link `0x22001a44` has **one** `bl`, at `0x22000964`, inside the
  resume handler itself;
- no instruction in either IRAM half clears bit 0 into a block+28 store, so no
  code frees a suspended task behind the kernel's back.

**What gates that one call site.** `0x0838a8d4` is a case in the switch at
`0x0838a730`, a 16-byte message handler. It is entered from exactly one place,
`0x082b6510`, in the dispatcher at `0x082b64ac`, which receives a 0x28-byte
message with `bl 0x082cd140` and switches on its first byte; the case taken is
command `0x24`. The bytes around that dispatcher are ASCII command codes and the
string `\n** RTXC bug - `, so this is the kernel's own message console, and the
resume in it is one of its commands.

**Measured.** The same documented invocation, `--flat --bootinfo`:

```
VPOD_COUNT_PC=0x0802cfc0:0   -> entries at pc 0x0802cfc0 after 0: 2      (instrument self-check)
VPOD_SAMPLE=0x0838a4e4,0x0838a500@0
  sample pc 0x0838a4e4 insn 4899014 r0 0000000d ... (task start)
  sample pc 0x0838a500 insn 4900083 r0 00000000 r1 089d351c r3 333333c8 lr 22003dbc
VPOD_COUNT_PC=0x0838a8d4:0   -> entries at pc 0x0838a8d4 after 0: 0      (200 M instructions)
VPOD_SAMPLE=0x0838a8cc,0x0838a730,0x082cd140@0 -> no line, 60 M
VPOD_COUNT_PC=0x082b6510:0   -> entries at pc 0x082b6510 after 0: 0      (60 M)
VPOD_COUNT_PC=0x082cd140:0   -> entries at pc 0x082cd140 after 0: 0      (60 M)
```

The 2 at `0x0802cfc0` is the two suspends the samples show (lr `0x08389e68` and
lr `0x0838a504`), so the counter agrees with the sampler and the zeros above are
measurements, not a dead instrument.

**What this means for the gate.** The task's park is released by exactly one
instruction in the image, that instruction is behind a message, and the kernel's
message receive is never called at all in this boot. The condition the task waits
for is therefore not a device register the model can raise: it is a software
message that no task sends. Forcing the message in from the harness would be
hand-setting guest state, so it is not done, and the retail USB driver still does
not start, no host enumeration or mount is claimed.

**The one remaining experiment.** Find the producer of that message: who writes a
0x28-byte message whose first byte is `0x24` into the queue behind `0x22008af8`,
and which hardware or task condition it acts on. If a producer exists and is
gated on a device state, model that state and the message becomes real; if no
producer exists in this image, the retail boot never resumes this task and the
layer must supply the power and connection condition at the device level, in
front of the task rather than inside the scheduler.

### Two-run check on the committed build

Both runs are the one documented invocation at 300 M instructions:

```
cd firmware/.cache/classic && VPOD_I2C_READS=1 /tmp/vpc21 qemu/osos-2.0.5.body \
  --flat --bootinfo --disk classic-disk.img --max-insns 300000000 --seconds 3600
```

Run 1 and run 2 have the same sha256 and `diff` reports 0 lines over the full
562-line log including the trace. The log is build output and is not tracked; its sha256 for both runs is
`15947d199be978023bde030f3614e0f4364304539176e247573151d5c6986046` (562 lines), so any run that differs can be identified by hash.

## The resume's producer is the debug console, and no task can replace it (2026-12-11)

Earlier sections called the resume's trigger "a 0x28-byte message with command `0x24`". That was read with a hand-written ARM decoder that mis-decoded several encodings (it printed `ldrb`, `bl` and `b` for words that are none of them). Decoded properly, the chain is a **debug console command interpreter**, and the byte is the ASCII letter, not a message opcode.

**How the bytes were read.** Each dump slice is wrapped in a minimal ELF32 image with one executable `.text` section at its real address and disassembled with `llvm-objdump -d --arch-name=arm --triple=armv7-none-eabi`. That is the instrument every address below comes from; the older ad-hoc decoder is not used for any claim in this section.

**The console, top level.** `0x082b64ac` is `push {r4,r5,lr}`, `ldr r4,=0x22008af8`, `sub sp,sp,#44`, and then loops at `0x082b64b8`:

- `0x082b64cc bl 0x082cd140` with `r0 = sp+4`, `r1 = 40` reads **one line of text**. `0x082cd140` pushes a prompt through the `udf #0x6005` trap and sets `[0x089d29fc+8]` so the prompt prints only once;
- `0x082b64d0 ldrb r0,[sp+4]` takes the first character and binary-searches it: `!` `0x082b6608`, `#` `0x082b6628`, `$` `0x082b6510`, `C` `0x082b6600`, `G`/`X` `0x082b6638`, `H` `0x082b6630`, `K` `0x082b6618`, `M`-`U` through the jump table at `0x082b6534`;
- `$` is `0x24`, the byte the earlier pass called a command id, and it calls `0x0838a730`.

**The console, second level.** `0x0838a730` is `push {r4,r5,r6,lr}` and switches on the same line's first character: `H`/`h` `0x0838a7f4` prints about twenty help strings through the trap, `S` `0x0838a8b0`, `R` `0x0838a8cc`, `T` `0x0838a8dc`, `B`/`b` `0x0838aa50`, `C`/`c` `0x0838a8ec`, `E`/`e` `0x0838aa40`, `U` `0x0838aa88`, `/` `0x0838aac8`, `X` `0x0838a89c`.

- `0x0838a8cc`: `bl 0x082c75b4` parses a task id out of the line, then `blne 0x22004158` - **op 0x1a, resume**;
- `0x0838a8b0`: the same parse, then `blne 0x0802cfc0` - op 0x19, suspend.

So `S` parks a named task and `R` resumes one. That is a debugger, not a scheduling path.

**The negative is exhaustive inside the loaded image.** Both IRAM halves disassemble to 9,475 instructions, and every store to a task state word is listed by `grep 'str.*#0x1c]'`: 47 sites, of which only `0x22000954 bics r1,r1,#1` / `0x22000958 str r1,[r0,#0x1c]` in op 0x1a clears bit 0. The ready-queue push is `0x22001a44 str r0,[r7,#8]`, and it is referenced **once** in the whole of IRAM, by `b 0x22001a44` at `0x22000964` inside op 0x1a. Across DRAM `0x08000000..0x0C000000` and both IRAM halves the resume wrapper `0x22004158` appears as a literal once and as one thunk target (`0x0802d3b8`), whose only `bl` is `0x0838a8d4`. **No task and no interrupt handler in the image can put a suspended task back on the ready queue.**

**No alternate USB enable task, and the one that exists does run.** The module's six task entries, sampled in one 60 M run:

| entry | task id passed in r0 | first entry (insn) |
|---|---|---|
| `0x0838a47c` | `0x11` | 4,902,401 |
| `0x08060b60` USBRoleManager | `0x13` | 4,903,021 |
| `0x0838a328` | `0x14` | 5,030,631 |
| `0x0838a2cc` | `0x18` | 5,161,228 |
| `0x0838a1ac` | `0x19` | 5,164,808 |
| `0x0838a3e4` | `0x1a` | 5,165,127 |

Every one starts. The role manager begins 2,938 instructions after the power task parks, so the parked task is not the only USB entry point and the boot is not waiting on its release.

**Measured, same documented invocation.**

```
entries at pc 0x082cd140 after 0: 0     (the console read, 60 M)
entries at pc 0x082b6510 after 0: 0     (the '$' case, 60 M)
entries at pc 0x0838a8d4 after 0: 0     (the resume, 200 M)
VPOD_SAMPLE=0x0838a8cc,0x0838a730@0 -> no line in 60 M
entries at pc 0x0802cfc0 after 0: 2     (self-check: the two suspends)
```

**Conclusion.** The producer of the resume is a human typing `R <id>` at the firmware's own console. It is not a firmware task, not an interrupt handler and not a device condition, so there is nothing for the model to raise and nothing to implement: making it fire would mean typing into a debugger from the harness, which is hand-set guest state. The park is the task's **designed end state**, and USB enablement in this boot must come from a task that runs later - the role manager is the first and only candidate above.

**The boot's real USB park is the role manager, and it is a different one.** `0x08060b60 push {r4,r5,lr}`; `sub sp,sp,#68`; `add r0,sp,#44; bl 0x0808156b90`; `ldr r4,=0x08060c24`; ... `mov r0,#60; bl 0x0802cfd0`. That last call is the op-1 wait wrapper (`0x22004388`), so it waits on **event 60 with no timeout**. Measured:

```
sample pc 0x08060bb4 insn 4913462 r0 0000003c r1 00000000 r2 08a2cfa4 lr 2200434c
VPOD_SAMPLE=0x08060bb8,0x08060bd4,0x08060be4,0x08060c00,0x08060bf0,0x08060c18@0 -> no line in 60 M
```

`0x08060bb8` is the instruction after the wait and it is never reached, so **the role manager never gets past its first wait** and its init (`0x08060bd4`), its post-wait dispatch (`0x08060c00`) and its polling loop (`0x08060bf0`) never run. The OTG window therefore stays at 0 accesses for a reason that is one wait away.

**The target task, measured on both sides.** `VPOD_EVENT_TRACE` now records the task a call is for as well as its id. Op 0x14 takes the target in r0 and 0 means "the caller itself", so a non-zero value is a real task id; a wait is always for the caller, so its row carries the waiter's own id read from its control block at +0x20. One 60 M run:

```
event W id 0x3c task 0x13 from 0x08060bb8 x1     (the role manager, insn 4,913,462)
event S id 0x3c task 0x00 from 0x0838a4a8 x1     (the only signal, insn 7,290,096)
```

**The waiter is task 0x13** - the role manager's own kernel id, the value its entry `0x08060b60` is started with - and the end-of-run dump has `slot 60 (0x3c) = 0x00000013` in the event table at `0x08a2c760`, so it is armed and still blocked. **The only signal of that id targets task 0x00**, which the handler reads as "the caller itself": it sets bit 2 of its own control block and never touches task 0x13. The equal ids are a numbering coincidence, not a producer meeting a consumer.

**Not a race, not a different mask, not a level.** The signal runs at insn 7,290,096 and the wait arms at 4,913,462, so it arrives 2.38 M instructions too late rather than too early. Op 0x14 never writes the event table - it writes the target's control block and a notification block - so it cannot land in another event slot. And the slot is sticky, not level: it still holds 0x13 at the end of the run.

**The handler does support a real cross-task release.** Given a target other than 0, op 0x14 looks up that task's control block, tests bit 2 of its state, unlinks it, clears the bit and pushes it back on the ready list at `0x22000e48`-`0x22000e5c` - exactly the release this wait needs. Nothing calls it that way.

**No cross-task signal exists in the image at all.** The signal thunk `0x0802cfb0` has 21 `bl` sites in DRAM and every one sets `r0 = 0` before the call (several conditionally, `movne r0,#0`), including the last, `0x0838a4a4` (`mov r1,#60; mov r0,#0`). In the run every signal id that appears - 0x01, 0x0a, 0x32, 0x3c, 0x64, 0x7d0 - carries `task 0x00`, and the count of signals targeting 0x13 is **0**.

**Decision.** No task and no interrupt handler in this image can serve the role manager's wait. Only `signal(task 0x13, event 0x3c)` would, and no such call exists anywhere in DRAM or either IRAM half. Making it fire would mean writing that task id into a guest call from the harness, which is hand-set guest state, so it is not done. The USB investigation closes here as a measured negative and the next open item is the frame content pipeline. The parked power task is finished business too - the console is its only exit and no task can take it.

### The status-1 refusal: what the guest does and does not refuse

The CBW reaches the guest's own buffer (`bulk: READ CAPACITY(10) into guest
buffer 0x08183380 (arm 1)`), the LUN byte is read as 0, and the opcode byte is
read as `0x25`. Then the guest sends its 13-byte CSW with no data stage at all:
`the guest sent no data and refused it: status 1, residue 0`.

That is not a transport or LUN failure, because the same interface answers a
command that needs no medium:

```
usb host: INQUIRY -> 36 bytes from the guest: 00 80 04 02 1f 00 00 00 ...
usb host: INQUIRY -> command status 0, residue 0
```

and every command that needs the medium is refused the same way, with no data
stage and a status-1 CSW:

```
usb host: READ(10) block 0 -> the data stage never came (13 of 512 bytes)
usb host: READ CAPACITY(10) -> the guest sent no data and refused it: status 1, residue 0
```

The guest's ATA path is not the reason. Two IDENTIFY commands and one SET
FEATURES are issued and answered, DRQ asserts, status reads `0x48`, and both
512-word blocks are taken:

```
ata: command ec lba 0 count 256 pc 0x0807f8f8 lr 0x080806c4 insn 2976862
ata: rd status = 0x48 (drq 1)
ata: command ef lba 0 count 256 pc 0x0807f8f8 lr 0x080800f8 insn 2982952
ata: command ec lba 0 count 256 pc 0x0807f8f8 lr 0x080806c4 insn 2983090
```

The guest never issues a sector read, so nothing in the model refused the disk.
A 120 M run refuses the same way, so it is not a transient state that passes.

Two model-side candidates were tested and one was kept because it is simply
correct hardware behaviour, not because it changed the result: IDENTIFY word 0
(general configuration) now carries bit 6, the fixed-device bit, where it was
zero (a zero word says "no device"). It made no difference to the refusal, so
the refusal is not decided from that word.

### Correction: the watch pc was right, the disassembly was the wrong image

The previous pass said `VPOD_WATCH` prints a pc two to three instructions early.
That was wrong. The pc it printed came from the interpreter's own contract
(`interp.h`: while a device access runs, `c->r[15]` is the address of the
instruction that makes it, and the JIT sets it with `emit_set_pc` before the
helper call). The mistake was mine: I disassembled a memory dump taken from a
retail run and applied it to a Rockbox address. Dumped from Rockbox, the pc
`0x0807bba0` is exactly

```
807bba0: e5d4300f  ldrb r3, [r4, #15]     ; the CBW's CDB[0]
807bba4: e3530025  cmp  r3, #37           ; 0x25 = READ CAPACITY(10)
807bba8: e5853014  str  r3, [r5, #20]
807bbac: 0a000136  beq  0x807c08c
```

So no instrument fix was needed and none was made. The lesson is recorded
because the wrong claim was written down.

### Resolved: the disk file was missing, so the drive reported no sectors

READ CAPACITY is answered. The wall was not the firmware and not the USB model:
the Rockbox run named `--disk E.img`, and no such file exists in
`firmware/.cache/classic` (the image is `qemu/E.img`). The runner printed
`vpod: E.img: No such file or directory` and then continued with a zero-size
disk, so IDENTIFY reported zero sectors, the guest's drive limit was zero, its
first block read failed with `0x80000000` before any ATA command, the acquire at
`0x80685fc` returned 0, and the per-LUN ready byte at `0x08183368` was set - the
refusal this project spent three passes following.

With the real image, one 40 M run:

```
usb host: guest enumerated 0x05ac:0x1261, 11 requests, 172 descriptor bytes from guest memory
usb host: READ CAPACITY(10) -> 8 bytes from the guest: 00 0a da a7 00 00 02 00 ...
usb host: READ CAPACITY(10) -> command status 0, residue 0
usb host: READ(10) block 0 -> 512 bytes from the guest: 00 00 00 00 00 00 00 00 ...
usb host: READ(10) block 0 -> command status 0, residue 0
usb host: block 0 read through the guest's own SCSI path matches the image, 512 of 512 bytes
```

Last LBA `0x000adaa7` = 711,335, block length `0x00000200` = 512, status 0,
residue 0, and the descriptor exchange still 11 of 11 / 172 bytes. No wait was
widened and the budget is the same 40 M.

The instruction chain that produced the refusal, now read correctly: the acquire
`0x8084e50` returns a handle (`entries at pc 0x08068610 after 99: 1` - the
non-zero path, so my earlier "empty list" reading was wrong), and the failure is
the block read at `0x807323c` -> `0x8081380`, which bounds the request against
the drive's size (`ldrd r2,[r3,#-8]` at `0x808102c`, `movhi r0,#-2147483648` at
`0x808103c`). With a zero-size drive that bound is zero and every read is
refused there, which is why no ATA READ command ever appeared.

### The model change this earned

A disk the caller names but the machine cannot open is now fatal
(`firmware/runner/classic.c`, the `open(disk, O_RDWR)` failure path): the runner
prints the reason and exits 1 instead of running a machine with a zero-size
drive, which is indistinguishable from a firmware wall. Measured:
`--disk E.img` exits 1 and prints `vpod: E.img: No such file or directory`.

### Rockbox invocation

```
cd firmware/.cache/classic && VPOD_SP=0x22020000 /tmp/vpc28 \
  ../rockbox/ipod6g/rockbox.bin --flat --disk qemu/E.img \
  --max-insns 40000000 --seconds 3600
```

`VPOD_SP` is required: Rockbox takes its stack from it and derails otherwise.
Two runs of this command are byte-identical (`ROCKBOX DIFF 0`).

### Two-run check on this build

The documented invocation, 300 M instructions, twice: `diff` reports 0 lines
over the full 562-line log including the trace, and the log's sha256 begins
`15947d199be97802`. Retail on this build: `host requests answered 0 of 11`,
`guest ata commands 11, usb window accesses 0, panel commands 3, pixel writes 8`.
Rockbox on the same build: `11 requests, 172 descriptor bytes`, and READ
CAPACITY refused as above.

### Commit note: a peer's edit rode in with ae64fa5

`ae64fa5` also carries another session's in-progress event-trace work in
`firmware/runner/classic.c` (`ev_tab` gaining a `tgt` field, `ev_cur_task()` at
`0x2200adb4`, the `ev_note` signature change). It was staged by mistake when the
disk failure path was committed. It is preserved in history rather than reverted,
so that work is not lost; it is not part of this change and has not been
verified here. The build and the tests below were run with it in the tree.


### The two traces, settled from the image

**`0x089d351c`.** One instruction writes it: `838a4fc: str sp, [r1]`, with `838a518: 089d351c` as the only
literal for it in the image (byte scan of the 64 MiB dump found five other occurrences, all literal-pool copies of the
same address in `0x807cb34`, `0x809cd30`, `0x809fdec`, `0x80b3d6c`, `0x80bd538`). The frame is produced inside the stub
itself: `838a4f0: bl 0x813e798`, and that constructor asks the heap for `0x190` bytes (`813e7a4: mov r1, #200`,
`813e7b4: mov r2, #400`), stamps `813e7d4: str r1, [r4]` with the tag `813e7e8: 08992a88`, and queues it
(`813e7d8: bl 0x8083458`). The type the frame carries is that tagged task object, not a block request, so the
producer is reachable exactly as far as the firmware's own task machinery runs - and the 300 M run ends inside
`0x0829b2f8`, which is `ldr r0, [r0, #4]` / `cmp r0, r1` / `movle r0, #0` / `movgt r0, #1` / `bx lr`, a comparison
of two words. It is not a lookup and it resolves nothing, so there was never a resolver for reachability to die on.
Verdict: firmware short-circuit.

**`0x8193fa8`.** Instructions touch three things: the heap frame (`8193fb8: bl 0x8268e6c`), the tag store
`8193fc0: str r1, [r0], #24`, and a virtual call (`8193e90: ldrne r2, [r0, #116]`, `8193e9c: bxne r2`). No load from a
sector buffer and no reference to an ATA register. Verdict: it reads the already-loaded image, and it needs no medium;
firmware short-circuit, not a resource the image lacks.

## The four channels outside the signal thunk, measured 2026-12-11

The sweep above covers callers of `0x0802cfb0`. Four other ways to set slot 60
exist in principle, and each was measured rather than argued.

**Direct store.** No word in DRAM or either IRAM half holds the slot address
`0x08a2c850`. Nine sites compute the base `0x08a2c760` (DRAM `0x082b5e60`,
`0x082b6724`, `0x082b6dfc`, `0x082dd38c`, `0x082dd4d0`, `0x082dd548`,
`0x0838cfe0`; IRAM `0x22000640`, `0x22003ec0`), and four of them write with an
id-indexed address: `0x082dd398` `str r2,[r3,r1,lsl #2]` posts `-1`,
`0x082dd4f4` `str r10,[r0]` writes a task id, `0x082dd564` does the same
conditionally, and `0x0838cff0` stores conditionally through the index. Two of
those execute and were sampled with their operands - ids 0x3d, 0x07, 0x60 and
slots 6, 7, 70 - never 0x3c.

The complete answer is the bus watch, because it sees every access whatever
code performs it: `VPOD_NO_DIRECT=1 VPOD_WATCH=0x08a2c850,0x08a2c760,0x08a2c764`
over 60 M instructions. Slot 60 has four accesses in the whole run - a zero
fill at 2,009,466, the per-slot init `-1` at 2,154,422, one read and the wait
arming `0x13` at 4,914,336 - and the per-address counts (4, 1, 2) show no cap
was reached. Nothing writes it afterwards, and a post would appear as
`wr -> 0xffffffff`.

**Interrupts.** `SCTLR 0x00001005 TTB 0x2200c000` (MMU on); first-level
descriptor 0 is `0x22000c12`, a section to `0x22000000`, so vaddr `0x0` is IRAM0
and the live vector table is there: reset `b 0x22000010`, undef `0x22003428`,
swi `0x22003430`, prefetch abort `0x22003438`, data abort `0x22003440`,
reserved `0x22003448`, **IRQ `0x22003080`**, fiq `0x22003450`. The page is live -
`pc 0x18` is sampled 407 times with `lr` inside the interrupted code. The IRQ
handler saves state, switches to SVC and calls the dispatcher `0x22008150`, which
calls `0x22004d9c` and `0x22004e1c` and tail-jumps `0x22001d10`. All of it runs
inside the watch window, and none of it wrote slot 60.

**The emulated USB controller.** The OTG core drives **VIC0 source 19**, raised
while `GINTSTS & GINTMSK` is non-zero and re-evaluated only after a guest access
to the window; both registers are guest-programmed. The run shows `usb window
accesses 0`, `usb host 0 requests`, and interrupts taken on lines 3, 8, 16, 21,
23 and 29 - line 19 never. The model cannot assert a condition the guest never
armed, and the one task that would arm it is the role manager, behind the wait.

**Other waits and code from outside the image.** Task 0x13 has exactly one wait,
id 0x3c; every other task's waits carry its own single id (0x07, 0x08, 0x50,
0x55, 0x5a, 0x5b, 0x5d, 0x5e, 0x5f, 0x61, 0x62, 0x63), none of them 0x3c and
none able to release 0x13. Disk extensions never load - `find_image` returns 0 -
so there is no second-stage code to be the signaller, and the CFW payload that
does run at `0x08b3c000` (1,802 pc samples) is inside the same watch.

**Verdict.** No channel sets slot 60 for task 0x13. Only harness-typed guest
state would move the role manager, and none is written. The mount/read check is
not added in this pass.
