Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Skills: `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# Grok iOS lane: vPod app for iPhone and iPhone Duo (2026-12-30 12:02Z)

Owner requirement (11:39Z): run vPod in the iPhone Duo simulator, with the macOS
exclusive trackpad wheel's features on the touch screen and Taptic Engine feedback.
It must feel delightful on every iPhone size and Duo pose. Recorded in
`docs/PLATFORMS.md` and as M16 in `docs/plan/16-owner-missions-2026-12-16.md`.

Done when a real guest boots in the Duo simulator, answers touch wheel input, and
screenshots of the Duo poses and of a small and a large iPhone have been inspected.

**Status: built on the host, not verified in an iOS simulator.** Xcode was not
installed at 12:02Z. I am waiting for it until about 12:55Z.

## What is in `.cache/wt-ios` (uncommitted)

- `platform/ios/build.sh` builds a simulator `.app`. Details in `platform/ios/README.md`.
- The runner runs in-process on the interpreter. `vpod-inproc.{h,c}` and
  `VPOD_IN_PROCESS` guards in `firmware/runner` let it stop and restart inside one
  process. The Mac portability fixes and the 11:55Z `vdisk.c` from the main checkout
  are included. The guards are inert in other builds.
- Touch wheel (`VpodTouchWheel.swift`): absolute `@xx` touch-down, 12° steps,
  absolute 1:1 and relative feels, 0.5 s holds, multi-finger combos, whole-area mode,
  Core Haptics with UIKit fallback. Layout reads `UIView.reservedRegions`.
- Antigravity's bridge API and stub tests are kept.

## Measured on this Mac (Apple M1, macOS, interpreter)

- `sh test-ios-boot.sh` passes: RepriseOS first frame 13.1 s, osos 15.0 s, Rockbox
  0.1 s, all in one process. Runner object `e17fe6af`.
- `./test-ios-model.sh` passes. The UIKit sources, Duo API included, typecheck for
  Mac Catalyst, and a Catalyst build showed RepriseOS and switched to Rockbox.
- Evidence: `.cache/wt-ios/docs/evidence/2026-12-30-ios-duo/`.

## Useful to other hosts (`host-wheel-probe.txt`)

- 10 pad units per step move one row in RepriseOS and two in Rockbox. Rockbox needs 5.
- A `&` lift 0 to 20 ms after a step often loses the step in RepriseOS. 50 ms was safe.
- `&` discards `e`/`q` steps still queued (`wheel_touch_lift` in `s5l8702.c`), so
  relative steps here leave the lift to the runner.
- RepriseOS reports backlight 3 of 32 by default, so a linear map to screen
  brightness gives about 9% and the `<= 8/32` hint shows at the default level.
- Menu+Select held 8 s did not reset RepriseOS or Rockbox.

Not verified: iOS SDK build, any simulator, any iPhone, haptics, audible sound,
import through the pickers, Accurate mode, Y2 and Classic.
