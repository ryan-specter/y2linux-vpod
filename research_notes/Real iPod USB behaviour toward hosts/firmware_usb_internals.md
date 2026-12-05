# iPod-side USB internals (PP5021C/PP5022 5G/5.5G Video, S5L8702 Classic): what the firmware expects from the controller and power inputs

Source conventions. "RB" = Rockbox `master` fetched 2026-12-04 from github.com/Rockbox/rockbox (line numbers are from that fetch; the ARC driver in this snapshot contains recent SET_ADDRESS/bus-reset rework, so older checkouts differ). "EM" = emCORE source as mirrored at github.com/gmh5225/iPods-emcore (no official freemyipod git reachable). "Local" = read-only files in this workspace (paths relative to the workspace root). The workspace's own model is `firmware/runner/dev_arc.c`, `dev_i2c.c`, `usb_bridge.c`.
Note for the report writer: the workspace's AGENTS.md rule 1 forbids naming reference projects in product docs/code. These are research notes, so sources are named; strip attributions before anything goes into product documentation.

## 1. The PP502x ARC/ChipIdea device controller: registers, descriptors, interrupt flow, and how Rockbox drives it

### Takeaway
The PP502x USB block is an ARC/ChipIdea (EHCI-style "USBOTG") controller at 0xC5000000, CPU IRQ 20, with an operational register set at +0x140 and endpoint registers at +0x1AC..+0x1C8. Rockbox's `usb-drv-arc.c` depends on USBSTS bits (INT, RESET, PORT_CHANGE, SOF), ENDPTPRIME/ENDPTSTATUS/ENDPTCOMPLETE behaving as the ChipIdea manual describes, PORTSC bits 0/7/27, and OTGSC bit 9. The workspace model handles priming and completion, but it never latches USBSTS.RESET, USBSTS.SUSPEND, USBSTS.SOF or PORTSC.SUSP. Rockbox and probably the retail OS use those for bus-reset recovery, suspend and isochronous audio.

### Cited Findings
**Base, IRQ, endpoints**
- `USB_BASE 0xc5000000`, `USB_IRQ 20` (`USB_MASK = 1<<20`), `USB_NUM_ENDPOINTS 3` on PP5020/PP5022. The QH array "needs to be 2048 byte aligned" (`USB_QHARRAY_ATTR`). — [RB firmware/export/pp5020.h L31-36, L110, L127, L580](https://github.com/Rockbox/rockbox/blob/master/firmware/export/pp5020.h)
- The ARC block's IRQ is dispatched from the CPU IRQ handler at high priority (`else if (CPU_INT_STAT & USB_MASK) usb_drv_int();`). On iPod Video the cable interrupt comes through `CPU_HI_INT_STAT & GPIO2_MASK` with `GPIOL_INT_STAT & 0x10` → `usb_insert_int()`. — [RB firmware/target/arm/pp/system-pp502x.c L69-100](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/pp/system-pp502x.c)

**Register map** (offsets from 0xC5000000; [RB usb-drv-arc.c L37-66](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/usb-drv-arc.c))
- 0x000 ID, 0x004 HWGENERAL, 0x008 HWHOST, 0x00C HWDEVICE, 0x010 TXBUF, 0x014 RXBUF, 0x100 CAPLENGTH (byte), 0x120 DCIVERSION, 0x124 DCCPARAMS, 0x140 USBCMD, 0x144 USBSTS, 0x148 USBINTR, 0x14C FRINDEX, 0x154 DEVICEADDR, 0x158 ENDPOINTLISTADDR, 0x160 BURSTSIZE, 0x170 ULPI, 0x180 CONFIGFLAG, 0x184 PORTSC1, 0x1A4 OTGSC, 0x1A8 USBMODE, 0x1AC ENDPTSETUPSTAT, 0x1B0 ENDPTPRIME, 0x1B4 ENDPTFLUSH, 0x1B8 ENDPTSTATUS, 0x1BC ENDPTCOMPLETE, 0x1C0+4n ENDPTCTRLn.
- USBCMD: RUN 0x1, CTRL_RESET 0x2, SUTW 0x2000, ATDTW 0x4000, ITC 0x00FF0000. USBSTS: INT 0x1, ERR 0x2, PORT_CHANGE 0x4, FRM_LST_ROLL 0x8, SYS_ERR 0x10, IAA 0x20, RESET 0x40, SOF 0x80, SUSPEND 0x100, HC_HALTED 0x1000. USBINTR mirrors these (INT_EN 0x1, ERR 0x2, PTC 0x4, RESET 0x40, SOF 0x80, DEVICE_SUSPEND 0x100). — [RB usb-drv-arc.c L68-140](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/usb-drv-arc.c)
- DEVICEADDR: address in bits 31:25 (`USBDEVICEADDRESS_BIT_POS 25`). ENDPOINTLISTADDR mask 0xFFFFF800. — same file L153-158
- PORTSC1: CCS 0x1, CSC 0x2, PE 0x4, PEC 0x8, OCA 0x10, FPR 0x40, SUSP 0x80, PR (port reset) 0x100, line status 0xC00 (SE0/J 0x400/K 0x800), PP 0x1000, PTC 0xF0000 (test modes), PHCD (low-power) 0x800000, PFSC (force full speed) 0x01000000, speed 0x0C000000 (FULL 0, LOW 0x04000000, HIGH 0x08000000), PTW 0x10000000, PTS 0xC0000000 (UTMI 0, ULPI 0x80000000). — same file L155-224
- USBMODE: DEVICE = 2, HOST = 3, SETUP_LOCK_OFF 0x8, STREAM_DISABLE 0x10. OTGSC: B_SESSION_VALID 0x800, A_VBUS_VALID 0x200. — same file L226-270
- ENDPTCTRLn: TX_ENABLE 0x800000, TX_DATA_TOGGLE_RST 0x400000, TX_DATA_TOGGLE_INH 0x200000, TX_TYPE 0xC0000 (shift 18), TX_STALL 0x10000; RX_ENABLE 0x80, RX_TOGGLE_RST 0x40, RX_TOGGLE_INH 0x20, RX_TYPE 0xC (shift 2), RX_STALL 0x1. The toggle-reset, toggle-inhibit and data-sink/source bits are "Not EP0". — same file L236-252
- Pipe bit masks: OUT ep n = bit n, IN ep n = bit 16+n (`pipe2mask = {0x01,0x010000, 0x02,0x020000, 0x04,0x040000,...}`). These apply to PRIME/FLUSH/STATUS/COMPLETE. — same file L349-359

**dQH / dTD layout** ([RB usb-drv-arc.c L272-345](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/usb-drv-arc.c))
- dTD (32 B, 32-byte aligned): +0 next pointer (bits 31:5, T = bit 0); +4 token: total bytes 30:16, IOC bit 15, MultO 11:10, status 7:0 (ACTIVE 0x80, HALTED 0x40, DATA_BUFF_ERR 0x20, TRANSACTION_ERR 0x08); +8..+0x18 five buffer page pointers (page0 = full address, pages 1-4 = 4 KiB-aligned successors); +0x1C reserved, which Rockbox uses for software bookkeeping (original length, in-use flag, pipe).
- dQH (64 B per pipe, pipe = ep*2 + dir with IN = 1): +0 capabilities (Mult 31:30, ZLT-select bit 29 `QH_ZLT_SEL 0x20000000`, max packet length 26:16, IOS bit 15); +4 current dTD pointer; +8 dTD overlay (32 B: next, token, 5 pages, reserved); +0x28 setup buffer (8 bytes); +0x30..+0x3C software fields.
- `EP_MAX_LENGTH_TRANSFER 0x4000`. Rockbox splits each transfer into dTDs of at most 16384 bytes (`tdlen=MIN(len,16384)`, L937) with `NUM_TDS_PER_EP 4` ("4 transfer descriptors per endpoint allow 64k transfers, which is the usual MSC transfer size", L306-308). Only the last dTD keeps IOC (`prepare_td` clears IOC on the previous one, L1060-1079).
- EP0 queue heads: OUT `64<<16 | IOS | ZLT`, IN `64<<16 | ZLT` (`init_control_queue_heads`). Bulk endpoints use mps = 512 if `PORTSC1 & 0x08000000` (high speed), else 64 (`init_endpoint` L466-500, `usb_drv_port_speed` L674-677).

**Init sequence**
- `usb_reset_controller()` (PP502x glue): set 0x7000002C |= 0x3000000; DEV_EN |= DEV_USB0 (0x8) | DEV_USB1 (0x400000); pulse DEV_RS for each; DEV_INIT2 (0x70000020) |= INIT_USB (0x80000000); spin until `0x70000028 & 0x80`; 0x70000028 |= 0x2; wait 100 ms; XMB_RAM_CFG (0x7000003C) |= 0x47A. Outside the bootloader it then disables USB0/USB1/INIT_USB "until USB is detected via GPIO". The comment there says disabling USB0 in the bootloader "makes the OF not load". — [RB firmware/target/arm/pp/usb-fw-pp502x.c L101-127](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/pp/usb-fw-pp502x.c)
- `usb_drv_reset()`: clear RUN; sleep 50 ms; set CTRL_RESET and spin until it self-clears. On PP5022/PP5024 only, a PHY bring-up follows that must run after the controller reset: it toggles 0x70000060 low nibble/bit 5 and 0x70000028 bits 0x10000/0x800, then spins on `0x70000028 & 0x80`. — [RB usb-drv-arc.c L392-428](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/usb-drv-arc.c)
- `usb_drv_init()`: reset → USBMODE = DEVICE → (optional force-FS) → init EP0 QHs → ENDPOINTLISTADDR = qh_array → DEVICEADDR = 0 → USBINTR = INT|ERR|PTC|RESET (0x47) → enable CPU IRQ → USBCMD |= RUN. It then enables every non-control endpoint as BULK in both directions, citing "manual 32.9.5.18: leaving an unconfigured endpoint control will cause undefined behavior for the data pid tracking". — same file L503-548

**Interrupt flow** (`usb_drv_int`, L562-605)
- `status = USBSTS & USBINTR`. If RESET: write status back (W1C), `bus_reset()`, `usb_core_bus_reset()`, return (this skips any simultaneous IOC/SOF, "Do not dispatch ... using stale descriptors").
- If INT: W1C INT, then `if (ENDPTSETUPSTAT & 1) setup_received();` and `if (ENDPTCOMPLETE) transfer_completed();`. ERR, PORT_CHANGE and SOF are W1C'd. SOF also calls `sof_received()`, which is used only by the batched/isochronous path.
- `setup_received()` (L1081-1117): copy the 8 setup bytes from QH0+0x28, W1C ENDPTSETUPSTAT bit 0, flush EP0 OUT and IN (ENDPTFLUSH, spin until clear), W1C ENDPTCOMPLETE bits 0 and 16, cancel waiters, then `handle_set_address()` or `usb_core_setup_received()`. Rockbox does not use the SUTW tripwire.
- `transfer_completed()` (L1119-1171): W1C ENDPTCOMPLETE; for each pipe it walks its own dTD chain. If any dTD is still ACTIVE it skips the pipe ("controller sets the pipe bit ... even if the TD doesn't have the IOC bit set"). Length = Σ(original length − remaining bytes in the token).
- SET_ADDRESS (L1220-1234 plus L1150-1157): the driver stores the pending address, primes a ZLP on EP0 IN, and writes DEVICEADDR (`addr<<25`) only when that status stage completes with length 0. It does not use the "address advance" bit (bit 24).
- `prime_transfer()` (L912-1022): build the dTDs, set QH overlay next = first dTD, clear the overlay HALT/ACTIVE bits, `ENDPTPRIME |= mask`, then busy-wait with IRQs off (≥250 ms in 1 µs steps) for the PRIME bit to clear, aborting if USBSTS.RESET appears. Afterwards it requires `ENDPTSTATUS & mask` or `ENDPTCOMPLETE & mask`; otherwise it logs "no prime!" and returns -3. On EP0 it aborts (-4) if a new SETUP arrived.
- `bus_reset()` (L1173-1200): disable SOF IRQ; DEVICEADDR = 0; W1C SETUPSTAT and COMPLETE; wait up to 10 ms for ENDPTPRIME to read 0; `usb_drv_cancel_all_transfers()` (ENDPTFLUSH = ~0 and spin, zero the dTDs, wake waiters with HALTED); log "slow reset!" if PORTSC.PR is already clear.
- Stall: `usb_drv_stall` sets or clears ENDPTCTRL TX/RX_STALL. On un-stall of a non-zero endpoint it also sets TOGGLE_RST (CLEAR_FEATURE(HALT) resets the data toggle). — L625-660
- Connection state: `usb_drv_connected()` = `(PORTSC1 & (SUSP|CCS)) == CCS`. `usb_drv_powered()` = `OTGSC & 0x200` (A_VBUS_VALID, "bus 4V4 ok"). — L685-696

**Observed register values on real hardware**
- A dump of a running 5G captured PORTSC1 (0xC5000184, also its alias at +0xF84) toggling between `0x28000605` and `0x28000205`: CCS, PE, bit 9, speed = high (0x08000000), bit 29, with only line-status bit 0x400 changing. — Local `ipod-emulator-dev/research/08-differential-register-map.md` L177. The dump came from a lab build with a USB console, per L244/L383.

**The workspace model (`firmware/runner/dev_arc.c`)**
- It models QH/TD walking, PRIME (completes EP0 IN immediately), OUT queuing before prime, IN segmentation at 512 B, ENDPTCTRL stalls forwarded to the bridge, OTGSC ID/AVV/ASV/BSV/BSE with BSVIS/BSEIS (W1C), and USBCMD.RESET → `arc_reset_state()`. ID = 0x0042FA05, CAPLENGTH = 0x40, DCCPARAMS = 8 | 0x180. — Local `firmware/runner/dev_arc.c` L35-79, L373-469, L614-707
- `arc_reset()` sets PORTSC.PR|CCS|HS but deliberately latches no USBSTS bit. The comment says a latched port-change "left IRQ 20 asserted" in the retail driver. — L532-546
- `arc_connect()` sets PORTSC = CCS|PE|HS (0x08000005). It never sets bit 9 or bit 29, which the real register showed (0x28000205). — L471-484

### Inferences
- Gap A: no USBSTS.RESET (0x40). Rockbox enables USBINTR_RESET_EN and does all of its reset recovery from that bit: flushing endpoints, zeroing DEVICEADDR, `usb_core_bus_reset()`, and deconfiguring class drivers when `usb_config != 0`. Without it, a host-side reset after configuration (macOS does this on errors) leaves Rockbox thinking it is still configured, with stale primed dTDs. Recommendation (inference): on a bus reset, latch USBSTS.RESET only if USBINTR.RESET_EN is set, set PORTSC.PR while the reset is in progress, and clear PR before the next SETUP. The retail driver evidently does not enable or acknowledge it the same way (per the model's comments), so gate it on USBINTR rather than dropping it.
- Gap B: no PORT_CHANGE after reset. On ChipIdea, PCI is set when the device port finishes reset and enters FS/HS operation, and on resume. Rockbox W1Cs it harmlessly. The model's note that the retail driver "does not clear it" suggests either the retail driver clears it through another path (for example writing back all of USBSTS) or it expects PCI only while PTC_DETECT_EN is enabled. That is unresolved; verify by tracing the retail ISR's USBSTS write.
- Gap C: speed signalling. The model sets only PORTSC bit 27. Real hardware also showed bit 9 (ChipIdea device-mode HSP, "high-speed port") and bit 29. `usb_bridge.c` L52-57 notes that the retail guest emits full-speed descriptors (bulk mps 64), and `dev_arc.c` L80-85 says the retail data TDs are 64 bytes. Inference (unverified): the retail OS may read the speed from a bit the model does not set, or sample it only on a PORT_CHANGE/RESET interrupt the model never raises, and so falls back to full speed. Setting PORTSC to the measured 0x28000205 pattern and raising PCI after reset is a cheap experiment.
- Gap D: suspend is never modelled. USBSTS.SUSPEND 0x100 and PORTSC.SUSP 0x80 are never set. `usb_drv_connected()` and the 100 mA/suspend charging logic depend on them. No other OS behaviour gated on suspend was found (see §2).
- Gap E: SOF is never raised. Rockbox's batched ISO path (USB audio and the iAP-over-USB audio stream, §6) refills dTDs only from `sof_received()`, so ISO-IN would stall. FRINDEX does advance by 8 per read (dev_arc.c L637), which is enough for `usb_drv_get_frame_number()`.
- Gap F: `prime_transfer` busy-waits for ENDPTPRIME to clear with IRQs off and then requires ENDPTSTATUS or ENDPTCOMPLETE. The model writes PRIME = 0 synchronously and leaves STATUS set (or COMPLETE set), so this is satisfied today. Keep it that way.

### Gaps
- No vendor datasheet for the PP502x USB block was found. The register semantics above come from Rockbox's citations of the Freescale i.MX "32.x" ChipIdea chapter. The real ID, HWDEVICE and DCCPARAMS values of a PP5022 were not found; the model's 0x0042FA05 and DCCPARAMS = 0x188 are unverified. Rockbox uses only 3 endpoints.
- The retail OS's own ARC driver (TD sizes, ISR order, whether it uses SUTW/ATDTW or address-advance) was not disassembled in this pass.

## 2. Cable detection: USB VBUS vs FireWire power, PMU bits, and the retail "Do not disconnect" / "OK to disconnect" logic

### Takeaway
On the 5G/5.5G, all cable sensing is GPIO port L. Rockbox treats L4 (active high) as USB power ("usb detect") and L3 (active low) as the main/FireWire charger. The retail OS's USBPowerSense task reads L5 (active low), per this workspace's own disassembly. None of these pins can tell a charger from a host. Rockbox therefore declares a host only when a SET_ADDRESS arrives (`USB_DETECT_BY_REQUEST`). On the Classic, VBUS is PCF50635 EXTON2 and FireWire/adapter is MBCS1.ADAPTPRES. The "Do not disconnect" state is a mass-storage-session state. Leaving it depends on eject or VBUS loss. No primary source on retail firmware internals was found for the exact triggers.

### Cited Findings
**PP502x iPod Video (Rockbox)**
- `#elif defined(IPOD_NANO) || defined(IPOD_VIDEO) /* GPIO L bit 4 is usb detect */ USB_GPIO GPIOL, MASK 0x10, VAL 0x10`. `usb_plugged()` = `(GPIOL_INPUT_VAL & 0x10) == 0x10`. — [RB usb-fw-pp502x.c L41-45, L195-198](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/pp/usb-fw-pp502x.c)
- Edge-triggered detection: `usb_insert_int()` reads the pin, flips INT_LEV to the opposite level, W1Cs the interrupt, and schedules a `HZ/5` (200 ms) debounce timeout that posts USB_INSERTED or USB_EXTRACTED. The comment says "Cannot always tell power pin from USB pin". — same file L200-219
- FireWire detect (GPIO C bit 1, active low) and the related reboot into Apple disk mode are compiled only with `USB_FIREWIRE_HANDLING`. That is set for 4G/Color/mini/mini2G only; the Video is excluded. — same file L247-275; corroborated by Local `ipod-emulator-dev/research/05-the-chip-inventory.md` L158-166
- `power_input_status()` for IPOD_VIDEO/NANO: `(GPIOL_INPUT_VAL & 0x08) == 0` → POWER_INPUT_MAIN_CHARGER; `(GPIOL_INPUT_VAL & 0x10) != 0` → POWER_INPUT_USB_CHARGER. `charging_state()` = `!(GPIOB_INPUT_VAL & 0x01)`. — [RB firmware/target/arm/ipod/power-ipod.c L47-92](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/ipod/power-ipod.c)
- LTC4066 control outputs (Video/Nano): GPIOL output bit 2 (0x4) = SUSP (high = draw nothing, USB suspend); GPIOA output bit 2 (0x4) = HPWR (high = 500 mA, low = 100 mA). CLDIS (GPO32 0x10000000) is left disabled as "not safe". — same file L192-252
- The Video's PCF50605 PMU sits at I²C 0x08. OOCS = reg 0x01, INT1 = 0x02, OOCC1 = 0x08 (CHGWAK 0x20, EXTONWAK 0x40). Rockbox reads no USB state from the PCF50605 on the Video; only the GPIOs are used. — [RB firmware/export/pcf5060x.h](https://github.com/Rockbox/rockbox/blob/master/firmware/export/pcf5060x.h), [RB firmware/drivers/pcf50605.c](https://github.com/Rockbox/rockbox/blob/master/firmware/drivers/pcf50605.c)
- Measured boot dependence: with GPIOL = 0x08 (no charger) Apple's bootloader checks the battery ADC, and channel 3 gates boot at exactly 0x080. The retail OS reads the L3 bit "130 times a boot" to choose between the charging screen and the menu. — Local `ipod-emulator-dev/research/09-what-the-hardware-must-supply.md` L52, L134-185

**Retail OS (workspace disassembly, 5G firmware)**
- The retail task "USBPowerSense" at 0x284A54 reads GPIO pin 101 = port L bit 5 and treats low as "USB power present" (check at 0x1C7E38). Before L5 was driven low the retail USB driver never started. — Local `Reality Check and Implementation Goals.md ` L297-303; Local `firmware/runner/dev_i2c.c` L165-178
- When the model drove L3 (FireWire power) low, the retail OS showed its FireWire notice instead of mounting. The retail string is "FireWire connections are not supported. To transfer songs, connect the USB cable provided." Apple's 5G service procedure retains an `FWPWR` presence check but no FireWire data test. — Local `docs/USB-SYNC.md` §2; Local `ipod-emulator-dev/research/05-the-chip-inventory.md` L28-45, L166-172

**Classic (S5L8702, Rockbox ipod6g)**
- The PMU is a PCF50635. EXTON2 = USB VBUS (high when present), EXTON3 = accessory (low when present), EXTON1 = button/hold-related (TBC). — [RB firmware/target/arm/s5l8702/ipod6g/pmu-target.h L66-69](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/s5l8702/ipod6g/pmu-target.h)
- `pmu_read_inputs_ooc()`: `OOCSTAT (0x12) & EXTON2 (0x04)` → `usb_insert_int()`, else `usb_remove_int()`. FireWire/adapter = `MBCS1 (0x4B) & ADAPTPRES (0x04)` (`MBCS1_USBPRES` = 0x01). Interrupts unmasked: INT1 ADPINS/ADPREM, INT2 EXTON2R/EXTON2F (USB), EXTON3R/F, INT6 GPIO2 (hold). The PMU IRQ arrives as a GPIO EINT and is serviced from a thread that reads INT1..INT2 (0x02..) and INT6 (0x85). — [RB ipod6g/pmu-6g.c L225-339](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/s5l8702/ipod6g/pmu-6g.c); register numbers from [RB firmware/export/pcf5063x.h](https://github.com/Rockbox/rockbox/blob/master/firmware/export/pcf5063x.h)
- Classic LTC4066 control: `GPIOCMD = 0xb070e | suspend` (SUSP on B7) and `0xb060e | fast` (HPWR on B6). C0 doubles the limit (100/500/200/~1000 mA table). `charging_state()` = `!(PDAT(11) & 0x10)`. `power_off()` arms wake on EXTON1|EXTON2. — [RB ipod6g/power-6g.c L34-140](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/s5l8702/ipod6g/power-6g.c)
- The Classic controller is a Synopsys DesignWare OTG (`usb-designware.c`), not ARC. Its FIFO split is rx 0x360 words, np-tx 0x40, p-tx 0x180 (0x820 words total), with a UTMI 16-bit PHY. — [RB firmware/target/arm/s5l8702/usb-s5l8702.c L29-41](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/s5l8702/usb-s5l8702.c)

**Rockbox host-vs-charger logic**
- For ARC, `USB_STATUS_BY_EVENT` and `USB_DETECT_BY_REQUEST` are both defined. — [RB firmware/export/config.h L1122-1124](https://github.com/Rockbox/rockbox/blob/master/firmware/export/config.h)
- On USB_INSERTED, the USB thread sets `usb_state = USB_POWERED`, enables the stack (controller RUN), and broadcasts SYS_EVENT_USB_INSERTED. It does not go to INSERTED (the mass-storage screen) until `USB_NOTIFY_SET_ADDR`: "first sign of a host that addresses before anything else". A wall charger therefore leaves Rockbox in POWERED/charging. — [RB firmware/usb.c L433-495](https://github.com/Rockbox/rockbox/blob/master/firmware/usb.c)
- Rockbox charging current: 100 mA when charging is disabled; when configured, the requested bMaxPower (500 mA); with `USB_CHARGING_FORCE` (the Video default) and `usb_no_host`, 500 mA; otherwise 100 mA. — [RB usb_core.c L1450-1460](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_core.c); [RB config/ipodvideo.h L157-163](https://github.com/Rockbox/rockbox/blob/master/firmware/export/config/ipodvideo.h)

**Eject / medium removal (Rockbox side)**
- START STOP UNIT with LoEj valid (`cb[4] & 0xF0 == 0`) and Start = 0 → `storage_flush()`. If LoEj (bit 1) is set → `ejected[lun] = true`. PREVENT ALLOW MEDIUM REMOVAL → `locked[lun]`, broadcast `SYS_USB_LUN_LOCKED`. An ejected LUN answers later commands as not-present. — [RB usb_storage.c L1149-1184](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_storage.c)
- Rockbox leaves its USB screen on USB_EXTRACTED (VBUS GPIO lost after the 200 ms debounce): it disables the stack, resets iAP state and sends SYS_EVENT_USB_EXTRACTED. — [RB usb.c L523-539](https://github.com/Rockbox/rockbox/blob/master/firmware/usb.c)

**Retail screens (user-level documentation only)**
- After an eject, the iPod shows a check mark and "OK to disconnect". The iPod can be unplugged safely when it shows "Charging", "OK to disconnect" or the main menu. Users report being stuck on "OK to disconnect" until they reset (Menu+Select). — [Apple Community thread 6380290](https://discussions.apple.com/thread/6380290), [ghacks](https://www.ghacks.net/?p=696), [Apple Community thread 3082722](https://discussions.apple.com/thread/3082722?page=1)
- In the workspace, the retail guest drew its own "Do not disconnect" screen while a Mac owned the disk. A stuck level-triggered IRQ 20 after unplug kept it on that screen until `arc_disconnect()` cleared USBSTS/COMPLETE/SETUPSTAT/EPSTATUS. — Local `firmware/runner/dev_arc.c` L486-530; Local `docs/USB-SYNC.md` §5

### Inferences
- The project maps L4 as "host attached, only while the bridge holds the port" (dev_i2c.c L171-173). That diverges from hardware: Rockbox's own `power_input_status()` reads L4 as USB VBUS, high with a wall charger too. Under the model, a charger-only state gives Rockbox L4 = 0 and L3 = 1, so Rockbox sees no power input at all and does not report charging. For fidelity, drive L4 = VBUS (any USB power), L5 low = VBUS (retail), L3 high always, and let SET_ADDRESS (Rockbox) or the controller session decide "host".
- Treat the L4/L5 split as "observed in firmware", not as confirmed wiring. Rockbox never reads L5 and the retail OS never reads L4 (per the workspace's disassembly). Both are probably derived from the same VBUS net through different paths, but that is unverified. Inference: drive both from one VBUS state.
- Retail eject path (inference from the Rockbox and libgpod behaviour plus user reports): macOS "Eject" sends START STOP UNIT (LoEj = 1, Start = 0) after PREVENT ALLOW MEDIUM REMOVAL (0). The retail OS then shows "OK to disconnect" and stays in disk mode until VBUS drops (L5 high) or the user resets. A host that only cuts VBUS returns the retail OS to the menu through USBPowerSense. Whether USB suspend (host sleep) alone ends "Do not disconnect" is unknown, so model PORTSC.SUSP/USBSTS.SLI correctly and observe.
- The dev_i2c.c comment says pins 1/2 = USB VBUS and pins 19/20 = FireWire. The workspace's chip-inventory note gives USB VBUS = pin 23 (common convention) and FireWire +12 V = 19-20. Pin numbering conventions are mirrored between sources (that note L189-196), so the dev_i2c.c comment's "pins 1 and 2" is likely wrong.

### Gaps
- No primary source (disassembly or Apple doc) was found for the exact retail-OS state machine between "Do not disconnect", "OK to disconnect", "Charging" and the menu. Apple's TA44686 ("About the Do not disconnect and OK to disconnect screens") was not retrieved.
- Whether the retail OS reads the PCF50605 OOCS for USB/charger. dev_i2c.c asserts it polls reg 0x08 for VBUS, which contradicts the datasheet's OOCS address 0x01. That claim is not independently verified here.

## 3. Rockbox USB modes on these iPods, and emCORE's USB

### Takeaway
On the Video, Rockbox presents 05AC:1209 ("Rockbox media player"). By default it presents mass storage + HID in config 1. "Charge only" presents only a vendor-class interface with no endpoints. In this snapshot an iAP class driver occupies config 2. Holding a button at plug-in toggles between charge-only and mass storage. emCORE is S5L87xx-only (Nano 2G and Classic, not PP502x). It presents VID FFFF:E000 "emCORE debugger" with a vendor-class interface and a 64-byte command protocol on EP0 plus optional bulk endpoints.

### Cited Findings
- Video config: `CONFIG_USBOTG USBOTG_ARC`, `HAVE_USBSTACK`, `USB_VENDOR_ID 0x05ac`, `USB_PRODUCT_ID 0x1209`, `HAVE_USB_HID_MOUSE`, `MAX_VIRT_SECTOR_SIZE 2048`, `DEFAULT_VIRT_SECTOR_SIZE 2048`, `IPOD_ACCESSORY_PROTOCOL`. — [RB config/ipodvideo.h L203-226, L235](https://github.com/Rockbox/rockbox/blob/master/firmware/export/config/ipodvideo.h)
- Device descriptor: product string "Rockbox media player", bcdDevice 0x0100, bMaxPower = (USB_MAX_CURRENT 500 + 1)/2, or 100 mA when charging is disabled. — [RB usb_core.c L82-164, L801-809](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_core.c)
- iSerial on PP iPods is built from the 64-bit value at 0x20004034 (Video) or 0x20002034 (other PP iPods) in the NOR mirror, as 16 hex UTF-16 digits right-aligned into a 52-byte descriptor. wString[0] is overwritten with a hex digit encoding the enabled-driver bitmask (`usb_core_set_serial_function_id`). — [RB usb_core.c L311-333, L591-600](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_core.c)
- Mode selection: `usb_power_only = usb_mode != USB_MODE_MASS_STORAGE`, inverted if any button is held at insertion. USB_POWERED state enables CHARGING_ONLY (and HID unless charge-only is built in), disables MASS_STORAGE and IAP. USB_INSERTED enables MASS_STORAGE, HID (setting), IAP, and disables CHARGING_ONLY. — [RB usb.c L202-269, L483-489](https://github.com/Rockbox/rockbox/blob/master/firmware/usb.c); modes enum `USB_MODE_MASS_STORAGE, USB_MODE_CHARGE, USB_MODE_ADB` at [RB usb.h L136-141](https://github.com/Rockbox/rockbox/blob/master/firmware/export/usb.h)
- Charge-only interface: class 0xFF (vendor), subclass/protocol 0, bNumEndpoints 0, in config 1. — [RB usb_charging_only.c](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_charging_only.c)
- Mass storage: `needs_exclusive_storage`. The CBW is held until all Rockbox threads ACK SYS_USB_CONNECTED and the disks are unmounted. INQUIRY is built from `storage_get_info` (vendor, product, revision; SPC-2; removable). Rockbox also implements SAT ATA PASS-THROUGH (12/16) IDENTIFY/SMART, and the iTunes time-set (WRITE BUFFER mode 1, buffer 0, offset 0x0C, length 0 or 0x0C). — [RB usb_storage.c L1440-1505, L1636-1673](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_storage.c)
- HID driver: config 1, no exclusive storage. — [RB usb_hid.c L826-831](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_hid.c)
- emCORE device descriptor: idVendor 0xFFFF, idProduct 0xE000, bcdDevice 2, strings "freemyipod.org" / "emCORE debugger", EP0 mps 64. It has one configuration with one interface of class 0xFF/0/0 and two bulk endpoints of 512 bytes. — [EM usb/usbglue.c L15-110](https://github.com/gmh5225/iPods-emcore/blob/HEAD/usb/usbglue.c)
- emCORE debug protocol: vendor control requests carry 16-word (64-byte) command blocks. Opcodes include 1 GET INFO (0 = version, 1 = user memory), 2 RESET, 3 POWER OFF, 4 READ MEMORY, 5 WRITE MEMORY (48 bytes inline, then 64-byte chunks), 8/9 I2C read/write, 10/11 console read/write, 15-20 thread/scheduler control, 21 EXECIMAGE, 22/23 boot-flash read/write, 24 EXECFIRMWARE, 25 HWKEYAES, 26 HMACSHA1, 27-29 storage info and sector read/write, 30-51 file/dir API, 52-57 malloc, 60/61 RTC. Bulk mode: a "START MEMORY TRANSFER" command (opcode 1 on the bulk control path) sets address and size, and the data moves in chunks of `maxpacket * max_transfer_size` (512 at HS, 64 at FS). — [EM usb/usbdebug.c L170-262, L560-810](https://github.com/gmh5225/iPods-emcore/blob/HEAD/usb/usbdebug.c)
- emCORE Classic-specific requests: 0xFFFF0001 GET DISK INFO, 0xFFFF0002 LOWLEVEL DISK ACCESS, 0xFFFF0003 ATA_BBT_RELOAD, 0xFFFF0004 ATA_BBT_DISABLE. — [EM target/ipodclassic/usbtarget.c L36-70](https://github.com/gmh5225/iPods-emcore/blob/HEAD/target/ipodclassic/usbtarget.c)
- The freemyipod emCORE page lists a "USB debugging API" and that emCORE "can run other kernels (such as Rockbox)". — Local `EmCORE - freemyipod.html`

### Inferences
- In the emulator, Rockbox's charge-only and mass-storage modes look identical to the controller until SET_CONFIGURATION. The emulator therefore needs nothing mode-specific, but the button state at the moment L4 rises does matter.
- The emCORE layout (VID FFFF, 64-byte EP0 blocks) applies only if a Classic (S5L8702/DesignWare) guest is emulated. It is irrelevant to the PP502x ARC model. The mirror used here may be a later fork of emCORE (it uses `usbglue.c`/`synopsysotg.c`), so opcode numbering should be checked against the original freemyipod SVN before relying on it.

### Gaps
- The original freemyipod SVN for emCORE and the libembios/emcore.py host tool were not retrieved.
- The exact Rockbox 3.x-era release behaviour (versus this master snapshot with the new iAP driver) was not compared.

## 4. Retail-firmware bulk transfer sizing and multiples of 512

### Takeaway
No primary disassembly of the retail ARC driver was collected. Observations through the workspace bridge are the only evidence. They show the retail OS arming many small data TDs (64-byte packets at full speed), and sometimes a single 16 KiB OUT TD for the CBW. Reads of 64 blocks × 2048 B and 32 KiB were served, and the disk reports 2048-byte logical sectors. For comparison, Rockbox uses 16 KiB dTDs, a 64 KiB read buffer, a 24 KiB write buffer (ATA) and a 512-byte CBW buffer.

### Cited Findings
- Rockbox: `READ_BUFFER_SIZE 64 KiB`; `WRITE_BUFFER_SIZE 24 KiB` for non-SD storage ("24k to 28k is optimal"); `MAX_CBW_SIZE 512` ("multiple of 32"). The CBW receive is primed with 512 bytes (`usb_drv_recv_nonblocking(EP_OUT, cbw_buffer, MAX_CBW_SIZE)`), so a 31-byte CBW completes the transfer as a short packet. Writes are double-buffered in `WRITE_BUFFER_SIZE/block_size` chunks. — [RB usb_storage.c L55-90, L526, L587-622](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_storage.c)
- On a short OUT packet the ARC retires the remaining dTDs. Rockbox computes the actual length from each dTD's remaining-bytes field. — [RB usb-drv-arc.c L1119-1171](https://github.com/Rockbox/rockbox/blob/master/firmware/target/arm/usb-drv-arc.c)
- Workspace observations of the retail guest: "The retail controller's full-speed data TD is 64 bytes, so one data phase can name 2048 of them" for a 256-block READ(10) (128 KiB). An earlier 64-TD walk delivered only 4 KiB and produced a status-1 CSW. — Local `firmware/runner/dev_arc.c` L80-86
- "A valid 31-byte CBW can be armed in a 16 KiB data TD", and "a 4 KiB Write(10) against a 512-byte TD" (the guest primes data TDs one at a time). — Local `dev_arc.c` L231-249, L597-603
- The retail guest served "repeated 64-block" reads and the Mac's 32 KiB reads, and a small write was confirmed. A 16 KiB write and an iTunes DB sync are still open. — Local `docs/USB-SYNC.md` §5
- The retail 5.5G disk reports 2048-byte logical sectors (14,658,336 of them) with an APM of 2048-byte blocks: `Apple_MDFW` at block 63, length 0x8000, and HFS from 0x8040. — Local `ipod-emulator-dev/research/17-the-boot-matrix.md` L1206-1208
- Rockbox defines `MAX_VIRT_SECTOR_SIZE 2048` for the Video ("larger sectors when accessed via USB"). — [RB config/ipodvideo.h L220-225](https://github.com/Rockbox/rockbox/blob/master/firmware/export/config/ipodvideo.h)

### Inferences
- With 2048-byte logical sectors, every retail SCSI data phase is a multiple of 2048 and therefore of 512, so "writes that are multiples of 512" are the normal case. The hard case is an OUT data phase spread over many small TDs that are primed incrementally. The controller must NAK (hold the host data) until the next prime, and must not complete a TD early. dev_arc.c handles this with its OUT queue.
- The 64-byte TD size is probably a consequence of the retail OS believing it is at full speed (see §1 Gap C), not an intrinsic design choice. At high speed the same driver would likely arm 512-byte packets. This is unverified.

### Gaps
- The retail maximum transfer per SCSI command, its read-ahead, and how it handles host transfers larger than its buffer were not established from code. A trace of the retail ARC prime calls (TD count/size per CBW) would close this.

## 5. Where the retail firmware gets its identity, and SysInfoExtended over SCSI

### Takeaway
The Apple flash bootloader leaves a `sysinfo_t` block in the last 256 bytes of IRAM: tag "IsyS" at 0x4001FF18 and a pointer at 0x4001FF1C on PP5022. The retail OS copies 248 bytes of it and reads the hardware/Gestalt ID at +0x84 and the RAM size at +0xE0. The bootloader fills the block from the NOR SysCfg page (logical 0x4000-0x4FFF: `SrNm`, `HwId`, `HwVr`, `Mod#`; SysCfg block read at 0x405C). The host reads SysInfoExtended as an XML plist through SCSI INQUIRY EVPD: page 0xC0 lists the page codes, and pages 0xC2.. carry the XML in chunks.

### Cited Findings
- Handoff addresses: `SYSINFO_TAG_PP5022 0x4001ff18`, `SYSINFO_PTR_PP5022 0x4001ff1c` (96 KB parts use 0x40017f1c). Field order per iPodLinux/ipodloader2: +0x00 "IsyS", +0x04 len (0x184), +0x08 BoardHwName[16], +0x18 pszSerialNumber[32], +0x38 FireWire GUID[16], +0x48 boardHwRev, +0x5C iram, +0x60 "Flsh" block, +0x74 "Sdrm" block, +0x7C sdram_base, +0x80 sdram_size, +0x88 "Frwr", +0x9C "Iram", +0xB0 pad. — Local `ipod-emulator-dev/research/02-retailos-boot.md` L257-288
- Measured consumers in the retail OS: RAM size from `[sysinfo+0xE0]` (breakpoint at 0x13E8). The device object is a ≤248-byte memcpy from the sysinfo pointer (0x281224-0x28124C), and the model comes from `+0x84`. The Gestalt ID 0x000B0005 ("iPod with Video") ends the boot loop, and 0x000B0010 also works because the jump table switches on the high halfword 0x000B. — same file L296-299, L380-450
- The workspace's retail runner writes a block at 0x4001FE00 with len 0x100, `+0x84 = hw_revision()`, `+0xE0 = DRAM size`, and sets 0x4001FF18 = 0x53797349 ("IsyS") and 0x4001FF1C = 0x4001FE00. — Local `retailos-y1-main/native-runner/src/machine.c` L588-601
- NOR SysCfg fields (retail 5G dump versus prototype): `SrNm`, `HwId` (3a 76 01 82), `HwVr` 0x000B0005, `Mod#` MA146. Apple's bootloader reads its SysCfg block at logical 0x405C, and Rockbox reads `IPOD_HW_REVISION` at 0x0000405C (bootloader) or 0x2000405C (after remap). A 'vers' record at 0x4040/0x8040 is used for the flash version. — Local `ipod-emulator-dev/research/07-the-flash-images.md` L103-112, L230-238, L714-718
- Retail 5.5G `HwVr` measured as 0x000B0011. Outside the SysCfg page (0x4000-0x4FFF, 18 bytes differ) the 5.5G NOR equals the 5G's. — Local `ipod-emulator-dev/research/17-the-boot-matrix.md` L1230-1236
- SysInfoExtended measured on a retail 5.5G: INQUIRY VPD pages 0xC2-0xE9 (40 pages, 235 keys; a re-read was byte-identical). FamilyID 6, UpdaterFamilyID 25, VisibleBuildID/BuildID 1.3/6.3, RAM 32, GamesPlatformID/Version 1/1, FireWireVersion 1.62, which is also the SCSI product revision. — same file L1188-1202
- Host-side read procedure: `sg_ll_inquiry(fd, cmddt = 0, evpd = 1, page, buf, 252, ...)`. Page 0xC0's payload (from byte 4, length = byte 3) is a list of page codes. Each listed page's payload (bytes 4.., length byte 3) is concatenated into the XML. Time sync uses WRITE BUFFER. — [libgpod tools/ipod-scsi.c L48-104](https://github.com/gtkpod/libgpod/blob/master/tools/ipod-scsi.c)
- The FireWire GUID (OUI 000A27) is used as the USB serial number. — Local `ipod-emulator-dev/research/05-the-chip-inventory.md` L52-57
- Rockbox does not read SysCfg for USB identity on PP iPods. It reads 8 bytes at NOR 0x20004034 (Video) for iSerial. — [RB usb_core.c L311-333](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_core.c)

### Inferences
- The struct offsets conflict. The documented boardHwRev is at +0x48, but the retail OS reads the model ID at +0x84 and RAM at +0xE0 (both in the "pad" area). The documented iPodLinux layout is therefore not exactly the 5G retail ROM's layout. For emulation, follow the consumer offsets measured in the retail OS, and also fill the documented serial (+0x18) and GUID (+0x38). Whether the retail OS reads the serial and GUID from sysinfo or directly from NOR SysCfg for SysInfoExtended was not established.
- The 0x20004034 serial Rockbox uses lies inside the SysCfg page (0x4000-0x4FFF), so it is plausibly the FireWire GUID record. That is unverified.
- To serve SysInfoExtended the retail OS must implement EVPD 0xC0 + 0xC2.. itself. An emulator only needs the controller to pass INQUIRY through; the content comes from the guest's identity (sysinfo + SysCfg). The bridge must not answer these on the guest's behalf.

### Gaps
- Where in the retail OS the SysInfoExtended XML is built (string table, which SysCfg keys feed SerialNumber/FireWireGuid/ModelNumStr) was not traced.
- A retail 5G (not 5.5G) SysInfoExtended dump is not recorded in the workspace notes.

## 6. iAP over USB (HID) and configuration 2

### Takeaway
Rockbox master now contains a USB iAP class driver bound to configuration 2. It exposes a USB Audio Class interface (isochronous IN, 1024 B) and a vendor-page HID interface (interrupt IN, 64 B) whose report descriptor uses Apple-style report IDs, one set for full speed and one for high speed. iAP packets travel in HID SET_REPORT (host→device on EP0) and interrupt-IN reports. The retail OS also exposes a configuration 2 with endpoint 0x82 (EP2 IN), which the workspace bridge had to remap.

### Cited Findings
- `usb_iap_ep_allocs`: ISO IN mps 1024 (UAC input) and INT IN mps 64 (HID input). `.config = 2`, `needs_exclusive_storage = false`. — [RB usb_iap.c L35-40, L662-667](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_iap.c)
- Interfaces: Audio Control (UAC 1.00 header, input terminal of type microphone with 2 channels, L/R), Audio Streaming alt 0/1, and HID (bcdHID 0x0111). — same file L42-170, L248-266
- HID report descriptor (full speed): Usage Page 0xFF00, Usage 1, Collection (Application), Report Size 8, Logical Max 0x80. Input report IDs 1-4 with counts 0x0C, 0x0E, 0x14, 0x3F; output report IDs 5-9 with counts 0x08, 0x0A, 0x0E, 0x14, 0x3F. The high-speed variant has input IDs 1-0x0C (5 … 0x2FF bytes) and output IDs 0x0D-0x15 (5 … 0xFF). — same file L191-246
- Control handling: GET_DESCRIPTOR(HID report) returns the FS or HS table by speed; HID SET_REPORT data is fed to `iap_feed_hid_report()` with `ignore_hid_report_id = true`. — same file L355-361, L392, L504-550
- Workspace observation: "iPod retailOS Config 2 declare[s] endpoints like 0x82 (EP2 IN)". The bridge answers HID SET_IDLE itself (300 ms class window) and accepts Apple's vendor request 0x40 (bmRequestType 0x40, wLength 0, "power request … mA" in wValue). — Local `firmware/runner/usb_bridge.c` L9-15, L1113-1166
- Other Apple devices label configuration 2 "iPod USB Interface". — [VirtualHere forum](https://www.virtualhere.com/node/4472); [libusb list dump, iPod touch 4G](https://sourceforge.net/p/libusb/mailman/message/29726267/) (not 5G/Classic-specific)

### Inferences
- If Rockbox's iAP config 2 is selected, its UAC ISO-IN stream is driven by `usb_drv_batch_*` and refilled only on SOF interrupts. The workspace model never raises SOF and does not schedule isochronous transfers (a stated non-goal), so Rockbox's USB audio over iAP would stall. HID iAP alone (interrupt IN + EP0 SET_REPORT) should work.
- The Apple vendor request 0x40 is handled by the bridge rather than forwarded. If the retail OS changes its charging state in response (for example HPWR via GPIOA bit 2), the guest never sees it. Forwarding it, or at least logging whether the retail OS implements it, would make the power path faithful. This is inference; the retail handler was not traced.

### Gaps
- The retail 5G/5.5G config-2 descriptor layout (interface classes, report descriptor, endpoint numbers beyond 0x82) was not captured in a citable form. The bridge log at `/data/podium/logs/usb-bridge.log` on the device would contain it.
- The retail behaviour on SET_CONFIGURATION(2) (whether it shows the "Do not disconnect" screen or the iTunes-sync "Connected" screen) is undocumented in the sources found.
