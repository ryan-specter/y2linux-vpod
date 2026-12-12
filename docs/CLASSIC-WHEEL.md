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
the volume screen fetches small deltas and its bar creeps. The model sends one
detent as a single 8-count packet (`s5l8702.c`, `WHEEL_UNITS`/`WHEEL_PACKET`),
because list screens measured one row per packet: a 24-count packet also moved
one row but added three volume steps. So every detent reaches the volume screen
as 8 counts at once.

`SetVolume` is `0x08155d00` (level in r1, capped at 168 when the limit applies,
stored at `[this+0x58]`, sent to the output setter `0x081a66c0`). It is called
directly from one site, `0x08155efc`, and sits in the volume object's vtable at
`0x0898f8f4`. How the volume screen scales counts into a level is not traced yet.

**Next change (not made):** keep the first packet of a touch whole, so it clears
the dead zone as now, and send later detents in the same touch as smaller
packets 4 ms apart (the wire rate), so the screen sees the same total in finer
steps. This is safe for lists only if a list moves by accumulated counts and not
once per fetch. Settle that first: trace one list screen's use of the delta, then
check on the player that 1 detent = 1 row in Music, Settings and Cover Flow and
that the volume bar moves in small steps.

## The clicker (dev_i2s.c, machine.c)

Today the click is a 30%-of-full-scale tick mixed into the guest's PCM
(`dev_i2s.c`, `click_mix`). It therefore passes through the host Master volume
and goes wherever the music goes (speaker, headphones, Bluetooth). On the Classic
the front end clicks on every key (`mach_click_host`), because the guest's piezo
is not modelled, so the guest's own Clicker setting is not followed.

What the iPod does: the piezo is a separate transducer at a fixed loudness, driven
by the OS only when its Clicker setting includes the speaker. The setting's
headphone option is a click the OS itself mixes into its audio, which is already
in the guest's PCM.

**Next change (not made):**
1. Find the GPIO or PWM the 2.0.5 OS pulses for its piezo and report it through
   `i2s_click()`, then stop host clicks for that guest. The guest's setting then
   decides.
2. Play the piezo click at a fixed level that does not depend on Master: scale
   the tick by the inverse of the current Master gain, with a cap, or give it a
   mixer path of its own.
3. Send it only to the Y2's speaker. With headphones or Bluetooth active, the
   speaker shares the DAC, so either drop the piezo click or use the Y2's haptic
   motor (`regulator-haptic`) as the tick. That choice is the owner's.

## Not verified

None of this was run on the player: the owner turned its Wi-Fi off on
2026-12-12 at about 20:41 to stop remote control.
