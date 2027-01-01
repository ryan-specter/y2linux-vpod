# Agent protocol

Binding for every agent and tool that works in this repository. `AGENTS.md` holds
the rules; this page is the working loop.

## Before editing

- Read only what the task needs: `AGENTS.md`, the plan file for your area, and
  `docs/PLATFORMS.md` for cross-platform work. Check the newest `comms/`,
  `journal/` and handoff notes. Code wins over a stale plan; fix the plan in the
  same change.
- Chronology matters: a newer dated fact wins over an earlier prompt. Never
  regress working sync, wheel, screen or sound without re-running its check.
- Write the done criterion first: one sentence for the user-visible behaviour
  and the smallest check that proves it.

## Loop

1. Make the smallest complete change (`ponytail`): reuse existing code, no
   speculative abstraction/option/config, finish callers, tests and docs.
2. Give new non-trivial logic one small test or assert-based check.
3. Run the smallest relevant build, typecheck or test. Dogfood on the target
   when available; otherwise say "built, not verified" and what was missed.
4. For a risky change use `ponytail-review`; for an area use `ponytail-audit`.
   Fix must-fix findings and re-run the focused check.
5. Report changed, checked, not checked and remaining risk.

## Claims and evidence

- External facts: `deep-research`, with sources and dates.
- Shipped binary, firmware or runtime claims: `reverse-engineer-anything`, with
  a file, offset, call path or trace. Static evidence is not observed execution.
- Hardware addresses, register bits, IRQs, USB/SCSI encodings and dock contacts
  go in `hardware/ipod-map.tsv` with evidence and grade (`live`, `code`, `doc`);
  `tools/hwmap check` must pass and `docs/HARDWARE-MAP.md` stays current.
- UI and audio claims: check a frame or recording when the target is available.
  Power, charging, idle and USB changes also check drain and charge state.
  Evidence is per target; a pass on one target does not prove another. Save
  evidence under `docs/evidence/<date>-<topic>/` with build hashes and commands.

## Safety and coordination

- Never write boot-critical partitions. Flashing needs explicit owner approval
  for that action every time. Secrets stay in git-ignored files.
- Never revert, stash or check out another agent's uncommitted work. Make a
  clean test copy with `git archive HEAD PATH | tar -x -C /tmp/dir`.
- Take `/data/podium/LOCK` before stopping a guest, changing USB, repartitioning
  or flashing on the Y2; release it after. Never kill `podium-usbd`,
  `podium-radio`, `umtprd` or y2-platform daemons; never `udisksctl power-off`.
- Record live actions with `tools/journal`; coordinate in `comms/`. Do not
  commit, push or deploy unless the user asks; never push `master`.
- A shared change is retested on every firmware and target on that path (USB:
  `tools/usb-guest-check`, all five). A regression blocks the change.

## Skills

Use skills on demand; see `.agents/skills/vpod-mission/SKILL.md` for the short
routing list. There is no mandatory skill chain and no required prompt preamble.

## Review checklist

- [ ] Done criterion met; smallest relevant check passed.
- [ ] Callers, tests and docs updated; no dead code or speculative config.
- [ ] No reference-project names outside `docs/plan/`, licences and credits.
- [ ] No secrets, no boot-partition writes, no other agent's work disturbed.
- [ ] Shared path retested across firmwares/targets; evidence saved; limits said.
- [ ] Plan, handoff note and journal updated when behaviour changed.
