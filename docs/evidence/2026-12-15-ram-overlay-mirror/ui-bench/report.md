# Dual-Device UI Benchmark Report

- **Timestamp (UTC):** `2026-12-15T11:52:16Z`
- **Classic Serial:** `None`
- **Y2 Serial:** `000A27DEADBEEF01`
- **Classic ROI (`W:H:X:Y`):** `480:296:42:244`
- **Y2 ROI (`W:H:X:Y`):** `390:266:600:240`

## Video Transition & Cadence Metrics (30 fps Mac Camera)

| Scenario | Classic Latency (ms) | Y2 Latency (ms) | Classic Trans (ms) | Y2 Trans (ms) | Classic Active FPS | Y2 Active FPS | Classic Flashes | Y2 Flashes |
|---|---|---|---|---|---|---|---|---|
| menu-transitions | 433.3 | 200.0 | 33.3 | 1200.0 | 30.0 | 5.0 | 0 | 0 |
| menu-transitions-extras | n/a | 33.3 | n/a | 400.0 | 0.0 | 20.0 | 0 | 0 |

## Scenario Outcomes & Panel-Shot White-Backplane Checks

### `menu-transitions` (`observed`)
- Checkpoint `music`: panel=`panels/menu-transitions-music.png` left_white_frac=`0.7071` right_white_frac=`0.0182` flash=`False` tear=`False`
- Checkpoint `artists`: panel=`panels/menu-transitions-artists.png` left_white_frac=`0.6787` right_white_frac=`0.0182` flash=`False` tear=`False`
- Checkpoint `extras`: panel=`panels/menu-transitions-extras.png` left_white_frac=`0.7397` right_white_frac=`0.0115` flash=`False` tear=`False`
- Checkpoint `clock`: panel=`panels/menu-transitions-clock.png` left_white_frac=`0.0014` right_white_frac=`0.0025` flash=`False` tear=`False`

### `status-transitions` (`observed`)
- Checkpoint `awake_home`: panel=`panels/status-transitions-awake-home.png` left_white_frac=`0.7852` right_white_frac=`0.0115` flash=`False` tear=`False`

## Y2 `runner.log` & `emulator.log` Counters (End of Run)

- `presents`: `1318` (before: `1192`)
- `last_st`: `st pc=22003b70 cpsr=60000013 traps=160618 guest=866175296 interp=241 jit=866175055 blocks=15101759/948864/807/0/8 p0=0 thumb=0 exec=0 stop=0 irq=486159 sleep=328579 gt=480288ms pcwatch=0 | s5l8702 vic0=00000000/21af010f vic1=00000000 bl=3 hold=0 wfi=1 sctlr=1005 ttb=2200c000 dctl=41118141 l0=0a0716c0 frgo=1 ata=2937/38 blr=06/01 usb=449138/218867 audio 26200 KB (0 KB lost, gap 29 ms)`
- `last_time`: `time: handlers 711 (1920 ms, of it asleep 1198 ms, COP 0 ms, caught up 82 ms) jit: step 241 read 7783385 write 1851921 link 786606 validate 0 priv 3970896 stepcls 210/0/0/31 cop 0 at 00000000 (asleep) native 0 presents 1318`
- `emulator`: `present: frames=240 gpu=0 avg_latency_us=15027 avg_cpu_us=7174`
- `emulator`: `present: frames=360 gpu=0 avg_latency_us=14948 avg_cpu_us=7064`
- `emulator`: `present: frames=480 gpu=0 avg_latency_us=15025 avg_cpu_us=7033`
- `emulator`: `present: frames=600 gpu=0 avg_latency_us=14858 avg_cpu_us=6926`
- `emulator`: `present: frames=720 gpu=0 avg_latency_us=14648 avg_cpu_us=6735`
- `emulator`: `present: frames=840 gpu=0 avg_latency_us=14408 avg_cpu_us=6589`
- `emulator`: `present: frames=960 gpu=0 avg_latency_us=14174 avg_cpu_us=6478`
- `emulator`: `present: frames=1080 gpu=0 avg_latency_us=14052 avg_cpu_us=6393`
- `emulator`: `present: frames=1200 gpu=0 avg_latency_us=13988 avg_cpu_us=6323`
- `emulator`: `present: frames=1320 gpu=0 avg_latency_us=13884 avg_cpu_us=6268`
