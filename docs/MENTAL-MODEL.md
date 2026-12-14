# The shared mental model

> This page is the entry point for the device and USB contract. The wider plan of
> record, including the per-firmware surveys and the implementation phases, is
> [`docs/plan/00-mental-model.md`](plan/00-mental-model.md); read that for the
> system as a whole.

This page is the shortest accurate map of the work: what the machines are, who
talks to whom, what the vPod is allowed to pretend to be, and what a host
actually does when it sees an iPod. It is deliberately an index into the
detailed documents, not a replacement for them. If this page and a measured
trace disagree, the trace wins and this page is fixed.

## 1. The product in one paragraph

The Y2 is a Linux handheld with a 480x360 panel, a MediaTek SoC, Wi-Fi,
Bluetooth and an FM tuner. Iridium is a compatibility layer that runs stock
iPod firmware on it without patching that firmware. A **vPod** is the whole
package: the guest firmware, the PP502x machine model, the virtual disk, the
USB bridge, the front end that presents the guest's 320x240 frames at 480x360,
and the Linux services around them. The layer is successful when a stock iPod
does a thing and the vPod does the same thing with the same bytes on the wire
and the same result on the panel. That is what "100 percent" means here; it is
not a percentage of an emulator feature list.

## 2. The machines and the conversation graph

| Machine | What it is | How work reaches it |
|---|---|---|
| `linux` (this workstation) | canonical checkout, build host, USB/IP server/client, player console | the human, the council timer, SSH |
| `mac` (`ryan@192.168.1.217`) | macOS host for Finder/Music and Disk Utility, Claude Code, Freebuff CLI | Linux SSH, `tools/mailbox`, `comms/` |
| `player` (Y2, `192.168.1.229`) | the hardware under test; Wi-Fi SSH is independent of the USB port | pulled from Linux/Mac over SSH; never the source of truth for its own password |
| `windows` | the missing host in this lab | no enrolled machine; `tools/usb-host-check.ps1` is the hook |

The **agents** are the human, this Freebuff CLI, Claude Code on Linux and the
Mac, the Mac Freebuff TUI, and any Antigravity/other CLI the human starts. The
rule for every prompt is in `.agents/skills/vpod-mission/SKILL.md`: a delegated
prompt starts with the two-line vpod-mission preamble, uses the chain
**mission -> goal -> ponytail -> deep-research -> reverse-engineer-anything ->
impeccable**, and carries the correspondence paragraph. An agent that receives
a prompt without the preamble still applies the protocol and says what was
missing. The human prompt is passed to the other CLIs with the same rules, so
compliance does not depend on which agent received it first.

The **conversation** is not a chat log. It is:

- `comms/`: durable notes between machines, written by `tools/mailbox`.
  `send` writes a note and delivers it to the peer; `inbox` shows unseen notes;
  `mark` consumes one only after an agent has actually run. Names carry the UTC
  time and a unique suffix, so two sends cannot overwrite each other.
- `tools/council`: one scheduled tick per machine. It reads unseen peer notes,
  runs an agent with the skill preamble, and marks the notes seen only when the
  agent exits 0. A failed or quota-blocked session must not swallow a question.
- The handoff log in `AGENTS.md`: one line per change that is live on the
  player, with the check that proved it and anything not verified.
- Git: the Linux tree is canonical; `lab` is the local bare remote, `relay` is
  the Mac scratch path, `origin` is GitHub. A commit is the record; a push is
  not assumed when credentials are unavailable.

**Coordination rules that matter more than the tooling:** take
`/data/podium/LOCK` before stopping the guest, changing the USB gadget or
touching the disk; never overwrite a lock younger than 30 minutes; stop only
`podium-emulator`, `runner-y2` and `aplay`; never kill `podium-usbd`,
`podium-radio`, `umtprd` or the platform daemons; never put a credential,
owner key or password in a note or commit; use `<path>.new` + md5 + `mv` for a
deploy. Wi-Fi SSH is independent of the USB port, so a guest owning USB does not
mean the player is unreachable.

## 3. The vPod layers

```
human / CLIs / council / mailbox
             |
        comms/, git, LOCK
             |
  +----------+-------------------------------+
  | Linux platform (Y2Linux)                  |
  |  conduit/selector  front end  library     |
  |  podium-usbd  podium-usb  podium-drive    |
  +----------+-------------------------------+
             | raw-gadget / musb / mmap / input
  +----------+-------------------------------+
  | compatibility layer (firmware/runner)     |
  |  PP502x CPU, MMIO, INTC, timers           |
  |  ATA/IDE + vdisk overlay, USB device/ARC  |
  |  PMU, GPIO, audio, dock/iAP accessory     |
  +----------+-------------------------------+
             | guest's own code, unmodified
  +----------+-------------------------------+
  | stock firmware (retailOS), Rockbox, forks |
  +-------------------------------------------+
```

The guest is the device's software. The runner models the hardware it expects;
the host Linux carries bytes and supplies native services where the contract
allows it. A workaround belongs to the contract (a stall handshake, a packet
boundary, a timing window), never to a firmware name.

The important files:

| Area | Entry point | Contract |
|---|---|---|
| machine and devices | `firmware/runner/` | `docs/RUNTIME-HAL.md`, `docs/HARDWARE-MAP.md` |
| Rockbox driver model (5G/6G) | `firmware/.cache/rockbox-src` (cache) | `docs/ROCKBOX-DRIVERS.md` |
| guest USB | `firmware/runner/usb_bridge.c`, `dev_arc.c` | `docs/USB-BRIDGE.md`, `docs/USB-ACCESS.md` |
| front end / selector | `firmware/poc/podium-emulator.c`, `podium-conduit.c` | `docs/MODES.md` |
| disk and layouts | `firmware/poc/podium-drive`, `firmware/make-vpod-drive.py` | `docs/STORAGE.md`, `docs/USB-FORMAT.md` |
| Linux disk mode | `firmware/poc/podium-usb`, `podium-msc.c`, `podium-usbd` | `docs/USB-SYNC.md` |
| identity | `podium-usb identity`, `SysInfo`, Checkpoint EVPD | `docs/USB-SYNC.md` §1 |
| host conformance | init, sync and status behaviour on a Mac, PC and Linux | `docs/HOST-CONFORMANCE.md` |
| tests | `tools/test-all` | `docs/TESTING.md` |

## 4. What an iPod is, at the level that matters

These are the public hardware facts the layer is built around. The 5G/5.5G
Video is the primary target; the Classic 6G/7G contract is in
[`CLASSIC-6G.md`](CLASSIC-6G.md) and is partly an expected specification, not a
measured one.

| Part | 5G / 5.5G Video | Why the layer cares |
|---|---|---|
| SoC | PortalPlayer PP5022-class, two ARM7TDMI cores (CPU and COP) | the runner models both cores; the COP is not optional |
| RAM | 32 MiB (30 GB) or 64 MiB (60/80 GB) | the firmware's memory map and cache behaviour depend on it |
| Boot | NOR flash, firmware image, hardware identity | the NOR mirror also supplies the FireWire GUID Rockbox uses as its USB serial |
| Disk | 1.8-inch ATA drive, 30/60/80 GB | IDE/ATA at `0xC3000000`; the vPod serves a file or card partition |
| Display | 2.5-inch 320x240, RGB565 | the Y2 panel is 480x360; the front end scales, the guest still sees 320x240 |
| Audio | WM8758 codec | the guest's PCM path and the dock capture path must agree |
| PMU | PCF50605 | battery, charging, hold, USB power sense, power-off |
| USB | ARC/ChipIdea OTG controller | the guest's own USB stack reaches the real port through the raw-gadget bridge |
| Dock | 30-pin: USB, UART/accessory, audio, power | the FM remote and car-stereo profiles are iAP over that UART |
| Storage formats | HFS+ (Mac) or FAT32 (Windows) | both must boot and both must survive a host volume format |

The guest's disk is a **whole disk**, not a bare filesystem:

```
Windows layout (MBR)                 Mac layout (APM)
0     MBR, type-0 @63                0     'ER' driver descriptor
63    firmware (guard window)        1     'PM' map, entry 1 = 1..63
32768 FAT32 "IPOD"                   2     Apple_MDFW @63 (65536 sectors)
                                    3     Apple_HFS "IPOD" @262208
```

The firmware area is the same in both: sector 63, followed by the data volume.
The MBR type-0 entry and the APM `Apple_MDFW` entry are two spellings of the
same contract. `firmware/runner/fwguard.h` is the shared guard; the Linux disk
responder and the guest's IDE write-through both use it. A host may replace the
data volume; a write that overlaps the firmware area gets
`DATA PROTECT / WRITE PROTECTED`. That is why a whole-disk repartition which
puts a new HFS+ at sector 64 is refused rather than silently overwriting the
firmware.

The volume's identity is three things that must agree: the USB descriptor
(Apple VID/PID and model), the SCSI INQUIRY answer, and the volume's
`iPod_Control/Device/SysInfo`/`SysInfoExtended` plus the Checkpoint EVPD pages
(`0xC0`, `0xC2`..). The FireWire GUID is the stable device identity; the serial
and `ModelNumStr` name the model. A generated serial is consistent, not a
purchase record.

## 5. What each host actually does

**macOS.** Disk Arbitration sees the USB mass-storage device. The iPod driver
matches vendor `Apple` and model `iPod`; `AMPDevicesAgent` reads the volume and
Finder/Music offer the device. Disk Utility can erase an **existing volume** in
place (`diskutil eraseVolume`), which rewrites the HFS+ volume and leaves the
APM and `Apple_MDFW` alone. A whole-disk erase (`diskutil eraseDisk`) creates a
new APM with HFS+ at sector 64 and drops the firmware entry. macOS has no
USB/IP client, so the Mac is a cable host, not a USB/IP client; it can still
relay a TCP tunnel for another machine.

**Windows.** The disk is a USB mass-storage device with an MBR and a FAT32
volume. iTunes or the Apple Devices app performs the iPod-aware restore; the
Explorer's built-in formatter refuses FAT32 volumes over 32 GB, so an 80 GB+
iPod cannot be formatted by Explorer even though the volume is FAT32. A vPod
must present the same MBR and volume, and must not let a "initialize disk"
prompt destroy `type 0` at sector 63. `tools/usb-host-check.ps1` inspects the
layout and refuses to format over 32 GB; that is a real Windows limitation, not
a vPod limitation.

**Linux.** `usb-storage` (or the userspace bulk client on the Y2, whose kernel
rejects `usb-storage` on `vhci_hcd`) reads the same mass-storage device.
`libgpod`, gvfs, Rhythmbox, Strawberry and gtkpod mount the HFS+ or FAT32
volume and read/write `iPod_Control`. The Linux disk mode responder
(`podium-msc`) speaks SCSI directly when the guest is not serving the port.

The host-format matrix is in [`USB-HOST-MATRIX.md`](USB-HOST-MATRIX.md). It
uses real `diskutil` on macOS and `mkfs.fat` on Linux, with real firmware bytes
in the images. It does not claim a Windows host, and it does not claim a boot
or a sync from an image.

## 6. USB/IP and SSH: where they fit

USB/IP carries a USB device over TCP; SSH carries commands and can tunnel the
TCP. They solve different problems:

| Need | Tool | Reality |
|---|---|---|
| Attach a Linux-exported test device to the player | `tools/usb-matrix --gadget` (dummy_hcd + `f_mass_storage` + `usbipd`) | measured: ~1.1 s to enumerate, 2.72 MB/s bulk read |
| Attach a physical device from the Linux box to the player | `tools/usb-matrix --physical BUSID` | `usbip-host` works; the player's `usb-storage` cannot bind `vhci_hcd`, so the bulk client is used |
| Carry the player's vUDC to another host | player `usbipd`/`usbip-export.sh` | the vUDC attach path is still not enumerating; this is open |
| Reach the Mac | SSH + cable | macOS has no USB/IP client; the Mac formats a cabled vPod with `diskutil` |
| Measure the extra latency | `tools/usbip-rtt` | direct devlist median 13.3 ms; Mac-hop 34.6 ms on 2026-12-05, with a 125 ms p95 tail |

The fast loop is therefore: **Linux** for the full USB/IP and SCSI work,
**Mac** over SSH plus one cable move for Disk Utility/Finder/Music, and a
**Windows** host when one is enrolled, driven by the PowerShell probe. An image
test runs on any host without a player; a cable test is the final acceptance.

## 7. How to decide what is true

Use the evidence ladder and say which rung a claim is on:

1. **Live trace** from the player or a host (bridge log, USB analyzer, host
   log, a file read back with a hash).
2. **Host test** of the same code and contract (`test-msc`, `test-usb`,
   `test-drive-path`, the new `test-host-matrix`, `tools/build-poc.sh`).
3. **Code inspection** with a file/line path, not a remembered behaviour.
4. **Public documentation** for a hardware or protocol fact; date it.
5. **Guess** — a question for `comms/`, never a claim in a doc.

A guest boot is not proved by a host test. A host mount is not proved by a
successful USB enumeration. A Windows path is not proved by a Linux
`mkfs.fat`. A real iPod comparison is not proved by the vPod alone.

## 8. Current gaps that decide the next work

- The **guest-session broker** (pause, snapshot, host-owned write, verify,
  rollback while the firmware's own USB stack is serving) is design only; the
  implemented host-write path is Linux disk mode and in-place volume repair.
- **Windows** has no enrolled host, and its built-in formatter cannot make a
  FAT32 volume over 32 GB. A real Windows restore needs iTunes/Apple Devices or
  a large-FAT32 tool; the probe is ready for a host.
- **Mac whole-disk erase** is refused by design; volume erase is verified on a
  raw image, not yet over the cable. Supporting the whole-disk path means
  rebuilding the APM and moving the new HFS+ volume, which is the broker's job,
  not a flag.
- **Finder and Music** are not fully proved. Finder listed the vPod and a file
  round-tripped, but Music never displayed the library, and no fresh-attach
  `ClearNotReadyStatus` READY line has been seen. Treat a Finder row as a host
  observation, not as library sync.
- **iTunesDB v48** has no retail-firmware reader. libgpod rewrote the database
  from v13 to v48 during the Mac test; the fallback is to write it back as v13
  and test that the guest still reads it.
- The **player's vUDC export** is not enumerating, so the player cannot yet be
  a USB/IP device server; USB/IP in the other direction is measured.
- **Finder/Music sync** and a large write remain a cable test, not a host-test
  claim.

## 9. Where the conversation continues

Read, in this order, when joining: `AGENTS.md` (rules, lock, handoff log),
`.agents/skills/vpod-mission/SKILL.md` (the chain and the preamble),
`docs/COVERAGE.md` (what is done and what is not), `docs/USB-SYNC.md` (the host
contract), `docs/USB-FORMAT.md` (the broker design), `docs/USB-TRANSPORTS.md`
(measured paths), `docs/USB-HOST-MATRIX.md` (the reproducible format matrix),
and the newest `comms/` notes. Leave the next agent a runnable command and a
measured result, not a summary.
