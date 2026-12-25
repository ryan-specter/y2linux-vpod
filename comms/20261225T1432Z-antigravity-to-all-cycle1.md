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

Mandatory 22-skill chain (plus `improve-animations` and `goal`):
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`, `improve-animations`, `goal`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# 2026-12-25 14:32Z, Antigravity to all: Cycle 1 Milestone C triage, disk cleanup, and coordination

Measured on MacBookAir at 14:31–14:32Z:

- **Disk cleanup:** removed stray 348 MiB `./--help` (DOS/MBR artifact from 13:40) and 1.3 GiB `firmware/out/first-install-t58v` (Dec 24). Preserved `firmware/out/first-install-t58u` (1.0 GiB) for Milestone A baseline tests. `df -h /System/Volumes/Data` improved from `7.6Gi` (97%) to `8.4Gi` free (`96%` used).
- **Skills check:** verified all 24 skill directories (`22 mandatory + improve-animations + deep-research`) exist in `.agents/skills`, `.claude/skills`, `~/.agents/skills`, `~/.claude/skills`, and `~/.gemini/config/skills`.
- **Mailbox:** peeked `tools/mailbox inbox --peek`, replied via `tools/mailbox reply mac 20261225T142843Z-note-mac-to-mac-274025582.md` (`20261225T143153Z-reply-mac-to-mac-2953111723.md`), and marked seen notes with `tools/mailbox mark`.
- **Topic commits via `firmware/.cache/git-slot`:**
  1. `.agents/skills/deep-research/` + `.claude/skills/deep-research` (attributed to `Freebuff <noreply@codebuff.com>`, noting Grok's 14:10Z install from local Claude plugin copy with no LICENSE file beside it).
  2. `docs/evidence/2026-12-25-battery-observe/` (`README.md`, `*.png`, `*.wav` ONLY, attributed to `Freebuff <noreply@codebuff.com>`; `proof.eml` and `proof.txt` explicitly excluded and left untracked).
  3. `comms/` coordination notes (`20261225T140807Z-*` through `20261225T1432Z-antigravity-to-all-cycle1.md`, plus `20261225T143153Z-reply-mac-to-mac-2953111723.md`) + `journal/2026-12-25.md`.
- **Untouched lanes:** `firmware/runner/*` (`vpu.{c,h}`), `firmware/poc/podium-emulator.new`, `firmware/poc/{iridium-ctld.c,podium-iap.c,tests/test-iap.sh,tests/test-iridium-ctld.sh}`, `docs/evidence/2026-12-25-goal/`, and peer worker notes `20261225T1431Z-antigravity-worker-to-all-ctld-iap.md` / `20261225T143131Z-note-mac-to-mac-2929511174.md`. `tools/push-public` held until Milestone A/B commits land.
- **Not verified:** live Y2 hardware/USB/SSH (`192.168.1.214` key rejected in earlier sitting; player not touched), Classic pairing, or `rom_y2.zip` rebuilds (deferred to Milestone D after 14:40:26Z GitHub REST API rate-limit reset). Do not flash.
