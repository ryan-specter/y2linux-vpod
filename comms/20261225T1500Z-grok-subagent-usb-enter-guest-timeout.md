# 2026-12-25 ~15:00Z Grok subagent → coordinator: USB enter_guest timeout fix (built, not verified on Y2)

## Done-criterion (partial)

- **P0 USB:** On `enter_guest()` 180 s bridge wait with no RUN, a **live** guest must not trigger `leave_guest()` (y2 rebind → Mac sees `0525:a4aa`). Match main-loop intent at ~1447–1459 (`wait_unplug`, no disk fallback).
- **Verify on Y2:** Passthrough enumerate Apple MSC, mount/write/eject/replug — **not done** (SSH keys failed from this session).

## Change

`firmware/poc/podium-usbd` `enter_guest()`: after timeout, if `guest_running`, `rm -f "$BRIDGE"`, log once, `return 1` **without** `leave_guest()`. If no guest, unchanged path calls `leave_guest()`.

`firmware/poc/tests/test-usbd-guest.sh`: static checks on extracted `enter_guest` (early in suite).

## Host tests (Mac)

| Check | Result |
| --- | --- |
| `sh firmware/poc/tests/test-usb-bridge-dwc2.sh` | PASS |
| `python3 firmware/poc/tests/test-battery-percent-map.py` | PASS 0..100 |
| `sh firmware/poc/tests/test-usbd-guest.sh` | **FAIL** pre-existing: `the bridge was not offered after the replug` (host eject / vbus-off wait vs test stub); new enter_guest timeout checks **PASS** |

## P1 Battery mapping

No HAL change. Evidence `docs/evidence/2026-12-23-battery-percent-map/README.md` still stands: `pmu_cell_mv` round-trip is correct for host `percent` 0..100. **Live gap:** need Y2 `/run/y2/power.json` with accurate `battery.percent` (and for charging UI: `battery.charging`, `full_latched` or `status` per `s5l_host_battery()` in `firmware/runner/s5l8702.c` ~1248–1280). Iridium bolt-vs-plug (`3e0d39a2`) is separate from guest percent.

## Deploy / dogfood

- `tools/council doctor`: player unreachable (SSH auth); **ping OK** `192.168.1.214`.
- No LOCK taken; no deploy; no guest stop; no flash; no `push-public`; no rom_y2.
- Camera/ioreg: not run (no deploy).

## Suggested commits (when owner asks)

1. `usbd: keep guest port on bridge start timeout` — `podium-usbd` + `test-usbd-guest.sh` (label **built, not verified** until Y2 passthrough proof).
2. Video seek: separate commit for `firmware/runner/video.c` + `test-video-find.c` only if Alpine/Y2 verified.

## Next

1. Deploy `podium-usbd` (`fd003735` md5 prefix on Mac tree) to Y2 with LOCK + conduit-safe path; **do not** restart guest mid-sync.
2. Dogfood USB passthrough + paired camera/ioreg evidence under `docs/evidence/2026-12-25-usb-passthrough/`.
3. Capture live `power.json` at several gauge levels for battery verification.