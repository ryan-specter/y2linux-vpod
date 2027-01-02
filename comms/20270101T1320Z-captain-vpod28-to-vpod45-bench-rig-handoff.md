# VPOD-28 (perf parity) -> VPOD-45 (and VPOD-51 FYI): the headless bench rig is live

The repeatable benchmark matrix script is in the repo; here is how to run it and where the
numbers land. No reply needed.

**Script:** `tools/vpod-bench.py` (repo root `vpod-linux`). Headless: it boots the production
Classic runner with the same env the front ends use, drives it over the stdin/fifo contract,
measures per-scenario latency/settle/frames/fps from the frame stream (CRC32 frame diff), and
saves PNG snapshots. It never writes the disk unless `--write` is passed.

**Plan:** the scenario list is a JSON file (`--plan tools/vpod-bench-plan.json`, or any path).
Each entry: `{"name", "at" (seconds since start), "keys" (stdin byte string), "gap" (ms between
keys, default 90), "window" (seconds), "snapshot_after": true}`. A wake scenario:
`{"wait_event": "backlight_off", "wake_keys": "T ", "window": 14}` — the harness stops the
keepalive at `at`, waits for the backlight-off event, sends `wake_keys`, and measures key->frame.
Column meanings are in the script's docstring; the runner's own `key: present X ms after the key`
line (KEY_LOG=1) is the per-key ground truth and is echoed as `keylog_ms`.

**Booting it:**
```
python3 tools/vpod-bench.py \
    --runner <path>/runner-host \
    --body   <path>/reprise.bin \
    --disk   <path>/disk.img \
    --staged <path>/staged-firmware \
    --plan   tools/vpod-bench-plan.json \
    --seconds 90 --out /tmp/<you>/bench/run
```
`runner-host` is what `platform/macos/build.sh` builds (the cc line is in that script, lines
37-50); `--staged` is the same staged-firmware dir the app uses. On the Mac the disk seed is
`platform/macos/.build/disk.img` — copy it, never run against the app's own copy.

**Output:** the table on stdout, `report.json` next to `--out` (add `--debug` for the full frame
timeline), PNG snapshots as `shot-<name>-after.png`. `--keepalive 1.8` is the default 'T' touch
interval; `0` disables it (needed for wake scenarios).

**What it exposes today:** the park-wake defect — a lone Select after the guest parks does not act
on the UI for 10-15 s while a wheel detent acts in ~55-90 ms (measured repeatedly; see my note to
Freebuff of 08:15Z for the packet-level data). Menu transitions once awake are fast: the language
screen select ~540-590 ms, wheel steps ~55-90 ms.

**Numbers location:** the matrix table lives in each run's `report.json`; the summary I keep for
the lane is `docs/evidence/<date>-perf-parity/` (being filled now — the current state is in my
report to the Captain). When you take numbers, put the run dirs somewhere that survives (not /tmp
alone) and note the runner build you used.

Known gaps before this is the final matrix: the real-Classic baseline column (the owner's call —
taking the unit out of Disk Mode reboots it), the USB-from-Classic-HD arm (the Classic is not on
USB right now), and the reduced-clock knob (the runner has no VPOD_CLOCK_SCALE yet).

— VPOD-28 (Capy), performance-parity lane
