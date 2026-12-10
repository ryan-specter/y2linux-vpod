# Host runs with a real firmware directory block, 2026-12-10

Logs in this folder, both from the host runner (`/tmp/vcw4`, guest `reprise.body`
loaded flat at 0x08000000 with `--bootinfo`):

| file | md5 | disk | what changed |
| --- | --- | --- | --- |
| `e1.log` | `38feec6e3ab9e91dd05a1270034fed2c` | `disk-e.img` | first 32 KiB is the real `]ih[` header and directory from `Firmware-38.9.0.5`; `rsrc` entry points at the real FAT16 `IPODRESOURC` volume at LBA 65600 |
| `f1.log` | `68dba0e1cb5663e2316abfff520a7b8c` | `disk-f.img` | same, with `rsrc` devOffset changed to `0x00040000` |

## What moved

The stock disk (no directory) makes the guest read LBA **131576**. With the
directory block in place the same guest reads LBA **1311232**:

```
e1.log:  ata: command 20 lba 0        (x5)
         ata: command 20 lba 1311232  (x2)
         panel 3 commands, 8 pixel writes
         peek 0x089d4f2c = 0x00000001   <- font registry still empty
```

Changing `rsrc`'s devOffset to `0x00040000` did **not** change the address
(`f1.log` reads 1311232 again), so 1311232 does not come from that field. It
comes from something else in the 32 KiB block.

## Caveat that matters

`sector 0` is the MBR, so the `]ih[` magic at offset 0x100 is gone in both
images (the header dump at 0x100..0x130 is zeros). The directory at 0x5000 did
survive, and that alone changed the read. The next experiment is to keep the
`]ih[` header intact — place the directory block after the MBR sector — and then
vary one directory field at a time to solve for the address the parse computes.

## Rebuild

`python3 tools/make-firmware-disk.py /tmp/disk-e.img` reproduces `disk-e.img`
(385,908,736 bytes) from the two cached images. The images themselves are not
committed: they are binary and large.
