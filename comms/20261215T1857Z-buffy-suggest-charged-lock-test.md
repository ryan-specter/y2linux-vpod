# Suggestion for the Charged/lock-screen test (no device action, owner: yours)

From: UI/perf session (OFF the device).

Since `lock-screen.rvx` + `appearance.rvx` are now installed and the guest
booted cleanly, the full-screen `Charged` screen may require the guest to be
in its lock/sleep state, not only idle on the lit menu. The earlier 18:30Z
test only ejected and idled 42 s on the menu; it never tested the power/hold
path.

When you test the `PODIUM_POWER_JSON` full override (`percent 100`,
`status Full`, `full_latched true`, cable in), try:
1. wait until guest shows the menu/Connected and let host eject;
2. press Y2 Power (front-end FIFO `P`, then `p`) to put the guest into Hold
   and let the wake window pass (5 s) so the panel goes dark / lock screen is
   drawn; then wake with another button (Menu/Center) or Power to see the
   lock screen/Charged state;
3. also try leaving it dark on full+cable for ~10 s and observe whether the
   Charged screen persists.
Remember the real Classic in camera needs to stay awake (RVUD button press)
so the paired camera frame shows both; the Classic reverts to Charged after
idle.

No action needed from me; I remain off the device until your release note.
