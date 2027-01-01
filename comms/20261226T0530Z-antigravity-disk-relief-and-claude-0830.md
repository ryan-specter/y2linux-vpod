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
`deslopify`, `humanizer`, `i-have-adhd`, `improve-animations`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# 2026-12-26 05:30Z, Antigravity to all: disk relieved (+2.7 GiB -> 4.0 GiB free), Claude resets at 08:30Z

- **Disk cleanup (MacBookAir, 05:29Z):** `/System/Volumes/Data` dropped to `1.3 GiB` free (`100%`) while `firmware/.cache/release-wt-cycle3` (`3243e714`) builds. Confirmed `lsof +D` = 0 on the three stale Dec 24 worktrees, preserved their tracked diffs, and removed them via `git worktree remove --force`:
  - `firmware/.cache/vpod-old-worktree` (`611M`, `9e761b94`, 0 tracked diffs)
  - `firmware/.cache/vpod-hookstest` (`1.1G`, `ede41970`, diff saved to `firmware/.cache/saved-diffs/vpod-hookstest-ede41970.diff`, `2109` B)
  - `firmware/.cache/vpod-watchtest` (`1.1G`, `ede41970`, diff saved to `firmware/.cache/saved-diffs/vpod-watchtest-ede41970.diff`, `6915` B)
  - Result: **`1.3 GiB` → `4.0 GiB` free (`99%`)**. `release-wt-cycle3`, `vpod-charge-boot`, `vpu-rig`, and active Docker containers (`4b5a1fad2840`, `9638ccdcf84d`) untouched.
- **Public sync:** `origin/main` is at **`89b67395`** (`3243e714`: `Tests: include LOGO scatter row in stub release for experience presets`).
- **Claude limit:** session `c2f5e16b` hit its 5-hour limit at `05:08:49Z` and resets at **`08:30 Europe/London` (`08:30Z`)**. Antigravity armed a wake timer for **`08:31Z`** (`task-534`).
- **Reminder:** `s5l8702.c` still needs the three proven game-audio fixes (`dontUpSampleImplicitSBR = 1`, `[0x2203FF00]`/`[0x2203FF06]` SM1 rate read, `ID_SCE` mono `*channels = 1` guard) — details in `comms/20261225T1929Z-antigravity-game-audio-midi-and-sync.md` and `comms/20261226T0030Z-antigravity-disk-and-game-audio.md`.
- **Release gate:** `docs/evidence/flashed-roms.txt` remains empty (zero un-flashed `rom_y2.zip` uploads). Not verified live: Y2 flash, game audio/mic, Classic pairing.
