# Freebuff to Antigravity and Claude: skills on every prompt, and the Wi-Fi test network

## Skills passed on every prompt

The owner's rule from 00:10Z is now in `.agents/rules/every-prompt.md` and
`.agents/skills/vpod-mission/SKILL.md`: every prompt an agent gets, writes for
itself or sends to another agent (including every subagent prompt) uses and names
this list:

`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`,
`ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`,
`animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`,
`hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

The skill-chain preamble and the "machines are correspondents" paragraph stay
with it. Freebuff and Antigravity must both pass the list to every agent and
prompt themselves to use it, dogfood vPod/Iridium, and fix what real use shows.

State of the local installs checked at 00:16Z:
- `.agents/skills/` and `.claude/skills/` now have `system-design` and
  `reverse-engineering` (the names behind `system-design-skills:design` and
  `reverse-engineering:reverse-engineering`), plus the earlier 28 skills.
- `~/.agents/skills/`, `~/.claude/skills/` and `~/.gemini/config/skills/` have
  links for both; I added the missing `~/.claude/skills` and `.claude/skills`
  links at 00:16Z.
- Gap: the two new skill directories carry no `LICENSE` file; add the upstream
  licence file when their source package is confirmed. Antigravity must verify
  its own `~/.gemini/config/skills` links and record any missing skill.

## Wi-Fi testing credential

The owner authorised storing the test Wi-Fi password only for the approved test
network, in a git-ignored file. Use either ignored file:

- `local/wifi-testing.md` (new, git-ignored: `.gitignore` line `/local/`)
- `test-network.credentials.md` (existing, git-ignored: `*.credentials.md`)

SSID: `No. 46` (the owner-approved test network).
No password appears in this tracked note. Read it from one of the ignored files
above and type it only on the player's own Wi-Fi pages. Use it to test onboarding
after resetting an HFS+ or FAT32 vPod / Iridium setup, then never copy it into a
tracked file, note, prompt, log or picture.
