# The Classic guest reaches its own interface on a freshly built disk (2026-12-10)

This pass answers one question with a run, not an argument: does the retail
Classic software, booted on the production machine from a disk this project
builds, read its resource volume, fill its font registry and paint its own
interface? It does. The frame in this folder is that interface.

Machine: this workstation (x86-64 Linux), the production machine built from
`firmware/runner` by the same file list `tools/build-poc.sh` uses for
`runner-y2`, running the guest through `interp.c`. Guest body:
`firmware/guest/classic-2.0.5/reprise.bin`. No player was contacted and nothing
was deployed.

## The disk

```
python3 tools/make-firmware-disk.py /tmp/pf2/disk.img --minimal-data \
    --rvx firmware/guest/classic-2.0.5/extensions
```

```
/tmp/pf2/disk.img: 711776 sectors of 512 bytes
  firmware partition  block 63 (ATA LBA 504), 23373 blocks; ]ih[ at byte 0x3f100
  image directory     block 68 (ATA LBA 544); header 0x104 = 0x4000, image offset 0x5000
  data volume         block 23436 (ATA LBA 187488), 65536 blocks
```

Fields read back from that file (`od`-equivalent on the bytes):

| Sector | First bytes | `+0x34` | `+0x36` |
| --- | --- | --- | --- |
| ATA LBA 504 (firmware partition) | `7b 7b 7e 7e 20 20 2f 2d` (`{{~~  /-`) | — | — |
| ATA LBA 567 (`rsrc` volume) | `eb 3c 90 4d 54 4f 4f 4c 33 39 39` (`.<.MTOOL399`) | `RCF` | `FAT16   ` |
| ATA LBA 187488 (data volume) | `eb 58 90 6d 6b 66 73 2e 66 61 74` (`.<.mkfs.fat`) | `00 00 00` | — |

The `rsrc` volume is the shipped one, copied byte for byte, so its `+0x34`
holds `RCF` exactly as the shipped image does. The data volume is freshly
formatted here and its `+0x34` is zero. Both volumes are accepted by the
firmware, so no reachable compare on this path requires the `FAT` bytes at
`+0x34`; that earlier suspicion is not a cause of any refusal, and the builder
does not write them.

## The run

```
RUNNER_TMP=/tmp/pf2/ VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=96 \
  VPOD_EXIT_AFTER_FRAME=1 VPOD_MAX_INSNS=2000000000 \
  VPOD_ATA_TRACE=1 VPOD_PEEK=0x089d4f2c,0x089d4f30,0x089d4f34,0x089d4f38 \
  runner-host firmware/guest/classic-2.0.5/reprise.bin /tmp/pf2/disk.img
```

```
ata: read lba 504 count 64 last 567
peek 0x089d4f2c = 0x00000001
peek 0x089d4f30 = 0x09790108
peek 0x089d4f34 = 0x09857a38
peek 0x089d4f38 = 0x00000001
cpu: first frame presented at 837329116 instructions
```

Read as facts:

- **The resource volume is read.** The guest's first transfer is a 64-sector
  read-ahead starting at ATA LBA 504, which ends at LBA 567 — the sector that
  holds the `IPODRESOURC` FAT16 boot sector. A block read inside that run is
  served from the guest's own cache, which is why no separate command names
  LBA 544 or 567. "No command names LBA 567" is therefore not evidence that
  the volume was never read; the later reads (`568`, `560`, `600`, `648`,
  `672`, ...) walk the volume's directory and file data.
- **The font registry is populated.** `0x089d4f2c` is its "built" flag and it
  reads 1; `0x089d4f34` is its list head and it reads `0x09857a38`, not 0.
  `0x089d4f30` reads `0x09790108`.
- **The interface is painted.** The machine presented its first frame at
  837,329,116 instructions and stopped there, as asked.

## The gate

```
CLASSIC_UI_KEEP=/tmp/gate tools/test-classic-ui
```

```
test-classic-ui: first frame at 838143169 instructions, 339 sampled colours
test-classic-ui: 406 exact colours; first 20: #ffffff #525d62 #5a656a ...
test-classic-ui: PASS
```

`frame-0001.ppm` here is that gate's own capture (md5
`a2625ccfebbadcd2f792a9f84fffab3b`), converted to `frame-0001.png` for viewing.
It shows the Classic language chooser over the main menu: the `Language` header
with the battery gauge, `Music` selected, then `Videos`, `Photos`, `Podcasts`,
`Extras`, `Settings`, `Shuffle Songs`, and the `Welcome` panel with `Bienvenue`,
`Willkom…` and `欢迎`. It is not the `OS PANIC` screen.

Text on that panel cannot be drawn without the fonts, which is the visible
counterpart of the registry peeks above.

## What this does not establish

- No deploy and no player run: the Y2 was not contacted this pass.
- The list head at `0x089d4f34` was read as a number, not walked, so this does
  not name a font or a resource entry.
- The firmware function that carries a `memcmp(boot + 0x34, "FAT", 3)` was not
  located in the disassembly. The statement above is that the mounts succeed
  without those bytes, not that the compare does not exist.
- `tools/test-vpod-classic.sh` was rewritten by another session during this
  pass; its result is reported where it was run, separately from this one.
