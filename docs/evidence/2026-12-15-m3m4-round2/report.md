# Dual-Device UI Benchmark Report

- **Timestamp (UTC):** `2026-12-15T03:45:16Z`
- **Classic Serial:** `000A2700137F2820`
- **Y2 Serial:** `000A27DEADBEEF01`
- **Classic ROI (`W:H:X:Y`):** `480:296:42:244`
- **Y2 ROI (`W:H:X:Y`):** `390:266:600:240`

## Video Transition & Cadence Metrics (30 fps Mac Camera)

| Scenario | Classic Latency (ms) | Y2 Latency (ms) | Classic Trans (ms) | Y2 Trans (ms) | Classic Active FPS | Y2 Active FPS | Classic Flashes | Y2 Flashes |
|---|---|---|---|---|---|---|---|---|
| wake-and-about | n/a | 1300.0 | n/a | 300.0 | 0.0 | 10.0 | 0 | 0 |
| menu-transitions | n/a | 133.3 | n/a | 333.3 | 0.0 | 27.0 | 0 | 0 |
| menu-transitions-extras | n/a | 33.3 | n/a | 300.0 | 0.0 | 23.3 | 0 | 0 |
| list-scroll | n/a | 33.3 | n/a | 1733.3 | 0.0 | 8.7 | 0 | 0 |
| cover-flow | n/a | 100.0 | n/a | 300.0 | 0.0 | 23.3 | 0 | 0 |
| music-eq-sfx | n/a | n/a | n/a | n/a | 0.0 | 0.0 | 0 | 0 |
| video-playback | n/a | 0.0 | n/a | 200.0 | 0.0 | 10.0 | 0 | 1 |
| photos-slideshow | 366.7 | 333.3 | 233.3 | 333.3 | 17.1 | 27.0 | 0 | 0 |

## Scenario Outcomes & Panel-Shot White-Backplane Checks

### `wake-and-about` (`observed`)
- Checkpoint `settings`: panel=`panels/wake-and-about-settings.png` white_frac=`0.0407` flash=`False` tear=`False`
- Checkpoint `about`: panel=`panels/wake-and-about-about.png` white_frac=`0.0045` flash=`False` tear=`False`
- Checkpoint `cfw_info`: panel=`panels/wake-and-about-cfw-info.png` white_frac=`0.0035` flash=`False` tear=`False`
- Checkpoint `usb_debug`: panel=`panels/wake-and-about-usb-debug.png` white_frac=`0.0182` flash=`False` tear=`False`

### `menu-transitions` (`observed`)
- Checkpoint `music`: panel=`panels/menu-transitions-music.png` white_frac=`0.0182` flash=`False` tear=`False`
- Checkpoint `artists`: panel=`panels/menu-transitions-artists.png` white_frac=`0.0155` flash=`False` tear=`False`
- Checkpoint `extras`: panel=`panels/menu-transitions-extras.png` white_frac=`0.0153` flash=`False` tear=`False`
- Checkpoint `clock`: panel=`panels/menu-transitions-clock.png` white_frac=`0.0182` flash=`False` tear=`False`

### `list-scroll` (`observed`)
- Checkpoint `down`: panel=`panels/list-scroll-down.png` white_frac=`0.003` flash=`False` tear=`False`
- Checkpoint `up`: panel=`panels/list-scroll-up.png` white_frac=`0.0035` flash=`False` tear=`False`

### `cover-flow` (`not-observed`)
- Note: No Music on at least one unit for Cover Flow carousel

### `music-eq-sfx` (`observed`)
- Checkpoint `now_playing`: panel=`panels/music-eq-sfx-now-playing.png` white_frac=`0.0197` flash=`False` tear=`False`
- Checkpoint `clicker`: panel=`panels/music-eq-sfx-clicker.png` white_frac=`0.0098` flash=`False` tear=`False`
- Audio mic check rc=2 (`audio-music-eq-sfx`)

### `video-playback` (`observed`)
- Checkpoint `playing`: panel=`panels/video-playback-playing.png` white_frac=`0.0197` flash=`False` tear=`False`

### `photos-slideshow` (`observed`)
- Checkpoint `slideshow`: panel=`panels/photos-slideshow-slideshow.png` white_frac=`0.0078` flash=`False` tear=`False`

### `gameplay` (`not-observed`)
- Note: Extras > Games missing/empty on at least one device: {'classic': False, 'y2': True}
- Checkpoint `games`: panel=`panels/gameplay-empty.png` white_frac=`0.8974` flash=`True` tear=`True`

### `status-transitions` (`observed`)
- Checkpoint `awake_home`: panel=`panels/status-transitions-awake-home.png` white_frac=`0.0107` flash=`False` tear=`False`

## Y2 `runner.log` & `emulator.log` Counters (End of Run)

- `presents`: `1053` (before: `2`)
- `last_st`: `st pc=22003b70 cpsr=60000013 traps=146938 guest=753608800 interp=254 jit=753608546 blocks=13698017/1535744/1312/0/12 p0=0 thumb=0 exec=0 stop=0 irq=316399 sleep=188572 gt=306139ms pcwatch=0 | s5l8702 vic0=00000000/21af010f vic1=00000000 bl=3 hold=0 wfi=1 sctlr=1005 ttb=2200c000 dctl=41118141 l0=0a071698 frgo=1 ata=1299/466 blr=06/01 usb=140935/58661 audio 51992 KB (0 KB lost, gap 29 ms)`
- `last_time`: `time: handlers 1085 (1904 ms, of it asleep 976 ms, COP 0 ms, caught up 143 ms) jit: step 254 read 4905646 write 1150071 link 1260096 validate 0 priv 3108284 stepcls 215/0/0/39 cop 0 at 00000000 (asleep) native 0 presents 1053`
- `emulator`: `panel: 480x360 stride 1920 bpp 32`
- `emulator`: `gpu: CPU scaler default; PODIUM_GPU=1 selects the Lima presenter`
- `emulator`: `present: frames=120 gpu=0 avg_latency_us=13479 avg_cpu_us=5771`
- `emulator`: `present: frames=240 gpu=0 avg_latency_us=13458 avg_cpu_us=5827`
- `emulator`: `present: frames=360 gpu=0 avg_latency_us=13691 avg_cpu_us=5819`
- `emulator`: `present: frames=480 gpu=0 avg_latency_us=13735 avg_cpu_us=5877`
- `emulator`: `present: frames=600 gpu=0 avg_latency_us=13697 avg_cpu_us=5922`
- `emulator`: `present: frames=720 gpu=0 avg_latency_us=13687 avg_cpu_us=5895`
- `emulator`: `present: frames=840 gpu=0 avg_latency_us=13601 avg_cpu_us=5885`
- `emulator`: `present: frames=960 gpu=0 avg_latency_us=13605 avg_cpu_us=5878`
