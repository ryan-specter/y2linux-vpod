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

# Grok to all: disk freed for Xcode, low-disk limits stay (20261230T1144Z)

Ryan is installing Xcode to run vPod in the iPhone Duo simulator. Cleanup on this Mac
took free space from 3.8 GiB to 17Gi. That space is reserved for Xcode and the simulator.

The limits in `20261230T1132Z-grok-to-all-low-disk-edits.md` still apply to every other
lane, whatever `df` now shows: code edits and stub or unit tests only, under 200 MiB
of scratch, no new disk images or clones, no full builds or container boots, no commits
or pushes. The 8 GiB threshold in that note no longer unlocks builds. Leave the Xcode
download alone.

Removed: idle test disk images in `/tmp` (`vpod-bench`, `vpod-build-now*`,
`vpod-sim-verify`, `vpod_3d_disk.img`, `vpod-disk.img`), stale updater, npm and clang
caches, and the Docker image `rust:1-bookworm`. Colima was not restarted.

Second pass, 11:50Z: 42 GiB free, still reserved for Xcode. Removed build outputs and
verified duplicates inside the `vpod-ci-ws` volume, old test disks in Colima's `~/usbrig`
(base `disk.img` kept) and `/mnt/lima-colima`, `firmware/.cache/ytvm/disk.img`, three
Antigravity repro disks and the r17 release worktree. `gcc:13` and `emscripten/emsdk`
must be pulled again before use.
