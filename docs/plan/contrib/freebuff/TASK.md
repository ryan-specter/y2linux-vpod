# Freebuff — contribution task

Read `docs/plan/README.md`, then `01-implementation-plan.md` §3-§5, then
`12-coverage.md`.

Your area: **the lab, the coverage harness and the sync experiments**.

1. Build `tools/verify` (T0.2) and prove it on one row: boot, menu, Clock.
2. Build `tools/coverage` (T0.14): the six ledgers write a `run.json` with a
   verdict, and an unlisted window fails the run.
3. Calibrate the Mac camera (T0.3) and add the macOS branch of the audio check
   (T0.4). The mic is mono and there is no line-in; say what that limits.
4. Run the sync experiments E1-E5 in `05-sync-and-library.md` on a scratch
   volume first. Never write the owner's only library.
5. Prove the USB passthrough switch in both states (U2.1, U2.2, S2.13): on gives
   the guest's own USB screen, off gives charger-only and a usable guest.
6. Record the results and every not-checked item in
   `docs/plan/contrib/freebuff/<UTC date>-<topic>.md`.

Take `/data/podium/LOCK` before stopping the guest. Never answer SCSI for the
guest. If a host sync cannot be started from this machine, say so and leave the
exact human action that would start it.

## Revision 6 addition

Own two new rows, in this order:

1. **T0.16, the wedge guard.** A guest can stop at `PV_CL_RESTORE`
   (`pc=0f000880`, IRQ masked) while `runner.log` keeps writing every 2 s, so the
   log-stale rule never fires. Parse the two newest `gt=` values; restart when
   `gt` is unchanged for 3 samples, CPU is high and no frame arrived for 10 s.
   Keep the log rule as a second signal. Gate: inject a freeze, recovery in
   15 s, 10 clean cycles.
2. **T0.20, `tools/classic-usbdebug`.** A host driver for the RepriseOS USB
   Debug extension: INFO (`0xD0`), READ (`0xD1`), INPUT (`0xD4`), PROFILE and
   SAMPLES (`0xD5`/`0xD6`). Read-only. Gate: INFO, one touch step and one
   framebuffer read from the desk Classic. Do not call `WRITE32`.

Update `WORKBOARD.md` for your rows in the same pass. Evidence goes under
`docs/evidence/2026-12-14-wedge-guard/` and `.../classic-oracle/`.

## Active coordination lock & split (2026-12-14 22:25Z)

- Read `comms/20261214T2225Z-mac-antigravity-to-freebuff-coordination.md` first.
- **One session on `y2pod` at a time:** never write `/run/podium/usb-cable-sim`, `/data/podium/usb-present`, `/usr/bin/*`, or inject keys unless *your* session holds `/data/podium/LOCK`.
- Whenever you deploy to `/usr/bin/`, run `/usr/bin/iridium-repair snapshot` so `S90conduit` does not revert your binaries on reboot.
- Clean up `/run/podium/usb-cable-sim` and restore `computer` in `/data/podium/usb-present` before releasing `/data/podium/LOCK`.
- Do **not** edit `firmware/runner/{s5l8702.c,dev_dwc2.c,usb_classic.c,jit.c}` or `tools/dual-ui-bench` (Antigravity active track).

## Track 1 & M4 Handoff Update (2026-12-15T08:10Z)

Read `comms/20261215T0450Z-mac-antigravity-to-freebuff-track1-handoff.md` and `comms/20261215T0810Z-mac-m4-to-freebuff-usb-dwc2-handoff.md`. Track 1 M1–M5 passed Gate 1 and Gate 2 (`docs/evidence/2026-12-15-dual-final/report.md`), and M4 Phase 1 completed the runner-side USB DWC2/MSC/eject audit and host tests (`dev_dwc2.c`, `usb_classic.c`, `disk_extent.c`, `test-dwc2.c`), leaving all 5 Freebuff files (`podium-conduit.c`, `podium-emulator.c`, `podium-usbd`, `usb_bridge_dwc2.c`, `dev_i2c.c`) completely untouched.

### Remaining Scope & Specific Changes Needed in Your 5 Locked Files

1. **`firmware/runner/usb_bridge_dwc2.c` (`S2.3` READ(10)/WRITE(10), EP0 OUT data & multi-packet IN):**
   - **`ep0_out()` (lines 206-220):** Both RepriseOS (`0x080e4d74`) and the 6G guest (`usb_dw_ep0_recv`) re-arm `EP0 OUT` for the next `SETUP` with `SNAK` (`1<<27`, setting `NAKSTS`) *before* decoding the `SETUP` and arming the OUT data buffer with `CNAK`. Guard `b.c.data` delivery/freeing on `!NAKSTS` (or check `done`) while still clearing `b.reset_pending = 0` and calling `pump()` on `EPENA | SNAK`.
   - **`ep0_in()` (line 192):** End the IN data stage on `(uint32_t)n == 0 || (n % dwc2_bridge_ep0_mps()) != 0 || b.c.got >= b.c.wlen` so >64-byte single-arm short replies do not hang waiting for a ZLP.
   - **`S2.3` `0x080EED54` (`READ(10)`):** Disassembly shows `0x080eed54` (`vtable+0x10`) is `0x081cf380` -> `0x08156710` -> `0x0828b390` -> `0x08289dec`, which arms `DIEPCTL3` (`EP 0x83` IN) via `0x080fcd08` and waits on `0x0828ab6c` (it is *not* a cache `memcpy`). Follow M4 Phase 2's live `S2.3` capture (`classic-probe rvud disk-mode on` + `VPOD_USB_XFER_TRACE=1`) to finish `READ(10)`/`WRITE(10)` and Finder/iTunes sync on a scratch copy first.
2. **`firmware/poc/podium-usbd` (`S2.3`, `diskutil eject`, `B4.1`):**
   - Require `classic-probe rvud disk-mode on` for `S2.3` MSC testing (`Disk Mode Off` intentionally returns `02/3a/00`).
   - Handle clean bridge teardown after `START STOP UNIT` (`0x1b` `LoEj=1`) / `DCTL.SftDiscon` (`USB_BRIDGE_EJECT_GRACE_MS`) without falling back to `still_linux_disk` or re-attaching while cable power stays on; keep 6G MSC + HID alive across its `DCTL` reconnect.
3. **`firmware/poc/podium-emulator.c`, `firmware/poc/podium-conduit.c`, `firmware/runner/dev_i2c.c`:**
   - Optimize `scale_frame()` horizontal 2:3 NEON pass and/or `PODIUM_GPU=1` Lima presenter (`podium-emulator.c`), keep `panel_owned_by_another()` (`podium-conduit.c`), and verify live `100%` `Charged` screen & USB hotplug parity (`dev_i2c.c` / `podium-emulator.c`).
4. **Do NOT revert** RepriseOS 0.5.5 `reprise.bin` (`b090a433efc88dca390c9d3e2d5aff10`), the 28 SDK 2.21 `.rvx` extensions, `/data/podium/guest/runner-y2`, M4 fixes (`dev_dwc2.c`, `usb_classic.c`, `disk_extent.c`, `test-dwc2.c`), or Track 1/M3 files (`s5l8702.c`, `frameout.c`, `dock.c`, `uartc.c`, `jit.c`, `jit.h`, `privtrap.c`, `cpu.c`, `tools/dual-ui-bench`).
5. **Required verification:** Pass all 8+ host tests (`test-dwc2.sh`, `test-usb-bridge-dwc2.sh`, `test-usbd-guest.sh`, `test-pc-watch.sh`, `test-s5l8702.sh`, `test-extents.sh`, `test-classic-usb.sh`, `test-dock.sh`) + `sh tools/hwmap check` + `tools/dual-ui-bench`, run `/usr/bin/iridium-repair snapshot` on `/usr/bin` deploys, and send continuous `tools/proof-mail` updates to `itsryanspecter@gmail.com`.

### Copy-Paste Prompt

```text
Take /data/podium/LOCK on y2pod after verifying it is free (track1 released it cleanly with /run/podium/usb-cable-sim absent, /data/podium/usb-present=computer, RepriseOS 0.5.5 + 28 SDK 2.21 extensions live, runner-y2 md5 72986463f004efe4643c702bb5ba1f04, and concurrent RVUD v2 on 000A27DEADBEEF01 + 000A2700137F2820). Read comms/20261215T0450Z-mac-antigravity-to-freebuff-track1-handoff.md and docs/plan/contrib/freebuff/TASK.md first.

Your owned scope (all 5 of your files were left completely untouched):
1. Fix USB mass-storage READ(10)/WRITE(10) past the guest 0x080EED54 read-ahead cache failure in firmware/runner/usb_bridge_dwc2.c (and verify Finder/iTunes mount + track sync safely on a scratch/test copy before touching real media).
2. Optimize firmware/poc/podium-emulator.c scale_frame() horizontal 2:3 NEON pass and/or PODIUM_GPU=1 Lima presenter latency/CPU.
3. Verify live 100% Charged screen and USB hotplug parity across dev_i2c.c and podium-emulator.c.

Hard guards: Do NOT revert RepriseOS 0.5.5 reprise.bin, the 28 SDK 2.21 extensions, or Track 1 changes in s5l8702.c/frameout.c/dock.c/jit.c/jit.h/privtrap.c/cpu.c/dual-ui-bench. Run /usr/bin/iridium-repair snapshot after any /usr/bin deploy, clean up /run/podium/usb-cable-sim and restore usb-present=computer before releasing LOCK, pass all 8 host tests + hwmap check + tools/dual-ui-bench, and send tools/proof-mail to itsryanspecter@gmail.com.
```

