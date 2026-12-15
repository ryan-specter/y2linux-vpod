# RepriseOS USB Debug: the bridge the lab needs

This page is the reference for the RepriseOS **USB Debug** extension on a vPod
guest: what it is, the wire protocol, the host tools we already have, the exact
state measured on the Y2 on 2026-12-14, and why its Settings row was missing.
It exists because every later claim about rendering, video, audio and speed on
the Classic guest is cheaper to make through this bridge than through a camera.

## 1. Why this extension comes first

The guest is the only thing that knows what OSOS is doing. USB Debug gives a
computer, over the same USB cable the player already has:

- the guest's live screen as text with positions (a screenshot substitute that
  needs no camera),
- wheel and button injection (an automated hand),
- memory and register reads (the guest's own view of MMIO),
- the extension list with each package's heap and load failure,
- boot and main-menu timestamps, per-site timing, event logs, faults and reset.

With Debugging on and **Disk Mode off**, the guest keeps the USB port and does
not show the iPod "Connected" screen; the debug endpoint still answers. That is
the whole reason the extension matters to Iridium: it lets the guest own the
port exclusively, as an end user expects, while the USB screens that would
otherwise block our automation stay away. Turning disk use off inside the guest
is then a guest setting, not an Iridium-wide switch.

## 2. The two halves

| Half | Where | What it does |
| --- | --- | --- |
| Extension | `/Reprise/Extensions/usb-debug.rvx` inside the guest volume | binds two USB dispatch sites and answers vendor control requests; adds **Settings > USB Debug** after Legal |
| Host tool | `reprise debug` (Rust, `host/`) and `tools/classic-probe rvud` (Python, this tree) | sends the requests, decodes replies |

The extension is loaded by the CFW core at boot. Its rows exist only while the
package runs, so a refused package means **no Settings > USB Debug row at all** —
the failure looks like a missing feature, not a load error.

## 3. Wire protocol (version 2)

Vendor control requests on EP0. `bmRequestType` is `0xC0` for IN and `0x40` for
OUT; `wValue`/`wIndex` carry a 32-bit argument as `index:value`. Replies up to
4096 bytes; a reply shorter than `wLength` is padded by 4 bytes so it cannot end
on a packet boundary.

| Request | Name | Direction | Meaning |
| --- | --- | --- | --- |
| `0xD0` | INFO | IN 64 B | identity, heap, extension list head, record offsets, flags |
| `0xD1` | READ | IN | read DRAM/IRAM/display-pipe window at the argument |
| `0xD2` | SET_ADDRESS | OUT | set the write pointer for `WRITE32` |
| `0xD3` | WRITE32 | OUT | write one word at the pointer, then advance it |
| `0xD4` | INPUT | OUT | kind 1 buttons (`value`), 2 wheel touch (position), 3 lift |
| `0xD5` | PROFILE | OUT | PC sampling: rate and ring entries |
| `0xD6` | SAMPLES | IN | drained PC/LR/µs samples |
| `0xD7` | SCREEN | OUT | arm a screen capture |
| `0xD8` | SCREEN_DATA | IN | header while pending, then the record block |
| `0xD9` | CLOCK | IN 4 B | `Clock_GetMicroseconds()` |
| `0xDA` | BOOT | IN | entry, first main menu, first idle, flush sequence |
| `0xDB` | HEAP_WATCH | OUT | sample free heap every *n* ms |
| `0xDC` | HEAP_STATS | IN | samples, latest, min, max, total |
| `0xDD` | STACK | IN | stack watermark words; `value` 1 re-arms |
| `0xDE` | FAULT | OUT | 1 undefined, 2 abort, 3 data abort (on the UI task) |
| `0xDF` | RESET | OUT | warm reset |
| `0xE0` | FLUSH | OUT | settings flush sequence, optional reset after *n* × 100 µs |
| `0xE1` | TIME_SITE | OUT | time one hook site id |
| `0xE2` | TIMINGS | IN | calls/total/min/max per timed site |
| `0xE3` | EVENTS | OUT | event-log entries to keep |
| `0xE4` | EVENT_LOG | IN | drained trace/event records |
| `0xE5` | HOLD | OUT | 0 release, 1 locked, 2 unlocked |
| `0xE6` | EXTENSION | OUT | enable/disable one extension by file name |
| `0xE7` | EXTENSION_RESULT | IN | state and result of the last `EXTENSION` |
| `0xE8` | DISK_MODE | OUT | 1 lets a computer mount the iPod |

### INFO reply layout

| Off | Type | Field |
| --- | --- | --- |
| 0 | u32 | magic `0x44555652` ("RVUD") |
| 4 | u16 | protocol version (2) |
| 6 | u16 | reserved |
| 8 | u32 | firmware id (`0x660eb6ff` for OSOS 2.0.5) |
| 12 | u32 | core build hash |
| 16 | u32 | max transfer |
| 20 | u32 | display pipe base (`0x38900000`) |
| 24 | u32 | heap total bytes |
| 28 | u32 | heap free bytes |
| 32 | u32 | extension list head (DRAM pointer) |
| 36 | 6 × u16 | record offsets: next, owner, file, live, peak, failure |
| 48 | u32 | clock Hz (1 MHz) |
| 52 | u32 | extension-name buffer (where the host writes `EXTENSION`'s name) |
| 56 | u32 | flags, bit 0 = disk mode allowed |
| 60 | 4 | unused |

### Extension record (160 bytes)

`next` +0, live heap +76, peak heap +80, failure byte +88, id text +90
(NUL-terminated). `failure` is the loader's `enum rvx_failure`: 0 running,
1 conflict, 2 no library, 3 library symbol, 4 no memory, 5 site mismatch,
6 load, 8 incompatible, 9 too new, 10 unreadable, 11 duplicate. Read it before
guessing why a row is absent.

### Screen capture

Header `RVSC` +4 status (0 pending, 1 ready), +6 record count, +8 total bytes.
Each record: `int16` top/left/bottom/right, u32 colour `0xRRGGBB`, u32 view
class, u8 length, then text, padded to 4 bytes. Text is what Apple's own draw
calls were asked to render, so a capture is the guest's UI, not a pixel dump.

## 4. How a package can be refused

`payload/rvx/package.c` (RepriseOS core) checks each file in order:

- magic `RVX0` (`0x30585652`), `format == 1`, firmware id equal,
- `sdk_api >> 16 == RVX_API_MAJOR` and **`sdk_api >= RVX_API_LAYOUT`** (an older
  layout is `INCOMPATIBLE`: the descriptor text changed from pointers to text ids
  at 2.12, and the manifest struct itself changed at 2.5),
- the body hash: FNV-1a over every byte after the 28-byte header,
- **the manifest version**: `m->version == 4` on a 0.5.1 core, `== 5` from 0.5.4
  on, else `UNREADABLE`,
- `minimum_api >> 16 == 2` and `minimum_api <= RVX_API` (newer than the core is
  `TOO_NEW`),
- category, module count, content folders, strings, entry catalog.

Then the loader binds hook sites; one address whose firmware word differs fails
the whole package with `SITE_MISMATCH`, and a held site fails it with `CONFLICT`.
Any of these leaves **no menu row**.

Version facts, read from the running guest and the release sources:

| Item | Value |
| --- | --- |
| Guest body on the Y2 | RepriseOS **0.5.1** (`strings reprise.bin` = `RepriseOS 0.5.1`) |
| v0.5.1 core (`payload/rvx/internal.h`) | `RVX_API 2.4`, `RVX_API_LAYOUT 2.4`, manifest version **4** |
| v0.5.4 core (latest release) | `RVX_API 2.21`, `RVX_API_LAYOUT 2.12`, manifest version **5** |
| 34 of the 37 packages in `/Reprise/Extensions` | SDK 2.4, `minimum_api 2.4`, manifest **4**; they run |
| `usb-debug.rvx` 0.1.7 | SDK 2.6, `minimum_api 2.5`, manifest **5**; no row |
| `lock-screen.rvx`, `skip.rvx` | SDK 2.6, manifest **5**; no row for the same reason |

### The measured answer, 2026-12-14 21:2x

`usb-debug.rvx` is refused at the **manifest version**, before the loader reads
`minimum_api`. A 0.5.1 core asks for `m->version == 4`; the file carries 5 at
file offset `0x20`, so `inspect()` returns `RVX_FAIL_UNREADABLE` (10) and the
package leaves no menu row. The three checks that were left open:

- **`/REPRISE/Crashes` is empty.** A refusal is an inspection result, not a
  crash. A rejected file keeps a record in RAM only, and it is cleared by the
  restart.
- **The index is complete.** `extension-manager.rvx` names `installed.txt` and
  `result.txt`. They live in `/REPRISE/Data/Extensions/extension-manager/`, and
  `installed.txt` holds `ext:usb-debug.rvx`; `result.txt` reads
  `37 extensions, 6 games`. No missing index entry hides the package.
- **The package expects a newer core.** Header `sdk_api` 2.6 passes the layout
  gate (needs ≥ 2.4), `minimum_api` 2.5 would be `TOO_NEW` on a 2.4 core, and the
  manifest version 5 is unreadable to it. Three independent gates close, and the
  first one closes before the others are tested.

The neighbours prove the pairing. Every package that produces a row is a SDK 2.4
/ manifest 4 file. The three that are not are USB Debug, Screen Lock and Skip,
and they are the three without rows. Editing the version byte would not help:
the 2.6 manifest moved the text pool to `text[8]` and `content_count` to
`uint16_t`, while 0.5.1 reads `text[7]` with a `uint32_t` `content_count`.

The durable fix is to stop mixing a v0.5.3 body with current extensions: assemble
or obtain a v0.5.4 body (core 2.21) and install the v0.5.4 set, which is built
for layout 2.12. `tools/fetch-reprise --assemble` names the Apple inputs that
are still missing here: `aupd-body.bin`, `apple-loader.bin`, and the six PE32
modules. Until those are present, the tracked v0.5.3 set is the only consistent
pair, and `usb-debug` must be built for that core.

## 5. Host tools in this tree

```sh
tools/classic-probe rvud info          # identity, heap, extension list head
tools/classic-probe rvud extensions    # every package, heap and failure byte
tools/classic-probe rvud screen        # live UI text and positions
tools/classic-probe rvud input 1 4     # button 4 (Center)
tools/classic-probe rvud input 2 48    # wheel touch
tools/classic-probe rvud disk-mode off # keep the guest off the disk
tools/reprise-keepawake 600            # a no-move touch every 45 s
```

`tools/cam-shot OUT.png` takes one camera frame, `tools/panel-shot OUT.png
--host y2pod` copies the guest's framebuffer, and `tools/audio-mic-check`
records and judges speaker output. `tools/proof-mail` attaches one of them to a
milestone email.

For scripted input on the player, `iridium-testkeys` must start **before** the
front end opens its inputs, and its `ps` name is truncated to `iridium-testkey`.
Write words to its FIFO (`/run/iridium/keys`): `up down pageup pagedown enter
menu left right play power`, `NAME*N`, `hold:NAME:MS`.

## 6. Debug identity so the vPod can sit beside the real iPod

`podium-emulator.c` reads `/data/podium/flags/manual/debug_serial` before it
starts a guest. If the file holds a serial, it exports `PODIUM_SERIAL`,
`PODIUM_GUID`, `VPOD_SERIAL` and `VPOD_GUID` and logs `usb: debug identity
<serial>`. The bridge then presents that serial, so a host can tell the vPod
from the real unit (`000A2700137F2820`) and both can be attached at once.

```sh
ssh y2pod 'mkdir -p /data/podium/flags/manual
           echo 000A27DEADBEEF > /data/podium/flags/manual/debug_serial'
```

Remove the file to return to the modelled identity.

## 7. USB passthrough state to expect

While a guest runs, the port belongs to the runtime's raw-gadget bridge:
`/run/podium-usb.owner` reads `owner=guest mode=ipod`. The guest's own USB stack
presents the iPod, which is why the guest can show "Connected" even with no
computer on the Y2's USB-C port — the bridge is a local host. `podium-usb disk
off` removes the disk and resumes the iPod system. `podium-usb serial show`
prints the Apple serial the guest presents.

The Y2's device controller is `/sys/class/udc/musb-hdrc.4.auto`; `not attached`
means no cable is on the data port, and then nothing appears on the Mac no
matter what the guest does.

## 8. Measured on the Y2, 2026-12-14

- Guest alive: `present: frames=120`, runner pid changed after a conduit
  restart; the panel captured Settings with the bottom rows visible.
- Settings at the bottom reads: Clicker, Date & Time, Sort By, Language, Legal,
  CFW Info, Extensions, Update RepriseOS, Reset Settings. **No USB Debug row**,
  although `usb-debug.rvx` 0.1.7 is in the tracked set and on the card.
- Our own extension rows are present, so added Settings rows work; the package
  itself is the problem.
- The panel was at brightness 1 of 32 (`/sys/class/backlight`), which scales every
  guest level to 1 and makes the device look dead in daylight.
- The guard gave up after four restarts in ten minutes and left the guest
  stopped, which is the state the owner saw as "completely locked up".

Evidence and commands: `docs/evidence/2026-12-14-usb-debug-y2/`.

## 9. 2026-12-14 21:5x — RepriseOS 0.5.5, both iPods on the bus, and the SCSI data stage

This pass moved the guest to the release the extension set was built for and
looked at the disk again from the wire. The menu question is now a panel check,
not a version mismatch: the guest body is **RepriseOS 0.5.5**
(`strings /data/podium/guest/classic/reprise.bin`) and the reported file on
disk is `usb-debug.rvx` 0.2.0 (manifest 5, SDK 2.6). That is the pairing the
0.5.5 core accepts; the earlier 0.1.7 file was refused by a 0.5.1 core at the
manifest-version gate (§4). This pass did not re-read the file or the loader's
RVUD state, and did not open the Settings row, so the menu remains unverified.

### Both units, distinct serials (measured)

With the real Classic and the Y2 on the same Mac, `ioreg -p IOUSB` listed:

```
+-o iPod@01120000   "USB Serial Number" = "000A2700137F2820"   (real Classic)
+-o iPod@01110000   "USB Serial Number" = "000A27DEADBEEF01"   (Y2 vPod)
```

The Y2's serial is the host-visible debug identity from
`/data/podium/flags/manual/debug_serial` (§6), and the runner logged
`usb: debug identity 000A27DEADBEEF01`. In normal use the flag is removed and
the guest presents the modelled identity, so the vPod blends in.

### The disk: sequence measured at 21:52Z

The guest booted to its own **Connected / Eject before disconnecting** screen
(panel frame, and a camera frame of the same panel), so the product is no
longer stuck on the charge-only screen in this configuration. macOS then sent
the Bulk-Only sequence; the bridge log is the primary record:

```
CBW op 0x00 (TEST UNIT READY)          -> SCSI CSW status 1
CBW op 0x03 (REQUEST SENSE)            -> key 0x2, ASC 0x04, ASCQ 0x01
CBW op 0x1b (START STOP UNIT)
CBW op 0x1e (PREVENT ALLOW)
CBW op 0x25 (READ CAPACITY)            -> answered (last block 25287423)
CBW op 0x5a (MODE SENSE 10)
CBW op 0x28 lba 0 blocks 1 (4096 B)    -> guest stalled IN 83
  bridge: bulk-only reset acknowledged
CBW op 0x28 lba 0 blocks 1 (4096 B)    (retry)
```

The first READ(10) is macOS asking for the partition table; the guest had the
data ready and halted the IN pipe. The bridge then tried to mirror that halt,
the controller answered **EINVAL**, and the old code returned without sending
the CLEAR_FEATURE the guest was waiting for. Every later command stalled the
same way. The fix in `firmware/runner/usb_bridge.c` (`usb_bridge_ep_stall`)
delivers the clear even when the controller refuses the halt on an endpoint
that has a live worker: the computer never saw a stall, so the host pipe is
already usable, and the guest must be released to finish its command status. Logged as `guest stalled IN 83: halt
set` followed by `to guest: setup 02 01 (own, for the computer's halt clear)`.

### What is still open

- **The mount did not complete in this pass.** `diskutil list` showed no
external disk after the retry. The remaining refusal is the **TUR/media
arbiter** (`02/04/01`, about four times a second): the USB client asks, the OS
disk user yields, and ownership does not reach the USB client. The live PC
hits at `0x081D8258` (yield) and `0x081DC004` + `0x0815DC58` (release path)
show the guest does run a release; the media-ready check still answers not
ready. That is the next link, and it is guest firmware, not the bridge.
- **The guest powered off after the host gave up.** The runner logged `runner:
stopped cleanly after guest power-off`; the front end then stopped and the
conduit stayed up with the last Connected frame. A real Classic returns to its
menu and sleeps instead. The sleep-versus-power-off split is still open.
- **A failed boot must not take the panel down.** A guest killed before its
first frame (a boot-timeout SIGKILL) used to set the front end's
`stop_requested`, and because the conduit exits when its emulator does, the
player went dark — the 20:07Z lockup. `podium-emulator.c` now keeps the error
screen up whenever no frame arrived and leaves the exit to a held Menu. Built
and deployed with the runner fix; a forced boot-timeout run is still to do.

### Addresses used in this pass

| Address | Role |
| --- | --- |
| `0x080EDA30` | SCSI dispatch on CDB byte 0 |
| `0x080F12F0` | TEST UNIT READY |
| `0x080F1C78` | media readiness (`02/04/01` at `0x080F1D60`) |
| `0x0815DBC8` / `0x0815DC00` / `0x0815DC3C` / `0x0815DC58` / `0x0815DCEC` | arbiter owner check / grant / pending / release / request |
| `0x081D8258` | OS disk user yield (posts system event 8) |
| `0x081DC004` | event-8 release slot (table `0x08996CFC`) |
| UDC EP `0x83` IN, `0x02` OUT | the guest's bulk pipes over `musb-hdrc.4.auto` |

## 10. 2026-12-14 23:0x — the arbiter hands over; READ(10) dies in the read-ahead cache

Measured on the live Y2 with the 0.5.1 body (`cf03a063…`) and the deployed
runner in interpreter mode. Evidence: `docs/evidence/2026-12-14-usb-read10/`.

**The media arbiter is no longer the blocker.** In one probe the first twelve
TEST UNIT READYs are refused `02/04/01`, then the hand-over completes about
four seconds in, the next TUR is answered, and INQUIRY, READ CAPACITY (last
block 25287423, 4096-byte blocks) and MODE SENSE all answer. The old
"TUR/media arbiter" line in §9 is closed.

**The new blocker is the guest's own read-ahead cache.** READ(10) lba 0,
1 block (4096 B) takes the cache path and fails there:

| Address | What it does |
| --- | --- |
| `0x080EDF08` | READ(10): readiness `0x080F1C78`, CDB parse, range check `0x080EEFC0` |
| `0x080EDFE0` | chooses the cache path when `[lun+0x73C] != 0`, `[lun+0x73D] == 0`, `[lun+0x73E] == 0` |
| `0x080EEAD8` | cache read: slot `0x080F0024`, fill `0x080F0C90`, then serve or fall through |
| `0x080EECCC` | serve from the cache: copy `vtable+0x10` at `0x080EED54`, compare at `0x080EED58` |
| `0x080EED70` | `0x8279B2C(sense, 0x22, 0, 0)` when the copy is short |
| `0x08279B2C` | sense setter `(sense, key, status, asc<<8|ascq)`; `02/04/01` is `(2, 2, 0x401)` from `0x080F1D20` |

The measured sequence (`pc-hits.txt`): slot `0x080F0024` for lba 0/1 block,
cache fill `0x080F0C90`, cache-serve `0x080EECCC`, copy `0x080EED54` with
`r1 = 0x1000`, **`0x080EED58` with `r0 = 0`** (the copy returned nothing), then
sense `0x22` at `0x080EED70`. The direct read `0x080EE084` and the chunked read
`0x080EDDC8` are never entered. The ATA counters move `720/19 → 723/19`: the
fill issued three ATA reads, not the 128-block window it then serves from.

So the guest asks its cache for a block the cache never filled, and turns the
empty copy into a SCSI failure that the transport reports as an IN stall on
`0x83`. Next measurements: the fill's completion path and slot buffer
(`[slot+0x48C]`), and `VPOD_STORE_DUMP=1` on the runner so "the window was
read" is bytes rather than inference.

**0.5.5 cannot boot on the vPod yet.** The release ships no body: the body is
an `osos` recipe (`tools/apply-reprise-recipe` builds it offline, 10,733,560 B)
and the boot chain also needs the matching `loader.bin` from the `companion`
recipe (178,176 B, built from Apple's `apple_loader` plus six PE32 modules that
this tree cannot decrypt). With the 0.5.1 loader the 0.5.5 body stops at
"Loading system… 5 %"; with the full old-API extension set it traps at
`pc=0x08B3E984`. The volume's `/Reprise/Firmware/loader.bin` is the file the
guest's own boot chain reads, so a 0.5.5 loader from the vendor installer is the
only route to a 0.5.5 guest.

## 11. 2026-12-15 — RepriseOS 0.5.5 Active, 28 SDK 2.21 Extensions, and `tools/dual-ui-bench` Parity

- §10's 0.5.1 rollback was superseded after `/data/podium/guest/classic/reprise.bin` (`10,733,560 B`, md5 `b090a433efc88dca390c9d3e2d5aff10`, **RepriseOS 0.5.5**) booted cleanly with the **28** compatible SDK 2.21 (`ext21.tar`) extensions in `/mnt/sd-ipod/Reprise/Extensions/` (`failure 0` in `rvud extensions`). The 10 incompatible/crash `.rvx` packages (`appearance.rvx` and missing-`codec`/API-incompatible items) are quarantined in `ext21-quarantine/` + `appearance.rvx.055-quarantine` on `/mnt/sd-ipod/Reprise/`.
- `Settings > USB Debug` is confirmed in **Debugging Without Disk Mode** (`Debugging On`, `Disk Mode Off`, `docs/evidence/2026-12-14-reprise-055-dual/usb-debug.png` and `docs/evidence/2026-12-15-dual-final/panels/wake-and-about-usb-debug.png`), allowing concurrent `RVUD v2` alongside the real Classic:
  - `1:4  iPod  serial 000A27DEADBEEF01    RVUD v2` (Y2)
  - `1:5  iPod  serial 000A2700137F2820    RVUD v2` (real Classic)
- Added `tools/dual-ui-bench` (camera ROIs `480:296:42:244` & `390:266:600:240`, `0xD4` button mask `0x01/0x02/0x04/0x08/0x10`, `LIFT_THRESHOLD=6` wheel sync, 5-filter PNG white-backplane/tear detector, 30fps transition latency/FPS/flash analyzer) and verified zero white-backplane flashes and zero horizontal tears across `docs/evidence/2026-12-15-dual-final/` (paired with Track 1 `runner-y2` `72986463f004efe4643c702bb5ba1f04`).
- Still open (for the USB/MSC/scaler track): `READ(10)` cache handoff / iTunes Finder sync on Y2 (`usb_bridge_dwc2.c`), `podium-emulator.c` `scale_frame()` NEON/Lima optimization, and `dev_i2c.c` live `100%` `Charged` + hotplug parity.

