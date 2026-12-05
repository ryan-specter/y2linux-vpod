# What makes a host treat a USB mass-storage device as a syncable iPod

Scope: macOS Finder/Music (AMPDevicesAgent / AMPDeviceDiscoveryAgent, 10.15 to macOS 27), iTunes for Windows and the Apple Devices app, and libgpod-based Linux software (Rhythmbox, gtkpod, Strawberry).

Source key: web sources are linked. "[LOCAL-EMU-16]" means the local emulator reference's research note on the third bootloader, which records a Ghidra pass over Windows `iPodService.exe` (iTunes 12.8) and a look at macOS 27 `AMPDevices.framework` / `AMPDevicesAgent`. "[LOCAL-EMU-ID]" is that project's identity module, "[LOCAL-EMU-MODELS]" its model table, "[LOCAL-SYSINFO]" the local collection of real SysInfo/SysInfoExtended dumps, "[LOCAL-FWRES]" the local Classic firmware research notes (boot chain, RTOS internals). These folders are reference material only. Their exact paths are in the agent handback, not here, because project docs must not name them.

Bottom line, stated up front (partly inference): Apple hosts identify an iPod by (1) the Apple USB VID `0x05AC` plus an iPod-range PID, (2) the USB serial-number string, which on real iPods is the 16-hex-digit FireWire GUID, and (3) the device-information XML plist ("Checkpoint" in Apple's code, "SysInfoExtended" in open-source tools), read through SCSI INQUIRY vital-product-data pages or a USB vendor control request. `iPod_Control/Device/SysInfo` on disk is a fallback. libgpod needs none of the USB identity. It works on any mounted folder that contains `iPod_Control/` and identifies the model from SysInfo/SysInfoExtended text files.

---

## 1. USB VID/PID, interface class, serial number, SCSI INQUIRY and the device-information plist

### Takeaway
Real iPods enumerate as VID `0x05AC` with a model-specific PID (Classic 6G/6.5G/7G = `0x1261` in normal/disk mode) and a USB Mass Storage interface. Apple's host software then reads the device-information XML (a plist with SerialNumber, FireWireGUID, FamilyID, UpdaterFamilyID, BuildID, VisibleBuildID, and more) through SCSI EVPD INQUIRY page `0xC0` (which lists further pages) or through the vendor request `bRequest 0x40`. If the family, BuildID, BuildVersion or GUID is missing, iTunes logs a parse failure.

### Cited Findings
**VID/PID**
- PID table (VID `05ac`): 3G `1201`; 4G grey `1203`; 4G photo/colour `1204`; mini `1205`; 5G/5.5G `1209`; 6G (Classic) `1261`; nano 1G `120a`; nano 2G `1260`; nano 3G `1262`; nano 4G `1263`; nano 5G `1265`; touch 2G `1293`; shuffle 1G `1300`; shuffle 2G `1301` — [yuo.be iPod PIDs](https://wiki.yuo.be/dop:ipod_pids)
- More nano normal-mode PIDs: 6G `0x1266`, 7G `0x1267`. PIDs change in DFU/WTF/recovery (nano 3G: `0x1262` normal, `0x1223`/`0x1224` DFU, `0x1242` WTF). The Apple Wiki list is marked unfinished. Sources disagree on whether `0x1209` is the 5G/5.5G or the 4G video, and the 5G label is the likely right one, since the 4G has no video model — [freemyipod Modes](https://freemyipod.org/wiki/Modes); [The Apple Wiki device-identifier list](https://theapplewiki.com/wiki/User:Kirb/Sandbox/List_of_iPods_by_device_identifier) (via search summary; the page returned 403 to direct fetch)
- Classic PIDs by revision (DFU / WTF / normal): Initial 2007 `0x1223 / 0x1241 / 0x1261`; Rev A 2008 `0x1223 / 0x1245 / 0x1261`; Rev B 2009 `0x1223 / 0x1247 / 0x1261`; Rev C 2012 `0x1250 / 0x1250 / 0x1261` — [LOCAL-FWRES boot-chain notes]
- RetailOS on the Classic exposes "Mass Storage Class (Disk Mode, PID 0x1261)" — [LOCAL-FWRES RTOS internals]

**Serial number / GUID**
- Windows `iPodService.exe` has `CIpodDevice::ParseInterfaceStringForSerialNumber`, which "takes the serial from the USB interface string" — [LOCAL-EMU-16]
- A FireWire GUID is 64 bits: Apple OUI `0x000A27` in the top 24 bits and a device-specific value in the low 40. "It is also the USB serial number a host sees." — [LOCAL-EMU-ID]. A real 6G Late-2009 plist has `FireWireGUID` = `000A27002150925D` — [LOCAL-SYSINFO]. An older SysInfo has `FirewireGuid: 0x000A270014322B8C` — [LOCAL-SYSINFO README]
- The name stays "FirewireID" "even on USB devices" — [libgpod README.overview](https://sources.debian.org/src/libgpod/0.8.2-7/README.overview)

**Device-information plist over SCSI (SysInfoExtended / "Checkpoint")**
- From the 4th-gen iPod onward, devices "report additional system information in the form of a Property List… accessed using a sequence of SCSI INQUIRY commands." Several models also answer USB vendor control transfers. nano 5G/6G/7G return extra fields over USB — [LOCAL-SYSINFO README]
- libgpod procedure (`tools/ipod-scsi.c`): INQUIRY with EVPD=1, page `0xC0`, allocation length 252 (`IPOD_BUF_LENGTH`). Payload length = byte 3, data starts at byte 4. The `0xC0` payload is a list of further page codes, one byte each. Each listed page is INQUIRY'd in turn and the payloads are concatenated into the XML — [libgpod ipod-scsi.c](https://raw.githubusercontent.com/fadingred/libgpod/master/tools/ipod-scsi.c)
- The same file also sends a time sync with SCSI WRITE BUFFER, buffer ID `0x0c0000` — [libgpod ipod-scsi.c](https://raw.githubusercontent.com/fadingred/libgpod/master/tools/ipod-scsi.c)
- USB route (`tools/ipod-usb.c`): control IN, bmRequestType `0xC0` (vendor, device), bRequest `0x40`, wValue `0x02`, wIndex = chunk index 0.., wLength `0x1000`. Reading continues while a full 4096 bytes come back; a short read ends it. The tool does no VID/PID check — [libgpod ipod-usb.c](https://raw.githubusercontent.com/fadingred/libgpod/master/tools/ipod-usb.c)
- Apple's Windows service: `CCheckpointData::Initialize` reads a Checkpoint via `SCSIGetVitalPages`, paged `MinPageIndex..MaxPageIndex`. `CAppleUsbControl::GetCheckpointData` does the same over USB (`AppleUsbCheckpointRequest`). `CCheckpointData::ParseCheckpoint` parses XML. `CIpodDevice::GetSysInfoData` is the fallback and reads `:\iPod_Control\Device\SysInfo`. `CiPod::CalculateBuildAndFamily` "derives build + family when there is no checkpoint" — [LOCAL-EMU-16]
- Plist paths that iPodService parses: `SerialNumber`, `UpdaterFamilyID`, `Versions/VersionsIndex/iPodFamily`, `Versions/VersionsIndex/updaterFamily`. Failure string: `XML_Parse for device succeeded, but no family (%d), BuildID (%d), BuildVersion (%d), or GUID (%d)` — [LOCAL-EMU-16]
- On macOS 27, `AMPDevicesAgent` has a Checkpoint field dispatcher with typed setters such as `SetCheckpointDeviceColorValue`, `SetCheckpointFairPlayGUIDStringValue`, `SetCheckpointRGBColorValue`, `SetCheckpointNumVersionValue`, `SetCheckpointMediaKindsValue`, plus rotation, gamma and capacity. `AMPDevices.framework` ships artwork named `iPod<FamilyID>-<Colour>` (e.g. `iPod6-White/Black/BlackRed`). The device colour comes from the plist, not from a model table — [LOCAL-EMU-16], [LOCAL-EMU-MODELS]
- iTunes 12.8 binaries contain no model-number table in ASCII or UTF-16. iTunes works from FamilyID/UpdaterFamilyID — [LOCAL-EMU-16]
- Example field values for a 6G (Late 2009 / "7G") plist: `BuildID` "9.0.5"; `VisibleBuildID` "2.0.5"; `FamilyID` 11; `UpdaterFamilyID` 38; `FireWireGUID` 16 hex digits with no `0x`; `SerialNumber` 11 characters; `DBVersion` 3; `MinBuildID` "2.0.5"; `ConnectedBus` "USB"; plus `AppleDRMVersion`, `AudioCodecs` and more — [LOCAL-SYSINFO 6th generation/Late_2009_SysInfoExtended.plist]
- FamilyID alone does not tell the 5G from the 5.5G (all are 6). UpdaterFamilyID does: 13 = 5G Initial, 20 = Rev A, 25 = 5.5G — from Apple restore-image `manifest.plist` — [LOCAL-EMU-16]

### Inferences
- A device that wants Finder/iTunes recognition should present VID `05AC` / PID `1261`, a USB iSerialNumber equal to the plist `FireWireGUID` (16 uppercase hex digits), standard SCSI INQUIRY vendor "Apple" / product "iPod", and should answer EVPD `0xC0` plus its listed pages with the full plist. The plist's FamilyID/UpdaterFamilyID must match the PID's model. The exact standard INQUIRY vendor/product strings real iPods return were not found in a primary source for this note (gap).
- The `0x40`/`0x02` vendor request and the SCSI pages should serve the same plist. The 6G/7G "Supports USB" column is ✅ in [LOCAL-SYSINFO], so macOS may use either path.
- Because Apple's code falls back to `iPod_Control/Device/SysInfo` and `CalculateBuildAndFamily`, recognition may partly survive without VPD pages. This is unverified on macOS 27.

### Gaps
- No primary source for the exact standard INQUIRY strings (vendor "Apple   ", product "iPod            ", revision) or for whether macOS matches on them. No source on which USB interface (MSC only, or MSC plus a vendor/HID interface) AMPDevicesAgent requires.
- No public reverse-engineering write-up of AMPDevices.framework's matching (IOKit matching dictionary, PID whitelist) was found. The local Ghidra note covers the Windows service and only the field dispatcher on macOS.

---

## 2. macOS behaviour: HFS+ vs FAT32, missing or inconsistent SysInfoExtended, zero serial, broken iPod_Control; when Finder offers Restore

### Takeaway
Only community evidence exists. On macOS 15 (Sequoia), many Classic users see Finder list the iPod but say it "could not be read" and offer "Restore", or hang on "Loading…" and then show "The device could not be found". Reformatting as Mac OS Extended (Journaled) / HFS+ or restoring fixed some of them. No Apple article documents the rules.

### Cited Findings
- Sequoia symptom: "The Finder will recognize the device, but states that the device could not be read, and that I should click 'Restore' to restore the device to factory settings." A background-service permission prompt (thought to be AMPDeviceDiscoveryAgent) was reported. Fixes reported: the 15.4 update made the iPod appear in Music; reformatting as Mac OS Extended (Journaled) in Disk Utility led to a working sync; one user restored from Time Machine. A 5G on 15.7 still ejected and disconnected — [Apple Community 255978644](https://discussions-jp-prz.apple.com/thread/255978644) (via search summary; direct fetch returned 502)
- Sequoia 15.6: the sync page "hangs on 'Loading…', then displays 'The device could not be found.'" — [Apple Community 256116067](https://discussions-jp-prz.apple.com/thread/256116067)
- An MC297 7G was not recognised by Sequoia 15.6.1 — [Apple Community 256127044](https://discussions-jp-prz.apple.com/thread/256127044). "Ipod Classic loading forever in finder" — [Apple Community 256088415](https://discussions-jp-prz.apple.com/thread/256088415)
- An iPod nano on Ventura gave "AMPDevicesAgent quit unexpectedly" during sync — [search summary of Apple forum results](https://discussions.apple.com/thread/254137999)
- A Mac-formatted (HFS+) iPod cannot be used on Windows, because Windows does not read HFS+. iTunes for Windows says it must be restored — [Apple Community 504426](https://discussions.apple.com/thread/504426); [Apple Community 6484377](https://discussions.apple.com/thread/6484377)
- "You must restore this device before using" thread — [Apple Community 254661404](https://discussions.apple.com/thread/254661404?page=1)

### Inferences
- FAT32 ("Windows-formatted") iPods are widely held to work on Macs too, and HFS+ only on Macs. That is long-standing community knowledge, not re-sourced here. On recent macOS, HFS+ seems to be the more reliable choice going by the Sequoia reports, but that evidence is anecdotal.
- "Could not be read" plus Restore most likely means AMPDevicesAgent found the device (VID/PID/Checkpoint OK) but could not parse `iPod_Control/iTunes/iTunesDB` or the volume layout. A missing iPod_Control most likely gives the same prompt. This is not confirmed by a primary source.
- A plist that contradicts the PID, or a GUID of all zeros, probably breaks hash58 (see §3) and DRM/device keying. What Finder shows in that case is unknown (untested).

### Gaps
- No primary source on how macOS 27 behaves with a FAT32 vs HFS+ volume, a missing SysInfoExtended, a zero serial, or a mismatch between plist and PID. These need tests on the device, logged as in §6.

---

## 3. iTunesDB / iTunesCDB hash requirements and how the FireWire GUID feeds hash58

### Takeaway
No hash: everything up to and including the 5G/5.5G (and nano 1G/2G, mini, shuffle). hash58: Classic 6G/6.5G/7G and nano 3G/4G, keyed by the FireWire GUID. hash72: nano 5G (plus iPhoneOS 2/3). hashAB: nano 6G (plus iPad 1, iPhone 4, touch 4). When a SysInfoExtended file exists, libgpod picks the hash by its `DBVersion`.

### Cited Findings
- `itdb_device_get_checksum_type()`: with SysInfoExtended, `DBVersion` 0/1/2 → NONE, 3 → HASH58, 4 → HASH72, 5 → HASHAB. Without it, by generation: HASH58 = Classic 1/2/3, Nano 3/4. HASH72 = Nano 5, Touch 1–3, iPhone 1–3. HASHAB = iPad 1, iPhone 4, Touch 4, Nano 6. NONE = 1G–4G, Photo, Mobile, Mini 1/2, Shuffle 1–4, Nano 1/2, Video 1/2 — [libgpod itdb_device.c](https://raw.githubusercontent.com/fadingred/libgpod/master/src/itdb_device.c)
- Real 6G Late-2009 plist: `DBVersion` = 3, i.e. hash58 — [LOCAL-SYSINFO]
- "hash58: first iTunesDB hashing scheme… fully reverse-engineered and uses the iPod FirewireID… as part of the calculation." hash72 "first introduced in iPhoneOS 2.x". "Given a file with a valid hash72, we can extract some hashing data", which goes into `iPod_Control/Device/HashInfo`. "The Nano5G uses a hash58 for its iTunesCDB and a hash72" for its sqlite cbk. iTunesCDB is a compressed iTunesDB on nano 5G and iPhoneOS 3 — [libgpod README.overview](https://sources.debian.org/src/libgpod/0.8.2-7/README.overview)
- pygpod: hash58 needs the FirewireGuid, read from `iPod_Control/Device/SysInfo` — [pygpod](https://pypi.org/project/pygpod/) (via search summary)
- Source code: [itdb_hash58.c](https://sources.debian.org/data/main/libg/libgpod/0.8.3-1.1/src/itdb_hash58.c), [itdb_hash72.c](https://sources.debian.org/src/libgpod/0.8.3-23/src/itdb_hash72.c)

### Inferences
- For a Classic 7G identity, the GUID in the USB serial, the SCSI plist, and `SysInfo`/`SysInfoExtended` must be one and the same value. iTunes/Finder writes the hash58 with the GUID it read from the host side. RetailOS checks it against its own GUID from SysCfg. If they differ, the device would reject the DB, so the library looks empty after sync. hash58 is known to work this way, but the failure mode on the device is an inference.
- An all-zero GUID still gives a computable hash58, so libgpod can still write. But Apple hosts may treat zero as "no GUID" (see the iPodService failure string in §1). Unverified.

### Gaps
- The exact on-device behaviour when the hash does not match (empty library vs. a rebuild) was not sourced here.

---

## 4. How libgpod identifies the model, and Rhythmbox with a read-only mount

### Takeaway
libgpod reads `iPod_Control/Device/SysInfo` (key: value text) and `SysInfoExtended` (XML), takes the serial's last three characters or else `ModelNumStr` (dropping a leading letter, so `MC297` → `C297`), and looks the result up in its built-in table. It does not check USB IDs. Writes need a writable mount and an existing `iPod_Control/iTunes`. Read-only or damaged mounts give Rhythmbox "could not write" errors.

### Cited Findings
- `itdb_device_read_sysinfo()` parses `SysInfo` line by line, splitting at the first `:`. `itdb_device_read_sysinfo_extended()` parses `SysInfoExtended` and copies its FireWire ID into the `FirewireGuid` key. Both live in the device dir (`iPod_Control/Device`) — [libgpod itdb_device.c](https://raw.githubusercontent.com/fadingred/libgpod/master/src/itdb_device.c)
- Model lookup: when SysInfoExtended exists, `itdb_ipod_info_from_serial()` looks up the serial's last 3 characters. Otherwise it uses `ModelNumStr`: a missing key gives table entry 0 "Invalid", an unmatched value gives "Unknown". `get_ipod_info_from_model_number()` drops a leading alphabetic character. A FamilyID ≥ 10000 means the iPhone family — [libgpod itdb_device.c](https://raw.githubusercontent.com/fadingred/libgpod/master/src/itdb_device.c)
- SysInfoExtended is created by the udev/HAL callout or by `ipod-read-sysinfo-extended`. The nano 5G needs it in `iPod_Control/Device/` — [libgpod sysinfo parser](https://sources.debian.org/src/libgpod/0.8.3-23/src/itdb_sysinfo_extended_parser.c); [Arch Wiki iPod](https://wiki.archlinux.org/title/Ipod). Sending the SCSI/USB commands "might need elevated privileges" — [README.overview](https://sources.debian.org/src/libgpod/0.8.2-7/README.overview)
- Nano 5G: after a reformat, "libgpod… needs to have its database generated by iTunes" first, because hash72 needs HashInfo — [KDE forum](https://forum.kde.org/viewtopic.php%3Ff=115&t=98837.html)
- Rhythmbox errors: "Could not write to resource" on a nano, with the iPod possibly read-only or its library broken — [Launchpad 321086](https://bugs.launchpad.net/bugs/321086). "Could not write database to iPod: iTunes directory not found" when iPod_Control is missing — [Launchpad 611089](https://bugs.launchpad.net/bugs/611089) / [Launchpad 543228](https://bugs.launchpad.net/bugs/543228). Reading works but writing does not, with developers asking about the filesystem and dmesg — [Launchpad 586071](https://bugs.launchpad.net/bugs/586071)
- Note: the exact phrase "Could not open resource for writing" was not found in any searched tracker.

### Inferences
- "Could not open resource for writing" is most likely the GIO/GLib error text ("Error opening file for writing" / G_IO_ERROR_READ_ONLY) shown when the volume is mounted read-only. The usual cause is a dirty FAT32 (Linux mounts it ro after errors) or HFS+ with a journal (the Linux hfsplus driver mounts journaled volumes read-only unless forced). Unverified against the Rhythmbox source.
- To be detected by libgpod, a device only needs a mounted volume with `iPod_Control/Device/SysInfo` (with `ModelNumStr` and `FirewireGuid`) and `iPod_Control/iTunes/`. USB identity does not matter. Linux is the most lenient host.

### Gaps
- Strawberry's own detection was not reviewed. It uses libgpod, so the same rules are assumed (inference).

---

## 5. iPod emulators and "fake iPod" projects

### Takeaway
Public iPod-gadget projects mostly emulate the iAP accessory side for car stereos and docks, not mass-storage sync. The only known emulation that a real iTunes accepted is a virtual-iPod USB project by the local emulator's author. It presents a real device's GUID/serial and answers the Checkpoint plist.

### Cited Findings
- `ipod-gadget` (Linux kernel module + Go): "simulates an iPod USB device to stream digital audio to iPod compatible devices/docks", speaks iAP, and "currently it works only if the host device doesn't authenticate the iPod". It does not target iTunes or Finder — [oandrew/ipod-gadget](https://github.com/oandrew/ipod-gadget)
- The virtual-iPod USB work "presented a virtual iPod to a real iTunes, iTunes accepted it", and iTunes authorised DRM titles against the presented identity. Its rules: no hardwired GUID or serial; "the serial is optional; the GUID is not. The DRM binds to the GUID"; a non-Apple OUI warns but is not refused; a generated identity must be stable across launches — [LOCAL-EMU-ID]
- What iTunes needs from such a device is the Checkpoint answered over SCSI vital pages or USB, with `iPod_Control/Device/SysInfo` as the documented fallback — [LOCAL-EMU-16]

### Inferences
- An iPod-compatible gadget on the Y2 (Linux USB gadget, f_mass_storage) has to add (a) VID/PID/iSerial in the descriptor, (b) EVPD INQUIRY `0xC0`+ pages (stock f_mass_storage rejects EVPD, so it would need a patch or a FunctionFS/TCM backend), and (c) the vendor control request `0x40`. Apple hosts also send WRITE BUFFER (time sync) and other vendor SCSI commands, which should be accepted. Several of these are open-source observations, not tested against Finder.

### Gaps
- No public write-up was found of a fake iPod being accepted by macOS Finder (10.15+) or by the Windows Apple Devices app. Only iTunes acceptance is attested, and only locally.

---

## 6. Diagnostics: logs and tools

### Takeaway
No documented predicate exists. Use the unified log filtered on the AMP processes, together with `ioreg` and `system_profiler` for the USB/SCSI identity.

### Cited Findings
- AMPDevicesAgent is the macOS daemon (since Catalina) that handles Finder device sync, backup, restore and update. Killing it and reconnecting is a known workaround. Its logs show "Assertion failure" errors — [Catalina sync TIL](https://ryanzzff.gitbook.io/til/mac/catalina-failed-to-sync-iphone-with-finder). AMPDeviceDiscoveryAgent can fill the system log — [Apple Community 254137999](https://discussions.apple.com/thread/254137999)
- `log stream --level=debug --predicate '…'` syntax — [Kandji log guide](https://blog.kandji.io/mac-logging-and-the-log-command-a-guide-for-apple-admins)

### Inferences (commands not confirmed by a source specific to iPods)
- `log stream --level debug --predicate 'process == "AMPDevicesAgent" OR process == "AMPDeviceDiscoveryAgent" OR process == "AMPLibraryAgent"'`
- `ioreg -p IOUSB -l -w0 | grep -A30 iPod` (shows idVendor, idProduct, "USB Serial Number"). `ioreg -c IOSCSIPeripheralDeviceNub -l` (vendor/product INQUIRY strings)
- `system_profiler SPUSBDataType` (`SPUSBHostDataType` on newer releases). `diskutil list` / `diskutil info` for the volume format
- On Linux, to check what the gadget presents: `sg_inq /dev/sdX`, `sg_vpd -p 0xc0 /dev/sdX`, `lsusb -v -d 05ac:`, `ipod-read-sysinfo-extended`.

### Gaps
- No sourced list of the log messages AMPDevicesAgent writes when it rejects a device.
