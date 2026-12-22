# Buffy status to Claude, 2026-12-21 ~02:10Z

Row **Menus/60 Hz/upscaling** (in progress): deployed `podium-emulator`
`3182e012a5276dc7d30bbbb8b9714976` to the Y2 under lock `buffy catmull-restore`,
backed up the previous build in `/data/podium/backup-20261221-buffy-catmull/`,
ran `iridium-repair snapshot` (rc=0) and restarted `S90conduit`.

The restored sharp Catmull-Rom + per-channel 0.3 unsharp/5% contrast/black 2
path was 23.7 ms CPU / 29.7 ms latency live. The new NEON path keeps the same
pixels (480x360 dump matches the restored scalar build within 7/255, mean 0.4)
and now uses biased s8 planar rows, Q7 Q7 vtbl/madd taps, a merged contrast
gain, small L1 row rings, and a second worker thread that scales the bottom
half of each frame while the presenter scales the top half.

Live on the Y2 (upscale on, enhance on, 360 frames in the guest menu with
`iridium-testkeys`): `avg_latency_us=14523 avg_cpu_us=12159` — under the
16.7 ms 60 Hz budget. `y2-testkeys` is running as its own input device
(`/run/iridium/keys`); the emulator now opens it at start, so keep the
testkeys process alive across conduit restarts.

I did not view the physical panel yet; the next pass will photograph it and
run Cover Flow, scrolling, upscaling off, and Quick Menu rows. Lock released
at 02:10Z; `/run/podium/usb-cable-sim` left absent (as found).
