# RepriseOS USB Debug, and driving two iPods from one Mac

This is the reference for the parts of a vPod that only exist over USB: the
debug endpoint the guest can expose, the identity a host sees, and the tools
that keep a desk iPod and a vPod apart. Addresses are guest virtual addresses
of the 2.0.5 body in `firmware/guest/classic-2.0.5/reprise.bin`
(file offset = guest − 0x08000000 + 0xAF98).

## 1. The extension

`usb-debug.rvx` is a normal RVX extension. It adds a Settings row and, once
Debugging is on, answers vendor control requests on endpoint 0 while the
guest's own USB stack owns the port. Nothing in the host has to be running for
the row to appear; the core draws it.

### 1.1 Why an extension might be absent although the file is there

RepriseOS leaves an extension off, without writing a crash report, when:

| Condition | Where it is decided |
|---|---|
| the file's `api` is newer than the core | header word at `+0x08` (`0x00020006` = 2.6) |
| a required library or core export is missing | import table of each module, by FNV-1a name hash |
| two extensions claim one `content` folder | compiled manifest |
| the module's own entry returns an error | module entry, logged only as "left off" |

A fault *inside* a running extension is different: it writes
`/Reprise/Crashes/<id>.txt` and the extension is skipped until the `.rvx`
changes. An empty `Crashes` folder therefore does not prove the extension
started.

### 1.2 Checks that need no guest

```sh
# header: magic, format, api, firmware, manifest size, entry count
python3 - <<'PY'
import struct
d=open('/Reprise/Extensions/usb-debug.rvx','rb').read()  # or the repo copy
print(struct.unpack_from("<7I", d))
PY

# its imports, resolved against the SDK's core.toml, and whether the body
# carries each name's hash (FNV-1a, little endian) near file 0xa37400
```

`usb-debug.rvx` 0.1.7: api 2.6, firmware `0x660eb6ff`, 2 entries, 55 imports,
four of them (`rv_debug_info`, `rv_debug_set_enabled`, `rv_debug_trace_slot`,
`rv_debug_site_argc`) used by no other extension in the set. All four hashes are
present in the body, so a missing export is not the reason it stays off.

### 1.3 The RVUD protocol (v2, extension 0.1.7)

Vendor requests, `bmRequestType` `0xC0` in / `0x40` out, `wIndex` 0:

| Request | Name | Value / index | Length | Answer |
|---|---|---|---|---|
| `0xD0` | INFO | 0 / 0 | 64 | the record below |
| `0xD1` | READ | `wValue` = address low 16, `wIndex` = high 16 | up to 4096 | memory |
| `0xD2` | SET_ADDRESS | same split | — | — |
| `0xD3` | WRITE32 | address, then `wValue` = value low 16, `wIndex` = high 16 | — | — |
| `0xD4` | INPUT | `wValue` = kind (1 button, 2 touch, 3 position), `wIndex` = argument | — | — |
| `0xD5` | PROFILE | 0 | 64 | performance counters |
| `0xD6` | SAMPLES | 0 | 64 | instruction samples |
| `0xD7` | SCREEN | 0 | 17 + text | one record: x, y, width, height, style, text |
| `0xD8` | SCREEN_DATA | 0 | 4096 | the 320×240 frame |
| `0xE8` | BOOT / disk-mode | 0 / 1 | — | restart, or Disk Mode on/off |

The INFO record (little endian):

| Offset | Field |
|---|---|
| `+0` | magic `0x44555652` ("RVUD") |
| `+4` | version (2) |
| `+8` | firmware id (`0x660eb6ff` for 2.0.5) |
| `+12` | core build hash |
| `+16` | maximum transfer |
| `+20` | display pipe base (`0x38900000`) |
| `+24` | clock in Hz (1000000) |
| `+28` | heap total, `+32` heap free |
| `+36` | extension list head |
| `+40`..`+50` | next / owner / file / live / peak / failure offsets inside a record |
| `+48` | clock, `+52` name buffer, `+56` flags (bit 0 = Disk Mode on) |

An extension record is 160 bytes: `next` at `+0`, `id` as text at `+90`,
live/peak/failure heap bytes at `+76`/`+80`/`+88`. `rvud extensions` walks it.

Because `0xD0` is also used by the hardware probe extension with a different
magic (`0x444F5056`, "VPOD"), always check the magic before parsing.

## 2. Telling two iPods apart

A desk iPod and a vPod both present `05ac:1261`, `bcdDevice` 1, manufacturer
"Apple Inc.", product "iPod", and — because the vPod models the desk unit — the
same USB serial string, the FireWire GUID `000A2700137F2820`. macOS and libusb
therefore hand back two devices with the same name.

```sh
tools/classic-probe rvud devices          # bus:addr, serial, and whether RVUD answers
tools/classic-probe rvud info --bus-address 1:4
```

`rvud devices` is the quickest way to know which one is live: the desk iPod
answers INFO, a vPod whose extension is not running returns a pipe error.

### 2.1 Giving the vPod its own USB serial

The model already has the two switches:

- `firmware/runner/s5l8702.c` `populate_identity()` reads
  `/data/podium/real-identity` (`MODEL`, `SERIAL`, `GUID`, `HWV`), then
  `/data/podium/apple-serial` and `/data/podium/firewire-guid`, then the
  environment (`PODIUM_SERIAL`, `PODIUM_GUID`, `IPOD_HWVR`).
- The GUID it keeps is written to SysInfo `+0x38`/`+0x3c` and to the SCfg table
  in NOR at `0x0` and `0x4000`, and that is the string the guest's USB
  descriptors carry.

So a vPod can stand out by holding a GUID of its own:

```sh
echo 000A2700DEB00001 > /data/podium/firewire-guid   # 16 hex digits
# then restart the guest, and the host lists the vPod under that serial
```

Two cautions, both measured or documented elsewhere in the tree: the disk's
`iPod_Control/Device/SysInfo` then disagrees with the model until
`iridium-vpod refresh-identity` runs, and a guest that finds a mismatched
identity may re-run its Device Preparation import. `podium-usb identity show`
reports `agree: no` while they disagree.

The debug flag is now implemented as `/data/podium/flags/manual/debug_serial`.
The front end reads it and sets `PODIUM_SERIAL` and `PODIUM_GUID` (plus the
`VPOD_*` names for the capture path); `s5l8702_serial()` and
`s5l8702_guid()` return those when set, and `usb_classic.c` uses the GUID for
the USB iSerial (string 3, line 97). The value used in this pass is
`000A27DEADBEEF01`; the guest logs `usb: debug identity 000A27DEADBEEF01`.
`podium-usb` `start_msc()` and `ipod_identity()` read the same flag, so the
**Linux disk fallback** also presents it. Only the host-visible string
changes: the runner's stored model serial/GUID and the disk's SysInfo are
untouched, so the real unit's identity is not rewritten. At 20:50Z the Mac
showed both units at once: `1:4 / 000A2700137F2820` (RVUD) and `1:5 /
000A27DEADBEEF01` (no RVUD), and the Y2's Linux disk as `/dev/disk5`
(`IPOD`, 103.6 GB).

## 3. The USB path, and where it stops

```
guest DWC2 driver -> dev_dwc2.c (controller model) -> usb_bridge.c
                  -> /dev/raw-gadget -> musb UDC -> computer
```

Observed on 2026-12-14 with a Mac attached while the guest ran:

```
usb-bridge.log: cfg 1 endpoint 0x01 (guest 0x02) enabled (1) maxp=512
usb-bridge.log: to guest: setup 00 09        (SET_CONFIGURATION)
usb-bridge.log:   guest: ack 0
usb-bridge.log: request 80 08 0000 0000 1    (GET_DESCRIPTOR, device)
usb-bridge.log: to guest: setup 80 08
usb-bridge.log:   guest: data 1
usbd.log:       computer connected: the guest's own USB (ipod)
usbd.log:       the guest's USB refused the computer's disk commands;
                the guest keeps the port until it exits
```

Control transfers work. The disk does not: the guest answers TEST UNIT READY
with check condition, sense `02/04/01` (not ready, becoming ready), about four
times a second, and macOS drops the device. The guest's own path, in guest
code:

| Address | Role |
|---|---|
| `0x080EDA30` | SCSI dispatch on CDB byte 0 |
| `0x080F12F0` | TEST UNIT READY handler |
| `0x080F1C78` | media readiness |
| `0x0815DBC8` | "does USB own the disk" |
| `0x0815DCEC` / `0x0815DC00` / `0x0815DC3C` / `0x0815DC58` | disk arbiter request / grant / pending / release |
| `0x08A7E920` | OS disk singleton |
| `0x081D8258` | yield (posts event 8, answers yes) |
| `0x081DC004` | release, reached only through the table at `0x08996CFC` |

The measured shape is: the USB client asks, the disk owner agrees to yield, the
client is queued, and the owner never releases. With a computer attached at
boot the guest also stops drawing (`presents 3`) and does not recover when the
port is taken away.

**The next experiment** is one trace, not a code change: with the Mac attached
and the guest booted, sample `0x081D8258` and then `0x081DC004`
(`VPOD_COUNT_PC=0x081D8258:…` then `0x081DC004:…`) and read the event-8 table
at `0x08996CFC`. If the release runs, the model is missing the hand-back; if it
never runs, the firmware is waiting on something the model owes it.

## 4. Tools that were used, and how to use them

| Tool | What it does | Example |
|---|---|---|
| `tools/panel-shot` | reads `/dev/fb0` over SSH and writes a PNG; the only way to see a guest that does not answer | `tools/panel-shot out.png --host root@192.168.1.248` |
| `/data/podium/run/keys.fifo` | bytes for the front end's key path: `M` `B` `P` `F` `C` `m` `b` `p` `f` `c` `q` `e` `L` `U` (case = press/release; `q`/`e` turn the wheel; `L`/`U` hold on/off) | `printf "eeee" > /data/podium/run/keys.fifo` |
| `/usr/bin/iridium-testkeys` | the same keys through uinput, the path a finger takes; must start before the front end | `setsid /usr/bin/iridium-testkeys /run/iridium/keys` |
| `tools/classic-probe rvud` | the debug endpoint: `info`, `read`, `write`, `input`, `screen`, `extensions`, `disk-mode`, `devices` | `… rvud screen --bus-address 1:4` |
| `tools/reprise-keepawake` | a no-move wheel touch every 45 s, so a guest does not sleep during a run | `tools/reprise-keepawake 600` |
| `tools/cam-shot` | the Mac camera, for a frame of the real panel | see its header |
| `tools/audio-mic-check` | records with the Mac microphone and judges the spectrum | `tools/audio-mic-check --seconds 10` |
| `tools/journal` | appends this work to `journal/<UTC date>.md` | `tools/journal "what" "why" "check"` |

The runner's status line is the guest's own instrument: `gt=` guest
milliseconds, `presents` frames, `irq=` interrupts, `wfi=`, `hold=`, `bl=`
backlight, `ata=R/W`, `usb=R/W`.

## 5. Open items from this pass

1. Why `usb-debug.rvx` does not start. The guest volume now has the official
   0.1.7 file (`d048cb05...`), but the row is still absent. Next: open
   Settings > Extensions while the guest is not holding `Connected`, read the
   extension record's failure byte, or install the real unit's newer file.
2. The boot deadlock with a computer attached (section 3). Needs the two
   counters above before any model change.
3. A host-visible debug identity (section 2.1) — **done** in this pass; the
   host has not yet seen it because the Y2's USB-C data port is not on the Mac.
4. iTunes/Finder sync, which cannot be observed until 2 and 3 are done.

## 6. Power: `Charged`, and the low-battery blocker

The guest follows the Y2's calibrated gauge in `/run/y2/power.json`; the
front end reads the same file every 2 s and sends the guest `%dddS` where `S`
is `u` (unplugged), `c` (charging) or `f` (powered, not charging).

- The battery model in `firmware/runner/dev_i2c.c` has the open-circuit
  curve is `cell_mv_by_decile` (3600, 3720, 3750, 3780, 3810, 3840, 3880,
  3950, 4020, 4100, 4180 mV) and the Apple gauge channel 3 uses
  `subtractive_table` (285 at 0 %, 510 at 100 %). Channel 2 is the
  `PMU_DIVIDER_FULL_MV = 6000` divider; channel 3 is the subtractive ADCIN1.
- `power_set(percent, state)` sets `pmu.percent`, the PCF50605 OOCS bit 2,
  GPIO L4 (host attached, from `usb_bridge_vbus()`), L5 (USB power, low while
  the cable is in), L3 (FireWire, never asserted), B0 (charging) and the
  optional host-presence pin (`PODIUM_USB_GPIO`).
- **Full:** `platform_battery()` now maps `percent >= 100 && charging` to
  `f`. Before this, a gauge that reports `Charging` at 100 % but has not set
  `full_latched` left the guest charging forever and it never drew the
  `Charged` screen. The real unit shows `Charged` on the same cable.
- **Low battery:** while the host is discharging and its gauge is below 2 %
  (0 or 1 %; 1.99 % itself is excluded), and no cable is present,
  `force_low_battery` makes ADC channel 2 read 3200 mV and channel 3 read
  260. The normal 0 % point is 3600 mV/285, which the retail gauge still
  treats as usable; 3200 mV/260 is below the low-battery blocker threshold.
  The state is recomputed on every `power_set()` so a cable or charger event
  clears it immediately.
- `hal_power_pressed()` now unlocks on one Power press while held; the old
  path only woke the dark panel and needed a second press.

## 7. Port ownership after a guest exits

`usb_bridge.c` owns `/run/podium-usb-bridge`; `podium-usbd` creates the
request, the runner's bridge removes it in its normal shutdown, and
`podium-usbd` removes it in `leave_guest()`. A stop that reaches the runner
as SIGKILL used to leave the request behind, and `podium-usbd` then logged
`the guest's USB bridge holds the controller` forever while the controller
stayed unbound. Two fixes now cover it:

- `podium-emulator` registers `usb_bridge_request_cleanup()` with `atexit()`;
  the request is removed when the front end leaves, including the Menu-hold
  exit to the selector.
- `podium-usbd` checks at startup whether the request's owner is
  `stale-guest` and removes it before the main loop.

A related test artifact is `/run/podium/usb-cable-sim`: a value of `0` tells
`usb_bridge_cable()` the cable is out and keeps the guest's USB down. Remove
it after a test; `podium-usbd` names it in the log
(`the cable switch ...=0 keeps the guest's USB down`).

## 8. Evidence and tools from 20:20–21:05Z

- At 20:20–20:40Z the debug identity was logged on the guest, but
  `/sys/class/udc/musb-hdrc.4.auto` read `not attached` and the Mac saw only
  `000A2700137F2820`. At 20:50Z the Y2's data port was on the Mac: the guest's
  USB appeared as `iPod@01110000 / 000A27DEADBEEF01` (no RVUD).
- With the guest's session stopped (`S90conduit stop`) and
  `podium-usb ipod on`, the Linux disk exported `/dev/mmcblk1p2` as
  `ffs.ipod`/`port: disk:ipod`; the Mac showed `disk5` (103.6 GB, `IPOD`)
  under the same debug serial. `podium-usb guest off` alone did not release
  the port; `podium-usbd` still owned the guest session. `podium-usb disk off`
  restored "the iPod system is starting", then `S90conduit start` brought the
  guest back on the bridge (`port: bridge`).
- `rvud devices` then listed `1:5 / 000A27DEADBEEF01 / no RVUD` and `1:4 /
  000A2700137F2820 / RVUD v2`; the Y2's guest and Linux disk both lack the
  `usb-debug` extension, so neither answers RVUD. The real unit's menu and
  `Debugging With Disk Mode` status are the section 6 evidence; `diskutil`
  still showed no real volume (T0.20).
- The real unit answered `rvud input 1 4` (Center) and `rvud screen`; the
  Settings list contains `USB Debug` and the status row `Debugging Without
  Disk Mode`. `rvud disk-mode on` changed the status to `Debugging With Disk
  Mode` and INFO flags to `0x00000001`; `diskutil` still showed no volume
  (T0.20).
- `tools/audio-mic-check --seconds 4` heard music from the Y2 headphones:
  RMS -48.3 dBFS, crest 86.0, no dropouts, verdict `music (very quiet)`. The
  capture and report are in
  `docs/evidence/2026-12-14-usb-debug/audio-mic/`.
- `tools/cam-shot` and a 4 s `avfoundation` recording produced a nearly black
  frame (`camera-20-36.mov`, `both-20-30.png`): the room was dark. Panel
  copies (`y2-now.png`, `y2-settings.png`, `y2-ext-list.png`) are the readable
  evidence.
- The bridge log at the same time: `the guest's USB controller is on
  musb-hdrc.4.auto (high speed); cable in, waiting for the guest's driver`;
  `usbd.log`: `the guest's USB refused the computer's disk commands; the
  guest keeps the port until it exits`.

## 9. Existing bus references

The model and trace catalogues remain in `docs/USB-BRIDGE.md` (wheel/keypad
page `0x7000c000`, I2C window at its first 256 bytes, the raw-gadget path and
SCSI/BOT), `docs/HARDWARE-MAP.md` (the I2C 0x51 wheel/PMU entries and the USB
vendor request `0xD0-0xD4`), `docs/CLASSIC-HWPROBE.md` (`0xD0..0xD4` and the
snapshot/ring), and `docs/USB-SYNC.md` (the SCSI identity and the
`iPod_Control/Device/SysInfo` fields). The runner's `dev_i2s` path runs
44.1 kHz S16_LE stereo; the kernel log line
`mt6582-afe ... DL1 44100 Hz S16_LE stereo DMA=0xa0058000` is the audible
output measured by the microphone check. ATA and IRQ counters are in the
runner's status line (`ata=R/W`, `irq=`), and the USB counters are `usb=R/W`.

## 6. Second pass: the extension does not load, and the identity is set

### 6.1 The Extensions app, read from the panel

Settings > Extensions on the guest is a category page, not a flat list:
`Usage 209.9 KB Used`, `Effects 8 Active`, `Media 14 Active`, `System 10
Active`, `Other 0 Active`, footer `37 Installed`. 37 installed against 32 active
means five images never become a running extension. A running one has a detail
page filled from the core's record (`Compressor`: `0.1.5`, `Uses dsp`, `File
compressor.rvx`, `Memory 6.2 KB, peak 6.2 KB`); a refused one has no page at
all.

### 6.2 The isolation run: the core refuses the image

With the guest stopped, every `.rvx` except `usb-debug.rvx` and
`extension-info.rvx` was moved out of `/Reprise/Extensions` (35 files, to
`/Reprise/Ext_off`), the volume unmounted and the guest booted. Settings then
ended: `Legal`, `CFW Info`, `Extensions`, `Reset Settings`. **No USB Debug
row, with nothing else installed.** No extension can be hiding the row; the
core does not start the image. The 35 files were moved back and the guest
booted again.

### 6.3 Why: the body is 0.5.1 and the extension wants a newer core

| Fact | Value |
|---|---|
| `usb-debug.rvx` | 10524 B, mode 755, manifest `0.1.7`, entry `main`, api 2.6, firmware id `0x660eb6ff` |
| RVX header | `RVX0`, format 1, module directory `RVMF` at offset 28 |
| Body on the device | `/data/podium/guest/classic/reprise.bin`, 10719044 B, `RepriseOS 0.5.1` |
| Other bodies | `reprise.bin.orig` 10721092 B and `firmware/.cache/reprise-live.bin` 10721092 B, both `RepriseOS 0.5.1` |

The `REPRISE-VERSION` file reads `0.5.3` because the updater writes the release
name it was given, but the executable body is 0.5.1 in every copy this tree
holds and on the device. A row needs a body newer than the image's core
requirement; until one exists there is nothing to toggle, so "disable disk use
in the extension" cannot be the hand-back control yet.

### 6.4 The host-visible debug identity, and the 16-digit rule

The flag exists: `/data/podium/flags/manual/debug_serial` is read into the
front end's `PODIUM_SERIAL` and `PODIUM_GUID` (`usb: debug identity …` in
`/data/podium/logs/emulator.log`). The guest's USB string descriptor is built
from the **SysInfo GUID**, and `populate_identity()` in
`firmware/runner/s5l8702.c` writes that field only when the value is exactly
16 characters. A first attempt with `VPOD-DEBUG-0001` (15 characters) left
both iPods reporting `000A2700137F2820`. Setting a 16-hex-digit value works:

```
echo 000A27DEADBEEF01 > /data/podium/flags/manual/debug_serial
```

after the next guest start `emulator.log` reads `usb: debug identity
000A27DEADBEEF01`, and the value reaches SysInfo because it is 16 characters.
Use hex digits only: the guest formats the GUID as hex text.

### 6.5 Building and deploying the front end from this Mac

The cached ARM toolchain in `firmware/.cache/tools` is x86-64 Linux. The
front end builds in a container against the tree's own Y2 library copies in
`firmware/.cache/sysroot`, which is what makes the ABI right:

```
docker run --rm -v "$PWD":/src -w /src debian:bookworm bash -c '
  dpkg --add-architecture armhf && apt-get update -qq &&
  apt-get install -y -qq gcc-arm-linux-gnueabihf libc6-dev-armhf-cross \
    libdrm-dev:armhf libgbm-dev:armhf libegl-dev:armhf libgles-dev:armhf &&
  arm-linux-gnueabihf-gcc -O3 -mcpu=cortex-a7 -mfpu=neon-vfpv4 \
    -mfloat-abi=hard -marm -D_FILE_OFFSET_BITS=64 -std=gnu99 \
    -I firmware/runner -idirafter /usr/include \
    -I/usr/include/arm-linux-gnueabihf -I/usr/include/libdrm \
    firmware/poc/podium-emulator.c firmware/poc/iridium-gpu.c \
    firmware/poc/snapshot_guard.c firmware/poc/keep_awake.c \
    -L/src/firmware/.cache/sysroot/usr/lib \
    -Wl,-rpath-link,/src/firmware/.cache/sysroot/usr/lib:/src/firmware/.cache/sysroot/lib \
    -Wl,--allow-shlib-undefined -lgbm -ldrm -lEGL -lGLESv2 -lm -lpthread \
    -o firmware/poc/podium-emulator.new &&
  arm-linux-gnueabihf-strip firmware/poc/podium-emulator.new'
```

A `-lgbm` that resolves to the host's x86-64 library instead of the sysroot is
the failure to watch for: check with `file`, which must say `ELF 32-bit LSB
pie executable, ARM, EABI5`. Deploy as `scp` to `/tmp`, compare `md5sum` with
`md5 -q` on the Mac, `chmod 755`, then `mv` over `/usr/bin/podium-emulator`
(never write into a running one) and restart `/etc/init.d/S90conduit`.

This pass shipped md5 `2ed8dc064700dfc996fa9e2fb91f4f30`, which contains the
input-ignored rule; the previous binary is kept on the device as
`/usr/bin/podium-emulator.prev-buffy2`.

### 6.6 The wedge guard, and how a test drives it

The rule is `wedge_input_ignored()` in `firmware/poc/wedge_guard.h`; the front
end stamps `runtime.last_input_ms` in `runner_key()` and restarts after
`WEDGE_INPUT_SILENT_S` (20 s) with three 2 s samples inside a 10 min window of
at most three restarts. A test run raises the trigger early with
`PODIUM_WEDGE_INPUT_SILENT_S=<seconds>` in the front end's environment; a
production start leaves it unset. The rule only fires while the guest's own
clock advances at wall speed, so an idle guest in `wfi` cannot trip it.

### 6.7 What the device showed after the fix (measured)

The debug identity needed a runner change, not only the flag. `populate_identity()`
took the GUID from `/data/podium/real-identity` (`GUID=000A2700137F2820`) and
`/data/podium/firewire-guid`, and never from `PODIUM_GUID`, so the flag reached
only the log. It now accepts an explicit `PODIUM_GUID` of 16 hex digits before
writing SysInfo+0x38, and `s5l8702_guid()` already prefers the same variable for
the string descriptor:

```
    const char *o = getenv("PODIUM_GUID");
    if (o && strlen(o) == 16 && strspn(o, "0123456789abcdefABCDEF") == 16)
        snprintf(guid, sizeof guid, "%s", o);
```

With the rebuilt runner (`runner-y2` md5 `71b90cb7cd2bc1ee050663edf701b5b4`,
static, built in the Debian container) and
`000A27DEADBEEF01` in the flag, one listing shows both units:

```
$ python3 tools/classic-probe rvud devices
1:5  iPod  serial 000A27DEADBEEF01  no RVUD
1:4  iPod  serial 000A2700137F2820  RVUD v2
```

So the vPod is distinguishable and addressable by `--bus-address 1:5` while the
real unit is on `1:4`. "no RVUD" is the USB Debug extension, not the identity.

**The disk path also completed once, before the runner change.** With the guest
booted at 20:29 and the real unit's USB path in place, macOS enumerated the
vPod and mounted its card:

```
/dev/disk5 (external, physical)
   0:  FDisk_partition_scheme    *103.6 GB  disk5
   1:  DOS_FAT_32 IPOD           103.6 GB  disk5s2
```

while the guest kept drawing (`presents 0 -> 31` in 6 s). That is a host-side
read of the guest's disk through the port with the guest alive, which is half
of the deadlock criterion; what it does not prove is the transfer continuing
across a guest or cable event.

**A trap worth knowing:** `/run/podium/usb-cable-sim` with the value `0` keeps
the guest's USB down (`usb_bridge_cable()` reads it before the real pins, and
`podium-usbd` names it in its log). It is written by the e2e test tools; a
stale copy survives a guest restart and makes an otherwise healthy port look
dead. Remove it before blaming the model:

```
rm -f /run/podium/usb-cable-sim
```

### 6.8 Still open after this pass

1. A RepriseOS body newer than 0.5.1. Nothing in the tree can assemble one and
the vendor installer is the only route; the USB Debug row, its disk-use
toggle and RVUD over USB all wait on it.
2. The disk hand-over trace (`0x081D8258`, `0x081DC004`, table `0x08996CFC`).
   The runner now builds again (`firmware/runner/dev_i2c.c` compiles in the
   container), so the counters can be added; the trigger needs a computer on
   the Y2's USB port, and both UDCs read `not attached` at the end of this
   pass.
3. ioreg proof of the second serial, for the same reason: no host on the port
   means no enumeration to read.

## 7. 2026-12-15 — RepriseOS 0.5.5, Dual-iPod `RVUD v2` Parity, `tools/dual-ui-bench`, and Track 1 Rendering + Thumb-1 JIT

### 7.1 RepriseOS 0.5.5 and 28 SDK 2.21 Extensions on `y2pod`

- `/data/podium/guest/classic/reprise.bin` is **RepriseOS 0.5.5** (`10,733,560 B`, md5 `b090a433efc88dca390c9d3e2d5aff10`), verified live in `CFW Info` (`RepriseOS 0.5.5`, `Build: e214ffbc`, `panels/wake-and-about-cfw-info.png`).
- **28** SDK 2.21 (`ext21.tar`) `.rvx` packages run on `/mnt/sd-ipod/Reprise/Extensions/` with `failure 0` (`battery-percentage` excluded/quarantined along with 9 packages requiring absent `codec` or trapping on boot in `ext21-quarantine/` + `appearance.rvx.055-quarantine` on `/mnt/sd-ipod/Reprise/`). FAT32 verified clean with `fsck.fat -n` before restarting `S90conduit`.
- `Settings > USB Debug` is enabled as **Debugging Without Disk Mode** (`Debugging On`, `Disk Mode Off`, `panels/wake-and-about-usb-debug.png`), so both the real Classic (`1:5`, `000A2700137F2820`) and Y2 (`1:4`, `000A27DEADBEEF01`) enumerate concurrently with `RVUD v2` (`python3 tools/classic-probe rvud devices`).

### 7.2 `tools/dual-ui-bench` Dual-Device Harness

- `tools/dual-ui-bench` drives both devices concurrently over `RVUD v2` while recording synchronized 1280x720@30fps Mac `avfoundation` video (`Classic ROI 480:296:42:244` on the left, `Y2 ROI 390:266:600:240` on the right), `tools/panel-shot` `/dev/fb0` frames, `RVUD 0xD8` snapshots, and `tools/audio-mic-check`.
- Button bitmask verified empirically on `0xD4`: `BTN_CENTER=0x01`, `BTN_NEXT=0x02`, `BTN_PREV=0x04`, `BTN_PLAY=0x08`, `BTN_MENU=0x10`; wheel stepping accounts for `usb-debug`'s `LIFT_THRESHOLD=6` before emitting motion steps, keeps Classic's backlight `Always On` (`Brightness = 100%`) at startup, refuses `Charged`/empty screens, and never enters `Reset Settings` unless explicitly targeted.
- PNG analyzer (`analyze_png_for_white_backplane`) unfilters all 5 PNG scanline filters (`0..4`) and compares `left_pane_white_frac` vs `right_pane_white_frac` to separate legitimate full-width white pages (`About`, `CFW Info`, `Notes`) from split-screen right-pane white-backplane pop-in / horizontal tear.

### 7.3 Track 1 Rendering, Dock/PMU, and Thumb-1 JIT Fixes (`runner-y2`)

- `firmware/runner/s5l8702.c`: atomic `FRGO` frame capture + 1 ms `DISP` burst settling; `(bg24 & 0x00ffffffu) == 0x00ffffffu` solid-white-plane guard in `disp_compose()`; LUT + ARM NEON composition; `pmu_refresh_mbcs23()` preserving 3.5mm FM Remote vs `Charged` jack priority (`test-dock.sh` / `test-s5l8702.sh`).
- `firmware/runner/frameout.c`: contiguous framebuffer copy avoiding partial scanline stalls.
- `firmware/runner/jit.c` / `jit.h` / `privtrap.c` / `cpu.c`: Thumb-1 JIT lowering, `r0..r6` guest register caching with `cache_clobber_host`, Thumb-1 undefined-shift UB cleanup (0 compiler warnings in `vpod-arm:latest`), `#include <stdlib.h>`, `HOUSEKEEP_PERIOD_US=8000`, `TIMER_CHECK_INSNS=128`.
- Deployed `runner-y2` (`1,207,324 B`, md5 `72986463f004efe4643c702bb5ba1f04`, `.text` byte-identical to `vpod-arm:latest` build `abfb746d28ac5c6370d9541d3d905f59`).

### 7.4 Measured Side-by-Side Comparison

| Capture | Path | Highlights & Caveats |
|---|---|---|
| Pre-M3/M4 baseline | `docs/evidence/2026-12-14-dual-baseline/report.md` | Y2 interpreter/unoptimized path showed split-screen white-backplane pop-in & tearing (`about` `0.6736`, `list-scroll down` `0.615`, `up` `0.8595`, `gameplay-empty` `0.7345`); `wake-and-about` trans `1766.7 ms`, `menu-transitions` `800.0 ms`, `extras` `1466.7 ms`. |
| M3/M4 bench check | `docs/evidence/2026-12-15-dual-bench-check/report.md` | Exercised `photos-slideshow` (`Classic 566.7 ms / 8.7 FPS` vs `Y2 400.0 ms / 8.3 FPS`) and `gameplay` (`Extras > Games` launching `Bounce`/`Doom`, `Classic 500.0 ms` vs `Y2 966.7 ms`, `white_frac=0.0`, `flash=False`). |
| Final Gate 1 (`dual-final`) | `docs/evidence/2026-12-15-dual-final/report.md` | **0** camera white flashes across all 6 windows and **0** panel flashes / **0** tears across all 15 `panels/*.png`. `wake-and-about`: Y2 `700.0 ms` vs Classic `1066.7 ms`; `menu-transitions`: Y2 `300.0 ms` (`26.7 FPS`) vs Classic `1033.3 ms` (`7.7 FPS`, 3.4x faster); `list-scroll`: Y2 `1000.0 ms` (`6.0 FPS`) vs Classic `1466.7 ms` (`13.0 FPS`); `presents 445 -> 2147`, `audio 98876..103012 KB (0 KB lost)`, `avg_latency_us=13566`, `avg_cpu_us=5899`. Media-empty items (`cover-flow`, `video-playback`, `photos-slideshow`, `gameplay` on `No Songs` / empty `Videos`/`Photos`/`Games` during final run) honestly marked `not-observed`, and `audio-music-eq-sfx-sfx` recorded `rc=2` (`verdict silence`, RMS `-68.6 dBFS`). |


