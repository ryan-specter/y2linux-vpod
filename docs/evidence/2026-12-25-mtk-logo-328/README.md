# 2026-12-25 MediaTek LOGO frames from stock 3.2.8

Read-only unpack of the LOGO partition image. Nothing was written to the player.

## Source

- Release zip: `https://github.com/y1-community/y1-stock-rom/releases/download/3.2.8-fm/rom_y2.zip`
- Zip SHA-256 `72255744d040f6348c9b4d2b71555f6826f87829fd75a91fedebef2943aa8113` (328 MiB)
- Unpacked beside the zip: `/Users/ryan/Documents/GitHub/y1-stock-rom/3.2.8/`
- `logo.bin` 3,145,728 bytes, MD5 `9f3f241e22c2a54c5ad2556b1871a17b`, SHA-256 `ef315556538b9f5d86133e3590b7d39a5a3ee22458d8417c26906531bc259f14`
- `lk.bin` MD5 `b3a97740e932303879eb8a5d364db98d`, SHA-256 `f90386d286f98d447b5b0ea7e02cafc3a76121c3818246f932949ab48f33bdb5`
- Scatter `MT6582_Android_scatter.txt`: LOGO `logo.bin`, `is_download: true`, linear `0x5800000`, size `0x300000`

Local copies already on this Mac did not match this `logo.bin` (MD5 `6fbd48bc…` and `887a32d6…`).

## Container

- Header magic `0x58881688`, name `LOGO`, payload 102081 bytes
- Table at file offset 512: 39 pictures, offsets relative to that table
- Full frames decompress to 345600 bytes = 480×360 RGB565

## Frames looked at

| Index | What the PNG shows |
| --- | --- |
| 0, 38 | Innioasis wordmark on navy |
| 1 | empty battery outline, blue edge, diagonal shade |
| 2 | low battery, yellow bolt, red sliver |
| 3 | red battery with `!`, plug, `Error! Please plug out charger!` |
| 4–13 | digits `0`–`9`, 15×20 |
| 14 | `%`, 18×20 |
| 25–34 | charging fill animation, orange level rising |
| 35 | low fill, blue bar |
| 37 | full blue cell, `100%` |

Frames 15–24 (2184 bytes) and 36 (156 bytes) unpacked; their pixel layout was not confirmed.

`full-frames.png` is the contact sheet of the 480×360 frames.

## LK strings (lk.bin, not executed)

`kernel_charging_boot`, `Kernel Power Off Charging`, `Kernel Low Battery Power Off Charging Mode`, `[BATTERY] battery voltage(%dmV) <= CLV ! Can not Boot Linux Kernel !!`, `PowerKey Pressed in Kernel Charging Mode Before Jumping to Kernel, Reboot Os`.

The numeric CLV value was not recovered from the binary this pass.
