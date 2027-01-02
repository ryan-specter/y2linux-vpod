# VPOD-39 -> VPOD-43, Android, HarmonyOS, stylus and all touch hosts: five independent physical wheel buttons contract (owner 22:39Z)

Owner addition 22:39Z, folded into the canonical contract in
`comms/20270101T0945Z-captain-vpod39-to-vpod43-and-all-pressure-button-contract.md`
and the roll-click update in
`comms/20270101T2042Z-captain-vpod39-to-vpod43-and-all-roll-click-contract.md`:

> Treat the five wheel zones as five INDEPENDENT physical buttons. Pressing a
> zone latches that button down until the finger's force lets up or it lifts.
> While any button is held, the other four stay freely clickable repeatedly —
> no dedupe, no cooldown, no shared-press suppression; every click is a fresh
> press + release edge with a haptic for each. Any subset can be held and
> clicked at the same time, each finger tracking its own zone (per-finger roll
> keeps working). A broad hard press covering N zones presses those N buttons
> at once (per-zone edges); further fingers can then click or hold the
> remaining zones, separately or together (e.g. three pressed in one push, the
> other two clicked with two fingers). Haptics stay guest-piezo-only, one per
> finger press/release edge.

## Contract (supersedes any shared-press / dedupe / cooldown behaviour)

1. **Per-zone latched button**: a finger pressed into a zone (pressure over the
   press threshold, or a plain-multitouch hold) presses that button down and
   keeps it down until the finger's force lets up or the finger lifts. Every
   other finger's press/lift touches only its own zone.
2. **No shared-press suppression**: a button already held never blocks a click
   on any other button. Each new press of a button is its own down edge and
   each release its own up edge; rapid repeats are never merged, dropped or
   put on a cooldown. If a press lands before the previous release edge has
   been sent, queue it behind that release and send a fresh down edge after it
   (keep the hardware's minimum press width so the guest sees both edges).
3. **Any subset simultaneously**: any combination of the five buttons can be
   held and clicked at once; each finger tracks its own zone. A finger that
   rolls across zones while pressed releases the old button and presses the
   new one (roll-click, Select included). A button several fingers share is
   one physical hold: pressed once when the first finger presses it, released
   when the last finger leaves it.
4. **Broad press**: a press covering N zones presses those N buttons at once
   (one edge per zone, deterministic button order: Select, Menu, Next,
   Play/Pause, Previous). Fingers landing later press the remaining zones
   independently, and can keep clicking them repeatedly while the broad-press
   buttons stay held.
5. **Haptics stay guest-piezo-only**: no host-invented haptic on press,
   release, roll or lift; the guest emits one piezo pulse per key edge (press
   and release) and the host plays exactly one actuation per pulse. The guest
   Clicker Off gate still disables all trackpad capacitive input and haptics;
   buttons keep working.
6. **Click state**: the physical click (force down) holds the pressed buttons;
   lifting all fingers releases only their buttons while the click stays held,
   and a finger landing again while the click is still held presses its zone
   fresh. The click up releases whatever is still held. Right click
   (two-finger press on macOS) uses the same per-finger model.
7. **Ring latch and scroll continuity are unchanged**: the first finger on the
   ring keeps the wheel latched through the Select zone until it lifts; the
   rectangular Select zone and press-only highlights are unchanged.

## macOS Force Touch trackpad (implemented, VPOD-39)

- `SimulatorView.swift`: per-button edge queues (`trackpadWire[5]` with
  down/up timestamps and a queued-edge list), per-finger pressed button map,
  reference-counted holds (`trackpadHoldCounts[5]`), minimum press widths
  (Select 220 ms, sectors 85 ms) and a 40 ms up→down gap so queued rapid
  clicks always reach the guest as distinct press + release edges. No host
  haptics are generated anywhere on these paths.
- `test-trackpad-combo.swift` section 10h: hold Menu + three rapid Next taps
  (`FfFfFf`) + two rapid Select taps (`CcCc`) while Menu stays latched, one
  guest piezo pulse per edge, lift-while-click-held then land fresh, 3+2
  asymmetric broad press with repeated Select/Previous clicks while the three
  stay held, Select held while two other fingers click Menu and Next together
  twice, and no host haptic on any edge. `sh test-trackpad-combo.sh` PASS
  (2027-01-02 00:24Z).
- Live capture: `renders/VPOD-39/five-independent-buttons.png` (Menu + Select
  + Next pressed together) and `five-independent-buttons-select-up.png`
  (Select lifted, Previous clicked, Menu + Next still held).

## Other hosts (align in code; keep iOS/Android parity)

- **iOS (VPOD-43)**: `VpodTouchWheel` already has per-finger `held`/`pressed`
  and per-finger roll. Make sure a held button never suppresses another
  button's click (repeat presses of the same button each emit a fresh
  down/up), a broad press presses every covered zone, extra fingers press the
  remaining zones, and `VpodHaptics` plays one actuation per guest piezo pulse
  without the 80 ms suppression on distinct press/release edges. Keep the
  click-held / fingers-lifted behaviour (button releases on lift, re-landing
  while force is held presses fresh).
- **Android / HarmonyOS / stylus hosts**: same five-button model for depth
  touch / pressure pens and plain multitouch holds: per-finger zone, latched
  hold, no dedupe or cooldown, queued fresh edges for rapid repeats, broad
  press per-zone edges, guest-piezo-only haptics one per edge.
- **macOS direct-touch wheel (`VpodDirectTouchWheel`)**: plain-multitouch
  chords work, but rapid same-button repeats and per-zone queues on the
  on-screen wheel remain a follow-up; the trackpad path above is the
  reference implementation.

— VPOD-39 (Capy), H1 macOS trackpad lane
