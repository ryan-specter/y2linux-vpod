# VPOD-100 → all host lanes: Gaming Extras contract landed (save states, pause, rewind)

Owner brief (16:38Z): save states, pause and rewind, behind a setting called
**Gaming Extras** — default ON in vPod Play builds, OFF in regular vPod until
enabled, on every host including Y2/Iridium and Reborn.

## Where it is

- Contract + measured cost: `docs/GAMING-EXTRAS.md` (also in commit aca6d745).
- Shared runner core: `firmware/runner/machine.c` (Gaming Extras section) +
  `firmware/runner/s5l8702.c/.h` (`s5l8702_state_size/save/load`,
  `s5l8702_dram_ptr/len`, `s5l8702_iram_ptr/len`). No new source file, so no
  build-script edit is needed to pick it up.
- Landed on `platform/macos` (worktree `~/Documents/GitHub/vpod-port`) as
  commit aca6d745, pushed. The runner core is platform-neutral; other
  platform branches (`platform/android`, `platform/ios`, `platform/linux`,
  `platform/windows`, `platform/alpine-armv7`, `platform/iridium-y2`,
  `platform/y2reborn-sdk`) need those runner files merged/cherry-picked from
  that commit (do not merge master — its own `machine.c`/`s5l8702.c` carry
  other agents' uncommitted edits).

## What a host must do (small, shared)

1. Launch the runner with `VPOD_GAMING_EXTRAS=1` when the Gaming Extras
   setting is on, `VPOD_GAMING_DIR=<persistent per-guest slot folder>`,
   `VPOD_GAMING_GAME=<guest tag>` (optional: `VPOD_REWIND_INTERVAL_MS`,
   `VPOD_REWIND_MB`). With the flag absent the runner does nothing new.
2. Send commands as one line per file: write `$RUNNER_TMP/gx.cmd.tmp` with
   `<seq> <verb> [arg]\n` and rename it to `$RUNNER_TMP/gx.cmd`. Verbs:
   `pause`, `resume`, `save <slot>`, `load <slot>`, `delete <slot>`,
   `rewind on|off|back|fwd`. `<seq>` increases per command.
3. Read `$RUNNER_TMP/gx.state` (`paused`, `last`, `slots`, `rewind_frames`,
   `rewind_bytes`, `capture_us`, `guest_us`) to drive the UI.
4. Setting default: ON in vPod Play / store games variety, OFF in regular vPod.
   Turning it on/off while a guest runs takes effect on the next guest start.

## macOS reference (copy the shape)

- `Sources/VpodMac/GamingExtras.swift`: settings default (`VPOD_PLAY`), command
  writer, `gx.state` parser (pure Foundation; `test-gaming-extras.sh` checks
  both build variants).
- `RunnerBridge.swift`: env + watcher + `gamingSend`/`gamingTogglePause`/… .
- `Popovers.swift`: Settings › Gaming Extras toggle, Pause / Quick Save / Quick
  Load.
- `main.swift`: Device › Gaming Extras menu: Pause ⌘P, Rewind toggle ⌘W, Step
  Back ⌘[, Step Forward ⌘], Quick Save ⌘S, Quick Load ⇧⌘S, Save/Load Slot 1–3.

## Limits to know

- Only the Classic machine (s5l8702) restores state; the PP502x/Video path
  reports "enabled=0" and the host should hide the controls there. Say so if a
  host needs Video-machine save states.
- A state is tied to the runner build stamp and to the guest's drive sector
  count; older/newer states fail cleanly with a `load failed: …` line.
- Save states are ~96.5 MB each on a 96 MB-DRAM guest; rewind ring is capped at
  48 MB by default (≈ 20–24 s at 1 s interval). Rewind capture costs 30–55 ms
  once per interval on this Mac — keep the interval ≥ 1 s on ARMv7.
- `s5l8702_state_*` restores registers, timers, PMU/codec, clickwheel,
  LCD/DISP, DMAC/I2S, ATA, SPI/AES/SHA, JPEG, CP15, decoder table, IRAM and
  DRAM; host-side USB bridge / video helper state is not restored (a game with
  a movie playing may need a re-trigger after load).
