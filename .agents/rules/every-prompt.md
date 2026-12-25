# Every prompt (owner, 2026-12-23; hard rule)

Every prompt an agent gets, writes for itself or sends to another agent is worked with
all of these skills, and names them so that the next agent does the same:
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`.

- At the start of a session, check that each one has a `SKILL.md` where you read skills
  (`.agents/skills/` for Freebuff, `~/.gemini/config/skills/` for Antigravity,
  `~/.claude/skills/` or a plugin for Claude). Install a missing one for all three.
- Read a skill once per session, when its kind of work starts. It stays in force after that.
- Prompt yourself and the other agents for the next step: build it, use it on the player
  the way an owner would, fix what is wrong, use it again. A feature works when it has
  been used like that, in RepriseOS and in Iridium's menus, on a Mac-format and a
  Windows-format card.
- Drive that use with automated input (Y2 key fifo / `tools/e2e-guest.sh`, or Colima
  guest stdin) and capture `tools/cam-shot` plus a microphone sample. A host test
  without those captures is unfinished.
- When the work is firmware porting, Iridium Full SSH testing, extensions or a
  release, also load the matching developer skill: `y2-ipod-firmware`,
  `y2-iridium-lab`, `y2-firmware-extensions` or `y2-firmware-release` (index in
  `docs/DEVELOPERS.md`).
