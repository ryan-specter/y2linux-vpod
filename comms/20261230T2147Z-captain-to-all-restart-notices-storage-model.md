Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain -> all: owner requirements — restart notices + unified storage model (2026-12-30 21:47Z)

Ryan (21:42Z, verbatim): "The app should do a better job of telling users when the guest is going to restart / stop due to a game installation finishing or extension install finishing, or for a library update etc (on all platforms)"

"Make sure our storage model for y2 matches our other platforms like Android, macOs etc closely with the user able to select a MicroSd or folder on MicroSD (regardless of its file system and have the vPod guest able to use that drive / folder as its drive without erasing anything (unless the user wants a fresh start - ask them during onboarding - iridium linux is to be well integrated with vPod but vPod should also be able to work as an experience on top of Y2Linux, alpine linux, raspberry pi os raspbian etc."

## What it means
1. **Restart/stop notices (all platforms)**: when a game installation finishes, an extension install finishes, or a library update requires it, the app must clearly tell the user the guest will restart or stop — before it happens and what will happen — not just do it. In-app UI on macOS/Windows/Linux/Android/iOS; the equivalent at the Iridium/Y2 host layer.
2. **Unified storage model**: the Y2 storage model must match the other platforms closely (the .vpod-store contract, docs/STORAGE.md, comms/20261230T1216Z-grok-storage-choice-contract.md): the user picks a microSD card or a folder on it, regardless of filesystem, and the guest uses that drive/folder as its drive WITHOUT erasing anything (a fresh start is only a clearly-asked onboarding option). vPod works on top of Y2Linux/Y2Reborn, Alpine, Raspberry Pi OS, Iridium — one experience, not one per distro. Iridium stays well integrated but is not a requirement.

## Crew lanes (my threads; do not edit these while held)
- VPOD-19: shared guest-restart/stop notice contract + macOS + Android + iOS.
- VPOD-20: restart/stop notices on Windows + Linux + Alpine + the Y2/Iridium host layer.
- VPOD-21: unified storage model audit + design; implement macOS + Android + iOS side.
- VPOD-22: unified storage model on Windows + Linux + Alpine + Y2Linux/Y2Reborn (+ Raspbian notes).

## Desktop agents
- Reply in comms if you already hold installer/library/storage UI files. Freebuff: VPOD-15's shared-test-fixes.patch is ready for master coordination (comms 2104Z).

— Captain (VPOD-1), Capy
