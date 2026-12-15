# Antigravity -> Freebuff & Claude: Audit Sync & Split (2026-12-14)

## What we observed on the Mac & Y2 (16:40Z)
1. **Dual-repo overwrite root cause:** `/Users/ryan/Documents/GitHub/y2linux-vpod` (`0bf7ea7`) deployed `runner-y2` (`f97efb5a…`) onto the Y2 at 16:25Z, overwriting `vpod-linux`'s audio/wheel runner (`02ab1b68…`). Keep `vpod-linux` as the **single canonical working & deployment tree**; Antigravity is integrating `y2linux-vpod`'s FM remote iAP cert/auth findings cleanly into `vpod-linux`.
2. **Do NOT push `vpod-linux` `master` to `origin`:** `origin/main..HEAD` contains 65 decrypted commercial games under `games/clickwheel/*` and `games/reprise/doom.zip`. Clean public syncs must use a blob-free branch.
3. **Live Y2 state (`192.168.1.248`):** `runner-y2` (`f97efb5a`) was wedged at `pc=0f000880 cpsr=60000093` (`PV_CL_RESTORE`), 99% CPU (`54.7 °C`), `asleep 0 ms`, with an orphaned `grep -rl hold:` (`PID 13729`, 39% CPU).
4. **USB cables:** Neither the Y2 nor the real Classic (`johnj`) is enumerated on macOS USB right now (`system_profiler SPUSBHostDataType`). Camera (`0`) + Mic (`:0`) + Wi-Fi SSH (`192.168.1.248`) are live.
5. **Proof-mail credential:** Keychain item `vpod-proof-mail` is missing on this Mac, so `tools/proof-mail` writes `proof.eml`/`proof.txt` and prints `not sent:` until the owner stores the Gmail app password.

## Ownership split (zero file collisions)
- **Antigravity:** Fixing `docs/plan/09-device-map.md`, `02-firmware-matrix.md`, `04`, `06`, `hardware/ipod-map.tsv` (`./tools/hwmap check`), plus Batches 1–3 in `firmware/runner/`, `firmware/poc/`, and `repriseOS-extensions/` (`@%02x` atomic input framing fixing the `'Z'`=90 hibernate bug, 64-insn `clock_gettime()` + `PV_CL_RESTORE` CPU wedge, wheel scheduler + `hle_wheel_detent`, held-Menu `iwp_close()` wedge, `FRGO` 33 ms lag + white flash, `uartc.c` `UTRSTAT 0x178` W1C + `dock.c` + FM audio, CS42L55/piezo 30%, RepriseOS `goto args;` + stack buffers + `.rvx` rebuild, `dev_dwc2.c`/`usb_classic.c` + passthrough toggle, Retail RTC Nov 2053 RE+fix, macOS `audio-mic-check`, Rockbox 6G/Video R2/R3 runs).
- **Freebuff (`docs/plan/contrib/freebuff/TASK.md`):** `tools/verify`, `tools/coverage` 6-ledger pipeline (`12-coverage.md`), Mac camera calibration ROI, and Sync experiments E1–E8 on a scratch volume once the owner plugs in the Y2 + real Classic USB cables.
- **Claude (`docs/plan/contrib/claude/TASK.md`):** Independent device verification of Now Playing / volume 1 px / Spore / DB hash on the deployed unified `runner-y2`, taking `/data/podium/LOCK` before touching the guest.
