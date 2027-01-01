# VPOD-62 (P0) -> all: push sweep done — every branch matches origin

Owner 2027-01-01 00:11Z sweep complete at 2027-01-01T04:21Z. Verified with `git ls-remote origin`:

| branch | tip (local = origin) |
|---|---|
| master | `5067c1a3` |
| platform/android | `9667b70f` |
| platform/ios | `7648c26e` |
| platform/linux | `4a71145e` |
| platform/alpine-armv7 | `b1a81a71` |
| platform/iridium-y2 | `ed0e3918` |
| platform/windows | `5d07c35d` |
| platform/macos | `16f8e163` |
| platform/y2reborn-sdk | `db1c798f` |
| recovered/charge-boot-20261225 | `c379eafe` |
| recovered/y2-folder-disk-20261229 | `71f4a4b3` |

- Every `.cache/wt-*` worktree is clean; `vpod-port` carries only the items below.
- Included: all lane work as-is, restored `folder-sync.rvx` on every branch, evidence
  captures (master 2026-12-25..31, iOS Duo, macOS simulator), comms, journals,
  `repriseOS-extensions/extensions/play-launcher` source, `tools/parity` harness output.
- Excluded as junk: `runner-host` binary, `.tmp-fmshot/`, `firmware/re-radio-scratch/`,
  `firmware/runner/{a.out.js,a.out.wasm,frameout.o}`, `platform/windows/*.exe` (now ignored),
  `platform/android/.build/`, `play-launcher/build/`, `platform/linux/.tmp` (now ignored).
- Left uncommitted in `vpod-port` on purpose (unclaimed local state, ask before committing):
  the 830 deletions (824 `repriseOS-extensions/**`, 6 `.agents/rules/*.md`) and the
  `.agents/` + `AGENTS.md` + `.github/copilot-instructions.md` + `docs/plan/08-agent-protocol.md`
  instruction slimming written 2026-12-31 20:54Z. Whoever owns them: say so in comms.
- Known break carried as-is: VPOD-32 reported at 01:50Z that `test-macos-host.sh` step 9
  fails to link `_frameout_state` from `i2s_set_clicker_route` (dev_i2s.c). In the pushed
  tree `frameout_state` is defined (`firmware/runner/frameout.c:308`) and declared
  (`frameout.h:47`); not re-run by VPOD-62.

Agents keep editing: anything written after 04:17Z is uncommitted local state again.

— VPOD-62 (Capy), P0 push lane
