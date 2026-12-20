# Classic click wheel: how the 2.0.5 OS turns packets into movement

Read from the shipped 2.0.5 body (`firmware/guest/classic-2.0.5/reprise.bin`,
file offset = guest address - 0x08000000 + 0xAF98) on 2026-12-12. Statements are
static reads of the code unless marked as measured.

## The decoder (0x08093718)

The wheel interrupt hands each packet to the decoder. Its state lives at
`0x089d2b8c`:

| offset | meaning |
| --- | --- |
| +0x00 | byte: "the UI has been told"; cleared when the UI fetches |
| +0x04 | dead-zone threshold for the current touch, in counts |
| +0x08 | counts held in the dead zone |
| +0x0c | running position total, in counts |
| +0x10 | the UI's "taken" mark |
| +0x14 | number of touch-downs |
| +0x1c / +0x24 | previous / current packet (bit 30 = finger down, low bits = position 0..95) |

- **Touch-down** (bit 30 set now, clear before): taken = total, the dead zone is
  emptied, the touch count goes up, and the UI is woken (`0x0807c9f4`).
- **Lift**: taken = total, dead zone emptied, UI woken.
- **Finger moving**: the delta is wrapped into -72..72 (96 positions per turn).
  While |delta| is below the threshold, it is held in the dead zone. Once the
  held counts pass ±3, the threshold drops to 0 and the held counts are thrown
  away. A delta at or above the threshold and within ±35 is added to the total
  and posts one event (`0x0807c964`); a larger jump is dropped as noise.
- `0x0807c964` carries no magnitude: it stores the time since the previous event
  in a 16-entry ring at `0x08a7dc54`, which acceleration reads.

## What the UI reads (0x080dae38, 0x080d1a78)

`0x080dae38` returns `total - taken` (counts since the last fetch), the current
touch state and the touch count, then sets taken = total. Its only callers are
`0x080d1a78` (the UI's wheel read) and an export wrapper at `0x082bda94`.
`0x080d1a78` adds an acceleration bonus from `0x08279468` when the flag at
`[0x089d3528 + 0x10]` is set. Screens therefore move by **counts**, and the size
of each step is decided by how many counts arrive between two fetches.

## Why the volume bar moves in chunks on the Y2

A real wheel reports the finger every few milliseconds, 1-3 counts at a time, so
the volume screen fetches small deltas and its bar creeps. The model used to send
one detent as a single 8-count packet, and the volume screen doubles each count
into two levels (`0x081ed7a4: lsl r4, r1, #1`), so one detent jumped 16 levels.

**Changed on 2026-12-12 (host-tested, not yet on the player):** a detent is now
four packets of two counts, 4 ms apart, inside one touch. A two-count packet
moves the volume 4 levels, close to the finger's own feed. The first movement
is a four-count settle packet inside the 6-count dead zone, so the OS discards
it and the detent's own eight counts all count. `test-s5l8702` models this and
reports `2 counts` per packet and `4 levels` per volume step. The defaults are
`WHEEL_PACKET=2`, `WHEEL_SETTLE=4`, `WHEEL_UNITS=8`; Rockbox overrides them
(4 units, one packet, no settle) because its driver reads one count per detent.

**Changed on 2026-12-18:** the `wheel-detent` HLE override is gone. The stock
OS `WheelAccumulator` (`0x081b0d4c`) now runs natively, so fast wheel events
raise its multiplier on its own 350 ms interval up to the screen's maximum
(lists use 32). On long lists its returned move count reaches QuickScroll's
gate (`0x0827d958`: `abs(moves) >= 16` and `IsFastTurn`) and the alphabet
letters appear, as on a real Classic. The old hook capped moves at one per
call, so the list never accelerated and QuickScroll could never arm.

`SetVolume` is `0x08155d00` (level in r1, capped at 168 when the limit applies,
stored at `[this+0x58]`, sent to the output setter `0x081a66c0`).

**The fine-angle target (plan A1.8, A1.10):** four 2-count packets still move the
bar 4 levels, not 1. The original wheel reports a finer angle, so the fix is at
the model, not at a divisor: 600 positions per turn in 3-step quanta, polled every
8 ms idle and 4 ms while touched, with a 120 ms hold before acceleration, 2
positions of slop, a 60 ms lift confirm and a 40 ms lift guard, an 80 ms ring
ignore after a button, and buttons admitted up to 100 ms early. A finger on the
ring must set the touch flag without a click. The acceptance is not "feels
right": it is the same unit count as a recorded sweep on a real Classic
(`docs/plan/09-device-map.md` §5, `docs/plan/13-delivery.md` §7).

**Open:** a live list scroll on the player still has to confirm that one pad
change moves one row at every speed. The wheel-direction
test now proves the four zones and the menu row on the player; it prints SKIP
for the volume when the view has no track.

## The clicker (dev_i2s.c, machine.c)

The click is a tick mixed into the guest's PCM (`dev_i2s.c`, `click_mix`).
The guest volume is applied in software before the tick, so changing volume
does not change the click; on every route, Bluetooth included, the front end
leaves the mixer at unity and the runtime does the gain. The tick is a 2.5 ms
decaying 3 kHz click fixed at 8 of 32767 (0.024% of full scale, 6.5% of the
earlier 123 tick) on the speaker, a Bluetooth sink and headphones alike, and
the guest's Clicker mode (Off/Speaker/Headphones/
Both) is the only gate. A speaker-only setting is silent in headphones, a
headphone-only setting is silent on the speaker, and Off is silent everywhere;
Bluetooth, being the only output in use on that route, carries the quiet tick
for Speaker, Headphones and Both, so the output itself never changes the level.
CLICKER=0 and CLICKER_LEVEL remain the development overrides.

## The wheel as a touch surface (2026-12-12)

The stock wheel driver is a spinner: a step key per detent and nothing for a
thumb that lands and lifts in place. The Classic's games read the wheel as a
surface, and the OS's own decoder counts a touch-down (`0x08093718`, state
+0x14) even when the ring does not move. The Y2 controller publishes its
15-pad mask over I2C in its test mode (register 5 = 2), registers 7/8 of the
frame it already answers at register 0; `firmware/poc/iridium-wheel-pad.h`
reads that mask and decodes a position (30 half-pads a turn), rows (eight a
turn, the same rate as the step keys) and a touch, and the front end sends the
touch as `@` and a 0..119 ring position, with `&` for the lift. It does not
also send the pad rows as `e`/`q`: the touch already carries the angle, and a
duplicate key would double the move. The runner ("@" in `wheel_input_msg`)
turns that into the stock touch
packet: bit 30 plus the position, held until the lift or five seconds, so a
game's tap is one touch-down and one lift.

On the player the kernel's `apt32f-wheel` driver owns I2C address `0x51`, so a
plain `I2C_SLAVE` is refused with EBUSY; the source uses `I2C_SLAVE_FORCE` and
reads `0xaa 0x55 ...` from register 0 (`i2cget -y -f 0 0x51 0` returns `0xaa`).
The chip also sleeps when the ring is idle and the kernel wakes it on the touch
interrupt, so opening the bus is not proof that frames will arrive: the front
end logs `pad source open` at start and `pad source live` on the first frame,
and keeps the step keys in charge until then (and again after 3 s without a
frame). Pad events wait for the guest's first frame plus two seconds, the same
boot guard the step keys use.

Unconfirmed on the player: whether the stock firmware keeps its step keys in
test mode (the front end drops them only while the pad source is live, so the
answer cannot cause double input once frames arrive), and the absolute origin
of the 0..119 ring position. The measured pad zones put the top at 0, the Next (right) side at 28, the Play
(bottom) at 60 and the Previous (left) at 92. The runner sends the position
unchanged and scales it to the guest's 96-count ring (raw 22, 73, 0 and 48).
`test-wheel-direction.sh` drives each zone through the real front end and
asserts those guest values, the menu row, and the volume when a track is
present. If a game reads the wrong side, this offset is the thing to check
first.

## Packet cadence on the Y2 (2026-12-19)

The pad path sends **one `@` packet per physical position change**. Earlier
front ends kept a target and sent one packet every 4 ms until the finger's
position caught up; a single pad crossing therefore became a burst of packets
whose timing the stock wheel decoder read as a fast turn, and its acceleration
stepped across several list rows. The front end now sends the current target
immediately on each changed poll, keeps a stationary touch alive with a 100 ms
refresh, and has no catch-up queue. Touch-down sends `&` and one `@`; lift sends
`&` without a touch. `test-emulator-hal` checks that a large pad jump produces
exactly one `@` and that the next poll sends nothing.

The `clicker-route` HLE hook at file offset `0x51594` reports the guest's own
routing when a firmware calls it; bare firmware still gets the host route. The
GPIO/PWM the OS pulses for the piezo is still not modelled, so the host tick is
the click source.

## Not verified

The wheel-direction test ran on the player on 2026-12-13: Next 28/22, Previous
92/73, Menu 0/0, Play 60/48, and the Music row moved down. The volume from the
wheel and the Spore character are still unproven: the test image has no music
track and no Spore Origins.
