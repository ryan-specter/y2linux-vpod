# vPod agent guide

vPod runs iPod Classic software on many hosts from one shared emulator. Every
rule below serves three outcomes: the end user gets working sync, wheel, screen
and sound; the code stays small, correct and fast; every target gets the same
features where its hardware allows.

## Truth and scope

- Current truth: the code and what it does, then the newest `comms/` and
  `journal/` notes. `docs/plan/` is the plan; later dates win. Never regress a
  working feature because an old note asked for it.
- Read only the files the task touches. State the done criterion (what behaviour
  and which check prove it) before you edit.
- Self-start on small decisions. Ask only when missing information blocks work.
- Never revert, stash or check out another agent's uncommitted work. Test a
  clean tree with `git archive HEAD PATH | tar -x -C /tmp/dir`. Coordinate
  through `comms/`; do not commit, push or deploy unless the user asks. Never
  push `master`.

## Done means verified

- Finish when the smallest relevant build, typecheck or test passes. Run the
  focused test for changed logic; do not run broad suites for routine changes.
- Dogfood on the real target when available, through the same input a user uses.
  If hardware, firmware or host capture is unavailable, say "built, not
  verified" and name what was not checked. Never call a build a fix.
- Evidence is per target and per firmware. A pass on one host says nothing about
  another. UI claims need a checked frame; audio claims need a checked recording;
  power, charging, idle or USB changes also check drain and charge state.
- Report what changed, what you checked, what failed, and the remaining risk.

## Code quality (Ponytail)

- Make the smallest complete change. Reuse a helper, pattern or platform
  feature that already exists. Skip features, options, layers and config nobody
  asked for; delete dead code.
- Finish the whole change: callers, tests, fixtures and docs it breaks. Grep
  callers before changing a signature. Fix the root cause once in shared code.
- Never cut input validation, error handling that prevents data loss, security,
  accessibility, or real-hardware calibration.
- Comment only why the code cannot show, in one line. Public interfaces,
  protocol steps, register writes, timing constants and units get a doc comment.
  No commented-out code.
- Performance is measured, not claimed. Avoid repeated work in hot paths,
  unbounded growth, per-item queries and O(n^2) on the expected load.
- New non-trivial logic (a branch, loop, parser, write, security rule, bug fix)
  gets one small test or assert-based self-check. Trivial edits need none.
- A known limit gets `shortcut: <limit>, <when to upgrade>`.

## Parity and architecture

- One shared runner and HAL. Hosts add lifecycle, display, input and capability
  adapters only. Never branch on a firmware or platform name; branch on hardware
  or protocol state, or check a capability. Absent hardware disables a feature
  everywhere instead of creating a separate feature set.
- Every feature works on every target where its hardware exists. Keep the same
  UI and input contract: guest 320x240 frames, keyboard/touch/wheel mappings,
  Back/Menu, and the platform capabilities in `docs/PLATFORMS.md`.
- CPU translation uses JIT where the host permits it, with the interpreter as an
  honest fallback. Keep both emulation modes: Enhanced/Performance (default) and
  Accurate. Keep sideload and store build flavours working through
  `VPOD_STORE_BUILD`.
- Shared changes reach every active target and `platform/*` branch. Build or
  test what this computer can; record what was not verified, and never leave a
  shared fix only on one host branch.
- Shared code must not cost another firmware. Retest every firmware on the
  changed path (Classic: RepriseOS/osos 2.0.5 and Rockbox; shared runner: both
  machines). A USB path change needs `tools/usb-guest-check` on all five
  firmwares before merge. A regression blocks the change.
- Product aims: accurate and enhanced modes, one firmware-neutral runner,
  measured on the target device, flashable packages with the firmware inside,
  and expansions that go upstream where they belong.

## Safety and boundaries

- Never write boot-critical partitions (PRELOADER, UBOOT/LK, MBR/EBR, NVRAM,
  PROTECT_F/S, SECCFG, PRO_INFO, calibration). Flashing is destructive and needs
  the owner's explicit approval for that action every time. Every flashable
  artifact ships with its SHA-256 list and exact partition set.
- Secrets (passwords, keys, tokens, serial numbers, home network addresses) stay
  in git-ignored files. Never copy them into tracked files, notes, logs or
  screenshots. Check `git diff --cached --stat` before commit.
- Before stopping the guest, changing USB, repartitioning or flashing on the Y2,
  take `/data/podium/LOCK` and release it after. A lock older than 30 minutes is
  stale. Never kill `podium-usbd`, `podium-radio`, `umtprd` or y2-platform
  daemons; never `udisksctl power-off` the vPod disk. Deploy via `.new`, verify
  checksum, then `mv`.
- Reference material is invisible in our product: do not name or cite reference
  projects in source, docs, UI, commits or tests except where a licence, credit
  list (`licenses/THIRD-PARTY.md`, `docs/CREDITS.md`) or `docs/plan/` requires it.
- Docs and the live site stay current in the same change when behaviour, a
  command, a path or a limit changes.

## Hardware facts and skills

- Every hardware address, register bit, IRQ, USB/SCSI encoding or dock contact
  used by the model goes in `hardware/ipod-map.tsv` with its evidence and
  severity (`live`, `code`, `doc`). `tools/hwmap check` must pass; regenerate
  `docs/HARDWARE-MAP.md` when the map changes.
- Skills live in `.agents/skills/` and are used on demand, not loaded as a
  mandatory chain: `ponytail` by default; `ponytail-review` for a change and
  `ponytail-audit` for an area; `reverse-engineer-anything` for binary,
  firmware or runtime claims; `embedded-systems` for firmware, timing, power or
  register work; `system-design` for architecture; `ipod-hardware` for device
  facts; `deep-research` for external facts; and the relevant interface skill
  for user-facing UI. State which skills you used.
- One firmware/protocol contract per test, not one guest per test. A test that
  passes only for one firmware is incomplete.

## Repo commands

- Host tests and build: `tools/test-all`, or the target's own build script
  (`platform/macos/build.sh` for the Mac app). Guest suites: `tools/e2e-guest.sh`
  and `tools/e2e-media`. Docs for contributors: `docs/DEVELOPERS.md`; platform
  contract: `docs/PLATFORMS.md`; recordings: `tools/journal` and `comms/`.
