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
it and the detent's own eight counts all count. List and Cover Flow screens
still move one item: the wheel-detent hook keeps the remainder and moves one
item per `WHEEL_UNITS` counts. `test-s5l8702` models this and reports `2 counts`
per packet and `4 levels` per volume step. The defaults are `WHEEL_PACKET=2`,
`WHEEL_SETTLE=4`, `WHEEL_UNITS=8`; Rockbox overrides them (4 units, one packet,
no settle) because its driver reads one count per detent.

`SetVolume` is `0x08155d00` (level in r1, capped at 168 when the limit applies,
stored at `[this+0x58]`, sent to the output setter `0x081a66c0`).

**Open:** the player still has to confirm 1 detent = 1 row in Music, Settings and
Cover Flow and a smooth volume bar. The player was offline when the model test
passed.

## The clicker (dev_i2s.c, machine.c)

The click is a tick mixed into the guest's PCM (`dev_i2s.c`, `click_mix`).
Master stays at 0 dB on the host; the guest volume is applied in software before
the tick, so changing volume does not change the click. The tick is fixed at 30%
of full scale on the speaker and about 3% on headphones, and it is silent on
Bluetooth. The Classic front end sends its route (`~s`, `~h`, `~b`) and the
runner gates the tick by that route and by the guest's Clicker mode
(Off/Speaker/Headphones/Both), so a headphone-only or off setting does not
click the speaker.

The `clicker-route` HLE hook at file offset `0x51594` reports the guest's own
routing when a firmware calls it; bare firmware still gets the host route. The
GPIO/PWM the OS pulses for the piezo is still not modelled, so the host tick is
the click source.

## Not verified

None of this was run on the player: the owner turned its Wi-Fi off on
2026-12-12 at about 20:41 to stop remote control.
