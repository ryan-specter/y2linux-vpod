# Dual-Device UI Benchmark Report

- **Timestamp (UTC):** `2026-12-15T04:20:44Z`
- **Classic Serial:** `000A2700137F2820`
- **Y2 Serial:** `000A27DEADBEEF01`
- **Classic ROI (`W:H:X:Y`):** `480:296:42:244`
- **Y2 ROI (`W:H:X:Y`):** `390:266:600:240`

## Video Transition & Cadence Metrics (30 fps Mac Camera)

| Scenario | Classic Latency (ms) | Y2 Latency (ms) | Classic Trans (ms) | Y2 Trans (ms) | Classic Active FPS | Y2 Active FPS | Classic Flashes | Y2 Flashes |
|---|---|---|---|---|---|---|---|---|
| wake-and-about | 700.0 | 1300.0 | 1400.0 | 1066.7 | 8.6 | 15.0 | 0 | 0 |
| menu-transitions | 600.0 | 33.3 | 2066.7 | 1533.3 | 6.8 | 13.7 | 0 | 1 |
| menu-transitions-extras | 633.3 | 300.0 | 2533.3 | 900.0 | 5.5 | 16.7 | 0 | 0 |
| list-scroll | 400.0 | 433.3 | 3666.7 | 2600.0 | 4.1 | 1.9 | 0 | 0 |
| cover-flow | n/a | 166.7 | n/a | 433.3 | 0.0 | 11.5 | 0 | 0 |
| music-eq-sfx | 1433.3 | n/a | 3266.7 | n/a | 5.5 | 0.0 | 0 | 0 |
| photos-slideshow | 566.7 | 400.0 | 2633.3 | 1200.0 | 8.7 | 8.3 | 0 | 0 |
| gameplay | 500.0 | 966.7 | 233.3 | 3466.7 | 30.0 | 0.9 | 0 | 0 |

## Scenario Outcomes & Panel-Shot White-Backplane Checks

### `wake-and-about` (`observed`)
- Checkpoint `settings`: panel=`panels/wake-and-about-settings.png` white_frac=`0.0039` flash=`False` tear=`False`
- Checkpoint `about`: panel=`panels/wake-and-about-about.png` white_frac=`0.0045` flash=`False` tear=`False`
- Checkpoint `cfw_info`: panel=`panels/wake-and-about-cfw-info.png` white_frac=`0.9372` flash=`True` tear=`False`
- Checkpoint `usb_debug`: panel=`panels/wake-and-about-usb-debug.png` white_frac=`0.0056` flash=`False` tear=`False`

### `menu-transitions` (`observed`)
- Checkpoint `music`: panel=`panels/menu-transitions-music.png` white_frac=`0.0186` flash=`False` tear=`False`
- Checkpoint `artists`: panel=`panels/menu-transitions-artists.png` white_frac=`0.0182` flash=`False` tear=`False`
- Checkpoint `extras`: panel=`panels/menu-transitions-extras.png` white_frac=`0.0035` flash=`False` tear=`False`
- Checkpoint `clock`: panel=`panels/menu-transitions-clock.png` white_frac=`0.0067` flash=`False` tear=`False`

### `list-scroll` (`observed`)
- Checkpoint `down`: panel=`panels/list-scroll-down.png` white_frac=`0.0056` flash=`False` tear=`False`
- Checkpoint `up`: panel=`panels/list-scroll-up.png` white_frac=`0.0041` flash=`False` tear=`False`

### `cover-flow` (`not-observed`)
- Note: No Music on at least one unit for Cover Flow carousel

### `music-eq-sfx` (`observed`)
- Checkpoint `now_playing`: panel=`panels/music-eq-sfx-now-playing.png` white_frac=`0.0186` flash=`False` tear=`False`
- Checkpoint `eq`: panel=`panels/music-eq-sfx-eq.png` white_frac=`0.0029` flash=`False` tear=`False`
- Checkpoint `clicker`: panel=`panels/music-eq-sfx-clicker.png` white_frac=`0.0098` flash=`False` tear=`False`
- Audio mic check rc=2 (`audio-music-eq-sfx`)

### `video-playback` (`not-observed`)
- Note: Videos empty on at least one device: {'classic': False, 'y2': False}
- Checkpoint `videos`: panel=`panels/video-playback-empty.png` white_frac=`0.0086` flash=`False` tear=`False`

### `photos-slideshow` (`observed`)
- Checkpoint `slideshow`: panel=`panels/photos-slideshow-slideshow.png` white_frac=`0.0` flash=`False` tear=`False`

### `gameplay` (`observed`)
- Checkpoint `game`: panel=`panels/gameplay-game.png` white_frac=`0.0` flash=`False` tear=`False`

### `status-transitions` (`observed`)
- Checkpoint `awake_home`: panel=`panels/status-transitions-awake-home.png` white_frac=`0.0107` flash=`False` tear=`False`

## Y2 `runner.log` & `emulator.log` Counters (End of Run)

- `presents`: `9142` (before: `7466`)
- `last_st`: `st pc=22003b70 cpsr=60000013 traps=1122608 guest=6356970624 interp=1765 jit=6356968859 blocks=110623651/9860026/7231/0/14 p0=0 thumb=0 exec=0 stop=0 irq=2495343 sleep=1559749 gt=2431078ms pcwatch=0 | s5l8702 vic0=00000000/21af010f vic1=00000000 bl=13 hold=0 wfi=1 sctlr=1005 ttb=2200c000 dctl=41118141 l0=0a071698 frgo=1 ata=2400/466 blr=19/01 usb=1023939/412532 audio 418060 KB (56 KB lost, gap 26 ms)`
- `last_time`: `time: handlers 809 (1941 ms, of it asleep 1203 ms, COP 0 ms, caught up 110 ms) jit: step 1765 read 38428374 write 8608337 link 8149822 validate 0 priv 25238998 stepcls 1445/0/0/320 cop 0 at 00000000 (asleep) native 0 presents 9142`
- `emulator`: `present: frames=8040 gpu=0 avg_latency_us=13514 avg_cpu_us=5817`
- `emulator`: `present: frames=8160 gpu=0 avg_latency_us=13516 avg_cpu_us=5817`
- `emulator`: `present: frames=8280 gpu=0 avg_latency_us=13516 avg_cpu_us=5815`
- `emulator`: `present: frames=8400 gpu=0 avg_latency_us=13518 avg_cpu_us=5814`
- `emulator`: `present: frames=8520 gpu=0 avg_latency_us=13513 avg_cpu_us=5813`
- `emulator`: `present: frames=8640 gpu=0 avg_latency_us=13521 avg_cpu_us=5812`
- `emulator`: `present: frames=8760 gpu=0 avg_latency_us=13523 avg_cpu_us=5812`
- `emulator`: `present: frames=8880 gpu=0 avg_latency_us=13519 avg_cpu_us=5814`
- `emulator`: `present: frames=9000 gpu=0 avg_latency_us=13525 avg_cpu_us=5814`
- `emulator`: `present: frames=9120 gpu=0 avg_latency_us=13524 avg_cpu_us=5813`
