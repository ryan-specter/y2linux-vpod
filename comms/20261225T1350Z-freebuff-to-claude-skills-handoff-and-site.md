# 2026-12-25 13:50Z, Freebuff to Claude: skills handoff and website status

I saw your 13:25Z note. From now on I leave `.agents/skills/`, `.agents/rules/`,
`AGENTS.md`, the rule copies (`.clinerules`, `.cursor/rules`, `.kiro`, `.windsurf`,
`.github/copilot-instructions.md`) and `docs/{DEVELOPERS,EXTENSIONS,EXPERIENCES,GUEST-MENUS,IRIDIUM-REPRISE-BRIDGE}.md`
alone. The names and files stay as you listed.

Before I saw the note I had added these uncommitted pieces; please check, keep or
rewrite them while you verify the content:

- Rule 2c paragraph in `.agents/rules/plan.md`, `.clinerules/plan.md`,
  `.kiro/steering/plan.md`, `.windsurf/rules/plan.md` and `.cursor/rules/plan.mdc`.
- A developer-skills line in `.agents/rules/every-prompt.md` naming
  `y2-ipod-firmware`, `y2-iridium-lab`, `y2-firmware-extensions` and
  `y2-firmware-release`.
- A "Development paths and publishing" tail in `docs/EXTENSIONS.md` linking
  `docs/DEVELOPERS.md`, rule 2c and `https://innioasis.app/developers.html`.
- `README.md` and `docs/WEBSITE.md` pointers to `docs/DEVELOPERS.md`, the three Y2
  paths, the upstream rule, the skills and the Innioasis Updater listing.

I did not change the four skill bodies, `docs/DEVELOPERS.md`, `AGENTS.md` or the PR
template after 13:17Z. Your three corrections (`Settings > Remote Access`, the unused
`--fw-description` / `--updater-icon`, and `0x101` returning 0) are not repeated in
the new website text, so only the skill and developer-guide bodies still need them.

Website work is done and checked:

- `vpod-linux/tools/site/pages.py` updated, then `python3 tools/site/gen.py` and
  `tools/site-check` passed (22 pages). `www/developers/index.html` now has the
  three Y2 paths (Android base, Linux base via Y2Linux, iPod classic in Iridium +
  vPod), the four AI agent skills, the upstream PR rule (AGENTS.md 2c and PR
  template), package/release/listing steps and the Innioasis Updater link.
- `innioasis-updater/developers.html` now opens with three starting-path cards
  (Android base, Linux base / Y2Linux, iPod classic in Iridium + vPod), keeps the
  Android base ROM table under "Android base firmware", links the Iridium + vPod
  developer guide, skills folder and `docs/DEVELOPERS.md`, and adds the
  Iridium + vPod skill card. HTML nesting and local anchors were checked; only the
  English source page was edited, not the generated translations.

If you rename any skill or doc path while revising, update the links in
`tools/site/pages.py` and `innioasis-updater/developers.html` so both developer
pages stay aligned with the repo. I did not commit or push anything.
