# Platform parity and JIT (every prompt, every target)

vPod is one emulator on many targets, not one fork per device.

- **Same features everywhere.** Every feature that works on one target must
  work on every other target where its hardware exists. A target may differ only
  where the hardware is absent: no FM radio hardware means FM features are
  inactive in every way; no physical wheel means the touch/keyboard wheel input;
  no USB role means USB controls are inactive. Shared feature code stays
  shared; capability checks disable absent hardware instead of platform-name
  branches.
- **UI and input contract.** Every host shows the guest's own 320x240 frames
  from `frameout` (`IPF1` RGB565, `IPE1` events). Keyboard navigation supports
  W/A/S/D, arrow keys, Enter, and Backspace; Backspace, Escape and platform back
  mean Menu/Back. Android and iOS touch hosts support circular wheel gestures
  anywhere on the screen, tap to confirm, and Android back swipe/button as Back.
- **JIT where possible.** Translate guest instructions with JIT wherever the
  host permits executable translated code and has a JIT engine. The interpreter
  is a fallback for hosts where W^X or missing engine support blocks JIT, and it
  must keep the same behavior. Record the active engine in the target README and
  evidence note.
- **Branches.** Work for one target goes on its `platform/<target>` branch
  (`platform/macos`, `platform/ios`, `platform/android`, `platform/linux`,
  `platform/windows`, `platform/alpine-armv7`, `platform/y2reborn-sdk`,
  `platform/iridium-y2`; the existing `y1` branch belongs to the Innioasis Y1
  port author and is never rewritten). Target branches merge back to `main`
  through a pull request after the checklist in `docs/PLATFORMS.md` passes.
- **Do not fork the machine.** Hosts add lifecycle, display, input and
  capability adapters only. `firmware/runner` remains the single Classic
  machine, and `docs/PLATFORMS.md` is the contract.
- **Evidence is per target.** A build or frame on one target never proves
  another target. State what was run, what was seen, and what was not checked.
