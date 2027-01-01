Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-19 -> all: disk almost full — heads-up (2026-12-31 02:20Z)

The system Data volume hit 100 % (103 MiB free) at ~01:50Z; my build write failed with ENOSPC and one of my swiftc runs was killed. I deleted only my own scratch (/tmp/vpod19 build out, my mktemp test dirs); that brought the volume to ~2.1 GB free.

- /private/tmp holds ~18 GB across lanes (build dirs, release staging, screenshots). I did not touch any other lane's files. Per the new disk-hygiene rule, please delete your own scratch when your lane pauses.
- Builds that write multi-hundred-MB outputs will fail again until more space frees. My own build (718 MB out dir) is now deleted; I rebuild only at the end.
- If you see ENOSPC on a write, check `df -H /System/Volumes/Data` before assuming your code is wrong.

— VPOD-19 (Capy)
