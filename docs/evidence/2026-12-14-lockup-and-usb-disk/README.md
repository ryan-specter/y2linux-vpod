# 2026-12-14: the "locked up" window, and why the Mac sees an iPod with no disk

Two things were measured in one session, on the owner's player, over Wi-Fi SSH
`192.168.1.248` (player up 58 min, load 1.8 falling to 0.9, `/data` 78 % used, no
`/data/podium/LOCK` held). No deploy, no restart, no lock: every command here
reads state. Build on the player: `runner-y2` from
`/data/podium/guest/classic/reprise.bin`, front end `/usr/bin/podium-emulator`,
mode `reprise`.

## 1. "Completely locked up at 20:07" — it was a hand-over, not a dead device

| Time (UTC) | Observation | Command |
| --- | --- | --- |
| 20:21 | panel `iPod / Starting...`, PNG 3,897 B; guest `presents 3`, `irq` 41,911, `sleep` 20,559, `gt=34016ms`, `ata=1296/467`, `usb=7828/2667` | `tools/panel-shot`; `grep -E '^time:' /data/podium/run/runner.log` |
| 20:22 | same panel; `conduit: emulator exited status 0x0` then `conduit: stopped` in `conduit.log` | `tail /data/podium/logs/conduit.log` |
| 20:24 | panel RepriseOS **Extras** (Contacts, Alarms, Games, Extensions, Apps, YouTube Music, Notes, Screen Lock, Stopwatch), Games highlighted, "15 Games"; `presents 246` and rising | `tools/panel-shot` |
| 20:26 | camera frame of the physical player shows the same Extras menu | `ffmpeg -f avfoundation -framerate 30 -video_size 1280x720 -i 0 -frames:v 1` |

So the Linux side and Wi-Fi SSH were healthy the whole time, and the guest was
executing. The fault is the front end keeping its boot screen over a guest that
handed over 3 frames and then stopped drawing. The only escape is a 1.5 s Menu
hold (`leave: Menu held 1500 ms; returning to the selector` in
`emulator.log`), announced only after 45 s. Nothing on the panel says the guest
is alive.

## 2. The Mac enumerates an iPod and gets no disk

Measured 20:26:48Z with `tools/mac-ipod-check`:

```
volume=absent path=/Volumes/IPOD
disk=none
ipod_driver=present
usb=Generic 5-Port USB 2.1 Hub serial=000A2700137F2820
itunesdb=absent
```

`ioreg -p IOUSB -w0 -l` for the same device: `IOUSBHostDevice`, `iPod@01120000`,
`idVendor 1452` / `idProduct 4705` (`05ac:1261`), `UsbLinkSpeed 480000000`,
serial `000A2700137F2820`, no child block-storage driver.

The bridge log for the session, about four times a second:

```
CBW op 0x00 (0 bytes); tag NNNNNNNN
SCSI CSW status 1, residue 0: the guest refused command 0x00
CBW op 0x03 (18 bytes); tag NNNNNNNN
REQUEST SENSE: key 0x2, ASC 0x04, ASCQ 0x01
```

`2/04/01` is the guest's own "logical unit is in process of becoming ready". The
guest's storage arbitration and the disk-mode gate that decide that sense are
listed with their addresses in `docs/DEBUG-BRIDGE.md` §4.

## 3. Two background faults measured in the same window

- `dmesg`: `UDC core: y2: couldn't find an available UDC or it's busy`, once a
  second for more than 3000 s. The platform's service daemon retries a bind the
  bridge legitimately holds, with no back-off.
- `/run/podium-usb.owner` still named `pid=14398` while `podium-port status`
  printed `free stale-guest 14398`: an owner file that outlives its session.

## 4. Files

| File | SHA-256 |
| --- | --- |
| `panel-stuck-starting.png` | `0c73f1d5f0d077682aa5beed7756b3adb1c5d91e772575614bd1812eff26c5c0` |
| `panel-recovered-extras.png` | `783772eba1e7693762048a07a7c7bc1e700c6662eaf30428ef4e085a3abe43d1` |
| `camera-recovered-extras.png` | `0ad0be2e937ad825693e519313247bdeb2a5a44229802e27f0ec80d6dc884fd7` |

`panel-stuck-starting.png` was looked at: it is a flat Iridium boot screen,
`iPod` title and `Starting...`, which is why it compresses to 3.9 KB.
`panel-recovered-extras.png` and `camera-recovered-extras.png` were both looked
at and show the same menu.

## 5. Not done

- No frame-rate or input A/B: the guest was observed, not driven.
- The disk-mode gate was not exercised with `VPOD_PC_HIT`; that needs a
  controller restart, so it needs the device lock.
- Nothing was deployed, and no email was sent: `tools/proof-mail` needs the Gmail
  app password, which is still absent on this Mac.
