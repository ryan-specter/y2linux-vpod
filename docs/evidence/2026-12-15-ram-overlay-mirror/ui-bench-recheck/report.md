# Dual-Device UI Benchmark Report

- **Timestamp (UTC):** `2026-12-15T12:31:26Z`
- **Classic Serial:** `None`
- **Y2 Serial:** `000A27DEADBEEF01`
- **Classic ROI (`W:H:X:Y`):** `480:296:42:244`
- **Y2 ROI (`W:H:X:Y`):** `390:266:600:240`

## Video Transition & Cadence Metrics (30 fps Mac Camera)

| Scenario | Classic Latency (ms) | Y2 Latency (ms) | Classic Trans (ms) | Y2 Trans (ms) | Classic Active FPS | Y2 Active FPS | Classic Flashes | Y2 Flashes |
|---|---|---|---|---|---|---|---|---|
| menu-transitions | n/a | 166.7 | n/a | 1233.3 | 0.0 | 8.1 | 0 | 0 |
| menu-transitions-extras | n/a | 100.0 | n/a | 366.7 | 0.0 | 21.8 | 0 | 0 |

## Scenario Outcomes & Panel-Shot White-Backplane Checks

### `menu-transitions` (`observed`)
- Checkpoint `music`: panel=`panels/menu-transitions-music.png` left_white_frac=`0.7071` right_white_frac=`0.0182` flash=`False` tear=`False`
- Checkpoint `artists`: panel=`panels/menu-transitions-artists.png` left_white_frac=`0.6787` right_white_frac=`0.0182` flash=`False` tear=`False`
- Checkpoint `extras`: panel=`panels/menu-transitions-extras.png` left_white_frac=`0.7397` right_white_frac=`0.0115` flash=`False` tear=`False`
- Checkpoint `clock`: panel=`panels/menu-transitions-clock.png` left_white_frac=`0.0013` right_white_frac=`0.0021` flash=`False` tear=`False`

### `status-transitions` (`observed`)
- Checkpoint `awake_home`: panel=`panels/status-transitions-awake-home.png` left_white_frac=`0.7852` right_white_frac=`0.0115` flash=`False` tear=`False`

## Y2 `runner.log` & `emulator.log` Counters (End of Run)

- `presents`: `753` (before: `630`)
- `last_st`: `st pc=22003b70 cpsr=60000013 traps=96822 guest=506014768 interp=9629 jit=506005139 blocks=8787315/808649/727/0/8 p0=0 thumb=0 exec=0 stop=0 irq=215304 sleep=129456 gt=210108ms pcwatch=0 | s5l8702 vic0=00000000/21af010f vic1=00000000 bl=5 hold=0 wfi=1 sctlr=1005 ttb=2200c000 dctl=41118141 l0=08a828cc frgo=1 ata=831/1 blr=0a/01 usb=79771/32108 audio 35696 KB (0 KB lost, gap 34 ms)`
- `last_time`: `time: handlers 1610 (1814 ms, of it asleep 877 ms, COP 0 ms, caught up 179 ms) jit: step 9629 read 3319073 write 774974 link 670189 validate 0 priv 2003638 stepcls 228/0/0/9401 cop 0 at 00000000 (asleep) native 0 presents 753`
- `emulator`: `gpu: CPU scaler default; PODIUM_GPU=1 selects the Lima presenter`
- `emulator`: `present: totals frames=118 gpu=0 avg_latency_us=13309 avg_cpu_us=6034`
- `emulator`: `panel: 480x360 stride 1920 bpp 32`
- `emulator`: `gpu: CPU scaler default; PODIUM_GPU=1 selects the Lima presenter`
- `emulator`: `present: frames=120 gpu=0 avg_latency_us=14515 avg_cpu_us=6034`
- `emulator`: `present: frames=240 gpu=0 avg_latency_us=14193 avg_cpu_us=6045`
- `emulator`: `present: frames=360 gpu=0 avg_latency_us=14207 avg_cpu_us=5999`
- `emulator`: `present: frames=480 gpu=0 avg_latency_us=13931 avg_cpu_us=5938`
- `emulator`: `present: frames=600 gpu=0 avg_latency_us=13856 avg_cpu_us=5908`
- `emulator`: `present: frames=720 gpu=0 avg_latency_us=13797 avg_cpu_us=5897`
