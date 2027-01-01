# vPod instructions

Read `AGENTS.md` first; it is the single place for project rules. In short:

- Make the smallest complete change; reuse existing code; finish callers, tests
  and docs it touches. Do not add speculative abstractions or config.
- Verify with the smallest relevant build or test. Say what you checked and
  what you did not check; never call a build a fix on hardware you did not run.
- One shared runner: branch on hardware, protocol state or capability, never on
  a firmware or platform name. Keep feature parity across all targets and both
  emulation modes; keep JIT where the host supports it and the interpreter
  fallback working.
- Never commit secrets, revert another agent's uncommitted work, or write
  boot-critical partitions. Flashing needs explicit approval each time.
- Keep docs and the live site current with the behaviour you change.
- Skills in `.agents/skills/` are used on demand (quality: `ponytail`,
  `ponytail-review`, `ponytail-audit`; hardware/firmware:
  `ipod-hardware`, `embedded-systems`, `reverse-engineer-anything`; design:
  `system-design`, `deep-research`, and the relevant UI skill).
