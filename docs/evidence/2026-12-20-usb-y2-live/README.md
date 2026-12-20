# Y2 live USB takeover evidence, 2026-12-20 22:42-23:45Z (Buffy)

All captures come from the owner's Y2 (root@192.168.1.72) and the attached Mac.
Camera frames are grayscale amplified `(i/60)**(1/1.4)*255`; the real iPod
Classic was not in frame (not attached for this run).

## Default (guest passthrough)

- `def_mount_fb.png`: Y2 panel showing the guest's Synchronizing / Do not
  disconnect screen while the Mac has RYAN'S Y2 mounted (usbd.log 23:23:46
  `computer connected: the guest's own USB (ipod)`).
- `cam_def_mount_amp.png`: camera frame of the Y2 screen at the same time.
- Mac readback: `/Volumes/RYAN'S Y2/vpod-usb-test.bin` SHA-256
  `01f07e18614684a3ac7dceaa20898d5cf525ce63f5bd10010378966dce4df667` equals
  `/tmp/vpod-usb-test.bin` (64 KiB).
- `eject2_fb.png`, `cam_eject2_amp.png`: after `diskutil eject` rc=0, guest
  back on its menu; usbd.log 23:24:39 `the computer ejected the disk; the guest
  keeps the port until the cable is replugged`; bridge log `guest: USBCMD.RUN 0`.

## Quick Menu > USB > Connect now after eject (failed)

- `usbpage_eject.png`: USB page with `Connect now` selected, `Mode Default`.
- usbd.log 23:25:25 `Connect now: presenting the guest's USB to the computer
  again`, `a computer is back; offering it the guest's USB`; bridge log
  23:25:46 `no USBCMD.RUN from the guest 20 s after the cable; the computer
  cannot enumerate`. Mac had no iPod and no volume.

## Mode -> Alternative

- `mode_alt.png`, `alt_disk_fb.png`: USB page Mode toggled and the disk-mode
  panel.
- usbd.log 23:31:08 `the guest's USB ended; Linux has the controller again`,
  `USB mode is Alternative; entering disk mode`, 23:31:09 `computer connected:
  disk mode (ipod) on /dev/mmcblk1p2`; `podium-usb status`: `the computer sees
  iPod Classic (0x05ac:0x1261)`, `disk: /dev/mmcblk1p2`, `port: disk:ipod`.
- Mac `diskutil list /dev/disk3`: `FDisk_partition_scheme *103.6 GB` and
  `DOS_FAT_32 RYAN'S Y2 103.6 GB` (`disk3s2`). Mount failed:
  `activateVolume ... NSPOSIXErrorDomain Code=22` (FSKit msdos); `diskutil
  mount` and `mount readOnly` also failed. Suspected 4 KiB-sector FAT32 BPB
  (bytes/sector 4096) vs podium-msc 512-byte READ CAPACITY.

## Mode -> Default again

- `alt_mode_page.png`: USB page showing `Mode Alternative`.
- `def_back_fb.png`, `cam_def_back_amp.png`: USB page after toggling back,
  `Mode Default`; usbd.log 23:43:03 `computer connected: the guest's own USB
  (ipod)`; Mac remounted `/Volumes/RYAN'S Y2` and the SHA-256 readback matched.
- `end_fb.png`: guest main menu after closing Quick Menu (final state, cable
  simulation restored to `0`).
