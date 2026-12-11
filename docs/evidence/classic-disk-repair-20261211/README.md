# The boot panic, repaired on the guest disk, and the frame it produces

The guest disk the player boots (`/media/sd/.vpod/classic-disk.img`, the same
layout as `firmware/.cache/classic/classic-disk.img`) names no firmware image.
RepriseOS mounts resource volume 4 (the fonts) from the firmware partition the
disk's own MBR names, so that mount fails, the font registry stays empty, the
`Helv` lookup returns NULL, and the guest data-aborts through that null object at
PC `0x0817B444` - the `OS PANIC / DATA ABORT` screen.

| file | md5 | what |
| --- | --- | --- |
| `booting.png` | `c8b7d3e64f28f07a3ee50dda574d33ed` | the first frame the production machine presents on the repaired image |

## The command, and the numbers it printed

```
$ tools/classic-disk-repair firmware/.cache/classic/classic-disk.img --check
disk        firmware/.cache/classic/classic-disk.img, 364204032 bytes, 88917 blocks
data volume block 23381 (byte 95768576), 524288 sectors from its own boot sector
firmware    .../Firmware-38.9.0.5, 95735808 bytes, block 1 (byte 4096)
entry 1     type 0x3f start 1 size 23373
entry 0     type 0x0c start 23381 size 65536
needs repair: run tools/classic-disk-repair firmware/.cache/classic/classic-disk.img
rc=1

$ cp firmware/.cache/classic/classic-disk.img /tmp/fix2.img
$ tools/classic-disk-repair /tmp/fix2.img
repaired: firmware at block 1, volume at block 23381, volume bytes unchanged (76d86f5af19472b8)

$ tools/classic-disk-repair /tmp/fix2.img
ok: the disk already names a firmware image and the volume
```

Before the repair the table read `entry 0 type 0x0c start 16510 size 72406`,
`entry 1 type 0x3f start 63 size 16384`, and the block the OS reads for the
firmware (`63 * 4096 = 258048`) held `0xbc030008` filler rather than the `]ih[`
header at `+0x100` that `find_image` (`0x806ec1c`) requires.

## The boot, on the production machine

```
$ RUNNER_TMP=/tmp/fix2a/ VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=96 \
    VPOD_EXIT_AFTER_FRAME=1 VPOD_MAX_INSNS=2000000000 \
    VPOD_PEEK=0x089d4f2c,0x089d4f34 \
    runner-host firmware/guest/classic-2.0.5/reprise.bin /tmp/fix2.img
stop: first frame presented, VPOD_EXIT_AFTER_FRAME at 834048096 instructions
peek 0x089d4f2c = 0x00000001
peek 0x089d4f34 = 0x09857a18
frame-capture: 1 frames, 320x240, 406 exact colours
```

`0x089d4f2c` is the font registry's built flag and `0x089d4f34` its list head:
`1` and `0x09857a18` is a populated registry, where the panicking disk ended with
`1` and `0`. The captured frame is the Classic language chooser over the main
menu (`Language`, `Music`, `Videos`, `Photos`, `Podcasts`, `Extras`, `Settings`,
`Shuffle Songs`, `Welcome`/`Bienvenue`/`Willkom...`), drawn with the fonts the
resource volume supplies - not the `OS PANIC` screen.

## Not verified

- Nothing ran on the player: `10.42.0.1` answers ping and refuses port 22. The
  repair has not touched `/media/sd/.vpod/classic-disk.img`.
- The frame is the first presented one; the menus were not navigated and the
  library's tracks were not listed on the repaired image.
- The data volume is byte-identical after the repair (its sha256 is checked by
  the tool), but no run walked its files.
