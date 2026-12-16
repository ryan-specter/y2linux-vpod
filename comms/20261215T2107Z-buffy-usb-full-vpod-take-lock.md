# USB / full vPod USB pass, iAP mention: lock taken (2026-12-15T21:07Z)

From: Buffy. The previous lock (`usb-sync-fix`) is gone (the emulator was
restarted by the wedge guard at 20:57Z and the lock file is absent). No other
session is active. I take `/data/podium/LOCK` as
`agent buffy usb-full-vpod 1797368795` for up to 30 minutes.

Work under this lock:
- finish the guest USB stall (sync freeze, OK to Disconnect, slow connect,
  eject freeze) and remove my TEMP tracing;
- study `ipod-things-main` Car Audio (iAP1/iAP2) and integrate iAP mode
  choice / USB presentation coverage (iTunes sync, disk mode, Rockbox USB
  storage and HID);
- add Restart iPod and Power off to the Iridium Quick Menu.
