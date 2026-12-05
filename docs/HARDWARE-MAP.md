# The iPod hardware map

One row per fact this project relies on about the device: memory and register
addresses, interrupt numbers, USB and SCSI encodings, dock contacts, and the
kernel interfaces the player exposes. It is generated from
`hardware/ipod-map.tsv` by `tools/hwmap doc`; edit the data file, never this
page.

Every row cites a file in this tree and a literal string in it. `tools/hwmap
check` fails when a cited string disappears, so a fact cannot outlive the code
that proved it. The grade says how it is known: `live` was seen on the player
or measured against it, `code` is implemented in this tree, `doc` is stated in
a design document because the implementation has not reached it yet.

New facts are added when a function is perfected, not in a separate pass:
whatever offset, bit or opcode the change depended on becomes a row with the
evidence that settled it. A row whose grade is still `doc` after the function
ships is a lie in waiting and should be upgraded or deleted.

## Memory-mapped registers

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `0x00000000` | boot ROM | 64 KiB mirrored ROM; holds the DFU entry at Menu+Select | doc | `0x00000000` in `docs/CLASSIC-6G.md` |
| `0x08000000` | DRAM | 64 MiB of mobile DDR; the ceiling the layer must lift | doc | `0x08000000` in `docs/SYSTEM-MODEL.md` |
| `0x20000000` | NOR flash window | 1 MiB NOR, mirrored; SysCfg, IMG1/IMG2 and disk mode | doc | `0x20000000` in `docs/SYSTEM-MODEL.md` |
| `0x22000000` | internal SRAM | kernel state, thunks and audio mailboxes | doc | `0x22000000` in `docs/SYSTEM-MODEL.md` |
| `0x38000000` | peripheral window | 128 MiB SoC register window | doc | `0x38000000` in `docs/CLASSIC-6G.md` |
| `0x38200000` | LCD controller | panel controller registers | doc | `0x38200000` in `docs/SYSTEM-MODEL.md` |
| `0x38400000` | I2S |  | 0x38400000 | `docs/SYSTEM-MODEL.md` in `DMA-fed audio FIFO to the codec` |
| `0x38900000` | video compositor | layer descriptors in DRAM, panel push; the 2D/3D hook point | doc | `0x38900000` in `docs/SYSTEM-MODEL.md` |
| `0x38C00000` | AES engine | AES-128-CBC for IMG1 firmware containers, family GID key | doc | `0x38C00000` in `docs/CLASSIC-6G.md` |
| `0x3C000000` | interrupt controller | SoC IRQ controller | doc | `0x3C000000` in `docs/SYSTEM-MODEL.md` |
| `0x3C100000` | RNG |  | 0x3C100000 | `docs/SYSTEM-MODEL.md` in `random number generator` |
| `0x3C200000` | click wheel | position, touch, mask and mode registers | doc | `0x3C200000` in `docs/SYSTEM-MODEL.md` |
| `0xC5000000` | USB OTG block | ChipIdea/ARC controller base for the 5G-class PP502x | doc | `0xC5000000` in `docs/CLASSIC-6G.md` |
| `0xC5000140` | USBCMD | operational command register (RUN 0x1, CTRL_RESET 0x2) | code | `R_USBSTS` in `firmware/runner/dev_arc.c` |
| `0xC5000144` | USBSTS | status; INT 0x1, PORT_CHANGE 0x4, RESET 0x40, SOF 0x80, SUSPEND 0x100 | code | `R_USBSTS` in `firmware/runner/dev_arc.c` |
| `0xC5000184` | PORTSC1 | port status; CCS 0x1, PE 0x4, RESET 0x100, HS 0x08000000 | code | `R_PORTSC1` in `firmware/runner/dev_arc.c` |
| `0xC50001A4` | OTGSC | OTG status; ID, A/B session valid, B-session-end W1C bits | code | `R_OTGSC` in `firmware/runner/dev_arc.c` |
| `0xC50001B0` | ENDPTPRIME | write a bit to arm the endpoint's next transfer | code | `ENDPTPRIME` in `firmware/runner/dev_arc.c` |
| `0xC50001B8` | ENDPTSTATUS | transfers the controller has taken but not completed | code | `ENDPTSTATUS` in `firmware/runner/dev_arc.c` |
| `0xC50001BC` | ENDPTCOMPLETE | W1C completion bits; OUT bit n, IN bit 16+n | code | `ENDPTCOMPLETE` in `firmware/runner/dev_arc.c` |

## Register bits that change behaviour

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `0x1` | USBSTS.INT | interrupt summary; the only bit the guest's USB task needs to wake | code | `STS_WAKE_BITS` in `firmware/runner/dev_arc.c` |
| `0x40` | USBSTS.RESET | bus reset latched for the driver, not just reflected | code | `0x40` in `firmware/runner/dev_arc.c` |
| `0x1` | PORTSC.CCS | connected: a host is on the port | code | `PORTSC_CCS` in `firmware/runner/dev_arc.c` |
| `0x4` | PORTSC.PE | port enabled after SET_CONFIGURATION | code | `PORTSC_PE` in `firmware/runner/dev_arc.c` |
| `0x08000000` | PORTSC.HS | speed field reads high speed; decides bulk max packet 512 vs 64 | code | `PORTSC_HS` in `firmware/runner/dev_arc.c` |
| `0x100` | OTGSC.ID | 1 = B-device (peripheral); the firmware checks it before acting as a device | code | `OTGSC_ID` in `firmware/runner/dev_arc.c` |
| `0x200` | OTGSC.AVV | A-VBUS valid; the retail USB power sense reads this | code | `OTGSC_AVV` in `firmware/runner/dev_arc.c` |
| `0x400` | OTGSC.ASV | A-session valid | code | `OTGSC_ASV` in `firmware/runner/dev_arc.c` |

## Interrupts

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `20` | USB OTG interrupt | level-triggered controller IRQ the firmware's USB task waits on | doc | `IRQ 20` in `docs/VPOD-USB-GOAL.md` |

## NOR flash and identity offsets

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `0x20004034` | FireWire GUID | 64-bit serial source; the 16 hex digits a USB iSerial is built from | code | `0x20004034` in `AGENTS.md` |
| `0x4001fe00` | boot handoff block | `IsyS` structure carrying board, serial, GUID and model to the OS | code | `0x4001fe00` in `firmware/runner/machine.c` |
| `0x20000000` | NOR mirror | the flash readable at its boot address inside the guest | code | `NOR_MIRROR` in `firmware/runner/machine.c` |

## USB device behaviour

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `0x05ac:0x1209` | device id | retail mass-storage identity the firmware itself presents | doc | `0x1209` in `docs/USB-SYNC.md` |
| `0x05ac:0x1261` | device id | descriptor template the bridge corrects when the firmware has none | doc | `1261` in `docs/USB-SYNC.md` |
| `ep 0x82` | bulk IN | guest's mass-storage data-in endpoint as the host sees it | doc | `0x82/0x01` in `docs/USB-SYNC.md` |
| `ep 0x01` | bulk OUT | guest's mass-storage data-out endpoint | doc | `0x82/0x01` in `docs/USB-SYNC.md` |
| `ep 0x81` | interrupt IN | second-configuration HID pipe that must not collide with audio | doc | `0x81` in `docs/USB-BRIDGE.md` |
| `EP0 SETUP` | control stage | 8-byte setup packet, then data, then status; prime and complete per transfer | code | `SETUPSTAT` in `firmware/runner/dev_arc.c` |
| `vendor 0x40` | Apple vendor read | request the discovery agent may issue for identity pages | doc | `0x40` in `docs/USB-SYNC.md` |
| `EVPD 0xC0` | identifier page | first Apple vendor page in the discovery sequence | doc | `0xC0` in `docs/USB-SYNC.md` |
| `EVPD 0xC2..0xE9` | vendor pages | the page range the vPod answers with status-0 CSWs | doc | `0xC2` in `docs/USB-SYNC.md` |

## SCSI commands the firmware answers

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `op 0x00` | TEST UNIT READY | must answer without a medium change or the host resets the bus | doc | `TEST UNIT READY` in `docs/USB-BRIDGE.md` |
| `op 0x12` | INQUIRY | standard and EVPD; vendor must read `Apple`, model `iPod` | doc | `INQUIRY` in `docs/USB-BRIDGE.md` |
| `op 0x1A` | MODE SENSE(6) | page 8 is refused by the guest; the refusal must reach the host as a stall | doc | `MODE SENSE` in `docs/USB-BRIDGE.md` |
| `op 0x1B` | START STOP UNIT | LoEj ejects the LUN; the eject is what moves the guest to OK to disconnect | doc | `START STOP UNIT` in `docs/USB-SYNC.md` |
| `op 0x28` | READ(10) | host reads in 64-block phases; each CBW's length sizes the OUT read | doc | `READ(10)` in `docs/USB-BRIDGE.md` |
| `op 0x2A` | WRITE(10) | journal and file writes arrive here; a short read stalls the guest until reset | doc | `WRITE` in `docs/USB-TRACE.md` |

## Dock connector contacts

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `contact L3` | dock detect | driving it low selected FireWire mode and unmounted the disk | doc | `L3` in `docs/USB-SYNC.md` |
| `contact L4` | VBUS sense | low after debounce ends the USB session on a real device | doc | `L4` in `docs/USB-SYNC.md` |
| `contact L5` | USB power sense | active-low power present; the retail USB task starts only when it is low | doc | `L5` in `docs/USB-SYNC.md` |

## Linux interfaces on the player

| Address | Name | Meaning | Grade | Evidence |
| --- | --- | --- | --- | --- |
| `/sys/class/udc/usbip-vudc.0` | virtual UDC | the interface USB/IP exports the gadget through | code | `usbip-vudc.0` in `AGENTS.md` |
| `usbipd tcp 3240` | export daemon | the player's own usbipd; `usbip list -r <y2>` reaches it | doc | `3240` in `docs/USB-IP-LINK.md` |
| `/sys/devices/platform/vhci_hcd.0/attach` | attach switch | root-only sysfs write a client needs to bind an exported device | doc | `attach` in `docs/USB-IP-LINK.md` |

## Adding to this map

1. Find the fact in a file in this tree (source or design document).
2. Add one tab-separated row to `hardware/ipod-map.tsv`, quoting the literal
   text that proves it.
3. `tools/hwmap check` must pass; `tools/hwmap doc` regenerates this page.
4. If the work was measured on the player, say `live`, not `code`.
