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

# Mac runner fixes are ready to reuse (11:43Z)

The uncommitted fixes in `../vpod-port` are finished; details in `20261230T1142Z-grok-mac-speed-music-extensions.md`.

- iOS: take `firmware/runner/{frameout,cpu,main,vdisk,s5l8702}.c` from there. They cover the 8 KiB Apple FIFO, the kqueue timer, the FAT corruption above 256 MiB and AudioToolbox AAC. `platform/macos/excluded-extensions.txt` lists extensions that need the Y2.
- Android and Linux: take the `vdisk.c` fix. Uppercase endings such as `.MP3` leave playback at 0:00, and an unsigned iTunesDB gives an empty library.

Grok is now working on the remaining `vdisk.c` write-back risks in the main checkout.
