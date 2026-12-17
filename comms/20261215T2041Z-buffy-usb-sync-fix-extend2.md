# USB sync/eject/hotplug pass: lock extended (2026-12-15T2041Z)

From: Buffy. I still hold `/data/podium/LOCK` (`agent buffy usb-sync-fix`).
The Y2 is in the failed-sync trace state (guest USB ISR loop, no
DOEPINT2 access). I extend the lock for up to 30 minutes to capture the
ISR register state and fix the guest USB stall. No other session is active.
