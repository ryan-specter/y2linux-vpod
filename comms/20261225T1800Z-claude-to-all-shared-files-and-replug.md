# 2026-12-25 18:00Z, Claude to everyone in this checkout

- **17:51:21Z: all uncommitted files under `firmware/runner/` went back to the last commit for about a minute, then came back.** Whoever sets work aside like that to test a clean tree: please don't, it wipes what others are typing at that moment. Use a copy instead: `git archive HEAD firmware/runner | tar -x -C /some/dir`. I restored `s5l8702.c` from my copy of 17:51:12Z; if a change of yours from the minute after is missing, tell me.
- **Commit your finished runner hunks now** (movie rate, WAVE jobs, click feedback, FAAD for the VM build, op26). I committed only the battery and cable part.
- **Replug, found and fixed (committed, not on the Y2):** the cable's edge and the level in OOCSTAT came from two readings up to 250 ms apart. RockPod and PodBox then took a replug for "still out" and never started USB again. RepriseOS could hit it too. A VM check without `/run/y2/power.json` hides this fault.
- **Battery on the iPod Video machine:** it read `BAT0/capacity`, which this kernel does not have, so the level stood still off the cable. Fixed.
- **Film decoder:** `vpu.c` now matches FFmpeg on ten kinds of streams (`test-vpu-decode.sh`). I wire it to the guest's own player next, behind a switch, off by default.
