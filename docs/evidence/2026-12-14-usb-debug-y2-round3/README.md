# 2026-12-14 — USB Debug on Y2, round 3: the drive, not the extension

All work over SSH (`ssh y2pod`, 192.168.1.248) and the Mac side. No owner
input, no screens read by a person: every picture here was taken with
`./tools/panel-shot` and read back by the agent.

## Result in one line

The vPod enumerates beside the real iPod with its own serial, the guest boots
and its screen answers input, but **USB Debug still does not answer RVUD on the
vPod**; the debug endpoint works only on the real iPod. The blocker is not
version arithmetic: this pass proved the volume itself was lost, rebuilt it,
and put the tracked extension set back.

## 1. Why the guest showed "Insert the microSD card"

The drive the front end boots is `podium-drive path`:

- `PARTITION=/dev/mmcblk1p2` (internal MMC, type `da`) — not laid out on this
  unit (`type=83`, 20480 sectors);
- else `DRIVE=/media/sd/.vpod/iPod.img` — **missing**;
- the only other images (`classic-disk.img`, `.fat32-20261211`,
  `.panic-backup`, `iPod.img.part`) start with `\0\0` and their volume area at
  offset 16 MiB is noise (`fa f2 b8 c3 …`), so `volume_base` refused them.

`/data/podium/logs/drive-check.log` said it exactly:
`losetup: /dev/loop1: No such device or address`, `podium-drive: no drive`, and
`conduit.log`: `the drive clean check reported problems` →
`Insert the microSD card`.

The card was also remounting read-only by itself:
`FAT-fs (mmcblk0p1): Volume was not properly unmounted. Some data may be
corrupt. Please run fsck.` Every write failed with `Read-only file system`
(`podium-drive: cannot make /media/sd/.vpod/iPod.img.part`).

## 2. Repair

`umtprd` (pid 446) held `/media/sd`; `killall -9 umtprd`, `umount -l`, then

```
fsck.fat -a /dev/mmcblk0p1
  Automatically removing dirty bit. *** Filesystem was changed ***
  /dev/mmcblk0p1: 2621 files, 854253/1310080 clusters   (rc 1 = corrected)
mount /dev/mmcblk0p1 /media/sd            # now rw
podium-drive create 400                    # /media/sd/.vpod/iPod.img, 400 MB
podium-drive path                          # /media/sd/.vpod/iPod.img
podium-drive fs                            # vfat 16777216
```

Do **not** copy `classic-disk.img` into it: that image is the corrupt one, and
doing so produced `boot@16M: fa f2 b8 c3` and `no drive` again.

`iridium-vpod mount /tmp/vp rw` + the tracked 18 extensions + `ext-diag.rvx`
were copied into `/Reprise/Extensions` (19 files, `usb-debug.rvx` md5
`d048cb05a92551db127b78749f904a82` = the tracked file), `iridium-vpod sync`
rebuilt the library, and the guest booted to its menu with `90.8 GB Free`.

## 3. The core's repository installs extensions by itself

After one boot the volume carried **39** packages: the tracked 18, `ext-diag`,
and 20 the core fetched itself (`battery-percentage`, `folder-sync`,
`hires-wav`, `languages`, `opus`, `scripts`, `vorbis`, `wavpack`, …). The
v0.5.3 core's repository works, so the earlier `37 → 2 → 0` decay was the
volume being rewritten under the guest, not a loader fault.

## 4. USB identity, measured

`./tools/classic-probe rvud devices`:

```
1:4  iPod  serial 000A27DEADBEEF01  no RVUD
1:5  iPod  serial 000A2700137F2820    RVUD v2
```

- the vPod's serial is `000A27DEADBEEF01` (debug identity
  `/data/podium/flags/manual/debug_serial` = `VPOD-DEBUG-0001`), the real
  iPod's is `000A2700137F2820`; both show as `iPod@01110000` / `iPod@01120000`
  in `ioreg`, both `05ac:1261`;
- `rvud info` on the vPod answers `libusb error -9: Pipe error` — the device is
  there, the vendor request is not handled, so **the extension is not loaded**;
- the real iPod answers v2, `core 0xe214ffbc`, `heap 6895120/54288352`,
  `extension list 0x0be4ccf0`, record offsets `file 98 / live 80 / peak 84 /
  failure 96` (this core's layout; the earlier unit's was 90/76/80/88).

## 5. Reading the refusal without the UI

`firmware/rvx/ext-diag/` is a new extension (SDK 2.6, `api = "2.5"`,
`[libraries] optional = ["reprise"]`) that asks `reprise_extension_count()` /
`reprise_extension()` and draws every package whose state is not running, plus
a Settings row `ExtDiag` after Legal. It is built with
`docs/RVX-BUILD-MACOS.md`.

It did **not** write its `state.txt`: the front end runs the library view with
`image_ro = 1` (`DISK_RO_OVERLAY=1`), so guest writes die in the RAM overlay and
never reach the drive — the same reason `/Reprise/Crashes` stays empty. Its
panel screen is the only durable output, and reaching Settings needs the
Connected screen out of the way first.

## 6. Input bytes, measured

The guest's own key stream (`/data/podium/run/keys.fifo`, raw bytes) is the only
reliable way to drive the UI from a script:

| byte | action |
| --- | --- |
| `e` / `q` | wheel one detent down / up |
| `C`, `c` | Center press / release — **the only byte that selects on the first-boot Language screen** |
| `\n`, `\0` | Select click (what the front end's `enter` sends); opens menu rows but does not select a language |
| `M`, `m` | Menu press / release |

`/run/podium/usb-cable-sim` = `0` hides the runtime's USB host so the guest
leaves `Connected` and shows its menu; writing it after the conduit starts is
what let this pass drive Settings at all.

## 7. Still open

1. `usb-debug.rvx` does not load on the v0.5.3 core while 39 other packages do.
   Next: open Settings > ExtDiag on the panel (the row is after Legal) and read
   the state digit for `usb-debug`; a byte of 8/9 means rebuild against the
   core's API, 3/5 means the package's imports do not match it.
2. The Connected screen reappears on every fresh USB attach; the cable switch
   clears it only until the next attach, so a scripted navigation pass has to
   set it after the guest has booted.
3. Guest writes still do not persist (RAM overlay), so no guest-side setting
   survives a restart.
