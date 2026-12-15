# Dual-Device UI Benchmark Report

- **Timestamp (UTC):** `2026-12-15T03:31:39Z`
- **Classic Serial:** `000A2700137F2820`
- **Y2 Serial:** `000A27DEADBEEF01`
- **Classic ROI (`W:H:X:Y`):** `480:296:42:244`
- **Y2 ROI (`W:H:X:Y`):** `390:266:600:240`

## Video Transition & Cadence Metrics (30 fps Mac Camera)

| Scenario | Classic Latency (ms) | Y2 Latency (ms) | Classic Trans (ms) | Y2 Trans (ms) | Classic Active FPS | Y2 Active FPS | Classic Flashes | Y2 Flashes |
|---|---|---|---|---|---|---|---|---|
| wake-and-about | 600.0 | 1800.0 | 1566.7 | 33.3 | 3.8 | 30.0 | 0 | 0 |
| menu-transitions | 333.3 | 66.7 | 1633.3 | 566.7 | 2.4 | 3.5 | 0 | 0 |
| menu-transitions-extras | 400.0 | 66.7 | 100.0 | 366.7 | 20.0 | 10.9 | 0 | 0 |
| list-scroll | 300.0 | 133.3 | 2233.3 | 2466.7 | 3.6 | 2.8 | 0 | 0 |
| cover-flow | 500.0 | 166.7 | 33.3 | 366.7 | 30.0 | 10.9 | 0 | 0 |
| music-eq-sfx | 733.3 | n/a | 2300.0 | n/a | 2.6 | 0.0 | 0 | 0 |
| video-playback | n/a | 0.0 | n/a | 400.0 | 0.0 | 10.0 | 0 | 0 |

## Scenario Outcomes & Panel-Shot White-Backplane Checks

### `wake-and-about` (`observed`)
- Checkpoint `settings`: panel=`panels/wake-and-about-settings.png` white_frac=`0.0407` flash=`False` tear=`False`
- Checkpoint `about`: panel=`panels/wake-and-about-about.png` white_frac=`0.0045` flash=`False` tear=`False`
- Checkpoint `cfw_info`: panel=`panels/wake-and-about-cfw-info.png` white_frac=`0.0038` flash=`False` tear=`False`
- Checkpoint `usb_debug`: panel=`panels/wake-and-about-usb-debug.png` white_frac=`0.7154` flash=`True` tear=`True`

### `menu-transitions` (`observed`)
- Checkpoint `music`: panel=`panels/menu-transitions-music.png` white_frac=`0.0182` flash=`False` tear=`False`
- Checkpoint `artists`: panel=`panels/menu-transitions-artists.png` white_frac=`0.0188` flash=`False` tear=`False`
- Checkpoint `extras`: panel=`panels/menu-transitions-extras.png` white_frac=`0.0153` flash=`False` tear=`False`
- Checkpoint `clock`: panel=`panels/menu-transitions-clock.png` white_frac=`0.0182` flash=`False` tear=`False`

### `list-scroll` (`observed`)
- Checkpoint `down`: panel=`panels/list-scroll-down.png` white_frac=`0.0056` flash=`False` tear=`False`
- Checkpoint `up`: panel=`panels/list-scroll-up.png` white_frac=`0.0041` flash=`False` tear=`False`

### `cover-flow` (`not-observed`)
- Note: No Music on at least one unit for Cover Flow carousel

### `music-eq-sfx` (`observed`)
- Checkpoint `now_playing`: panel=`panels/music-eq-sfx-now-playing.png` white_frac=`0.0197` flash=`False` tear=`False`
- Checkpoint `clicker`: panel=`panels/music-eq-sfx-clicker.png` white_frac=`0.9372` flash=`True` tear=`False`
- Audio mic check rc=2 (`audio-music-eq-sfx`)

### `video-playback` (`observed`)
- Checkpoint `playing`: panel=`panels/video-playback-playing.png` white_frac=`0.0197` flash=`False` tear=`False`

### `photos-slideshow` (`not-observed`)
- Note: Photos empty on at least one device: {'classic': False, 'y2': True}
- Checkpoint `photos`: panel=`panels/photos-slideshow-empty.png` white_frac=`0.0107` flash=`False` tear=`False`

### `gameplay` (`not-observed`)
- Note: Extras > Games missing/empty on at least one device: {'classic': False, 'y2': False}
- Checkpoint `games`: panel=`panels/gameplay-empty.png` white_frac=`0.5509` flash=`True` tear=`True`

### `status-transitions` (`observed`)
- Checkpoint `awake_home`: panel=`panels/status-transitions-awake-home.png` white_frac=`0.0407` flash=`False` tear=`False`

## Y2 `runner.log` & `emulator.log` Counters (End of Run)

- `presents`: `None` (before: `2`)
- `last_st`: ``
- `last_time`: ``
- `emulator`: `gpu: CPU scaler default; PODIUM_GPU=1 selects the Lima presenter`
- `emulator`: `present: frames=120 gpu=0 avg_latency_us=13883 avg_cpu_us=5854`
- `emulator`: `present: frames=240 gpu=0 avg_latency_us=13613 avg_cpu_us=5888`
- `emulator`: `present: frames=360 gpu=0 avg_latency_us=13630 avg_cpu_us=5880`
- `emulator`: `present: frames=480 gpu=0 avg_latency_us=13541 avg_cpu_us=5921`
- `emulator`: `present: frames=600 gpu=0 avg_latency_us=13485 avg_cpu_us=5936`
- `emulator`: `present: frames=720 gpu=0 avg_latency_us=13563 avg_cpu_us=5917`
- `emulator`: `present: frames=840 gpu=0 avg_latency_us=13597 avg_cpu_us=5908`
- `emulator`: `present: frames=960 gpu=0 avg_latency_us=13515 avg_cpu_us=5895`
- `emulator`: `present: frames=1080 gpu=0 avg_latency_us=13508 avg_cpu_us=5884`
