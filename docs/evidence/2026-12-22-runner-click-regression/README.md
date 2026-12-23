# Runner click regression, 2026-12-22 (Freebuff)

Terminal only, Colima VM (aarch64), classic emulator in Docker. No Y2 was touched.

## Builds compared

| Name | Source | md5 |
| --- | --- | --- |
| current | tree at 20:57Z (click change + usb_bridge start-over + op23 20 s) | `ea33b0d6b26fb6cfb05d61d677b8ffc0` |
| HEAD | `git` HEAD `6099f694` | `e4dccf23a85819d6005ae253e2162d78` |

Guest bodies: RepriseOS `firmware/guest/classic-2.0.5/reprise.bin` md5
`b090a433efc88dca390c9d3e2d5aff10`; stock osos `686d8e89...`; Rockbox 6G
`edb9f2bf...`. Disk for RepriseOS: `disks/reprise.img` md5
`a056b8de6f4f5668c4c4e5940fbbc13d`. Plan `rig/plan-lean.json`: boot to
main menu, wheel 4 detents, Select, Menu, idle 60 s.

## Result

**Current tree gives ZERO click events on RepriseOS although Settings > Clicker
is On.** HEAD gives clicks for the same input. This fails the rule "clicker On
gives one per row" and should block the click change until fixed.

| Runner | Guest | Clicker | Keys sent (clickable) | Click events | Min interval | FATAL/abort | Idle 60 s | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| HEAD | RepriseOS 0.5.5 | On (Settings shows On) | wake L,U,C; 4 wheel + Select | 5 | 0.992 s | 0 / 0 | no (exit 124 at 168.1 s; Menu/idle not reached) | `formal-lean-reprise-head-on`: buttons C at 131.7 s and 4 wheel at 161-164 s |
| current | RepriseOS 0.5.5 | On | wake L,U,C; 4 wheel + Select + Menu | **0** | n/a | 0 / 0 | no in lean run (only `idle60-start`); yes in full run `formal-reprise-current-on` (191 s) | `formal-lean-reprise-new-on2`: 0 clicks, 168.9 s, 76 presents, 0 FATAL |
| current | stock osos 2.0.5 | not run | | | | | | not run (time) |
| current | Rockbox 6G | not run | | | | | | not run (Rockbox menu plan not prepared) |
| HEAD | stock osos / Rockbox | not run | | | | | | not run (time) |
| Clicker Off | any | not run | | | | | | not run (menu path to Clicker not completed) |

Correction: `formal-reprise-current-on` was built at 18:24 from the current
tree before the 20:36 `usb_bridge` edit; it had 0 click events too (click change
was already in the tree). So both current runs agree: 0 clicks.

## What the logs show

- `formal-lean-reprise-head-on/runner.log`: HEAD emits `FRAMEOUT_EVENT_CLICK`
  from the front end on `e`, `C`, `M`; harness summary `click_events=5`.
- `formal-lean-reprise-new-on2/runner.log` and `formal-reprise-current-on/runner.log`:
  current tree has no click events (`event_counts` only `2`, `3`, `5`).
  `hooks: clicker-route at 00051594 runs natively` is present. The guest's
  piezo timer path in `s5l8702.c:2311` did not pulse on wheel input in the
  emulator on this image; removing the front-end click removed the events.
- No FATAL, data abort or panic in any RepriseOS run. Audio bytes were produced
  (current 50,260 KB in the full 191 s run; no audio lost).

## Commands

```sh
# host tests (Mac)
sh firmware/poc/tests/test-usb-reset-state.sh
sh firmware/poc/tests/test-usb-bridge-dwc2.sh
# click runs (inside Colima VM)
cd /tmp/click-regression
python3 harness.py --name formal-lean-reprise-new-on2 \
  --runner /tmp/click-regression/build/runner-host-current-new \
  --body /tmp/click-regression/bodies/reprise.bin \
  --disk-source /tmp/click-regression/disks/reprise.img \
  --plan /tmp/click-regression/plan-lean.json
# HEAD build same command with runner-host-head
```

## Not verified

- stock osos 2.0.5 and Rockbox 6G click runs: not run.
- Clicker Off (none) not run.
- Three-firmware old/new table and `tools/test-classic-ui`,
  `tools/test-classic-disk`, `test-s5l8702.sh`, `test-dwc2.sh`,
  `test-usb-bridge-dwc2.sh` (only the two reset/bridge host tests ran).
- Not on Y2, no real clicker audio capture beyond runner audio bytes.
