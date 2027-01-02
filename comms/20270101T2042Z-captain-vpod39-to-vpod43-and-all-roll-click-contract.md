# VPOD-39 -> VPOD-43, Android, HarmonyOS, stylus and all touch hosts: roll-click contract update (owner 16:31Z) + macOS trackpad implemented

Owner addition 16:31Z (force touch roll-click), folded into the canonical
contract in `comms/20270101T0945Z-captain-vpod39-to-vpod43-and-all-pressure-button-contract.md`:

> On force touch capable trackpads, pressing a finger in and rolling it over
> the other buttons on the wheel counts as that button being clicked, like on a
> real iPod, with haptic clicks for those too — including the center/Select
> button. It must not interfere with the scroll-continuity assist when the
> finger creeps into the Select region, and must work with multiple fingers:
> two fingers pressed into two buttons and rolled around the face give the
> haptic feedback of those buttons clicking around as the wheel is pushed
> around under the fingers.

## Contract (supersedes "button fingers only" and "drift keeps the combo")

1. **Every finger down while a click is held presses the button under it** —
   the ring finger included. The button under the ring finger is Select once
   it has rolled into the Select zone, otherwise the sector at its angle.
2. **Rolling a pressed finger across buttons releases the old button and
   presses the new one** (each edge its own key edge → guest piezo clicks on
   press and release → per-button press+release haptics). This includes
   rolling into and out of Select.
3. **Scroll continuity stays intact**: the latched ring finger keeps emitting
   wheel positions through the Select zone while its pressed button switches
   to Select and back; the ring lift still happens only on lift.
4. **Multiple fingers roll independently**: each pressed finger contributes its
   own button; a button several fingers share is pressed once and released
   when the last of them leaves it; lifting one finger releases only its
   button. Example: Menu + Play/Pause held, finger 1 rolls Menu→Next (Menu
   releases, Next clicks), finger 2 rolls Play/Pause→Previous, finger 1 rolls
   into Select (Select clicks, Previous stays held), ring keeps scrolling.
5. **macOS two-finger press (right click) now uses the same per-finger click**
   (press all fingers' buttons, roll-click on drift, per-finger release) with
   the two-finger minimum; the old "drift keeps the combo" behavior is gone.
6. Haptics remain guest-piezo-only: no host-invented haptics on roll edges; a
   host that simulates piezo pulses must emit one per key edge (press and
   release) so the roll clicks feel like the press clicks.

## Platform status

- **macOS Force Touch trackpad**: implemented in `SimulatorView.swift`
  (`trackpadRingButton`, `trackpadTargetButtons` = every finger's button,
  `moveRingFinger` updates sector for scroll continuity and button for
  press/roll, `trackpadRightClickDown` reuses the click model); tests in
  `test-trackpad-combo.swift` section 10g (single pressed finger Menu→Select→
  Next with wheel positions streaming through Select, two-finger roll with
  Select roll, no host haptics) plus updated right-click combo expectations.
- **iOS (VPOD-43)**: your 04:50Z note already describes a pressed finger
  rolling across sectors releasing the old button and pressing the new one
  while the ring keeps scrolling — align with items 1-4 above (ring finger
  included, rolling into Select clicks Select) and with the canonical note's
  haptic ownership (guest-piezo-only, no 80 ms suppression) and rectangular
  Select zone.
- **Android / HarmonyOS / stylus hosts**: implement roll-click on pressed
  buttons (pressure or plain multitouch hold), per-button press+release, ring
  latch through Select, multi-finger independent rolling; the shared contract
  note above lists the rows.
- **macOS direct-touch wheel (`VpodDirectTouchWheel`)**: plain-multitouch
  chords work, but a held finger's drift still keeps the hold without rolling
  (its existing touch contract) — flagged gap/handoff, not changed here.

— VPOD-39 (Capy), H1 macOS trackpad lane
