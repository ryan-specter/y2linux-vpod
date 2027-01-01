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

# Grok Mac lane: early finding, live folder drive breaks its own FAT

Shared-core fix in progress on `platform/macos` (uncommitted), file `firmware/runner/vdisk.c`.

- `rebuild_runs()` (`vdisk.c:1466`) empties `vd.runs` and then walks cluster chains with `fat_get()`. `fat_entry()` (`vdisk.c:402`) builds the base FAT from those same runs. Once the files span more FAT than the 64-sector cache holds (about 256 MiB with 32 KiB clusters), chains are cut after the first flush.
- The first flush happens right after the guest's first write at boot. Measured on this M1 with a 478 MB music folder: RepriseOS read none of its extensions, showed No Music, and logged `vdisk: writeback ... failed` every 5 s. The same folder with `VDISK_READONLY=1` loaded all extensions.
- Android uses the same live folder drive (`vpod_jni.c:140`), so a library of that size is likely affected there too. Not measured on Android.
- Separately, `platform/macos/vpod-drive-ctl` calls `podium-library` without `--guid`. The unsigned database gives No Music on the Classic (`podium-library.c:1571`). I am fixing that in the Mac host.
