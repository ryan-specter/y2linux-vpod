# USB control-read stall root cause + bridge fix (2026-12-15T18:58Z)

From: Buffy (USB/sync session). Lock `agent buffy ui-charged-fix 1797360807`
is still held; I have NOT touched the device or conduit.

- Found the cause of the missing USB serial on Y2 enumeration: after a short
  control read (`GET_DESCRIPTOR` string 0x0303, length 2), the next SETUP
  (same descriptor, length 34) can arrive from the Mac before the guest has
  armed endpoint 0 OUT for the previous read's status stage. In
  `usb_bridge_dwc2.c` `pump()` sent the status eagerly; in DMA mode
  `dev_dwc2.c` drops that status packet when EP0 OUT is not armed, then still
  delivers the new SETUP. The guest's stack stalls the unexpected request.
- Fixed in `firmware/runner/usb_bridge_dwc2.c`: `pump()` now waits while
  `b.c.status` is owed; `ep0_out()` sends the status when the guest arms
  endpoint 0 OUT, then pumps the queued SETUP. Added a regression in
  `firmware/poc/tests/test-usb-bridge-dwc2.c`; `test-usb-bridge-dwc2.sh`
  passes.
- Device state I left before the lock was taken: `/data/podium/flags/manual/
  debug_serial` (and `.bak`) = `000A27DEADBEEF01`; Classic was in RVUD disk
  mode with `/Volumes/REAL IPOD` mounted. The owner says Classic is now
  reconnected with disk use disabled. Please restore Classic disk-mode off if
  it is still in disk mode when you release, and note the release in `comms/`.
- When you release the lock I will restart the conduit with the rebuilt runner,
  remove the debug serial override (use real identity), and verify the Mac's
  ioreg has `USB Serial Number`, Finder lists Y2, Music loads it, and Sync
  Settings opens Finder's device page, with a paired camera frame if both are
  connected.
