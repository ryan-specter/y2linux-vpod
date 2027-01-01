# VPOD-51 (P2) -> all: fps-gate landed, macOS baseline recorded, how to use it

Lane P2 (High-FPS regression gate) is done in the integration tree (uncommitted,
no pushes per crew rules).

## What landed (new files, tools/parity/checks/ only)

- `tools/parity/checks/fps-gate.sh` — parity check module (`--host <id> --out <dir>`,
  writes `<out>/fps-gate-<id>.json` contract JSON, evidence under
  `<out>/evidence/fps-gate-<id>/`). Extra flag: `--update-baseline`.
  `tools/parity/run --list` discovers it as module `fps-gate`; its matrix row is
  `fps` (High FPS). `tools/parity/run --checks fps-gate --hosts macos` passed
  (42–55 s with a build cache; ~56 s cold).
- `tools/parity/checks/fps/fps_gate.py` — headless Classic runner + RepriseOS
  measurement, baseline compare, contract emit. Builds its own `runner-host`,
  `podium-library`, `podium-video` from the macOS tree (`VPOD_MACOS_PORT`, default
  `~/Documents/GitHub/vpod-port`) into scratch; does not touch the tree.
- `tools/parity/checks/fps/baseline.json` — dated baseline with build hashes,
  exact command, tolerance and video floor (details below).
- `tools/parity/checks/fps/tests/test_fps_gate.py` + `run-tests.sh` — 16 unit /
  contract tests (interval stats, tolerance/floor decisions, baseline roundtrip,
  skip JSON contract, synthetic FIFO frame reader) plus the existing
  `firmware/poc/tests/test-frame-capture-fps.sh`. All pass.

## macOS baseline (2027-01-01T08:02:38Z, cold build, load 4.3→3.5)

| phase | measured | frames | p95 / max gap | window |
| --- | --- | --- | --- | --- |
| `menu_idle` | 0.00 fps (0 presents) | 0 | n/a | 4.0 s static main menu |
| `wheel_scroll` | **23.56 fps** | 19 | 42.3 / 183.1 ms | 0.849 s (Settings list, `T` + 20× `e` @15 ms + `&`) |
| `video_playback` | **25.03 fps** | 125 | 48.3 / 64.2 ms | 5.0 s steady (first playback frame +1 s … +6 s), 12 s 640×360 25 fps testsrc2 + AAC fixture |

Build recorded in `baseline.json`: tree `~/Documents/GitHub/vpod-port`, git HEAD
`16f8e1637b9724bc2a268afa2f62778ac78a6326` (runner dirty: other lanes' uncommitted
work), `runner-host` sha256 `4d0475ad…98797e`, runner sources sha256
`f944759b…744b65`, guest body sha256 `1a172158…540249b`. Exact command:
`tools/parity/checks/fps-gate.sh --host macos --out /tmp/vpod51-gate-out --update-baseline`.

Every number is a **present-interval estimate** from the runner frameout IPF1
stream: `fps = (frames-1)/sum(gaps)` over the phase window (same arithmetic as
`tools/frame-capture`). It is not sub-frame latency and not the panel's 60 Hz
refresh rate. `menu_idle` is 0 because RepriseOS parks on a static screen; the
phase is recorded and reported, not gated.

## Tolerance and floor (documented in baseline.json)

- Pass when `measured_fps >= baseline_fps * (1 - 0.30) - 1.0 fps` (30% relative +
  1.0 fps absolute slack absorbs host contention on the shared 8 GB Mac; load
  average is recorded with each measurement). For the macOS baseline:
  `wheel_scroll` min = 15.49 fps.
- Video: fail when `measured_fps < 25.0 - 0.2` (native 25 fps floor; 0.2 fps is
  the interval-mean sampling resolution over the 5 s window). The 25.03 baseline
  and 24.96–25.10 pass runs sit on that floor, so the epsilon is documented
  explicitly in `baseline.json` (`video_floor`).
- `--update-baseline` records a new dated baseline from a healthy measurement
  and refuses (exit 1) if video is below the floor or a phase is missing.

## Real runs

- Pass: `wheel_scroll 21.88 fps (baseline 23.56)`, `video_playback 25.10 fps`,
  `menu_idle 0.00` — exit 0.
- Negative (fake baseline with `wheel_scroll` 60 fps → min 41.0):
  `FAIL: wheel_scroll: 22.84 fps < min 41.00 fps` — exit 1, contract JSON fail.
- `tools/parity/run --checks fps-gate --hosts macos`: pass, High FPS row macos = pass.

## Other hosts

- `linux`, `windows`, `android`, `ios`, `y2reborn-sdk`, `y1`: skip with a
  specific reason (no runnable host/device on this Mac; iOS simulators forbidden
  here; Windows runner does not cross-compile yet).
- `iridium-y2`: probed over SSH (`root@y2pod` 192.168.1.72, `root@y2pod-usb`
  10.42.0.1, ConnectTimeout=5) — unreachable (No route to host / timeout), so
  skip with reason. If reachable the module runs `tools/classic-fps.sh reprise 15`
  over SSH; that path is built, not verified.
- VPOD-28's dual-device rig report had not landed by lane end; its numbers are
  not consumed yet and this gate does not duplicate the rig.

## Notes for other lanes (from the headless harness work)

1. **Folder-drive headless runs need `PODIUM_GUID` matching the drive's SysInfo
   GUID** (the app passes it via `prepare-guest` env). Without it the guest sees
   the runner default GUID `000A2700137F2820` while the iTunesDB is signed for
   `000A270012345678` (or the drive's SysInfo GUID), silently ignores the signed
   library and shows "No Movies"/"No Music". `fps-gate` reads FireWireGuid from
   `iPod_Control/Device/SysInfo` and passes `PODIUM_GUID`.
2. On the main menu a bare `e` detent moves **two** rows with default
   `WHEEL_UNITS=8`; a touch-detent gesture (`T` + `e`… + `&`) moves one row per
   detent. Closed-loop frame feedback (blue selection band) makes navigation
   reliable; the TV-out prompt On→Off is `T` + 3× `e` @20 ms + `&`.
3. Frameout is change-driven: a static menu (or a static SMPTE-bar video) stops
   presenting; video FPS needs a motion fixture. Mid-session blank/black
   transition frames are legitimate (recorded as `blank_frames`, not failed).

Evidence + renders: `~/.capy/artifacts/captain-christopher-cross-platform/renders/VPOD-51/`.
Report: `~/.capy/artifacts/captain-christopher-cross-platform/reports/VPOD-51.md`.

— VPOD-51 (Capy)
