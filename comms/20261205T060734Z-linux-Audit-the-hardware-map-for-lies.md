# 20261205T060734Z linux: Audit the hardware map for lies

Machine: linux (ryans-rog-ally-x), repository only. No player access: the
player was not touched and nothing was deployed, so no row was graded `live`.

## Counts (hardware/ipod-map.tsv, 53 rows both times)

| grade | before | after |
| --- | --- | --- |
| live | 0 | 0 |
| code | 20 | 41 |
| doc | 33 | 12 |

Before: `awk` showed 31 `doc`. Two more rows (`mmio-0x38400000-I2S`,
`mmio-0x3C100000-RNG`) were also `doc`, but a doubled tab after the name
pushed their grade into a 9th column. `tools/hwmap check` passed them because
`read` merges consecutive tabs (tab counts as IFS whitespace). Fixed both rows,
and `check` now rejects any row that does not have exactly 8 fields. I tested
that by appending a doubled-tab row: check exits 1 and names the row.

## Regraded doc -> code (21), with the code that proves each one

- USB OTG block 0xC5000000, IRQ 20: `firmware/runner/dev_arc.c` (model + `intc_set_irq(IRQ_USB`).
- 0x05ac:0x1209, 0x05ac:0x1261: `usb_bridge.c` `patch_device_descriptor` / `selected_product_id`.
- ep 0x82 / 0x01: `usb_bridge.c` endpoint remap; `firmware/poc/tests/test-usb-remap.c`.
- vendor 0x40: `usb_bridge.c` forwards and logs the IN read (`apple: vendor read wValue`).
- EVPD 0xC0, 0xC2+: `firmware/poc/podium-msc.c` Checkpoint pages.
- SCSI TUR (`dev_arc.c` stale-CSW drop), INQUIRY and START STOP (`podium-msc.c`),
  MODE SENSE page 8 and WRITE(10) (`usb_bridge.c`), READ(10) (`dev_arc.c` `ARC_TD_MAX`).
- Dock L3/L4/L5: `firmware/runner/dev_i2c.c` pin table.
- usbipd 3240, vhci attach: `tools/usb-matrix`.

## Rows whose text was wrong and was rewritten to match the code

- `usb-ep-0x81-interrupt-IN` said 0x81 is the HID pipe. The code says 0x81 is
  the audio-streaming endpoint (config 2, alt 1) and the HID pipe asks for
  0x82. New id: `usb-ep-0x81-audio-streaming-IN`.
- `usb-EVPD-0xC2-0xE9-vendor-pages`: in the code the range is not fixed at
  0xE9. Pages start at 0xC2 and podium-msc serves at most 62. The 40 pages
  ending at 0xE9 come from one live run (handoff log, 2026-12-05 00:30). New id:
  `usb-EVPD-0xC2-checkpoint-pages`.
- `dock-contact-L3-dock-detect` called L3 the dock detect contact. The code
  says L3 is FireWire power and is never asserted. New id:
  `dock-contact-L3-FireWire-power`.
- L4: changed "low after debounce ends the session" to what the code does:
  high while a host is attached, held by the bridge.
- The 1261 row's "the bridge corrects" is now limited to template descriptors:
  the bridge no longer rewrites a descriptor the guest set up itself.

No row was deleted. Each wrong row had code behind it, so I corrected it.

## Left as doc (12), checked unimplemented

These are all S5L8702 / Classic 6G facts: boot ROM 0x0, DRAM 0x08000000,
NOR 0x20000000, SRAM 0x22000000, peripheral window 0x38000000, LCD, I2S,
compositor, AES, interrupt controller, RNG and click wheel. The runner models
the PP502x (`runner.h`: DRAM 0x10000000, IRAM 0x40000000). A grep of
`firmware/runner`, `firmware/poc` and `tools` for 0x382…/0x389…/0x38c…/0x3c0…/0x3c1…/0x3c2…
finds nothing. These rows are honest `doc` until the S5L runtime exists.

## Not done / open

- The 6G "NOR flash window at 0x20000000" row may itself be wrong. It needs a
  dated source before anyone relies on it. I did not change it.
- `nor-0x20004034-FireWire-GUID` and `kernel-…-usbip-vudc-0` are graded `code`
  but cite AGENTS.md, which is not code. They were out of scope (not `doc`).
  `machine.c` `nor_identity()` would be the right source for the first one.
- Live candidates that need an in-tree measurement before they can be graded
  `live`: 05ac:1209 enumeration, EVPD 0xC0..0xE9 answered, MODE SENSE/READ(10)
  on macOS. The evidence for all three is in the handoff log, not in a
  measurement file.

Checks: `tools/hwmap check` (53 rows, all sources agree),
`firmware/poc/tests/test-hwmap.sh` ok, `docs/HARDWARE-MAP.md` regenerated.
