# Dual-Device UI Benchmark Report

- **Timestamp (UTC):** `2026-12-15T03:15:10Z`
- **Classic Serial:** `000A2700137F2820`
- **Y2 Serial:** `000A27DEADBEEF01`
- **Classic ROI (`W:H:X:Y`):** `480:296:42:244`
- **Y2 ROI (`W:H:X:Y`):** `390:266:600:240`

## Video Transition & Cadence Metrics (30 fps Mac Camera)

| Scenario | Classic Latency (ms) | Y2 Latency (ms) | Classic Trans (ms) | Y2 Trans (ms) | Classic Active FPS | Y2 Active FPS | Classic Flashes | Y2 Flashes |
|---|---|---|---|---|---|---|---|---|
| wake-and-about | 733.3 | 1300.0 | 933.3 | 1766.7 | 17.1 | 10.8 | 0 | 0 |
| menu-transitions | 800.0 | 900.0 | 300.0 | 800.0 | 23.3 | 18.8 | 0 | 0 |
| menu-transitions-extras | 733.3 | 366.7 | 666.7 | 1466.7 | 12.0 | 8.9 | 0 | 0 |
| list-scroll | 400.0 | 3500.0 | 2266.7 | 33.3 | 7.1 | 30.0 | 0 | 0 |
| cover-flow | n/a | n/a | n/a | n/a | 0.0 | 0.0 | 0 | 0 |
| music-eq-sfx | 1166.7 | n/a | 2133.3 | n/a | 6.6 | 0.0 | 0 | 0 |
| photos-slideshow | 1500.0 | 200.0 | 100.0 | 3066.7 | 30.0 | 10.1 | 0 | 0 |

## Scenario Outcomes & Panel-Shot White-Backplane Checks

### `wake-and-about` (`observed`)
- Checkpoint `settings`: panel=`panels/wake-and-about-settings.png` white_frac=`0.0407` flash=`False` tear=`False`
- Checkpoint `about`: panel=`panels/wake-and-about-about.png` white_frac=`0.6736` flash=`True` tear=`True`
- Checkpoint `cfw_info`: panel=`panels/wake-and-about-cfw-info.png` white_frac=`0.0407` flash=`False` tear=`False`
- Checkpoint `usb_debug`: panel=`panels/wake-and-about-usb-debug.png` white_frac=`0.0182` flash=`False` tear=`False`

### `menu-transitions` (`observed`)
- Checkpoint `music`: panel=`panels/menu-transitions-music.png` white_frac=`0.0182` flash=`False` tear=`False`
- Checkpoint `artists`: panel=`panels/menu-transitions-artists.png` white_frac=`0.0182` flash=`False` tear=`False`
- Checkpoint `extras`: panel=`panels/menu-transitions-extras.png` white_frac=`0.0107` flash=`False` tear=`False`
- Checkpoint `clock`: panel=`panels/menu-transitions-clock.png` white_frac=`0.0079` flash=`False` tear=`False`

### `list-scroll` (`observed`)
- Checkpoint `down`: panel=`panels/list-scroll-down.png` white_frac=`0.615` flash=`True` tear=`False`
- Checkpoint `up`: panel=`panels/list-scroll-up.png` white_frac=`0.8595` flash=`True` tear=`True`

### `cover-flow` (`not-observed`)
- Note: No Music on at least one unit for Cover Flow carousel

### `music-eq-sfx` (`observed`)
- Checkpoint `now_playing`: panel=`panels/music-eq-sfx-now-playing.png` white_frac=`0.0186` flash=`False` tear=`False`
- Checkpoint `clicker`: panel=`panels/music-eq-sfx-clicker.png` white_frac=`0.0045` flash=`False` tear=`False`
- Audio mic check rc=2 (`audio-music-eq-sfx`)

### `video-playback` (`not-observed`)
- Note: Videos empty on at least one device: {'classic': True, 'y2': False}
- Checkpoint `videos`: panel=`panels/video-playback-empty.png` white_frac=`0.9182` flash=`True` tear=`False`

### `photos-slideshow` (`observed`)
- Checkpoint `slideshow`: panel=`panels/photos-slideshow-slideshow.png` white_frac=`0.0` flash=`False` tear=`False`

### `gameplay` (`not-observed`)
- Note: Extras > Games missing/empty on at least one device: {'classic': False, 'y2': True}
- Checkpoint `games`: panel=`panels/gameplay-empty.png` white_frac=`0.7345` flash=`True` tear=`True`

### `status-transitions` (`observed`)
- Checkpoint `awake_home`: panel=`panels/status-transitions-awake-home.png` white_frac=`0.0107` flash=`False` tear=`False`

## Y2 `runner.log` & `emulator.log` Counters (End of Run)

- `presents`: `None` (before: `5`)
- `last_st`: ``
- `last_time`: ``
- `emulator`: `present: frames=120 gpu=0 avg_latency_us=12919 avg_cpu_us=5688`
- `emulator`: `present: frames=240 gpu=0 avg_latency_us=13261 avg_cpu_us=5685`
- `emulator`: `present: totals frames=256 gpu=0 avg_latency_us=13148 avg_cpu_us=5678`
- `emulator`: `panel: 480x360 stride 1920 bpp 32`
- `emulator`: `gpu: CPU scaler default; PODIUM_GPU=1 selects the Lima presenter`
- `emulator`: `present: frames=120 gpu=0 avg_latency_us=13935 avg_cpu_us=5657`
- `emulator`: `present: frames=240 gpu=0 avg_latency_us=13645 avg_cpu_us=5675`
- `emulator`: `present: frames=360 gpu=0 avg_latency_us=13700 avg_cpu_us=5694`
- `emulator`: `present: frames=480 gpu=0 avg_latency_us=13420 avg_cpu_us=5683`
- `emulator`: `present: frames=600 gpu=0 avg_latency_us=13393 avg_cpu_us=5680`
