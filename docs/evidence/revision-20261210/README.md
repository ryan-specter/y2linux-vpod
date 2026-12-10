# RevisionOS on the player, 2026-12-10

Two purposes: get the RevisionOS guest (the reprise body,
`/data/podium/guest/classic/reprise.bin`) drawing and navigable on the player
through the real input path, and record what its right-hand pane and our
presenter do while it is navigated.

## How the run was made

```
ssh root@192.168.1.83
  cat /data/podium/LOCK                     # free; taken for the pass
  printf reprise > /data/podium/mode
  /etc/init.d/S90conduit stop
  setsid /usr/bin/iridium-testkeys /run/iridium/keys   # virtual keypad, evdev path
  setsid /etc/init.d/S90conduit start
```

`iridium-testkeys` creates a uinput keypad **before** the front end starts, so
every key below arrived as a real `/dev/input` event, not through the guest
FIFO. Keys are written as `down ` (with a trailing space, which is what ends a
word) and turns are 2 s apart.

## What the run showed

| Step | Panel | File |
| --- | --- | --- |
| Boot with no input | the Classic main menu: Music, Videos, Photos, Podcasts, Extras, Settings, Shuffle Songs, right pane "No Music" | `menu-main.png` |
| Five `down` | Photos selected | `pane-photos-white.png` |
| Two `down` + `enter` | Extras: Clocks, Calendars, Contacts, Alarms, Games, Apps, Notes, Screen Lock, Stopwatch | `extras-list.png` |
| `menu`, five `down` | Settings selected, right pane "iPod / 229 MB Free" | `pane-settings-status.png` |
| `enter` | Settings list: About, Shuffle, Repeat, Main Menu, Music Menu, Volume Limit, Backlight, Brightness, **Wi-Fi** | `settings-list-wifi-row.png` |

`menu-main.png` has md5
`9a9c4a3a53b7049dd75ada21c7b775c6`, byte-identical to
`../classic-20261208/reprise-main-menu.png`. The guest drew the same
screen on the panel in both sessions.

**The guest does draw without any input**, in about 35 s of guest time, when the
conduit starts it. The earlier pass's "32,193 empty frames" was a run the conduit
had restarted in a loop, not a property of the guest.

**The Wi-Fi row is already in the Settings list.** It comes from the
`.rvx` extension set on the data volume, so the added menu this feature needs is
already present; nothing has to be added to reach it.

## The right pane

Every capture above shows the pane redrawing with the item: the music note on
Music, a blank white pane on Photos (no artwork, no placeholder), the podcast
figure, the shuffle arrows with "Shuffle Entire Music Library", the iPod status
with the free-space bar on Settings. The pane is therefore drawn by the guest per
selection, not by our front end.

## Present cost, same run

The front end logged `present: totals frames=212 gpu=0 avg_latency_us=16067
avg_cpu_us=8517` and, on a second start, `frames=34 gpu=0 avg_latency_us=16302
avg_cpu_us=8587`. Every presented frame went through the CPU scaler at a 16 ms
floor, 8.5 ms of it CPU. `gpu: CPU scaler default; PODIUM_GPU=1 selects the Lima
presenter` says the GPU path was not selected.

## The wheel path, traced 2026-12-10

The runner now has a `WHEEL_TRACE=1` instrument (`firmware/runner/s5l8702.c`)
that prints one line per key byte, per emitted packet and per packet the guest
pops. A test runner carrying it was run from `/tmp` (never installed) with the
same image and the same keys, and it showed where a press goes:

| Run | key bytes | packets emitted | packets the guest popped |
| --- | --- | --- | --- |
| 5 keys, 2 s apart | 5 | 30 | 0 |
| 40 keys, 1.2 s apart | 40 | 255 | 53 |

The key lines read `wheel: key e touch=0 queue=0 move=0`, so each byte starts
a gesture, but the emitted packets far exceed what the guest consumes, and
`wheel_emit()` overwrites the oldest entry when its 16-packet FIFO is full. That
is where a press is lost: the guest has not read it yet.

The model also schedules a gesture's steps against the **guest** clock
(`wheel_next_us` from `cpu_guest_time_us()`), and that clock stops while the
guest sleeps: the status line reports `sleep=69776` of `gt=158655` ms. Presses
that arrive during those windows leave a gesture half done, which is the same
loss seen from the other side.

Two shapes were measured and rejected, so no wheel behaviour change is shipped:
- A detent emitted in one burst (6 packets, then 3) made the guest pop packets
  (`12 pops`) while the selection stayed on Music. The source states the
  contract one key must satisfy: 8 ring units = one item, 2 units per packet,
  4 ms apart, lift after. A burst breaks it.
- A deeper FIFO or a wake-before-deliver step would hide the loss rather than
  fix the contract, so neither was taken.

What the next pass must do: deliver each detent at the contract's pace even
while the guest sleeps (so the FIFO is drained or the packets are not emitted
early), and prove 20 down plus 20 up with one row per press. That work is a
model change to the wheel queue, not to the presenter.

## Why the last run put the launcher in front, and what proves the guest in front

Two things had to be right before any multi-press run, and neither was:

- The conduit was still running. It draws its own menu on the panel and takes
  the keys, so the emulator behind it never saw them. With the conduit stopped
  and the emulator started directly, the first press produced a `wheel: key`
  line and moved the selection one row (`wheel-probe-one-row.png`: Music to
  Videos).
- `/run/iridium/keys` was a plain file left by an earlier `printf >`. The key
  injector creates that path with `mkfifo`, so it exited on `File exists` and
  no key device existed. Removing the file before the injector starts is what
  makes the path real; the probe above is the check that it did.

## The wire contract, traced from one press

`wheel-trace.txt` holds the trace: anchor at ring position 0, four 2-unit steps
(2, 4, 6, 8) with the touch bit set, lift at 8 with it clear, and the guest
popped every packet. That is the documented shape, one press per item.

## The 20-press result: still not one row per press

`wheel-20down-01.png` shows Videos, `wheel-20down-04.png` Photos and
`wheel-20down-20.png` Podcasts: 20 presses at 1.2 s moved the selection three
rows, and 20 up brought it back to Music (`wheel-20up-20.png`). Counters for
those 40 presses: 41 keys, 275 packets emitted, 262 popped. The guest reads
the packets and does not scroll for each of them, so a press is lost between
its read and its own list movement.

One variant was measured and rejected: hold every step until the FIFO is empty
so the guest can never see two packets at once. While the guest was busy the
position stopped at 0 and presses piled up in the queue (`pos=0` repeated,
`queue=1`, then `queue=2`); the wheel waited for ever rather than overwriting.
The trace of that is in the same file. The gate in the tree is "a free slot",
not "empty".

So the remaining work is on the guest's own side of the contract: it must be
given one detent at a time at a rate its own poll keeps up with, or the wire
shape must match what it expects when two packets are pending. The presenter
and pane code are untouched; the captured pane frames and the 15.7 ms present
cost in this folder are unchanged.

## The consumers, read out of the running guest (2026-12-10, seventh pass)

A 10 MiB window of the live guest (the whole loaded image) was copied off the
player and every `bl`/`b` into the wheel routines was resolved statically, then
the four consumers were disassembled. All of it is appended to
`guest-wheel-parse.txt`.

**The parse, read in full** (`0x0805f684`, registered as a callback by the wheel
thread at `0x0805f738`):

```
805f6a8  cmp  ip, #0x8000001a      ; pkt & 0xBC0000FF == opcode 0x1A
805f6b4  lsl  ip, r0, #19
805f6b8  tst  r0, #0x40000000      ; touch
805f6bc  lsr  ip, ip, #27          ; five bits: 8-12
805f6c0  str  ip, [r3, #0x20]      ; state->mask = bits 8-12
805f6c8  streq r0,[r3,#4] = 6      ; on release, state->[4] = 6
805f6cc  mvnne ip, #0xfc00         ; 0xFFFF03FF
805f6d0  andne r0, ip, r0, lsr #16 ; high half, masked
805f6d8  orrne r0, r0, #0x40000000 ; touch bit
805f6e0  strne r0, [r3, #0x24]
805f714  mov r0, #7 ; str r0,[r1,#0x14]   ; ack the controller
```

So bits 8-12 of an `0x1A` packet are a **five-bit button mask**, not a wheel
value, and `0x0807443c` compares that field with the previous one
(`state+0x20` against `state+0x18`) and posts button events 3/1/2/4/0 for bits
0/1/2/3/4. There is no ring position in the packet at all.

**Where a turn can come from:** the wheel service `0x08364564` is a five-case
state machine: case 0 polls the buttons (`0x023A`), case 3 sleeps 25, then polls
the position engine `0x08364450` (`0x063A`) and tail-branches into it. Across the
whole image only four sites call it: `0x0805f740` (case 0, the thread's init),
`0x0836052c` (case 2), `0x08360548` (**case 3**, the position poll) and
`0x083605c0` (case 2). Case 3 is reached only from the switch in `0x083604a0`
for states 5 and 6.

**Why the selection still does not move — measured, not guessed.** With a packet
queued and IRQ 23 enabled and asserted, the guest does not service the wheel for
tens of seconds:

```
wheel: irq=0 enable=00000000 status=00000001 t=15093755440
wheel: irq=1 enable=00000001 status=00000001 t=15093758012
wheel: irq=0 enable=00000001 status=00000000 t=15093758164
wheel: irq=1 enable=00000001 status=00000001 t=15094449278   <- stays asserted
wheel: read data c000001a pos=0 t=15141663285               <- about 47 s later
```

**Corrected by the eighth pass — the delivery is fine.** Printing the VIC0 line
23 state that the guest itself programmed, and the hand-off of one detent:

```
wheel: vic23 raw=1 en=1 fiq=0 wfi=0 t=15515971359
wheel: irq=1 enable=00000001 status=00000001 t=15515975945
wheel: read data c000001a pos=6 t=15515976072      (+127 us)
wheel: irq=0 enable=00000001 status=00000000 t=15515976093
irqs: L8=1355 L16=90 L21=45 L23=7
```

The guest enabled line 23 for IRQ (`en=1 fiq=0`), the CPU takes it (`L23` grows),
and the guest reads the packet about 130 us later. The earlier "once per 23-47 s"
reading came from a boot-time window before the menu ran; it was wrong. **The
interrupt controller, the mask and the line are not the blocker**, and nothing in
the wheel model needed changing for delivery.

A right-arrow **button click** sent through the same path behaves the same way:
no `wheel: key` reaction in the frame, no button event in the guest, the packet
stays queued until the next rare service. So the blocker is upstream of the
packet: the guest's wheel task services the controller only rarely and never
enters the position poll (case 3) while a menu is displayed. The packet now
carries the button mask in bits 8-12 with touch in bit 30 — what the parse
reads — and the `0x063A` answer carries the ring position in bits 16-30 for the
moment the guest does poll it.

**This does explain part of the slow-navigation report.** One press produces a
clean detent and a queued packet, and the guest then takes tens of seconds to
service it, so the visible reaction to a turn is late by that amount whatever
the packet contains. That is a scheduling defect in the guest path as emulated
here, not pane drawing. The **flicker** is not explained by it: the two pane
frames either side of a press are byte-identical, and the 15.7 ms present
latency measured earlier still accounts for a frame rate near 64 Hz with the
presenter spending that time whether or not a key arrived; the presenter and the
pane drawing were not modified.

**Exact failing step:** the guest reads and parses every detent and then does
nothing, because it reports a turn only from the `0x063A` engine, and only service
case 3 polls that engine. Find the guest code that moves the driver's state
machine (`0x083604a0`) into states 5 and 6 while a menu is on screen; that is the
one call that turns a delivered detent into a scroll. It is firmware state, not
interrupt delivery, not scheduling of the ISR, and not a packet field.

## The guest's own parser, read out of the running guest (2026-12-10, sixth pass)

Previous passes guessed the packet layout. This pass read it. The running
emulator keeps the guest's DRAM in a shared memory file that is mapped at the
guest's own addresses, so `/proc/<runner>/mem` at `0x08000000` is the guest's
memory: 8 MiB from there was copied off the player during a live run
(`md5 2543cba00bab390cc5ec5f29a6f52828`, later runs differ) and disassembled.
That live image matches `docs/CLASSIC-6G.md` exactly (`ldr r0,[r6,#0x14]` at
`0x08364350`, `str r0,[r5,#0x1c]` at `0x08364514`). The cached
`firmware/.cache/classic/reprise-device.bin` is a different artifact, which is
why the documented addresses did not map onto it; the live dump needs no base
adjustment at all.

The disassembly is kept as `guest-wheel-parse.txt`. The four functions that
matter:

| guest address | what it does |
|---|---|
| `0x08364318` | the transfer the guest starts: writes `+0x14 = 1`, sends the command, waits for `+0x0C` bit 0, reads `+0x18`, then writes `+0x14 = 1` and `+0x10 = <its own timestamp>` |
| `0x083643a4` | engine for command `0x8000023A`; buttons = `(answer << 11) >> 27`, i.e. bits 16-20 |
| `0x08364450` | engine for command `0x8000063A`; value = `(answer << 1) >> 17`, i.e. bits 16-30 |
| `0x0805f684` | the packet parse the wheel thread (`0x0805f738`) calls: opcode check `pkt & 0xBC0000FF == 0x8000001A`, field = `(pkt << 19) >> 27`, i.e. bits 8-12, and `tst r0,#0x40000000` for touch; the `0x8000023A` answer's buttons are `(pkt << 11) >> 27` |

The shift is the point. `lsl 19` then `lsr 27` keeps **five** bits, and they are
bits 8-12, not the absolute ring position: the guest stores the field as the
wheel's value for that packet. Bits 16-30 belong to the `0x063A` answer, and the
low byte is the opcode word the parse compares (`0xBC0000FF` keeps bits 0-7), so
a field anywhere in bits 0-7 changes the opcode and the packet is dropped.

**The parse runs on our packets.** Read from guest memory at `0x089d2b8c`, the
wheel state object the parse writes, before and after one press:

```
before   00000000 00000012 08a72994 00000000 00000006 00000000 00000000 00000000
         00000002 00000000 00000000 00000000 00000000 08a1a330 00000000 00000000
after    00000000 00000012 08a72994 00000000 00000006 00000000 00000000 00000000
         00000004 00000000 40000000 00000000 40000000 08a1a330 00000000 00000000
```

The 5-bit field moved 2 → 4 and `0x40000000` (the touch bit) appears in the
object, so our packet reaches the guest's wheel state machine. The packet now
carries the **step** (2 units) in bits 8-12 with touch in bit 30, four steps plus
a lift per detent, and the `0x063A` answer carries the ring position in bits
16-30.

**Still failing: the selection does not move.** Frames before and after the press
are byte-identical (`9a9c4a3a53b7049dd75ada21c7b775c6`), and over a whole menu
session the guest issues only the boot-time `0x023A` commands (four of them) and
never `0x063A` (`grep -c "wheel: cmd 0000063a"` = 0), so the position answer is
never asked for and the step from the parsed state object to the list scroll is
still not established. That is the exact failing step for the next pass: find
which consumer reads `0x089d2b8c` into a scroll, and what it needs before it asks
for the position. The static list of that object's users is
`0x0805f730`, `0x0805f794`, `0x080744d0`, `0x0807ca04`, `0x080937f8`, `0x080dae7c`;
`0x0807443c` is the button dispatcher that compares the object's `+0x18` and
`+0x20` fields and posts button events.

**Boot reliability is unchanged and is not caused by this work.** A run is only
accepted when `presents` grows past the boot screen. In this pass the same binary
and the same image gave `presents 10`-`11` on some boots and stopped at
`presents 1` on others (parked in the guest's idle loop with `hold=1 wfi=1`);
retrying the identical binary and mode boots to a menu. Every measurement above
is tied to an accepted boot, and each parked attempt was counted, not hidden.

## One clean detent reaches the guest, and the row still does not move (2026-12-10, fifth pass)

Change in the tree this pass: **a press owns its packet stream.** At the start of
a gesture the runner now clears whatever the guest has not read yet
(`wheel_start_gesture`), and a button packet may no longer be emitted while
the guest is touching; the button state is flushed after that gesture's lift
(`wheel_sync_buttons` returns while `wheel_touching`, `s5l8702_wheel_poll`
flushes it after the lift). Wire contract untouched: 2 units per packet, 8 units
per detent, 4 ms apart, lift after the last step, scan handshake unchanged.

The press the guest now receives, on a boot the `presents` test accepted
(`presents 10`) with the Music menu drawn:

```
wheel: drop unread=2 queue=0
wheel: key e touch=1 queue=0 move=8 unread=1
wheel: read data c000001a pos=0 t=13652087682   anchor, touch
wheel: read data c002001a pos=2 t=13652088093
wheel: read data c004001a pos=4 t=13652094728
wheel: read data c006001a pos=6 t=13652099745
wheel: read data c008001a pos=8 t=13652105958
wheel: read data 8008001a pos=8 t=13652111138   lift, touch released
```

Six packets, no stale packet inside the detent, no button packet between the
anchor and the lift, and the whole detent read in 23 ms. Frames before and after
the press are byte-identical (`9a9c4a3a53b7049dd75ada21c7b775c6`):
`wheel-clean-detent-no-move.png`, trace in `wheel-clean-detent-trace.txt`. **The
selection stayed on Music.**

### What was ruled out for the missing row

The guest reads the detent and does not scroll, so the next question is its own
parse of the packet. Four layouts were tried on the player, one boot each, and
every one left the frame hash above unchanged:

| Position field | Result |
|---|---|
| bits 16-23 (the committed layout) | no move |
| bits 8-15 | no move, same frame hash |
| bits 21-27 (the field the controller's own `0x023A` answer uses for buttons) | boot did not reach a menu in that run |
| bits 0-7 | no move, same frame hash |
| position added to the `0x023A` answer, which carried none | no move |

So the ring position field is **not** what the guest's driver reads to scroll,
or it rejects the packet for another reason (opcode, touch semantics, or the
driver not being the one that runs in the menu). That is the open question, and
it is now the only one between this tree and one row per press.

A negative worth recording: RevisionOS boot is flaky on this player. Three of
ten runs this session stopped at `presents 1` with the guest at `pc=0x22003b70`
(`hold=1 wfi=1`), and the same binary booted to a menu on the retry. A run is
only evidence when `presents` grows past the boot screen, which is why every
number above is tied to a boot that did.

### Does the repaired input path explain the slow navigation or the flicker?

No, not for these runs. A press reaches the guest as one clean detent inside
23 ms and the guest reads every packet of it, so the input path is not adding
latency here, and the two frames either side of the press are identical, so the
backdrop did not change state across it. The pane frames already captured
(`pane-photos-white.png`, `pane-settings-status.png` and `pane-shuffle.png`
in this folder) and the 15.7 ms present latency remain the
candidates for the flicker and for the slow navigation: at 15.7 ms per present,
the presenter alone caps the frame rate near 64 Hz and spends that time whether
or not a key arrived. I did not modify the presenter or the pane drawing, and I
did not measure the present path again this pass, so this is an assessment, not
a measurement.

## Both sides of a wheel read, timestamped (2026-12-10, fourth pass)

`WHEEL_TRACE=1` now stamps every guest read of the controller and every change
of our own wheel interrupt line (`wheel: read data|empty … t=<µs>`,
`wheel: irq=<0|1> enable=… status=… t=<µs>`). One probe press on a menu the run
had already proved (`presents 10`):

```
wheel: key e touch=1 queue=0 move=8
wheel: read data c000001a pos=0 t=12376425748
wheel: read data 8000001a pos=2 t=12376427185
wheel: read data c000001a pos=4 t=12376431919
wheel: read data 8000001a pos=6 t=12376435879
wheel: read data c000001a pos=8 t=12376441744
wheel: read c002001a pos=8 t=12376447613
wheel: read c004001a pos=8 t=12379237657   (+2.79 s)
wheel: irq=1 enable=00000001 status=00000001
```

**The read rate is not a guest timer period.** The guest read six times in
22 ms — intervals of 3.0, 1.4, 4.7, 4.0, 5.9 and 5.9 ms — then stopped for
2.79 s. It reads as fast as the controller has something to hand over and then
waits for the receive status and the interrupt, which the trace shows we do
assert (`irq=1`, `enable=00000001`, `status=00000001`). The earlier "2.6 reads a
second" was packet availability, not the guest's own rate.

So the rate is not what stops one press from moving one row: this press got all
six packets inside 22 ms and the selection stayed on Music. What the guest does
with that sequence is where it goes wrong, and the sequence it received is not a
single clean detent: it starts with read packets left over from boot (the same
pairs `c000001a`/`8000001a` appear before the press), and the detent's steps
arrive around them. The next step is to make the first packet the guest reads
after a press be the anchor of that press, with no stale packets and no
`wheel_sync_buttons()` packet between the anchor and the lift, then re-probe.

The two instruments are kept in the tree: they are silent unless `WHEEL_TRACE`
is set and change no behaviour.

## Scan-driven delivery, and the number that decides it (2026-12-10, third pass)

The gesture now starts from the guest's own read of the controller: `wheel_pop()`
produces exactly one packet per read, 4 ms apart, and nothing is ever queued.
Build `c21e8f0da1e39de7dc26028d064015ea`.

Accepted by `presents 10` and a visible menu. Then one probe press:

```
wheel: key e touch=0 queue=1 move=0
wheel: emit c000001a pos=0 touch=1 queue=1     <- the anchor, produced by the read
wheel: pop c000001a pos=0                     <- the guest read once, and stopped
```

The selection stayed on Music. The guest read **one** packet and did not come
back for the next, so the detent never reached it.

**The number that decides this mission.** The guest's wheel task reads the
controller about 2.5 to 3 times a second in this emulator: 6 reads in the ~40 s
of this run, 262 reads in ~100 s of the committed build. A row needs a full
detent (8 ring units) to pass between two of those reads. At 2 units per packet
that is **four guest reads per row**, so the fastest this guest can move is one
row per ~1.4 s — while the proof presses arrive every 1.2 s.

That single number explains both failure shapes seen so far, and they are the
same fact from two sides:

- queue the packets → the guest reads four at once and folds them into one
  sample: presses are lost (committed build, 20 presses → 3 rows).
- deliver one packet per read → nothing is lost and nothing folds, but the guest
  needs four reads per row it cannot afford at this speed: the row does not move
  inside the interval (this run).

So the requirement "one row per press at 1.2 s with 2-unit packets" holds only if
the guest polls the controller at least four times per 1.2 s, i.e. at least
~3.3 times a second — right at the measured rate, with no margin. The next step
is therefore about **guest read rate**, not packet shape: measure the interval
between `wheel: pop` lines when the guest is idle versus scrolling, and find why
its wheel task waits (a timer period, a task priority, or the emulator's own
slice length). The scan-driven producer is written and builds clean; it is not in
the tree because with the current rate it moves nothing.

## The gate, measured both ways (2026-12-10, second pass)

Three builds, same board, same command, same guest, each judged by `presents`
before anything else was believed:

| build | gate on | `presents` | a press |
| --- | --- | --- | --- |
| committed `70e082c` (`34119ef…`) | none (free slot, overwrites) | 10 | moves the selection, folds presses |
| strict drain on every packet (`af57bf1…`) | every packet, lift included | **1** | never reached a menu |
| gate on detent steps only (`fb20d2f…`) | `wheel_move != 0` | 11 | menu up, press **held**, row stayed |

So the lift must never be gated: a held lift leaves the guest in a touch state it
never sees released, and the boot parks on its first frame. With the lift always
delivered the guest boots, and the trace of the first press reads

```
wheel: key e touch=1 queue=0 move=8
wheel: hold pos=0 touch=1 queue=0 move=8 wait=9
```

`wait=9`: nine packets from boot were still unread when the press arrived, and
the guest had popped only 15 all run. The guest does not drain the model's
packet stream at all during boot, so any drain-gated pacing waits and the row
never moves. That is why this gate is not in the tree
(`firmware/runner/s5l8702.c` is back at `70e082c`).

**What the next pass must model instead.** The controller is a scan handshake,
not a FIFO: the guest writes `+0x14` to start a scan, the controller clears that
bit, and `+0x0C` bit 0 reports the result while bit 3 answers a command written
to `+0x04` (`docs/HARDWARE-MAP.md`, `docs/CLASSIC-6G.md`). Answering each scan
the guest starts with **one** packet gives one packet per guest poll by
construction: no queue, no folding, nothing to overwrite, and a scan the guest
does not start simply is not answered.

### Do these reports explain slow navigation and the flicker?

The input path plausibly explains **part of the slow-navigation report**: with
folding, one press can need several detents to move one row, so the wheel feels
unresponsive and uneven. It does not explain the pane flicker: the pane frames
already captured in this folder (`pane-photos-white.png`,
`pane-settings-status.png`, `pane-shuffle.png`) and the measured present cost of
`frames=120 gpu=0 avg_latency_us=15652 avg_cpu_us=8544` are presenter-side, and
no presenter or pane code was touched in this work.

## Why the guest folds presses, and the gate that was not kept

The firmware's wheel task **polls** the controller; it does not take one
interrupt per packet (`docs/CLASSIC-6G.md`, the driver code at DRAM
`0x08364514` reads `0x3C200000`, `+0x04` read for a send, `+0x1C` for the packet,
`+0x14` to start a scan). Two packets waiting when it polls therefore become one
movement sample, which is why 20 presses moved 3 rows even though the guest
popped every packet.

The repair that follows from that was built and run: emit a step only when the
guest has read the previous one, so one detent is one sample, with a
`wheel: hold pos=… wait=N` line whenever the wheel waits. Test binary md5
`f153bb02a34eeade0ddfb67aac40445a`.

Measured on the player, that build **never left the boot screen**: after
266 s of guest time the runner reported `presents 1` and the guest parked at
`0x22003b70` in `wfi`, and a probe press was received (`wheel: key` 1) without
the panel changing. So the strict gate is **not in the tree**; `s5l8702.c` is
back to the committed state at `70e082c`, which delivers input and keeps the
documented wire shape but still folds presses.

Recorded for the next pass, in order:

1. Gate the steps **within** a gesture on the guest's read (one outstanding
   packet), but let the boot's own button packets through unchanged, and require
   a growing `presents` count before trusting a run.
2. Boot first with the committed runner, confirm the menu and `presents` grows,
   then compare the same board with the gated runner.
3. If the gate still parks the boot, the boot's own wheel reads are the thing to
   trace (the `wheel: pop` lines before any key byte).

## The queue repair, written 2026-12-10

`firmware/runner/s5l8702.c` now does two things it did not do before, and both
are needed for the contract above:

- `wheel_room()` gates every gesture step in `s5l8702_wheel_poll()`. A step is
  emitted only when the guest has left a free slot in the 16-word FIFO, so a
  step is never written over an unread packet. The steps stay pending and are
  delivered when the guest pops.
- Each delivered step also advances `wheel_host_gate_us`, a `CLOCK_MONOTONIC`
  deadline. While the guest is in `wfi` its own clock does not move, so the loop
  paces the remaining steps on wall time instead, still one 2-unit step at a
  time, still a lift after the detent. Nothing about the packet shape changed.

State: the runner builds clean with `-Wall -Wextra` (md5
`6f9f047cca7be198782d76d32a10364b` for the test binary). **The on-player proof of
this repair is not captured yet.** The traced binary was deployed to `/tmp` and
started, but the run that followed put the front end in front of the guest: the
six key bytes went to the launcher (it moved its own selection to Rockbox 6G and
took the Enter), and the runner log holds `0` key lines. The earlier trace runs
in this folder came from the same direct-start command, so the trigger is a
front-end state, not the model. The next session must confirm the guest, not the
launcher, is in front (one `wheel: key` line in `runner.log` before the sequence)
and then run 20 down plus 20 up at 1.2 s, then the 2 s and 5 s spacings.

## What was not reached

Input stopped moving the selection partway through the pass. Eight `down` at
1.2 s moved one row, seven at 2.5 s moved two, four at 5 s moved none, while the
front end logged `key: code 108 value 1` and `value 0` for every press. The events
reach the front end and its `runner_key()` writes them to the guest pipe without
error, so the loss is after that point - the model's click-wheel queue is the
suspect, not the guest and not evdev. Because of that, the Wi-Fi row was reached
and captured, but the network list behind it and the password step were not.

## What this proves and what it does not

Proves: RevisionOS boots and draws on the player; its menus are navigable through
the real evdev path; the Settings list carries our Wi-Fi row; the right pane
redraws per selection; the presenter is CPU-scaled at about 16 ms per frame.

Does not prove: anything about the Wi-Fi network list, the Search keyboard, a
typed password, or a joined network. Nothing was deployed or flashed.

## The position field: what makes the guest scroll (2026-12-10, ninth pass)

Reading the parse instruction by instruction settles the packet. An `0x1A` packet
carries **two** fields (guest `0x0805f6b4`..`0x0805f6e8`):

```
805f6b4  lsl  ip, r0, #19
805f6b8  tst  r0, #0x40000000      ; touch
805f6bc  lsr  ip, ip, #27          ; bits 8-12
805f6c0  str  ip, [r3, #0x20]      ; state->buttons = bits 8-12
805f6cc  mvnne ip, #0xfc00         ; 0xFFFF03FF
805f6d0  andne r0, ip, r0, lsr #16 ; bits 16-25 = ring scan position
805f6d8  orrne r0, r0, #0x40000000 ; touch into the stored word
805f6e0  strne r0, [r3, #0x24]     ; state->position
805f6d4  streq r2, [r3, #0x24]     ; on release the position is cleared to 0
```

So bits 16-25 are the ring position and bits 8-12 are the buttons, and a packet
that leaves the position at zero reads as "the ring did not move". That is what
the model did until this pass, and it is why every detent was delivered, read and
then ignored.

The consumer of `state+0x24` is `0x080dae38`, which pops `(time delta, position,
buttons)` and clears the state's "new" byte, and the position goes through
`0x080a7bec`:

```
80a7bec  and  r4, r0, #0x40000000  ; keep touch
80a7bf4  bic  r0, r0, #0x40000000
80a7bf8  rsb  r0, r0, #119         ; 119 - position
80a7bfc  lsl  r0, r0, #3
80a7c00  mov  r1, #3
80a7c04  bl   0x8026690            ; modulo three: a 3-phase ring position
```

and feeds the scroll state machine `0x080a7c14`, whose state byte `+0x44` and
fields `+0x0c/+0x10/+0x48..+0x60` carry the accumulator and the click thresholds.

**Measured on the player, one boot each, 320x240 frames scaled to 480x360, row
index from `tools/panel-row`:**

| scan counts per wire unit | counts per detent | selection row after 1..5 presses | moves |
| --- | --- | --- | --- |
| none (bits 16-25 zero) | 0 | 0 0 0 0 0 0 | 0 of 6 |
| 1 | 8 | 0 0 0 0 0 0 | 0 of 6 |
| 2 | 16 | 0 1 1 2 2 2 | 2 of 5 |
| 3 | 24 | 0 1 1 1 1 1 | 1 of 5 |
| 4 | 32 | 0 1 1 2 2 | 2 of 4 |
| 8 | 64 | 0 0 0 1 1 1 | 1 of 5 |

Frame pair from the accepted boot (`presents 9`, menu drawn):
`scroll/press-00-before.png` row 0 (Music) and `scroll/press-01-one-row.png` row 1
(Videos) differ in the selection row and in the pane, so a detent now reaches the
list; `scroll/press-03-one-row.png` shows row 2 (Photos).

**Exact failing step.** One detent does not yet move exactly one row, because the
guest's own click conversion does not scale with the position delta: 16, 24, 32
and 64 counts per detent all give the same handful of moves, and the moves do not
land on a common lattice (16 and 48 counts at 16/detent; 32 and 96 at 32/detent;
24 alone at 24/detent; 192 at 64/detent). So the state machine at `0x080a7c14`
gates on something other than distance travelled — its `+0x44` state byte and
the `+0x0c/+0x10` time pair, i.e. a velocity or debounce term. Decode those
fields and set the packet's position sequence to whatever that gate accepts; the
wire contract (8 units per detent, 2 per unit, 4 ms apart, one lift) stays as it
is.

**The `0x083604a0` state machine is the standby path, not the menu path.** Its
only callers pass the argument directly: `0x0807b314` (`mov r0,#2` then
`mov r0,#5` around a screen update), `0x080ea26c` (`mov r0,#1` then `#4`),
`0x083603b8` (`#7` then a shutdown call). States 5 and 6 are the only ones that
poll the `0x063A` engine, and they are entered by those two call sites, so a menu
never polls it. The menu takes its turn from the `0x1A` position field above.
That corrects the previous pass's reading, which put the `0x063A` poll on the
menu's critical path.

**Slow navigation and flicker.** Yes for the first: until this pass every detent
was parsed and dropped, so a turn did nothing at all, and the frame pairs above
show the list now responding. The flicker is not explained here: the pane frames
either side of a press are identical when the selection does not move, and the
15.7 ms present latency still bounds the rate near 64 Hz whether or not a key
arrived. The presenter and the pane drawing were not touched.

### The derived rate, and why it is not the committed one (tenth pass)

The phase helper `0x080a7bec` is exact: `((119 - pos) * 8) mod 3`, and since 8 is
2 modulo 3, one scan count is one phase step and three counts make a cycle. A
detent is eight wire units, so the arithmetic says three counts per detent, i.e.
`floor(units * 3 / 8)`, which reads 0, 1, 2, 3 across the four step packets.

Measured on the player at that rate: **the selection did not move once in six
presses** (rows 1 1 1 1 1 1 1 from `tools/panel-row`, trace emitting positions
36, 38, 40, 40, 42, 44, 46, 48). So a click is not one 3-phase cycle as far as
this state machine is concerned, and the phase helper is not the gate. The
committed rate remains the best measured one (two counts per wire unit, sixteen
per detent, two moves in five presses), marked `shortcut:` in the code.

The gate is therefore in `0x080a7c14` itself, which is entered by event type
(`[r0+0x1c] -> [lr+8]` is compared against 1, 2, 4, 8, 16 and 32) and reads
position `+0x24`, byte `+0x44` (state 0..3) and the `+0x0c`/`+0x10` pair as an
accumulator: `r6 = pos * [0x0c] + [lr] + ([0x10] >> 2)`, with `+0x48..+0x60`
holding the threshold table. Decoding that table is the next step.

## USB passthrough (pass 9, newest)

Measured on this computer with the Y2 attached:

- `usb/host-side.txt`: the host lists `05ac:1261 Apple, Inc. iPod Classic`
  with a block device `sdb` of 0 B. That identity is `podium-usbd`'s own disk
  fallback; no guest media is behind it, so nothing can be mounted.
- `usb/bridge-waiting.txt`: `podium-usbd` opened the UDC, saw the cable and
  waited for the guest's `USBCMD.RUN`; after 20 s it logged that the computer
  cannot enumerate.
- `usb/guest-run.txt`: the reprise guest booted to its menu (`presents 10`)
  and kept drawing for the whole run. `usb/guest-menu-with-cable.png` is that
  menu with the cable in; no USB screen appeared.

Two model gaps were found and fixed in `firmware/runner/s5l8702.c`, both
hardware facts the 5G model already had and this one did not: `OOCSTAT` (0x12)
now carries `EXTON2` (bit 2) while external power is present, and `INT3`
(0x03) carries `EXT2ON2R` (bit 4) when a cable is in at boot. After both,
the measured result was unchanged: the guest still sends no `USBCMD.RUN`.

So the gating step is the guest's own power/USB application stage: it does not
act on the cable report, which is the same wall the retail body hits, not a
podcast-facing model gap. Next step is to trace the guest's reads of 0x12/0x03
to see whether its power task polls them at all, and only then to decide which
interrupt line the model must raise.

The Wi-Fi password field masks what it holds: `wifi-password-dots.png` shows
`**` for two typed characters. Both pods passed: the radio binary is deployed
and the field dots as intended; the USB screen is still not captured.

## USB: the cable is read and still ignored (pass 10, superseded by pass 11 below)

The model now reports the cable the way the PMU does, and a new instrument
`VPOD_USB_PLUG_AFTER_MS` plugs it in N host milliseconds after the first PMU
read, which is the order a player sees in use. With the cable in from reset,
and again with it plugged 40 s in, the guest reads `OOCSTAT` (0x12) about once a
second: `e1` before the plug (no external power), `e5` after it (`EXTON2` set).
The plug edge lands in the register, and `MBCS1` (0x4b) reads `03` throughout.

`usb/plug-edge.txt` holds those reads and the bridge's line. After the plug the
bridge still logs only `cable in, waiting for the guest's driver`, and no
`USBCMD.RUN 1` appears: the guest sees the cable, reports it, and does not start
its device controller. Two runs of that build also parked at `presents 1` and
were not used as results; the earlier builds that reached the menu (`presents
10+`) never started the controller either.

Correction (same pass, after review): that run is not a sound negative. In it
`pmu_update_battery()` computed its own cable level and set `MBCS1` = 0x03 and
the `INT3` latch from reset, before `VPOD_USB_PLUG_AFTER_MS` was even parsed, so
the guest was told "cable present" through one register and "no cable" through
`OOCSTAT`. `MBCS1` reading `03` throughout the held-off window is that defect,
not a guest decision. The tree now has one owner for the cable
(`pmu_vbus()`/`pmu_cable_edge()`), parsed before the first battery refresh, and
`INT3` latches only on the reads that carry the cable.

The corrected build (`runner-cable`, md5 `8445533de9d86c67c880b85775748dcd`)
was started on the player with the plug 40 s in, but it did not reach a menu
(`presents 1`), the runner log disappeared, and the bridge stopped: that run is
inconclusive and is not used as evidence either way. So the question the next
pass owns is still open: with all three registers in agreement, does the guest
start its controller on the plug edge, and if not, what does its power task do
with the `EXTON2` answer it receives? The 0 B `sdb` on the computer is the
daemon's fallback presenting an iPod identity with no media; it must not be
left that way.

The Wi-Fi password field shows dots: `wifi-password-dots.png` (`**` for two
typed characters), deployed and verified on the panel.

## PMU cable: one owner, and what the player showed (pass 11, newest)

The cable now has one owner: `pmu_cable_level()` in `firmware/runner/pmu_cable.h`,
a pure function of the clock and the settings, used by `pmu_vbus()` so `MBCS1`
(0x4b), `OOCSTAT` (0x12) and the `INT3` (0x03) `EXT2ON2R` latch cannot disagree.
It is parsed before the first `pmu_update_battery()` and refuses to charge
through a held-off or unplugged cable. `firmware/poc/tests/test-pmu-cable.sh`
compiles and asserts nine cases (hold, plug edge, unplug window, replug,
charging versus on-battery); it passes. `VPOD_USB_UNPLUG_AFTER_MS` and
`VPOD_USB_REPLUG_AFTER_MS` let a run take the cable out and put it back after
boot.

On the player (`runner-replug`, md5 `e903961487c714abceb8baee30479365`), one
accepted boot reached `presents 44` with the menu drawn; the boot before it was
parked at `presents 3` and is not used. The guest polls the PMU about once a
second and the two registers agreed at every read captured: `OOCSTAT e5`
(`EXTON2` set) and `MBCS1 03` (USBPRES|USBOK), with the host charging. The
guest did not read `INT3` (0x03) in any captured sample, so the latch is
unobserved rather than contradicted.

`USBCMD.RUN` never appeared: the bridge logged `cable in, waiting for the
guest's driver` and then stopped, and the computer was never given a device by
the guest. The unplug/replug window at 45 s/60 s was not captured: the PMU
trace stops at its 200-line cap inside the first minute, so those reads are
missing. That specific claim (does a post-boot replug start the controller) is
therefore still unmeasured, not answered; the next pass must trace only value
changes, without a cap, and read the window after the menu is up.

The registers the guest reads are now synthesised from that one level on every
read (`pmu_oocstat()`, `pmu_mbcs1()`, `pmu_int3_edge()` in the same header, so
the test pins the encodings too: 0xe1/0xe5, 0x00/0x03, 0x10), and the battery
ADC's charge state comes from the cable, not the battery. `test-pmu-cable.sh`
now asserts 14 cases and passes.

A later run with the same file but the change-only trace (`runner-pmu2`, md5
`5208e9758d95143fdc725007c2b03ddc`) parked at `presents 1` on all three
attempts, so it produced no window either; the only PMU reads it recorded are
the boot ones (`MBCS1 03`, `OOCSTAT e5`). The post-boot unplug/replug question
is therefore **still unmeasured**; the boot park is the thing that blocks it
(3 of 3 in that run, 1 of 4 in the run before), not the instrument.

Host side: `podium-usb disk on|ipod on` now refuses an image with no size
(`no media in ...; refusing to present a disk with no size`), deployed to the
player and run against a 0-byte file (exit 1). The daemon's fallback therefore
leaves the port without a disk instead of exporting an identity with no media.
The `05ac:1261` / 0 B `sdb` on this computer did **not** disappear when the
player's `y2` gadget was unbound and rebound. That is not enough to attribute it
to another device (the platform daemon can rebind within seconds), so its owner
stays unverified; what is proven is the guard: an empty backing store can no
longer be exported at all.
