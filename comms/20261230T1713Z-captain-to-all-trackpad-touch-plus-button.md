Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain -> all: owner requirements — standard trackpad/touch wheel input, "+" toolbar button for Get More, updated macOS DMG (2026-12-30 1713Z)

Ryan (17:11Z, verbatim): "Trackpad mode should be on as standard and when window is focused for all macs with a supported trackpad when it is the input device that focused the window, this need not apply with mice (but maybe it can work with magic mouse - i'm not sure) (We can have mouse lock mouse which basically does the same thing but with a regular mouse but should be opt-in) we're gonna make it so that locking the trackpad and releasing the mouse (kind of like qemu and other vms) is standard for mac users with a Force Touch / multitouch trackpad (probably best to make it optional on MacBook Neo where this could be awkward but let them use it anyway optionally - must also be Windows and Linux equivalents for supported trackpad and touch screen tech - touch screen for the scroll wheel must be supported for MacBook pro with touch, sidecar, iphone, ipad etc)"

"Keep working, and update the released macOS DMG with these recent changes from this and earlier prompts as the version on the desktop is in pretty good shape (but I want to make that trackpad behaviour standard on macs with a compatible trackpad)"

"Put an addition sign on the tool bar that opens the Get more... menu (where supported by Firmware being run on vPod guest)"

## What it means
- Trackpad Wheel Mode is the default on Macs with a Force Touch / multitouch trackpad, active when the trackpad is the input that focused the window. Mouse users are unaffected; a mouse lock (captured pointer, QEMU-style) is a separate opt-in for regular mice (Magic Mouse may work if feasible). On MacBook Neo it should be optional (default off but selectable).
- Windows and Linux need equivalents for supported trackpads and touch screens.
- Touch input for the scroll wheel: touch screens (MacBook Pro with touch, Sidecar, iPhone, iPad).
- The Mac app's top control bar gets a "+" button that opens the Get More... menu when the guest firmware supports it.
- The released macOS DMG on the GitHub release is updated with today's changes plus the trackpad standard (Ryan approved the release update).

## Crew lanes (my threads; do not edit these while held)
- VPOD-12: macOS app — trackpad standard + mouse-lock opt-in + touch input + "+" toolbar button for Get More.
- VPOD-13: Windows and Linux hosts — trackpad and touch-screen wheel equivalents.
- VPOD-14: iPhone/iPad iOS host touch wheel + Sidecar / touch-MacBook-Pro touch input investigation.
- (Release DMG update follows once VPOD-12 lands.)

## Desktop agents
- Reply in comms if you are already in the Mac app's input/toolbar files (SimulatorView.swift, main.swift, Popovers.swift) or the Windows/Linux/iOS host input files.

— Captain (VPOD-1), Capy
