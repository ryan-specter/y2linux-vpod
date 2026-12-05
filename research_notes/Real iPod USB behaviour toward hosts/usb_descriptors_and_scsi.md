# Real iPod USB behaviour toward hosts: descriptors and mass-storage/SCSI protocol (5G/5.5G Video, Classic 6G/7G)

Source key (used below):
- [RH-444670] Red Hat bug 444670, dmesg of a real iPod Video 80 GB (05ac:1209): https://bugzilla.redhat.com/show_bug.cgi?id=444670
- [ARCH-269555] Arch forum, dmesg of a real iPod Classic 160 GB late 2009 A1238 (05ac:1261), 2021: https://bbs.archlinux.org/viewtopic.php?id=269555
- [FBSD-34151] FreeBSD forum, kernel log of a real iPod Classic 80 GB (05ac:1261), FreeBSD 8.3: https://forums.freebsd.org/threads/yet-another-ipod-thread.34151/
- [SPINICS-07472] linux-driver-devel 2010-08-26, full `lsusb -v` of a real iPod nano 1G (05ac:120a, same PortalPlayer-era retail OS family as the 5G): https://www.spinics.net/lists/linux-driver-devel/msg07472.html
- [LIBGPOD-SCSI] libgpod tools/ipod-scsi.c: https://github.com/gtkpod/libgpod/blob/master/tools/ipod-scsi.c
- [LIBGPOD-USB] libgpod tools/ipod-usb.c: https://github.com/gtkpod/libgpod/blob/master/tools/ipod-usb.c
- [RB-STORAGE] Rockbox firmware/usbstack/usb_storage.c: https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_storage.c
- [RB-CORE] Rockbox firmware/usbstack/usb_core.c: https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_core.c
- [RB-IPODVIDEO] / [RB-IPOD6G] Rockbox firmware/export/config/ipodvideo.h and ipod6g.h: https://github.com/Rockbox/rockbox/tree/master/firmware/export/config
- [USBIDS] linux-usb.org usb.ids: http://www.linux-usb.org/usb.ids
- [APPLEWIKI-PID] The Apple Wiki "USB Product IDs" (raw wikitext): https://theapplewiki.com/wiki/USB_Product_IDs
- [LINUX-UD] Linux 6.18 drivers/usb/storage/unusual_devs.h (local copy /home/deck/.cache/iridium-kernel/linux-6.18.56/...; upstream https://github.com/torvalds/linux/blob/master/drivers/usb/storage/unusual_devs.h)
- [LINUX-SCSIGLUE] Linux drivers/usb/storage/scsiglue.c: https://github.com/torvalds/linux/blob/master/drivers/usb/storage/scsiglue.c
- [LINUX-SD] Linux drivers/scsi/sd.c (sd_spinup_disk): https://github.com/torvalds/linux/blob/master/drivers/scsi/sd.c
- [LOCAL-SYSINFO] local `ipod-sysinfo-main/` (README.md + models/iPod/{5th,6th generation}/*.plist), dumps from real devices (upstream: https://github.com/... "ipod-sysinfo"; local path given because upstream URL not recorded in the copy)
- [LOCAL-EMU17] local `ipod-emulator-dev/research/17-the-boot-matrix.md`, addendum "a retail 5.5G, measured over USB (2026-09-23)" and iPodService.exe disassembly notes
- [LOCAL-EMU02] local `ipod-emulator-dev/research/02-retailos-boot.md` (RetailOS disassembly: 248-byte clamp)
- [LOCAL-IPL] local `iPodLinux-SVN-master/apps/desktop/installer2/scsi_inquiry.c` (iPodLinux installer SysInfoExtended reader)
- [LOCAL-NUGGET] local `nugget-y1-main/` (kernel_mods/ipod_vpd.c, tools/patch_kernel_ipod.py, docs/IPOD_SYNC.md) — a third-party *spoofer*, not a real iPod; used only as secondary/corroborating evidence.
- [LOCAL-FWRES] local `ipod-classic-firmware-research-main/DECRYPTION_GUIDE.md` and `architecture/BOOT_CHAIN.md` (PID tables; partly conflicts with Apple Wiki/usb.ids — see Gaps)

## Device descriptor per model, configurations, and which config hosts select

### Takeaway
Real retail iPods enumerate as VID 0x05ac, bDeviceClass 0 (interface-defined), bcdUSB 2.00, ep0 64 bytes, three strings (Mfr=1, Product=2, Serial=3), and **two configurations**: config 1 = a single Mass Storage (SCSI transparent, Bulk-Only) interface with two 512-byte bulk endpoints; config 2 = "iPod USB Interface"-style composite of USB Audio Class 1.0 (control + streaming, iso IN) plus a HID interface (interrupt IN) used for iAP. iSerialNumber is the 16-hex-digit FireWire GUID (e.g. `000A27001615FDB7`). Linux picks config #1. Manufacturer string differs: "Apple" on the 5G/5.5G Video vs "Apple Inc." on the Classic.

### Cited Findings
**Product IDs**
- usb.ids under `05ac Apple, Inc.`: `1209 iPod Video`, `1261 iPod Classic`, `1223 iPod Classic/Nano 3.Gen (DFU mode)`, `1245 iPod Classic 3.Gen (WTF mode)`, `120a iPod Nano`, `1260 iPod Nano 2.Gen`, `1262 iPod Nano 3.Gen` — [USBIDS](http://www.linux-usb.org/usb.ids)
- Apple Wiki: `0x1209 iPod with video (5th generation)`; `0x1261 iPod classic (6th generation)`; `0x1223` = DFU for iPod classic 6G and nano 3G; WTF mode PIDs for the Classic are per hardware revision: `0x1241` (Late 2007), `0x1245` (Late 2008), `0x1247` (Late 2009), `0x1250` (Late 2012, "WTF Mode") — [APPLEWIKI-PID](https://theapplewiki.com/wiki/USB_Product_IDs)
- Rockbox builds for the iPod Video and Classic reuse the Apple IDs: `#define USB_VENDOR_ID 0x05ac` / `#define USB_PRODUCT_ID 0x1209` (ipodvideo.h) and `0x05AC` / `0x1261` (ipod6g.h) — [RB-IPODVIDEO/RB-IPOD6G](https://github.com/Rockbox/rockbox/tree/master/firmware/export/config)
- The Classic's disk mode and its normal retail-OS USB both use PID 0x1261 (local table "Disk Mode PID 0x1261" for all four Classic revisions) — [LOCAL-FWRES] `ipod-classic-firmware-research-main/architecture/BOOT_CHAIN.md`; a third-party tool likewise detects "the USB id `05ac:1261` (disk mode or Rockbox)" — [b4nst/pod issue #71](https://github.com/b4nst/pod/issues/71)
- Linux has `UNUSUAL_DEV` (US_FL_FIX_CAPACITY) entries only for older iPods: 0x1202, 0x1203, 0x1204 (also US_FL_NOT_LOCKABLE), 0x1205, 0x120a; the comment says "the bcdDevice appears to change with firmware updates, I changed the range to maximum for all iPod entries" (0x0000–0x9999). There is **no** entry for 0x1209 or 0x1261 — [LINUX-UD](https://github.com/torvalds/linux/blob/master/drivers/usb/storage/unusual_devs.h)

**Real iPod Video (05ac:1209, 80 GB) — Linux dmesg** — [RH-444670](https://bugzilla.redhat.com/show_bug.cgi?id=444670)
- `usb 1-5: configuration #1 chosen from 2 choices`
- `usb 1-5: New USB device found, idVendor=05ac, idProduct=1209`
- `usb 1-5: New USB device strings: Mfr=1, Product=2, SerialNumber=3`
- `usb 1-5: Product: iPod` / `usb 1-5: Manufacturer: Apple` / `usb 1-5: SerialNumber: 000A27001615FDB7`
- (bcdDevice not printed by that kernel version.)

**Real iPod Classic (05ac:1261) — Linux dmesg (160 GB, late 2009, A1238)** — [ARCH-269555](https://bbs.archlinux.org/viewtopic.php?id=269555)
- `usb 1-3: new high-speed USB device number 22 using xhci_hcd`
- `usb 1-3: New USB device found, idVendor=05ac, idProduct=1261, bcdDevice= 0.01`
- `usb 1-3: New USB device strings: Mfr=1, Product=2, SerialNumber=3`
- `usb 1-3: Product: iPod` / `usb 1-3: Manufacturer: Apple Inc.` / `SerialNumber: XXXXXXXXXXXXXXXX` (redacted; 16 chars)
- `usb-storage 1-3:1.0: USB Mass Storage device detected` (interface 0 of configuration 1)

**Real iPod Classic (05ac:1261, 80 GB) — FreeBSD 8.3** — [FBSD-34151](https://forums.freebsd.org/threads/yet-another-ipod-thread.34151/)
- `ugen1.3: <Apple Inc.> at usbus1`
- `umass0: <Apple Inc. iPod, class 0/0, rev 2.00/0.01, addr 3> on usbus1` → bDeviceClass 0, bcdUSB 2.00, bcdDevice 0.01
- `umass0:  SCSI over Bulk-Only; quirks = 0x0000`
- User remark: "the other two USB interfaces do nothing but make the iPod's screen light up slightly" (config 2's extra interfaces).

**Full `lsusb -v` of a real iPod nano 1G (05ac:120a)** — closest available full dump of the PortalPlayer-era retail OS that the 5G/5.5G shares; [SPINICS-07472](https://www.spinics.net/lists/linux-driver-devel/msg07472.html)
- Device: `bLength 18, bcdUSB 2.00, bDeviceClass 0, bDeviceSubClass 0, bDeviceProtocol 0, bMaxPacketSize0 64, idVendor 0x05ac, idProduct 0x120a, bcdDevice 0.02, iManufacturer 1, iProduct 2, iSerial 3, bNumConfigurations 2`
- Config 1: `wTotalLength 32, bNumInterfaces 1, bConfigurationValue 1, iConfiguration 0, bmAttributes 0xc0 (Self Powered), MaxPower 500mA`
  - Interface 0 alt 0: `bNumEndpoints 2, bInterfaceClass 8 Mass Storage, bInterfaceSubClass 6 SCSI, bInterfaceProtocol 80 Bulk (Zip), iInterface 0`
  - EP `0x82 EP 2 IN`, Bulk, `wMaxPacketSize 0x0200 1x 512 bytes`, bInterval 0
  - EP `0x01 EP 1 OUT`, Bulk, `wMaxPacketSize 0x0200`, bInterval 0  (note IN and OUT use different endpoint numbers: 2 IN / 1 OUT, IN listed first)
- Config 2: `wTotalLength 149, bNumInterfaces 3, bConfigurationValue 2, iConfiguration 4, bmAttributes 0xc0, MaxPower 500mA`
  - If 0: Audio / Control Device (1/1), 0 endpoints; AC HEADER `bcdADC 1.00, wTotalLength 30, bInCollection 1, baInterfaceNr(0) 1`; INPUT_TERMINAL `bTerminalID 1, wTerminalType 0x0201 Microphone, bAssocTerminal 2, bNrChannels 2, wChannelConfig 0x0003 (L,R)`; OUTPUT_TERMINAL `bTerminalID 2, wTerminalType 0x0101 USB Streaming, bAssocTerminal 1, bSourceID 1`
  - If 1 alt 0: Audio Streaming, 0 endpoints. If 1 alt 1: 1 endpoint; AS_GENERAL `bTerminalLink 2, bDelay 1 frames, wFormatTag 1 PCM`; FORMAT_TYPE_I `bNrChannels 2, bSubframeSize 2, bBitResolution 16, bSamFreqType 9 Discrete: 8000 11025 12000 16000 22050 24000 32000 44100 48000`; EP `0x81 EP 1 IN` Isochronous, Synch None, `wMaxPacketSize 0x00c0 1x 192 bytes, bInterval 4, bRefresh 0, bSynchAddress 0`; class EP_GENERAL `bmAttributes 0x01 Sampling Frequency, bLockDelayUnits 0, wLockDelay 0`
  - If 2: HID, subclass 0, protocol 0, 1 endpoint; HID descriptor `bcdHID 1.01, bCountryCode 0, bNumDescriptors 1, bDescriptorType 34 Report, wDescriptorLength 208`; EP `0x82 EP 2 IN` Interrupt, `wMaxPacketSize 0x0040 1x 64 bytes, bInterval 1`
- In the same thread a second user (Maciej Grela) says his iPod "has two configurations - one is normal usb-storage" and the second has audio and HID; Greg KH: the HID interface is probably there so iTunes can control the device and "probably isn't a real 'HID' device at all" — [SPINICS-07472](https://www.spinics.net/lists/linux-driver-devel/msg07472.html)
- A Classic-side project reports config 2 on 05AC:0x1261 = "UAC1 source plus iAP HID"; another iAP-bridge project's descriptor table lists if0 audio control, if1 audio streaming with iso IN, if2 HID with 64-byte interrupt IN and no interrupt OUT — (search summaries of [Ricolinos/ipod-custom-os](https://github.com/Ricolinos/ipod-custom-os), [Senyeah/pi5-usb-sniffer](https://github.com/Senyeah/pi5-usb-sniffer); not verified line-by-line)

**iSerialNumber = FireWire GUID**
- Real 5G Video serial string `000A27001615FDB7` [RH-444670]; SysInfoExtended `FireWireGUID` values are the same format, e.g. 5G `000A270014BF5706`, 6G `000A2700133ADC50`, 6G late 2009 `000A27002150925D` — [LOCAL-SYSINFO] `models/iPod/*/SysInfoExtended.plist`
- Rockbox on the iPod Video builds its USB serial from the 64-bit value Apple's bootloader leaves at `0x20004034` (`0x20002034` on other PP iPods), "convert from a little-endian 64-bit int into a utf-16 string of hex characters", 16 uppercase hex digits — [RB-CORE](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_core.c)
- Apple's Windows iPodService has `CIpodDevice::ParseInterfaceStringForSerialNumber` ("takes the serial from the USB interface string") — [LOCAL-EMU17] (Ghidra disassembly of iPodService.exe)

**Config selection / acceptance**
- Linux: selects configuration #1 ("configuration #1 chosen from 2 choices") → usb-storage binds to `1-x:1.0` — [RH-444670], [ARCH-269555]
- The nugget spoofer's author documents macOS/iTunes validation as "ITIPodValidateUSBConfiguration: numConfigurations == 2 and configuration->bNumInterfaces == 1 || 3" — [LOCAL-NUGGET] `tools/patch_kernel_ipod.py` lines 155–157 (secondary; source of this symbol name not given)

### Inferences
- An emulator should present bNumConfigurations=2, config 1 = 1 interface (MSC 08/06/50, EP 0x82 IN bulk 512, EP 0x01 OUT bulk 512), config 2 = 3 interfaces (AC, AS with alt 0/1 + iso 0x81 IN 192 bytes, HID with interrupt 0x82 IN 64 bytes). Config 2's iConfiguration = 4; the string at index 4 is presumably "iPod USB Interface" (string text not seen in any dump found — inferred from the task brief and wide community usage).
- bcdDevice: Classic retail = 0x0001 (two independent real dumps). nano 1G = 0x0002. For the 5G/5.5G Video no real value was found; nugget uses 0x0002 (inferred to match the nano 1G family; unverified). Linux's comment says bcdDevice changes with firmware.
- Manufacturer string: "Apple" (5G Video, PortalPlayer firmware) vs "Apple Inc." (Classic, 2007+). Product "iPod" on both.
- bmAttributes 0xc0 / MaxPower 500mA are from the nano 1G dump; inferred same on Video; Classic not verified.
- Windows: config selection by the Windows USB stack is normally config 1 (usbccgp/usbstor bind to first config); iTunes may switch to config 2 for iAP — inferred, no primary source found.
- Disk-mode (button-combo) PID equals the normal PID on the Classic (0x1261); on the 5G, disk mode is inside the retail OS image ("Disk mode *is* inside OSOS on PP iPods" — [LOCAL-EMU] research/03) so descriptors are expected to be identical; no dump comparing the two was found.

### Gaps
- No real `lsusb -v` of a 5G/5.5G (0x1209) or Classic (0x1261) was found online; endpoint numbers, wTotalLength, HID report descriptor (208 bytes on nano 1G) and string index 4 text are unverified for these models. Capturing `lsusb -v` and the HID report descriptor (`usbhid-dump`) from the user's real 5.5G is recommended.
- macOS/Windows configuration choice not documented by a primary source.
- Local PID table [LOCAL-FWRES] conflicts with Apple Wiki/usb.ids for nanos (e.g. it lists nano 7G DFU 0x1263, WTF 0x1267; usb.ids says 0x1263 = nano 4G normal, 0x1267 = nano 7G normal) and gives Classic Rev C DFU = 0x1250 (Apple Wiki only lists 0x1250 as Late-2012 WTF). Treat the local table as unreliable for nanos.
- DFU/WTF device descriptors (DFU class, strings) for the Classic not researched in detail; 5G has no USB DFU (it is PortalPlayer; recovery is via disk mode).

## Disk mode (button combo) versus normal retail-OS USB

### Takeaway
On both PortalPlayer (5G/5.5G) and S5L8702 (Classic) iPods, the retail OS's "Connected / Do not disconnect" USB session and the button-combo disk mode present the same PID (0x1209 / 0x1261) and the same mass-storage identity; no primary source documenting descriptor differences was found.

### Cited Findings
- Classic disk mode PID = 0x1261 for all hardware revisions — [LOCAL-FWRES](local) `architecture/BOOT_CHAIN.md` table; corroborated by "05ac:1261 (disk mode or Rockbox)" — [b4nst/pod #71](https://github.com/b4nst/pod/issues/71)
- On PP iPods disk mode is entered by writing `"diskmode\0\0hotstuff\0\0\1"` to IRAM at `0x4001ff00` and rebooting; disk mode is part of the OS image ("Disk mode *is* inside OSOS on PP iPods") — local `ipod-emulator-dev/research/05-the-chip-inventory.md` line 264, `research/03-rtxc-and-the-video-coprocessor.md` line 185
- SysInfoExtended carries `ForcedDiskMode` (false in all real dumps), `HotPlugState` (5G: 0) — [LOCAL-SYSINFO]

### Inferences
- `ForcedDiskMode` should be `true` when emulating button-combo disk mode (inferred from key name).
- A FreeBSD user's note that the iPod "says 'Connected' as soon as I plug it in" [FBSD-34151] matches normal retail-OS behaviour: the OS goes into the USB-connected screen on enumeration.

### Gaps
- No dump comparing descriptors/strings/INQUIRY between disk mode and retail-OS USB. Whether disk mode still exposes config 2 (audio/HID) is unknown.

## Bulk-Only Transport: packet size, transfer size, errors, GET_MAX_LUN, reset

### Takeaway
High-speed BOT with 512-byte bulk endpoints, a single LUN (GET_MAX_LUN = 0), "quirks = 0x0000" on FreeBSD and no Linux unusual_devs entry for 0x1209/0x1261, i.e. the iPod is a well-behaved BOT device. Host transfer sizes: Linux caps usb-storage at 240 sectors (of 512 B) by default; macOS 10.11 caps USB2 at 256 sectors. No primary source gives the iPod's own maximum.

### Cited Findings
- Bulk wMaxPacketSize 512 on both bulk endpoints (high-speed) — [SPINICS-07472](https://www.spinics.net/lists/linux-driver-devel/msg07472.html); Classic enumerates "high-speed" on xhci — [ARCH-269555]; FreeBSD reports `40.000MB/s transfers` — [FBSD-34151]
- `umass0: SCSI over Bulk-Only; quirks = 0x0000` — [FBSD-34151]
- Single LUN: Windows `iPodService` "rejects the device as an unsupported multi-card reader, as authentic iPods only possess a single LUN" (author's finding when his spoof returned max_lun=1) — [LOCAL-NUGGET] docs/IPOD_SYNC.md §8.3 (secondary, empirical)
- Linux `max_sectors = 240` for usb-storage; comment: "Microsoft Windows 7 limiting transfers to 128 sectors for both USB2 and USB3 and Apple Mac OS X 10.11 limiting transfers to 256 sectors for USB2 and 2048 for USB3 devices" — [LINUX-SCSIGLUE](https://github.com/torvalds/linux/blob/master/drivers/usb/storage/scsiglue.c)
- SysInfoExtended advertises `MaxTransferSpeed` = `61440` (5G, 6G, 6G late 2009) — [LOCAL-SYSINFO]
- Rockbox (third-party firmware on the same hardware, *not* Apple behaviour): GET_MAX_LUN (0xFE) returns `storage_num_drives() - 1`; Bulk-Only Reset (0xFF) acks with zero-length status, discards any pending CBW, and per "UMS BOT 3.1 ... shall preserve the value of its bulk data toggle bits and endpoint STALL conditions despite the Bulk-Only Mass Storage Reset" does not reset endpoints; on invalid CBW it stalls both IN and OUT; it moves data in 64 KiB chunks (24 KiB read buffer on ipod6g) — [RB-STORAGE](https://github.com/Rockbox/rockbox/blob/master/firmware/usbstack/usb_storage.c), [RB-IPOD6G]

### Inferences
- 256 sectors × 512 B = 128 KiB is the macOS USB2 request; with 2048/4096-byte logical blocks, the host's READ(10) transfer length field will be 64 (2 KiB blocks) or 32 (4 KiB blocks) for 128 KiB. The emulator should accept any length up to at least 128 KiB, ideally 1 MiB+ (Linux can raise max_sectors), streaming data rather than buffering a whole command.
- Error handling: follow BOT spec 6.7 (phase-error/CSW status 1 with residue; stall IN when device has less data than dCBWDataTransferLength). Apple-specific deviations unknown.

### Gaps
- Apple firmware's actual maximum per-command transfer, stall-vs-CSW choices, and reset handling are undocumented publicly. A USB capture (usbmon/Wireshark) from a real 5.5G with an over-length READ and an invalid opcode is needed.

## SCSI command set: INQUIRY, VPD/SysInfoExtended, MODE SENSE, capacity, and others

### Takeaway
Standard INQUIRY returns vendor `Apple`, product `iPod`, revision `1.62` with ANSI version 0 on both the 5G Video and the Classic (removable direct-access). SysInfoExtended is served as EVPD pages: page 0xC0 lists the data page codes (0xC2… on a real 5.5G: 0xC2–0xE9, 40 pages), each data page carries ≤248 bytes of XML (4-byte header + payload, libgpod requests 252 bytes). MODE SENSE(6) returns a 104-byte (0x68) response with an 8-byte block descriptor; the Video does not return a caching page (Linux "Assuming drive cache: write through") while the Classic does (WCE=0, RCD=0). READ CAPACITY reports 2048-byte blocks on 5.5G and 4096-byte blocks on the Classic. Time is set via SCSI WRITE BUFFER mode 1, buffer 0, offset 0x0C0000.

### Cited Findings
**Standard INQUIRY**
- 5G Video: `scsi 6:0:0:0: Direct-Access     Apple    iPod             1.62 PQ: 0 ANSI: 0` — [RH-444670]
- Classic 160 GB: `scsi 2:0:0:0: Direct-Access     Apple    iPod             1.62 PQ: 0 ANSI: 0` — [ARCH-269555]
- Classic 80 GB on FreeBSD: `da0: <Apple iPod 1.62> Removable Direct Access SCSI-0 device` (RMB=1, version byte 0) — [FBSD-34151]
- `FireWireVersion` in SysInfoExtended is `1.62` on 5G, 6G and 6G late 2009 — [LOCAL-SYSINFO]; a measured retail 5.5G: "`FireWireVersion` | 1.62 — also the SCSI product revision" — [LOCAL-EMU17]
- Spoofer's byte layout (secondary): `00 80 02 02 1f 00 00 00 'Apple   ' 'iPod            ' '1.62'` (36 bytes; it uses version 0x02, which conflicts with the real "ANSI: 0") — [LOCAL-NUGGET] kernel_mods/ipod_vpd.c

**EVPD / SysInfoExtended ("Checkpoint")**
- libgpod: `IPOD_XML_PAGE = 0xc0`; `do_sg_inquiry` issues INQUIRY with EVPD=1, page code, `IPOD_BUF_LENGTH = 252`; reply length is `buf[3]`, payload starts at `buf+4`. It first reads page 0xC0 and treats its payload bytes as the list of page codes (NUL-terminated loop `for (i = 0; offsets[i]; i++)`), then reads each listed page and concatenates payloads — [LIBGPOD-SCSI](https://github.com/gtkpod/libgpod/blob/master/tools/ipod-scsi.c)
- iPodLinux installer: sends `cdb = {0x12, 1, 0xC0, 0, SCSI_INQUIRY_DBUFSIZE, 0}`, checks `dbuf[1] == 0xC0`, then `page_start = dbuf[4]`, `page_end = dbuf[3+dbuf[3]]` and reads every page from start to end inclusive — [LOCAL-IPL] scsi_inquiry.c lines 43–141
- Real retail 5.5G: "SysInfoExtended, read as SCSI INQUIRY vital-product-data pages `0xC2`–`0xE9` (40 pages, 235 keys; a second read was byte-identical)" — [LOCAL-EMU17]
- RetailOS code clamps a registered blob length "`cmp r4, #0xf8 ; clamp length to 248`" — [LOCAL-EMU02] (context: device object copy; the 0xF8 = 248 page payload is also what the spoofer uses: `#define IPOD_XML_PAGE 0xf8`, `IPOD_XML_FIRST_PAGE 0xc2`) — [LOCAL-NUGGET]
- Apple's Windows `iPodService.exe`: `CCheckpointData::Initialize` "reads a Checkpoint off the device via `SCSIGetVitalPages`, paged, `MinPageIndex..MaxPageIndex`"; `CAppleUsbControl::GetCheckpointData` reads the same over USB (`AppleUsbCheckpointRequest`); required fields: "no family (%d), BuildID (%d), BuildVersion (%d), or GUID (%d)"; fallback `CIpodDevice::GetSysInfoData` reads `:\iPod_Control\Device\SysInfo` — [LOCAL-EMU17]
- USB vendor-request path (alternative to SCSI): libusb control IN, `LIBUSB_ENDPOINT_IN | LIBUSB_REQUEST_TYPE_VENDOR | LIBUSB_RECIPIENT_DEVICE` (bmRequestType 0xC0), `bRequest 0x40`, `wValue 0x02`, `wIndex` = chunk index 0,1,2…, `wLength 0x1000`; loop stops when a reply is shorter than 0x1000 — [LIBGPOD-USB](https://github.com/gtkpod/libgpod/blob/master/tools/ipod-usb.c)
- Which models support which path: iPod 5th gen = SCSI ✅, USB ❌; iPod 6th gen (and late 2009) = SCSI ✅, USB ✅ (no extra fields over USB); 4th gen/Photo/mini = SysInfo file + SCSI — [LOCAL-SYSINFO] README table
- Key SysInfoExtended values from real dumps: 5G: `BuildID 6.3`, `VisibleBuildID 1.3`, `FamilyID 6`, `UpdaterFamilyID 13`, `RAM 32`, `MaxTransferSpeed 61440`, `ConnectedBus USB`, `VolumeFormat FAT32`, `MaxFileSizeInGB 4`; measured retail 5.5G: `UpdaterFamilyID 25`, `RAM 32`; 6G: `BuildID 9.1.2`, `VisibleBuildID 1.1.2`, `FamilyID 11`, `UpdaterFamilyID 24`, `RAM 64`, `MinITunesVersion 7.6`, `DBVersion 3`, `rbsync` <data>; 6G late 2009: `VisibleBuildID 2.0.5`, `UpdaterFamilyID 38`, `MinITunesVersion 10.7`, `VolumeFormat Unknown` — [LOCAL-SYSINFO], [LOCAL-EMU17]

**MODE SENSE**
- 5G Video: `sd ... Mode Sense: 68 00 00 08` then `Assuming drive cache: write through` — [RH-444670]
- Classic: `Write Protect is off`, `Mode Sense: 68 00 00 08`, `Write cache: disabled, read cache: enabled, doesn't support DPO or FUA` — [ARCH-269555]
- Linux usb-storage uses MODE SENSE(6) for SCSI-transparent subclass devices ("Disk-type devices use MODE SENSE(6) if the protocol (SubClass) is Transparent SCSI") — [LINUX-SCSIGLUE]

**READ CAPACITY / block size**
- 5G Video 80 GB: `39075372 2048-byte hardware sectors (80026 MB)` — [RH-444670]
- Retail 5.5G 30 GB: "2048-byte logical sectors, 14,658,336 of them", Apple Partition Map with 2048-byte blocks (Mac-formatted) — [LOCAL-EMU17]
- Classic 160 GB: `39023511 4096-byte logical blocks: (160 GB/149 GiB)`; Classic 80 GB FreeBSD: `76126MB (19488471 4096 byte sectors ...)` — [ARCH-269555], [FBSD-34151]
- Rockbox mirrors this: ipodvideo `MAX_VIRT_SECTOR_SIZE 2048`/`DEFAULT_VIRT_SECTOR_SIZE 2048`; ipod6g `MAX_VIRT_SECTOR_SIZE 4096`/`DEFAULT_VIRT_SECTOR_SIZE 4096` ("the device has larger sectors when accessed via USB") — [RB-IPODVIDEO/RB-IPOD6G]
- ipodloader2 issue: the 5.5G "presents the drive to the host as having 2048 byte logical sectors, when in reality the drive has 512 byte logical sectors" (search summary of [crozone/ipodloader2#11](https://github.com/crozone/ipodloader2/issues/11))

**TEST UNIT READY / START STOP**
- Classic: `sd ... [sdc] Spinning up disk...` followed ~1.7 s later by `.ready` — [ARCH-269555]. In Linux this message is printed only when TEST UNIT READY returns CHECK CONDITION with sense key NOT READY (excluding ASC/ASCQ 04/03, 04/0B, 04/0C, 04/1B, 04/24, 04/25), after which Linux sends START STOP UNIT (`[1]=1` IMMED, `[4]=1` START) and polls TUR — [LINUX-SD](https://github.com/torvalds/linux/blob/master/drivers/scsi/sd.c)

**WRITE BUFFER (time sync) and other vendor commands**
- libgpod `sync_time`: `sg_ll_write_buffer(fd, 1 /*mode*/, 0 /*buffer id*/, 0x0c0000 /*offset*/, buf, len=12)`; payload big-endian `{u16 year; u16 day-of-year; u8 tz (15-min units east of UTC); u8 hour; u8 min; u8 sec; u8 dst; u8 pad[3]}` — [LIBGPOD-SCSI]
- Rockbox accepts that exact CDB: `[1]==1`, `[2]==0`, `[3..5]==0c 00 00`, `[6..7]==0`, `[8]==0 || 0x0c`, `[9]==0`; comment: "Some versions of itunes set the parameter list length to 0. Technically it should be 0x0c, which is what libgpod sends" — [RB-STORAGE]
- Opcode 0xC6: freemyipod says 0xC6 "is used for proprietary Apple SCSI commands and exists in unmodified firmware", documented for nano 4G firmware update and nano 6G/7G ipod_sun — (search summaries of [freemyipod Ipod_sun](https://freemyipod.org/wiki/Ipod_sun), [freemyipod Nano4G_firmware_upgrade_process](https://freemyipod.org/wiki/Nano4G_firmware_upgrade_process), [CUB3D/ipod_sun](https://github.com/CUB3D/ipod_sun); pages could not be fetched directly — bot-protected)
- Caution: the `0xc6 · 0xc8 · 0xec · 0xef` sequences in the local emulator notes (research/17, research/10) are **ATA** opcodes (SET MULTIPLE, READ DMA, IDENTIFY, SET FEATURES) on the internal disk, not SCSI — local `ipod-emulator-dev/research/17-the-boot-matrix.md` line 165

### Inferences
- Standard INQUIRY should be 36 bytes: byte0 0x00, byte1 0x80 (RMB), **byte2 0x00** (both Linux "ANSI: 0" and FreeBSD "SCSI-0"), byte3 response format likely 0x02 (not visible in logs), additional length 0x1F, vendor `Apple   `, product `iPod` + 12 spaces, revision `1.62`. (byte2=0 is directly evidenced; byte3 inferred.)
- Page 0xC0 payload: bytes 0xC2, 0xC3, … up to last page (0xE9 on the measured 5.5G). Pages 0x00 contents, whether 0xC1 exists, and 0x80/0x83 pages are not documented for real iPods; the spoofer's page 0x00 lists `00 C0 C2…`, which is plausible but unverified. Avoid NUL bytes in the 0xC0 list (libgpod stops at 0).
- Per-page payload ≤248 bytes (4+248 = 252 = libgpod's allocation length); hosts that ask for 255 must still get ≤248 payload to avoid splitting differently from Apple — inferred from libgpod 252 + measured 40 pages for ~9–10 KB XML.
- MODE SENSE(6) mode-data-length 0x68 (=104, total 105 bytes) is consistent with header 4 + block descriptor 8 + ~92 bytes of pages returned for page 0x3F. The block descriptor block length presumably equals the logical sector size (2048/4096) — inferred. The Video's MODE SENSE for the caching page (0x08) evidently fails or returns no page 8 (Linux falls back to "Assuming drive cache: write through"); the Classic returns page 8 with WCE=0, RCD=0, and DPOFUA=0 in the device-specific byte.
- TUR on the Classic returns NOT READY while the HDD spins up (ASC likely 04/01 or 04/02 — exact ASC not visible); START STOP UNIT(start, immed) is accepted. Emulating this is optional but makes Linux logs match.
- Report write protect off (device-specific byte 0x00).

### Gaps
- No packet capture of a real iPod's VPD 0x00/0x80/0x83, REQUEST SENSE, READ FORMAT CAPACITIES, PREVENT/ALLOW (Linux has US_FL_NOT_LOCKABLE only for 0x1204, suggesting later iPods accept PREVENT ALLOW MEDIUM REMOVAL — inferred), SYNCHRONIZE CACHE, or MODE SENSE(10) responses was found. Full 104-byte MODE SENSE page content unknown.
- Apple vendor SCSI opcodes (0xC6 subcommands etc.) for 5G/Classic retail firmware: no public documentation found; documented only for nanos. Disassembling the retail OS's SCSI dispatcher (e.g. the 5.5G 1.3 `osos` in the local repo) is the way to close this.
- 7G (late 2009 "160GB thin") vs 6G differences: both use 0x1261 and 4096-byte sectors in the cited logs; no differences in INQUIRY found.
- Recommended first-hand capture: on Linux with the user's real 5.5G, `sg_inq -p 0xc0 /dev/sdX`, `sg_inq -p 0x00/0x80/0x83`, `sg_modes -a -6 /dev/sdX`, `sg_modes -p 0x08`, `sg_readcap`, `sg_rmsn`, `sg_turs -v`, `sg_requests`, plus `usbmon` capture of an iTunes/Finder session.
