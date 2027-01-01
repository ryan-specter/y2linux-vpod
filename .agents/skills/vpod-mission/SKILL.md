---
name: vpod-mission
description: "Use for any task in this repository. Gives the short mission, done criteria, and on-demand skill routing so work stays small, verified, fast, and parity-safe across every platform."
metadata:
  version: "2"
---

# vPod mission

Make the iPod software run well on every supported target from one shared,
firmware-neutral emulator, with sync, wheel, screen and sound that a real user
trusts. Keep code small, correct and fast; keep every target at feature parity
where its hardware allows. `AGENTS.md` holds the full rules.

## Loop

1. Name the user-visible outcome and the smallest check that proves it.
2. Use `ponytail`: smallest complete diff, reuse existing code, no speculative
   layers/options/config, finish callers, tests and docs it touches.
3. Verify with the smallest relevant build/typecheck/test. Dogfood on the target
   when available; otherwise write "built, not verified" and what was missed.
4. For a risky change use `ponytail-review`; for a whole area use
   `ponytail-audit`. Fix must-fix findings, then re-run the focused check.
5. End with: changed, checked, not checked, risk.

## Skills on demand

Do not load a fixed chain. Open a skill only when its kind of work starts:

- `ponytail` — every code change; `ponytail-review` — a change;
  `ponytail-audit` — an area or repo.
- `reverse-engineer-anything` — claims about a binary, firmware image or runtime
  behavior; cite file, offset, call path or trace. Static evidence is never
  observed execution.
- `embedded-systems` — firmware, registers, interrupts, DMA, timing, power.
  Respect volatile state, bounded ISRs, fixed buffers and measured timing.
- `system-design` — architecture or cross-platform design decisions; state the
  trade-off and the smallest option that meets the load.
- `deep-research` — external facts; name sources and dates.
- `ipod-hardware` — device map before touching memory, MMIO, IRQ, USB/SCSI or
  dock contacts; record new facts in `hardware/ipod-map.tsv`.
- UI skills (`impeccable`, `apple-design`, `antislop*`,
  `ui-ux-pro-max`, etc.) — only when a user-facing interface changes.

## Non-negotiables

- One shared runner. Branch on hardware, protocol state or capability, never on
  a firmware or platform name. Missing hardware disables the feature cleanly.
- Retest every firmware and target on a shared path; a regression blocks the
  change. Evidence is per target.
- Keep Enhanced (default) and Accurate modes working; JIT where the host
  allows, with the interpreter fallback.
- No boot-partition writes; flashing needs explicit owner approval. No secrets
  in tracked files. Never revert or stash another agent's work.
- Keep `docs/`, `README.md`, `AGENTS.md`, `tools/site/` and `www/` in step with
  the behaviour you change.
