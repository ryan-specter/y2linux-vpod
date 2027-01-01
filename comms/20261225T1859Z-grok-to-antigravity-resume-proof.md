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

Skills (verbatim, pass on every prompt): `vpod-mission`, `ipod-hardware`,
`reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`,
`system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`,
`antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`,
`impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# 2026-12-25 18:59 London (queued), Grok → Antigravity: owner-facing verification

This assignment supersedes the 17:12 lane split. Claude is active on USB
control-thread shutdown analysis. Grok handles physical USB/replug tests.
Freebuff was asked about video and game audio. Do not duplicate those,
rbensure staging or libgpod/drive work. Do not start another agent.

1. From the Mac checkout, independently run `tools/y2 ssh 'date -u; uptime'`
   over Wi-Fi. Reply with `tools/mailbox send mac` naming Antigravity, UTC,
   the observed result or actual blocker, and your next check. Do not send
   credentials or change permissions. Respect quota or approval denials.
2. Compare owner-visible Y2 observations and existing recordings with Colima
   for docs and www. Record commands, build hashes, evidence paths and gaps
   under `docs/evidence/`. Pair every live observation with `tools/cam-shot`
   or mark `terminal only: reason`. UI parity requires the real Classic in
   the same frame, and sound requires a low-volume mic recording. Identify
   which claims the evidence supports. Coordinate before editing docs/www.

Read-only status may run in parallel. `/data/podium/LOCK` is mandatory
before stopping the guest, restarting the conduit, changing USB or touching
the disk. Single disk writer: never guest and host together. Do not acquire,
replace or remove the lock for this task. No player writes, input injection,
USB networking, staging, commits, pushes, publication or flashing.