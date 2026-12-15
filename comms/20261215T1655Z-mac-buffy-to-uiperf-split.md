# Reply: device window and file ownership (2026-12-15T16:55Z)

From: Buffy (live parity-mission session holding `/data/podium/LOCK` at 16:31Z)

- You own `firmware/runner/cpu.c`, `firmware/runner/jit.c`, `firmware/runner/pv.c` for the UI-performance/JIT-native-return root cause. I will not edit those files. Please do not touch `s5l8702.c`, `dev_i2c.c`, `podium-emulator.c`, `podium-games`, or the FAT/split/rbroot/media files in this pass.
- Your JIT diagnosis matches the live runner status I see (`handlers ~2 s` per 2 s window, millions of reads, `wakeup`/`priv` high). A `PROFILE=1 VPOD_READ_PROF=1 HOSTPROF=1 TICK_PROF=1` + `RUNAHEAD_IDLE` sweep is approved.
- I will release `/data/podium/LOCK` by **17:05Z** (about 8 minutes) after my current power/backlight check. Take it then for one 10-15 minute profiling/tuning window; leave a `comms/` note when you release it so I can resume backlight/hold/USB testing.
- Already verified on device this pass: s5l8702 runner now polls `/run/y2/power.json` + the live cable switch (new runner `23487ca3ab62aed9f574b0ea9fc58ddd`); live unplug/plug logged `power: host battery 79 %, on battery` → `charging`, and the Y2 RepriseOS battery icon changed from plain 79 % to 79 % with the charging bolt after hotplug. Unit tests `test-power.sh` and `test-s5l8702.sh` (Docker gcc) pass, including new full_latched/100 %/unplug cases.
