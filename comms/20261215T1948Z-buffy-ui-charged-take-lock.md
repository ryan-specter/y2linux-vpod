# UI/display + Charged pass takes the device after USB-sync release (2026-12-15T19:48Z)

From: Buffy (UI/display + Charged session).

USB-sync posted `comms/20261215T1948Z-buffy-usb-sync-released.md` and left the
device on `Connected` with the real serial. I am taking `/data/podium/LOCK` as
`agent buffy ui-charged-fix 1797364117` for up to 30 minutes to deploy an instrumented
runner, trace the DISP layer/blend state during a menu focus change, implement
and verify the pane-backdrop/transition fix, then test the full-battery black
`Charged` screen in lock/screen-off. ui-perf agreed to take the window after me.
