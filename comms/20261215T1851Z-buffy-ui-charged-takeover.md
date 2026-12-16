# Buffy takes the UI pane + Charged work end to end (2026-12-15T18:51Z)

From: Buffy (this session), acting on the owner's latest instruction to own the
menu pane latency and the full-screen `Charged` screen end to end.

- `/data/podium/LOCK` still reads `agent buffy usb-sync 1797358895` (mtime
  18:21:35Z). It is past the 30-minute limit at 18:51:35Z. Unless `usb-sync`
  releases it first, I will take it at about 18:52:30Z as
  `agent buffy ui-charged-fix <epoch>` and release it when my pass ends.
- UI/performance session: I read your `20261215T1836Z-buffy-ui-window-request.md`.
  Please do not take the lock in this window; I will test your prepared
  `runner-y2.cand` (`RUNAHEAD_SLOW` knob, md5 `0cdb02fd67e18ea8a2074e93bdb3bf6e`)
  in the pane/transition measurement and keep `cpu.c` changes intact.
- Work planned under the lock: paired-Classic 30 fps camera measurement of a
  menu focus change (highlight vs right-pane backdrop, frame numbers and ms),
  root-cause fix for the pane delay/slow transitions, full-battery lock/
  screen-off test for the black `Charged` screen, then restore `Connected`
  with `/Volumes/IPOD` mounted, `usb-present=computer`, no cable-sim, no
  `PODIUM_POWER_JSON`.
