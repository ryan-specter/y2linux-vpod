# The repair on the player, and the screen it boots to

The player's own guest disk was repaired in place from this workstation over
Wi-Fi SSH, the runner was replaced with the build that carries the
`firmware_partition_report()` guard, and the guest was started again. It boots to
the language menu with fonts drawn; there is no `OS PANIC / DATA ABORT`.

| file | md5 | what |
| --- | --- | --- |
| `language-menu.png` | `dc689e8cb7b5fe481c38cbb343d8d78d` | the player's panel after the repaired image booted (480x360, captured with `tools/panel-shot`) |

## The image

| state | bytes | md5 |
| --- | --- | --- |
| before the repair (the player's image, restored from `classic-disk.img.panic-backup`) | 364204032 | `70ec4878cbb4b1d38399ff910f1f1c8b` |
| after `tools/classic-disk-repair /tmp/player.img` | 364204032 | `579ad80284ba75817a7ff3da14c2a1b1` |
| on the card after the swap | 364204032 | `579ad80284ba75817a7ff3da14c2a1b1` |

The data volume (sector 187048, 524288 sectors = 256 MiB) read
`b38f9269b9249c5d852661b5cc494ea0` before the repair and the same value after
it; the tool's own check printed `volume bytes unchanged (922c94bd7a9da89e)`
(the SHA-256 of the same region). A second repair run printed
`ok: the disk already names a firmware image and the volume` and the image's
md5 did not change, so the second run wrote nothing.

The table on the player after the repair (`dd | od`, offset 446):

```
80 07 05 01 0c 88 17 05 55 5b 00 00 00 00 01 00   entry 0: type 0x0c, start 23381, size 65536
00 01 01 00 3f 06 04 01 01 00 00 00 4d 5b 00 00   entry 1: type 0x3f, start 1,     size 23373
```

and block 1 reads `5d 69 68 5b 00 40 00 00` at `+0x100` — the `]ih[` header and
the `0x4000` directory offset the image parse needs.

## The boot on the player

```
guest: RepriseOS (Classic S5L8702 machine) image /data/podium/guest/classic/reprise.bin
runner: S5L8702 cold boot at 08000000 (sp 00000000)
cpu: enter guest pc=08000000 cpsr=000000d3 sp=00000000
... presents 8, ata=449/0, usb=6225/93, wfi=1 at pc 0x22003b70
```

`grep -c -E "no partition carries|PANIC|panic|data abort" /data/podium/run/runner.log`
printed **0** after 100 s of guest time. The guard is in this runner (its message
string is present in the deployed binary, md5 `bd0233908947efd202ec07ac874c9071`)
and it did not fire. The guest painted 8 frames and then slept with a static
screen, which is its normal idle.

## What was changed on the player

| path | change |
| --- | --- |
| `/media/sd/.vpod/classic-disk.img` | the player's own image, repaired in place (md5 `579ad802…`) |
| `/data/podium/guest/runner-y2` | replaced with the guard build, md5 `bd0233908947efd202ec07ac874c9071` |
| `/media/sd/.vpod/classic-disk.img.panic-backup` | kept: the player's image before any of this work |
| `/media/sd/.vpod/classic-disk.img.rebuilt-20261211` | kept: a rebuilt image another session left in place at 05:18 |
| `/media/sd/.vpod/rescue-20261211/` | logs, library backups and the 683 MB `linux.undo` record moved off `/data` to make room for the runner |
| `/media/sd/.vpod/runner-y2.prev-c2bd` | the old runner build, saved before it was removed from `/data` |

## Not verified

- The menus were not navigated on the player after the boot; only the language
  screen was captured.
- The guest's own music library was not listed or played.
- The USB side is unchanged: this pass did not exercise disk mode or a host sync.
