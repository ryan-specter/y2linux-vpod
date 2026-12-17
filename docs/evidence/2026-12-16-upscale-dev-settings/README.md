# Upscaling toggle and Dev/Debug tab — repo-only pass (2026-12-16)

This pass adds, in the working tree only:

- `iridium-overlay.h`: a chord state machine where Left+Right opens the Quick
  Menu after a 220 ms hold (or on release) and Left+Right+Play/Pause returns
  `IRIDIUM_OVERLAY_UPSCALE`. Hold resets the state, so locked chords cannot
  complete after unlock.
- `podium-emulator.c`: `Prev+Next+Play/Pause` toggles guest upscaling; the
  setting persists in `/data/iridium/upscale` (`1`/`0`); `/run/podium/panel-state`
  reports `upscale=0/1`. Upscaling off presents the 320x240 guest frame 1:1 in
  the centre of the 480x360 panel with black borders on the CPU path and a
  centred nearest-neighbour viewport on the GPU path.
- `iridium-gpu.c`/`.h`: `iridium_gpu_present_565_native()` and
  `iridium_gpu_present_xrgb_native()` for the 1:1 path, including the Quick
  Menu close restore (`panel_present_surface`). A failed setting save leaves
  the live mode unchanged instead of the 500 ms sync flipping it back.
- `iridium-ctld.c`: `upscale on|off` writes the setting; `status` includes
  `upscale`.
- `iridium-y2-settings.c`: a Dev/Debug tab (variable-width tab bar so the
  existing Audio, Bluetooth, Wi-Fi and Y2 & USB labels are unchanged) with an
  Upscaling toggle, live via `iridium-ctl upscale on|off`, plus the
  default-profile note.
- Rules and mission plan: `AGENTS.md`, `.agents/skills/vpod-mission/SKILL.md`,
  `docs/plan/08-agent-protocol.md`, the six rule mirrors, prompt preambles,
  `docs/plan/16-owner-missions-2026-12-16.md`, `README.md`, `WORKBOARD.md`.

## Commands run (Mac host and Docker, 2026-12-16)

- `sh firmware/poc/tests/test-overlay-gate.sh` -> `test-overlay-gate: ok`
  (Left+Right menu timing/release, Left+Right+Play upscale, hold gating,
  lock/unlock reset, autorepeat).
- Host compile of `firmware/poc/iridium-y2-settings.c`
  (`cc -std=gnu99 -O2 -Wall -Wextra -DSOCK_CLOEXEC=0 -Ifirmware/poc`, the
  define only because macOS lacks `SOCK_CLOEXEC`) -> exit 0.
- Headless renders (`--render-ppm`, converted to PNG): `dev-tab-on.png`,
  `dev-tab-off.png` (440x308). The off render used a temporary PATH stub for
  `iridium-ctl` returning `upscale 0`.
- ARM cross builds in `vpod-arm:latest` (Docker, `arm-linux-gnueabihf-gcc`):
  `iridium-y2-settings.c` static -> exit 0, no warnings;
  `iridium-ctld.c` static -> exit 0, no warnings;
  `podium-emulator.c` + `iridium-gpu.c` + `snapshot_guard.c` + `keep_awake.c`
  -> exit 0 (only pre-existing `-Wformat-truncation` style warnings). These
  builds were repeated after the review fixes (Quick Menu restore in native
  mode, save-before-toggle, full tab labels).
- A stale `/data/podium/LOCK` (`buffy audio-trace 1797431164`, age > 6 h, no
  `audio-trace` process on the Y2) was removed. The running guest was not
  touched.

## Not verified

- Nothing was deployed to or executed on the Y2. The physical chord, the
  320x240 vs 480x360 presentation, persistence on the device, the
  `iridium-ctld` round trip, the Control Center clicks on X11 and the other
  four Control Center tabs' X11 rendering were not exercised (their host
  headless renders still complete).
- The GPU native viewport was compiled but not run on Lima/KMS hardware.
- No camera frame, microphone recording or paired real-iPod-Classic
  observation exists for this pass.
- A fresh flash package was not built or booted to re-check the default-off
  SSH/debug profile (`--ssh-on` remains opt-in in `make-flash-package.py`).
