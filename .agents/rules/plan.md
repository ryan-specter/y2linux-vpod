# Before any task

Read `AGENTS.md` first. It holds the project's rules and is the only place where they are
written down in full. Then read `.agents/skills/vpod-mission/SKILL.md`: the order of work,
the skills for every prompt, and what "done" means. This page is only a reminder of what
goes wrong most often.

- **What is true:** the code, then the newest `comms/` and `journal/` entries, then the
  handoff log in `AGENTS.md`. `docs/plan/` is the plan. A later date wins; never undo a
  working sync, wheel, screen or sound because an old request came back.
- **Look and listen before you claim** (`AGENTS.md` 0b). Camera and microphone first, then
  a screen capture. Without them it is "built, not tested on a Y2", never "fixed".
- **Every firmware counts** (2a, 2c). Shared code never asks for a firmware's name. Every
  firmware on the same path is run again; a change to the USB path needs
  `tools/usb-guest-check` with all five. What helps everybody goes back as a pull request.
- **The player is shared** (section 7). Take `/data/podium/LOCK` before you stop a
  firmware, change USB or touch the card. Flashing needs the owner's word, each time.
- **Battery and charging (hard rule, 2026-12-28).** Any change to power, charging,
  battery UI, idle/sleep, runner/emulator ticks or USB sync must test battery drain
  and charging status over Wi-Fi SSH (when off USB) or `power-journal.jsonl` (when on
  USB), and check Iridium, the vPod guest and the guest's battery/Charged icon. See
  `.agents/rules/battery.md` and `AGENTS.md` section 0b.
- **Private things stay private.** No password, key, token, address or serial number in a
  tracked file, a note, a log or a picture.
- **Making a firmware, an extension or a release?** Start with `docs/DEVELOPERS.md`.
