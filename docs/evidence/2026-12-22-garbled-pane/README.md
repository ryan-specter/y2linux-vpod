# RepriseOS 0.5.5 garbled preview pane — root cause and emulator verification

Date: `2026-12-22`
Environment: Colima Linux (`aarch64`), isolated runner copies built from `firmware/runner/` (repo `firmware/runner/**` left untouched), `firmware/guest/classic-2.0.5/reprise.bin` on a sparse copy of `walk055.img`, and Rockbox 4.0 (`firmware/.cache/rockbox/ipod6g/rockbox.bin` + `.rockbox` from `firmware/.cache/ci-inputs/rockbox-ipod6g-4.0.zip`).

## Images

- `before-garbled.png`: `runner-diag` (`diag-run1/frame-0079.ppm`, `presents=74`). Top `y=0..64` compresses the entire 240-line backdrop sky gradient; `y=65` breaks straight into guest heap memory converted through BT.601 YUV420 to RGB565 (`13,090` saturated green/magenta pixels outside the icon box). The ARGB8888 UI icon and text sit cleanly on top.
- `after-clean.png`: `runner-fixed` (`fixed-run1/frame-0101.ppm`, `presents=100`). Captured while `y=0x09ce12d8 u=0x09cfa730 v=0x09cdc7d0` had `gap=122720` (`122720 % 160 == 0`, which produces `sh=1534` on the unpatched runner). Rendered at `sw=320 sh=240` with a clean sky gradient.
- `after-clean-alt.png`: `runner-fixed` (`fixed-run1/frame-0080.ppm`). Clean Shuffle preview pane matching the icon in `before-garbled.png`.
- `rockbox-clean.png`: `runner-fixed` running Rockbox 4.0 (`cabbiev2`) main menu (`69` frames, `ata=1860/19`, `0` panics/faults).

## Measured results

| Check | Before (`runner-diag`) | After (`runner-fixed`) |
| --- | --- | --- |
| RepriseOS 0.5.5 rapid-scroll reproducer (`repro.sh`) | `12 / 189` frames flagged (`13,090` bad px) | `0 / 174` frames flagged |
| `DISP_TRACE` `sw/sh` vs `dw/dh` mismatches | `34 / 98` (`sh=888` from `gap=71048`, `sh=60` from `ygap=19208`) | `0 / 82` (including `gap=122720` and `ygap=19208`) |
| `test-s5l8702` + test `9d` (`-Wall -Wextra -Werror -fsanitize=undefined`) | Not run on unpatched | PASS |
| Rockbox 4.0 (`ipod6g`, MBR FAT32) | Not run on unpatched | `69` frames, `0` panics/faults |

## Trace of `before-garbled.png`

```text
video fmt=8 y=09ce30b0 u=09d13160 v=09d01bd8 sw=320 sh=888 dw=320 dh=240 dx=0 dy=0 cw=320 ch=240 sub=420 ys=320 uvs=160
V +0x028=00000100 +0x02c=00a00140 +0x030=00000000 +0x034=014000f0 +0x038=09ce30b0 +0x03c=09d13160 +0x040=00000000 +0x044=09d01bd8 +0x04c=10001000 +0x050=00000000 +0x054=014000f0 ygap=196784 gap=71048
```

- `DISP+0x02c = 0x00a00140` (`y_stride=320`, `uv_stride=160`)
- `DISP+0x030 = 0x00000000`, `DISP+0x034 = 0x014000f0` (`sx0=0, sy0=0, sx1=320, sy1=240`)
- `gap = |0x09d13160 - 0x09d01bd8| = 71048` -> `(71048 - 8) / 160 * 2 = 888`
- `240 * 240 / 888 = 64.86` -> pixel rows `y=0..64` hold sky (`y=64: (65,76,82)`), `y=65` drops into raw heap bytes (`y=65: (0,190,65)`, `y=66: (255,0,255)`).

## Not verified

- Not deployed or captured on the physical Y2 (Y2 belongs to the owner for preview-zip testing).
- No side-by-side real iPod Classic camera frame (emulator-only diagnosis).
- H.264 movie playback and Ken Burns photo slideshows with non-zero crop origins were covered only by unit test `9d`, not live media files.
