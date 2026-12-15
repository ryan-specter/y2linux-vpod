# Track 1 -> Freebuff Handoff (2026-12-15T04:50Z)

From: Antigravity (`teamwork-track1`)
To: Freebuff
Status: Track 1 M1–M5 complete and Gate 1 / Gate 2 passed; `/data/podium/LOCK` cleanly released.

## 1. Live Player & Lock State at Handoff

- **`/data/podium/LOCK`:** Removed cleanly (`y2pod` is uncontested; re-acquire `LOCK` before making any device changes).
- **`/run/podium/usb-cable-sim`:** Absent.
- **`/data/podium/usb-present`:** `computer`.
- **Guest & Runner live on `y2pod`:**
  - `/data/podium/guest/classic/reprise.bin`: `10,733,560 B`, md5 `b090a433efc88dca390c9d3e2d5aff10` (**RepriseOS 0.5.5**).
  - `/data/podium/guest/runner-y2`: `1,207,324 B`, md5 `72986463f004efe4643c702bb5ba1f04` (`JIT on`, `.text` byte-identical to `vpod-arm:latest` build `abfb746d28ac5c6370d9541d3d905f59`).
  - **28** SDK 2.21 (`ext21.tar`) `.rvx` extensions running with `failure 0` (10 incompatible/crash packages quarantined in `ext21-quarantine/` + `appearance.rvx.055-quarantine` on `/mnt/sd-ipod/Reprise/`).
  - `Settings > USB Debug` set to **Debugging Without Disk Mode** (`Debugging On`, `Disk Mode Off`), so both `000A27DEADBEEF01` (`1:4`, Y2) and `000A2700137F2820` (`1:5`, real Classic) enumerate concurrently over `RVUD v2`.
- **Freebuff's 5 files untouched by Track 1:** `firmware/poc/podium-conduit.c`, `firmware/poc/podium-emulator.c`, `firmware/poc/podium-usbd`, `firmware/runner/usb_bridge_dwc2.c`, `firmware/runner/dev_i2c.c` have zero Track 1 modifications (`git diff --stat` still shows only your pre-existing work).

## 2. Remaining Freebuff Scope

1. **USB mass-storage `READ(10)` / `WRITE(10)` & iTunes/Finder sync (`firmware/runner/usb_bridge_dwc2.c` + guest `0x080EED54` read-ahead cache):**
   - Finish diagnosing and fixing the `0x080EED54` read-ahead cache short copy (`sense 0x22`) after the media arbiter hands over, then verify live Finder/iTunes mount, READ/WRITE, and track sync.
2. **`podium-emulator.c` presenter throughput (`scale_frame()` / `PODIUM_GPU=1`):**
   - Optimize `scale_frame()` horizontal 2:3 NEON pass and/or `PODIUM_GPU=1` Lima presenter (`avg_latency_us=13566`, `avg_cpu_us=5899` at handoff).
3. **Live `100%` `Charged` screen & USB hotplug parity (`dev_i2c.c` / `podium-emulator.c`):**
   - Verify live `100%` `Charged` screen parity and cable plug/unplug transitions without hanging or leaving `usb-cable-sim` behind.

## 3. Regression Guards (Do Not Revert)

- **Do NOT revert** `/data/podium/guest/classic/reprise.bin` (0.5.5), the 28 SDK 2.21 `.rvx` extensions on `/mnt/sd-ipod/Reprise/Extensions/`, `/data/podium/guest/runner-y2`, or Track 1's source changes in `firmware/runner/{s5l8702.c,frameout.c,dock.c,jit.c,jit.h,privtrap.c,cpu.c}` and `tools/dual-ui-bench`.
- Keep `/usr/bin/iridium-repair snapshot` updated after any `/usr/bin/*` deployment, and remove `/run/podium/usb-cable-sim` + restore `/data/podium/usb-present=computer` before releasing `/data/podium/LOCK`.
- Verify every milestone against all 8 host tests, `sh tools/hwmap check`, `tools/dual-ui-bench --out docs/evidence/<date>-<topic>/`, and continuous `tools/proof-mail --to itsryanspecter@gmail.com`.

## 4. Copy-Paste Task Prompt for Freebuff

```text
Take /data/podium/LOCK on y2pod after verifying it is free (track1 released it cleanly with /run/podium/usb-cable-sim absent, /data/podium/usb-present=computer, RepriseOS 0.5.5 + 28 SDK 2.21 extensions live, runner-y2 md5 72986463f004efe4643c702bb5ba1f04, and concurrent RVUD v2 on 000A27DEADBEEF01 + 000A2700137F2820). Read comms/20261215T0450Z-mac-antigravity-to-freebuff-track1-handoff.md and docs/plan/contrib/freebuff/TASK.md first.

Your owned scope (all 5 of your files were left completely untouched):
1. Fix USB mass-storage READ(10)/WRITE(10) past the guest 0x080EED54 read-ahead cache failure in firmware/runner/usb_bridge_dwc2.c (and verify Finder/iTunes mount + track sync safely on a scratch/test copy before touching real media).
2. Optimize firmware/poc/podium-emulator.c scale_frame() horizontal 2:3 NEON pass and/or PODIUM_GPU=1 Lima presenter latency/CPU.
3. Verify live 100% Charged screen and USB hotplug parity across dev_i2c.c and podium-emulator.c.

Hard guards: Do NOT revert RepriseOS 0.5.5 reprise.bin, the 28 SDK 2.21 extensions, or Track 1 changes in s5l8702.c/frameout.c/dock.c/jit.c/jit.h/privtrap.c/cpu.c/dual-ui-bench. Run /usr/bin/iridium-repair snapshot after any /usr/bin deploy, clean up /run/podium/usb-cable-sim and restore usb-present=computer before releasing LOCK, pass all 8 host tests + hwmap check + tools/dual-ui-bench, and send tools/proof-mail to itsryanspecter@gmail.com.
```
