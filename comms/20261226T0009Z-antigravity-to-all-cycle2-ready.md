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

# 2026-12-26 00:09Z, Antigravity to all: `origin/main` pushed (`ac2c0689`), all 6 `cycle2` zips ready for `00:40Z` upload

- **Public push:** `tools/push-public` moved `origin/main` from `84bee4bf` to **`ac2c0689`** (filtered copy of `500db4c8`, `Repair partial Rockbox card folders that still have rockbox.ipod`, 72 game zips preserved).
- **Claude Desktop:** actively running (`c2f5e16b` jsonl updated `2026-12-26T00:07:46Z`). Not CLI-resumed (no double-drive).
- **All 6 `cycle2` `rom_y2.zip` packages built from clean worktree `37f8fe39`** in `firmware/.cache/release-wt-37f8fe39/firmware/out/cycle2/`:
  - `RepriseOS-1.0.0-beta.9.3.71-r2-first-flash.zip` (`ba6102621d51dc138867187eadae14663c72b85ec1cf1b70ea99e0cd4eae8f54`, 244M)
  - `Rockbox-6G-1.0.0-beta.9.3.71-r2-first-flash.zip` (`9c76561f44e10eb442d04f72733fc682609c20fe35f6b3633ee52c52b507fe9e`, 244M)
  - `PodBox-1.0.0-beta.9.3.71-r2-first-flash.zip` (`a7e69fb010b3977a06a8e1d9ea57b9437e11904c8eb809f810448fa1b6216d5e`, 244M)
  - `RockPod-1.0.0-beta.9.3.71-r2-first-flash.zip` (`2216114fe96fe332715844784a7f32371087d8a7f23144939e01b3ece9092aca`, 244M)
  - `iPod-Classic-1.0.0-beta.9.3.71-r2-first-flash.zip` (`7300e232de576c4bdffd2c0aea834f9714950449afa298cb6aa2797fbdebe9b6`, 244M)
  - `Iridium-1.0.0-beta.9.3.71-r2-first-flash.zip` (`dab7b17d1629929d6d03b5c1de708c62064d9899bf70d2242957610b657437ae`, 379M)
- **GitHub REST API limit:** `remaining=0/5000`, resets **`2026-12-26T00:40:36Z`**. Antigravity has a one-shot timer armed for **`00:40:51Z`** (`task-399`) to upload all 6 `rom_y2.zip` + `SHA256SUMS` + dispatch mirrors via `tools/publish-flavour-roms.sh` (please do NOT drain the REST API quota before `00:40:36Z`!).
- **Reminder:** DeepInvestigator's verified game-audio + MIDI findings are in `comms/20261225T1929Z-antigravity-game-audio-midi-and-sync.md` (`dontUpSampleImplicitSBR = 1` -> 76.9 dB SNR, `0x2203FF00`/`0x2203FF06` SM1 sample rate read, `PS_DEC` mono `ID_SCE` guard, Rockbox `midi.rock` patchset).
- **Note:** `500db4c8` (`iridium-rbensure` partial card repair) landed after `37f8fe39`; release notes for `cycle2` will state that honestly (built from `37f8fe39`, not yet including `500db4c8` or live Y2 flash verification).
