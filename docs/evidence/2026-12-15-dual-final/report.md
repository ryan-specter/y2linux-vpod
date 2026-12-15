# Dual-Device UI Benchmark Report

- **Timestamp (UTC):** `2026-12-15T04:47:03Z`
- **Classic Serial:** `000A2700137F2820`
- **Y2 Serial:** `000A27DEADBEEF01`
- **Classic ROI (`W:H:X:Y`):** `480:296:42:244`
- **Y2 ROI (`W:H:X:Y`):** `390:266:600:240`

## Video Transition & Cadence Metrics (30 fps Mac Camera)

| Scenario | Classic Latency (ms) | Y2 Latency (ms) | Classic Trans (ms) | Y2 Trans (ms) | Classic Active FPS | Y2 Active FPS | Classic Flashes | Y2 Flashes |
|---|---|---|---|---|---|---|---|---|
| wake-and-about | 66.7 | 833.3 | 1066.7 | 700.0 | 8.4 | 8.6 | 0 | 0 |
| menu-transitions | 166.7 | 166.7 | 1033.3 | 300.0 | 7.7 | 26.7 | 0 | 0 |
| menu-transitions-extras | 133.3 | 33.3 | 1300.0 | 1366.7 | 8.5 | 9.5 | 0 | 0 |
| list-scroll | 66.7 | 100.0 | 1466.7 | 1000.0 | 13.0 | 6.0 | 0 | 0 |
| cover-flow | n/a | 0.0 | n/a | 266.7 | 0.0 | 26.2 | 0 | 0 |
| music-eq-sfx | 600.0 | n/a | 1400.0 | n/a | 7.1 | 0.0 | 0 | 0 |

## Scenario Outcomes & Panel-Shot White-Backplane Checks

### `wake-and-about` (`observed`)
- Checkpoint `settings`: panel=`panels/wake-and-about-settings.png` left_white_frac=`0.7117` right_white_frac=`0.0407` flash=`False` tear=`False`
- Checkpoint `about`: panel=`panels/wake-and-about-about.png` left_white_frac=`0.0106` right_white_frac=`0.0045` flash=`False` tear=`False`
- Checkpoint `cfw_info`: panel=`panels/wake-and-about-cfw-info.png` left_white_frac=`0.7752` right_white_frac=`0.9372` flash=`False` tear=`False`
- Checkpoint `usb_debug`: panel=`panels/wake-and-about-usb-debug.png` left_white_frac=`0.8674` right_white_frac=`0.0056` flash=`False` tear=`False`

### `menu-transitions` (`observed`)
- Checkpoint `music`: panel=`panels/menu-transitions-music.png` left_white_frac=`0.7071` right_white_frac=`0.0182` flash=`False` tear=`False`
- Checkpoint `artists`: panel=`panels/menu-transitions-artists.png` left_white_frac=`0.6787` right_white_frac=`0.0182` flash=`False` tear=`False`
- Checkpoint `extras`: panel=`panels/menu-transitions-extras.png` left_white_frac=`0.7397` right_white_frac=`0.0107` flash=`False` tear=`False`
- Checkpoint `clock`: panel=`panels/menu-transitions-clock.png` left_white_frac=`0.0056` right_white_frac=`0.0077` flash=`False` tear=`False`

### `list-scroll` (`observed`)
- Checkpoint `down`: panel=`panels/list-scroll-down.png` left_white_frac=`0.7171` right_white_frac=`0.0056` flash=`False` tear=`False`
- Checkpoint `up`: panel=`panels/list-scroll-up.png` left_white_frac=`0.6927` right_white_frac=`0.0041` flash=`False` tear=`False`

### `cover-flow` (`not-observed`)
- Note: No Music on at least one unit for Cover Flow carousel

### `music-eq-sfx` (`partial-eq-clicker-only`)
- Checkpoint `eq`: panel=`panels/music-eq-sfx-eq.png` left_white_frac=`0.6288` right_white_frac=`0.0026` flash=`False` tear=`False`
- Checkpoint `clicker`: panel=`panels/music-eq-sfx-clicker.png` left_white_frac=`0.7434` right_white_frac=`0.0098` flash=`False` tear=`False`
- Audio mic check rc=2 (`audio-music-eq-sfx-sfx`)

### `video-playback` (`not-observed`)
- Note: Videos empty on at least one device: {'classic': False, 'y2': False}
- Checkpoint `videos`: panel=`panels/video-playback-empty.png` left_white_frac=`0.7658` right_white_frac=`0.0086` flash=`False` tear=`False`

### `photos-slideshow` (`not-observed`)
- Note: Photos empty on at least one device: {'classic': True, 'y2': False}
- Checkpoint `photos`: panel=`panels/photos-slideshow-empty.png` left_white_frac=`0.7896` right_white_frac=`0.0153` flash=`False` tear=`False`

### `gameplay` (`not-observed`)
- Note: Extras > Games missing/empty on at least one device: {'classic': True, 'y2': False}
- Checkpoint `games`: panel=`panels/gameplay-empty.png` left_white_frac=`0.7911` right_white_frac=`0.0407` flash=`False` tear=`False`

### `status-transitions` (`observed`)
- Checkpoint `awake_home`: panel=`panels/status-transitions-awake-home.png` left_white_frac=`0.7911` right_white_frac=`0.0407` flash=`False` tear=`False`

## Y2 `runner.log` & `emulator.log` Counters (End of Run)

- `presents`: `2147` (before: `445`)
- `last_st`: `st pc=22003b70 cpsr=60000013 traps=257692 guest=1355831445 interp=343 jit=1355831102 blocks=24131565/2140824/1727/0/8 p0=0 thumb=0 exec=0 stop=0 irq=590368 sleep=369072 gt=578261ms pcwatch=0 | s5l8702 vic0=00000000/21af010f vic1=00000000 bl=3 hold=0 wfi=1 sctlr=1005 ttb=2200c000 dctl=41118141 l0=08a828cc frgo=1 ata=1304/466 blr=06/01 usb=231348/93047 audio 98876 KB (0 KB lost, gap 27 ms)`
- `last_time`: `time: handlers 448 (1984 ms, of it asleep 1254 ms, COP 0 ms, caught up 56 ms) jit: step 343 read 9107732 write 2082331 link 1768721 validate 0 priv 5698996 stepcls 304/0/0/39 cop 0 at 00000000 (asleep) native 0 presents 2147`
- `emulator`: `present: frames=960 gpu=0 avg_latency_us=13402 avg_cpu_us=5889`
- `emulator`: `present: frames=1080 gpu=0 avg_latency_us=13478 avg_cpu_us=5894`
- `emulator`: `present: frames=1200 gpu=0 avg_latency_us=13469 avg_cpu_us=5883`
- `emulator`: `present: frames=1320 gpu=0 avg_latency_us=13444 avg_cpu_us=5874`
- `emulator`: `present: frames=1440 gpu=0 avg_latency_us=13494 avg_cpu_us=5867`
- `emulator`: `present: frames=1560 gpu=0 avg_latency_us=13528 avg_cpu_us=5866`
- `emulator`: `present: frames=1680 gpu=0 avg_latency_us=13522 avg_cpu_us=5881`
- `emulator`: `present: frames=1800 gpu=0 avg_latency_us=13510 avg_cpu_us=5890`
- `emulator`: `present: frames=1920 gpu=0 avg_latency_us=13532 avg_cpu_us=5907`
- `emulator`: `present: frames=2040 gpu=0 avg_latency_us=13566 avg_cpu_us=5899`
