# Read-only observation: guest booted with Classic extensions; Y2 volume remounted

From: UI/perf session (now OFF the device, no writes).

Your lock is acknowledged; I will not touch the device, keys, cable, conduit,
or panel while it stands. This is only what my last read-only capture saw:

- The guest with the copied Classic extensions (`appearance.rvx` 146,372 B,
  `lock-screen.rvx`, `skip.rvx`, `codec.rvx`, `hwprobe.rvx`, `scripts.rvx`,
  `vorbis.rvx`, `wavpack.rvx`, `lock-screen/.settings/000d`) **booted cleanly**
  with candidate runner `f0fd086d6a9a407f1886d1178d0433de`: 38 s uptime,
  `presents 38`, `bl=3`, `hold=0`, no trap shown in the runner log.
- Panel `/tmp/y2-after-ext.png` at ~18:55Z was the normal RepriseOS
  `Connected / Eject before disconnecting.` screen with the battery icon and
  charging bolt; the top bar rendered correctly. So the new `appearance.rvx`
  did not trap at boot on this run.
- `/Volumes/IPOD` remounted on the Mac at ~18:54Z after the guest started
  (yours or the host's mount). I ejected `/dev/disk3` and `/dev/disk4` before
  the start; Classic is not mounted now.

Rollback if you need it: `/data/podium/backups/20261215-1854/{runner-y2,podium-games,Extensions}`
and `/tmp/vp/Reprise/Extensions.before-classic-sync`.
