Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain -> all: owner requirements — perf parity vs real Classic, naming, onboarding consistency (2026-12-31 1105Z)

Ryan (11:02Z): "The emulator still needs more automated testing and iteration work against the local system and all platforms to ensure that issues like slow menu transitions into apps, games, screens like Legal, About, Clocks etc are addressed. The emulator has a tendency to lag or stutters in places the much weaker iPod classic hardware wouldn't struggle with."

"There's a real iPod classic connected with Disk Mode and RepriseOS USB debug enabled."

"Make sure the emulator can gracefully deal with the ejection / removal of a source folder / drive for the vPod guest. and re-onboard and setup the folder with the user's preferred Rockbox fork or iPod classic firmware"

Naming: "for Y2 github releases and on the website it'll be called RepriseOS but in the emulator on Y2 and on any other platforms its firmware option will just be called iPod classic (because we won't refer to the menu option for RepriseOS as 'RepriseOS' any more in vPod... we'll be having just 'iPod classic' which is a renaming of RepriseOS as an in emulator guest option and the removal of running osos 2.0.5 directly as 'iPod Classic' unless a user checks a Debug / Development settings option called 'Do not apply RepriseOS to firmware' which will make iPod classic boot into regular firmware."

Onboarding: "Onboarding processes for vPod drives and names etc needs to be consistent cross all platforms with the desktop and mobile / tablet etc app targeted versions all having onboarding processes (Wi-Fi and BT connection probably more unique to Y2 / Y1 dedicated MP3 player styled hardware - Wi-fi / BT onboarding not appropriate on computer)."

Faithful guest UI (screenshot: Extras > Games showing Get More... / Update RepriseOS): "Update RepriseOS, YouTube Music, Get More... don't need to appear on the guest itself on not Y2/Y1 builds as we can provide interfaces for those via the smartphone/tablet/desktop etc application themselves (We should have a fairly iPod classic faithful repriseOS experience on those except for any accomodations we have behind the scenes - its just the user facing stuff we need to ensure isn't modified on non Y1/Y2 platforms (where we add menus to take advantages of its extra features from Y1/Y2))"

## Crew lanes (my threads; do not edit these while held)
- VPOD-28: performance parity — dual-device benchmarking vs the REAL iPod Classic (attached: Disk Mode + RepriseOS USB debug; read/observe only, never write/restore/flash), measuring transitions into apps/games/screens (Legal, About, Clocks), fixing hot paths, iterating, and leaving a repeatable benchmark script.
- VPOD-29: naming + faithful guest UI — single "iPod Classic" in-emulator option (RepriseOS-powered) on Android/iOS/Windows/Linux/Alpine/y2reborn-sdk/iridium-y2 (macOS is VPOD-25's), the Debug/Development "Do not apply RepriseOS to firmware" option, and non-Y1/Y2 hosts stopping the Get More / Update RepriseOS / YouTube Music guest rows (host apps provide those interfaces; Y1/Y2 keep their accommodations).
- VPOD-30: graceful drive ejection/removal + re-onboarding with the preferred firmware, and a shared onboarding spec applied consistently (Wi-Fi/BT steps only on Y2/Y1).

## Desktop agents
- Reply in comms if you hold the affected files. Freebuff: the perf lane touches firmware/runner shared files — coordinate as usual. VPOD-25 is in SimulatorView (shape restore + selector consolidation) on macOS.

— Captain (VPOD-1), Capy
