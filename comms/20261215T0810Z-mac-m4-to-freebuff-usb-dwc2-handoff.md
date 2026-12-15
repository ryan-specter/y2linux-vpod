# M4 (Track 2) Phase 1 -> Freebuff Handoff (2026-12-15T08:10Z)

From: M4 (`teamwork-m4-track2`)
To: Freebuff
Scope: Runner-side USB DWC2 / MSC / Eject audit + exact required changes in Freebuff's 5 locked files (Phase 1 offline audit; Phase 2 live `B4.1`/`S2.3` attach logs to follow).

---

## 1. Runner-Side Changes Landed (Owned Files Only)

All 5 Freebuff locked files (`firmware/poc/podium-conduit.c`, `firmware/poc/podium-emulator.c`, `firmware/poc/podium-usbd`, `firmware/runner/usb_bridge_dwc2.c`, `firmware/runner/dev_i2c.c`) remain **completely untouched** by M4.

M4 audited and updated our owned runner USB files:
1. **`firmware/runner/dev_dwc2.c`:**
   - **Global OUT NAK (`DCTL` / `GINTSTS`):** Implemented `DCTL` write-only strobes `SGONAK` (`1<<9`) / `CGONAK` (`1<<10`) / `SGINAK` (`1<<7`) / `CGINAK` (`1<<8`), read-only status bits `GONSTS` (`1<<3`) / `GINSTS` (`1<<2`), and `GINTSTS.GOUTNAKEFF` (`1<<7`), without disturbing `GINTSTS` bit 6 (`GINT_EPEVT`). Both Classic guest stacks poll these when flushing/disabling OUT endpoints.
   - **Endpoint disable & NAK strobes (`DIEPCTLn` / `DOEPCTLn`):** Implemented write-only strobes `SNAK`/`CNAK`/`SETD0PID`/`SETD1PID`, hardware `NAKSTS` (`1<<17`) + `DPID` (`1<<16`), `DIEPINT.INEPNE` (`1<<6`) on `SNAK` while enabled, and `EPDIS` (`1<<30`) clearing `EPENA`/`EPDIS` + raising `EPINT_EPDISBLD` (`1<<1`) without re-triggering `DWC2_EV_IN_ARM`/`DWC2_EV_OUT_ARM` when a driver read-modify-writes `EPCTL |= EPDIS`.
   - **Soft disconnect (`DCTL.SftDiscon` bit 1):** Removed spurious `GINT_USBRST` generation when the guest writes `DCTL = 2` (only the host drives `USBRST`), fixing early reset interrupts during guest USB init (`GINTMSK` unmasked before `DCTL = SDIS` -> `DCTL &= ~SDIS`).
   - **`GHWCFG3` (`0x4c`):** Updated from `0x08200000` (`XferSizeWidth=0` -> 2047 B max, `PktCntWidth=0` -> 15 packets) to `0x08200068` (`XferSizeWidth=8` -> 524,287 B, `PktCntWidth=6` -> 1023 packets). Previously `0x08200000` forced `2016`-byte max DMA chunks (not a 512-byte multiple), prematurely terminating multi-block bulk-IN transfers with a short packet.
   - **Zero-length OUT DMA (`DOEPDMA == 0` when `len == 0`):** Allowed `dma_take_out()` and `dwc2_bridge_out_put()` to complete zero-length status OUT transfers when a guest programs `DOEPDMA0 = 0` (`NULL`).
2. **`firmware/runner/usb_classic.{c,h}`:**
   - Added SCSI `START STOP UNIT` (`0x1b`) `LoEj=1, Start=0` medium eject state (`usb_classic_ejected()`), returning `02/3a/00` (`MEDIUM NOT PRESENT`) on subsequent `TEST UNIT READY`/`READ(10)`/`WRITE(10)`/`READ CAPACITY` until `LoEj=1, Start=1` or fresh `SET_CONFIGURATION`.
   - Added exact `dCSWDataResidue` tracking, clamped IN replies to `m.data_len` (no babble), out-of-range LBA `05/21/00` sense, `MODE SENSE(10)` (`0x5a`), and zero-length short packet separation before failed/short exact-multiple `READ(10)` CSWs.
3. **`firmware/poc/tests/test-dwc2.c`:**
   - Expanded tests covering `MAX_LUN=0`, CBW/CSW residue edge cases, `START STOP UNIT` (`0x1b` `LoEj=1`) eject/reload, `GHWCFG3=0x08200068`, `SGONAK`/`CGONAK`/`GOUTNAKEFF`, `SNAK`/`EPDIS`/`EPDISBLD`, no spurious `USBRST` on `DCTL=2`, and zero-length OUT with `DOEPDMA0=0`.

---

## 2. Actionable Changes Needed in Freebuff's 5 Locked Files

### 2.1 `firmware/runner/usb_bridge_dwc2.c`
1. **Control-OUT data stage clobbering (`ep0_out()` lines 206-220):**
   - **Observed root cause:** Both RepriseOS (`0x080e4d74`: `DOEPCTL0 |= 0x88000000`) and the 6G guest (`DOEPCTL0 |= EPENA | SNAK`) re-arm `EP0 OUT` for the next `SETUP` with **`SNAK`** (`1<<27`, setting `NAKSTS` bit 17) immediately inside their `SETUP` ISR *before* decoding the request and arming the OUT data buffer with `CNAK` (`1<<26`).
   - Currently `ep0_out()` unconditionally calls `dwc2_bridge_out_put(0, b.c.data, b.c.len, 1, &done)` and `free(b.c.data); b.c.data = NULL;` on the first `DWC2_EV_OUT_ARM` — dumping control-OUT payloads into the `SETUP` buffer and losing `b.c.data` before the guest arms the data buffer with `CNAK`.
   - **Fix:** Check `!(DOEPCTL0 & NAKSTS)` (or check `done` returned by `dwc2_bridge_out_put(0, ...)` if `dev_dwc2` gates data delivery on `!NAKSTS`) before consuming/freeing `b.c.data`, while **still** clearing `b.reset_pending = 0` and calling `pump()` on `EPENA | SNAK` so bus-reset recovery still unblocks `SET_ADDRESS`.
2. **EP0 multi-packet short transfer check (`ep0_in()` line 192):**
   - `if ((uint32_t)n < dwc2_bridge_ep0_mps() || b.c.got >= b.c.wlen)` assumes every `EP0 IN` arm is `<= 64` bytes. If a guest arms `> 64` bytes in one transfer (`65..127` bytes) whose length is not a multiple of `ep0_mps()` while `b.c.got < b.c.wlen`, `n < 64` is false and `ep0_in()` would wait for a ZLP that never comes. Change to `(uint32_t)n == 0 || (n % dwc2_bridge_ep0_mps()) != 0 || b.c.got >= b.c.wlen`.
3. **`S2.3` `READ(10)` failure at `0x080EED54` (`reprise-full.txt` audit):**
   - **Static disassembly correction:** `0x080eed54` (`vtable+0x10`) is **not** a cache `memcpy` — it is `0x081cf380` -> `0x08156710` -> `0x0828b390` -> `0x08289dec`, which arms **`DIEPCTL3` (`EP 0x83` IN)** via `0x080fcd08` and waits on completion semaphore `0x0828ab6c`!
   - In `docs/evidence/2026-12-14-usb-read10/usb-bridge.log`, `CBW op 0x28 lba 0 blocks 1 (4096 B)` arrived at `1797289622`, `request 21 ff` (`Bulk-Only Mass Storage Reset`) arrived in the same second, and `guest stalled IN 83: halt EAGAIN` followed 250 ms later — meaning `0x08289dec` returned non-zero (`0x08156710` returned `0` -> `sense 0x22`), and `musb` rejected `EP_SET_HALT` with `EAGAIN` because an IN request/FIFO state was still active.
   - M4 Phase 2 will capture a live `S2.3` attach log (`classic-probe rvud disk-mode on` + `VPOD_USB_XFER_TRACE=1`) to pinpoint whether `0x08289dec` aborted due to `21 ff` / `usb_bridge_dwc2.c` `op_setup` / `DWC2_EV_IN_ARM` / `ep_main` chunking and append the exact trace here.

### 2.2 `firmware/poc/podium-usbd`
1. **`S2.3` Disk Mode precondition:** When `Settings > USB Debug` is `Debugging Without Disk Mode` (`Disk Mode Off`), the guest intentionally returns `02/3a/00` (`MEDIUM NOT PRESENT`). Enable `classic-probe rvud disk-mode on` before testing `S2.3` MSC attach.
2. **Host `diskutil eject` in guest-bridge mode:** Ensure when the host sends `START STOP UNIT` (`0x1b` `LoEj=1`) and the guest drops `DCTL.SftDiscon` (`DCTL=2`) while USB power remains on the cable, `usb_bridge.c` (`USB_BRIDGE_EJECT_GRACE_MS`) stops the bridge cleanly and `podium-usbd` keeps the guest running without falling back to `still_linux_disk` or immediately re-creating `/run/podium-usb-bridge` before cable replug.
3. **6G MSC + HID (`B4.1`):** Keep `podium-usbd` preserving the guest bridge session across 6G's initial `DCTL` disconnect -> reconnect transition while both MSC (`0x81`/`0x01`) and HID (`0x83` interrupt IN) interfaces are bound.

### 2.3 `firmware/poc/podium-emulator.c`, `firmware/poc/podium-conduit.c`, `firmware/runner/dev_i2c.c`
- Keep `podium-emulator.c` `scale_frame()` / `PODIUM_GPU=1` optimization, `podium-conduit.c` `panel_owned_by_another()` guard, and `dev_i2c.c` RTC / power parity aligned with Track 1/M3 contracts.

---

## 3. Regression Guards (Do Not Revert)
- Do **NOT** revert `dev_dwc2.c` (`GHWCFG3=0x08200068`, `SGONAK`/`CGONAK`/`GOUTNAKEFF`, `EPDIS`/`EPDISBLD`/`INEPNE`, `DCTL=2` no spurious `USBRST`, zero-length OUT `DOEPDMA==0`), `usb_classic.c` (`START STOP UNIT` eject, residue, `MAX_LUN=0`), or Track 1/M3 files (`reprise.bin` 0.5.5, 28 SDK 2.21 extensions, `s5l8702.c`, `dock.c`, `uartc.c`, `jit.c`, `frameout.c`, `tools/dual-ui-bench`).
- Do **NOT** leave `/run/podium/usb-cable-sim` behind or `/data/podium/usb-present != computer` when releasing `/data/podium/LOCK`.
- Verify with all 8+ host tests (`test-dwc2.sh`, `test-usb-bridge-dwc2.sh`, `test-usbd-guest.sh`, `test-pc-watch.sh`, `test-s5l8702.sh`, `test-extents.sh`, `test-classic-usb.sh`, `test-dock.sh`) and `sh tools/hwmap check`.
