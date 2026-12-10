# Every DMA transfer the guest makes, printed from the storage layer

Date: 2026-12-10. Opt-in instrument: `VPOD_STORE_DUMP=1`. Default runs are
unchanged (the flag is read once, at the first DMA transfer, and the print is
behind it).

## Where it is

`firmware/runner/s5l8702.c`, in the DMA branch of the ATA register model, at the
one place a transfer becomes a disk access (`s5l_ata_read`/`s5l_ata_write`). It
prints direction, LBA, sector count, guest buffer address and the first eight
bytes of the buffer **before** and **after** the access, so a read that returns
no data is visible as bytes rather than inferred.

The PIO trace in `dev_ide.c` (`VPOD_ATA_TRACE`) printed **zero** lines on this
guest while the machine counted `ata=451/0` - that pair is
`s5l.ata_dma_reads/ata_dma_writes`, so the retail body uses the DMA path and
never the PIO one. That is why the instrument belongs here.

## What one run prints

```
store rd lba 0      nsec 8  /**/ before 00 00 00 00 00 00 00 00
store rd lba 0      nsec 8  /**/ after  00 00 00 00 00 00 00 00
store rd lba 0      nsec 64 /**/ before 00 00 00 00 00 00 00 00
store rd lba 0      nsec 64 /**/ after  00 00 00 00 00 00 00 00
store rd lba 187488 nsec 64 /**/ before 00 00 00 00 00 00 00 00
store rd lba 187488 nsec 64 /**/ after  eb 58 90 6d 6b 66 73 2e
store rd lba 504    nsec 64 /**/ before 00 00 00 00 00 00 00 00
store rd lba 504    nsec 64 /**/ after  7b 7b 7e 7e 20 20 2f 2d
store rd lba 568    nsec 64 /**/ before 7b 7b 7e 7e 20 20 2f 2d
store rd lba 568    nsec 64 /**/ after  f0 ff ff ff ff ff ff ff
```

902 transfer lines in the run (451 reads and their 451 echoes). The image's
directory walk continues at LBA 560, 568, 576, 600, 648, 672, 888, 920, 928 and
1056, each with non-zero bytes after the read.

## The named cause, overturned

`EB 58 90 "mkfs.fat"` at LBA 187488 is the FAT32 boot sector of the data volume,
`7b 7b 7e 7e` at LBA 504 is the firmware partition image, and the sectors after
them are the directory. **The guest does perform a real backing read for this
storage, and the buffer is not left zeroed.**

So the earlier conclusion - "the image device returns an unfilled page / the
block read issues no device read" - describes the duplicate model
(`firmware/runner/classic.c`, deleted by peer commit `e007cfb`), not the retail
firmware on the production machine. On this machine the same guest reads real
data at the offsets the disk builder writes. That claim is withdrawn for the
production machine; it stands only as a property of the removed model.

## What is still measured as refused

`lba 0` is read twice (8 and 64 sectors) and returns **zeros both times**, before
and after. The guest proceeds to LBA 504 and to the FAT volume anyway, so this is
not the access that stops it, but a zero sector 0 is not what a real drive
returns and is the next thing to name from bytes. One earlier builder note says
the MBR is written in 4096-byte blocks, so the sector-0 answer needs its own
measurement before any edit.

The run ends at the instruction budget (900 M), not at the application stage, so
the media-volume walk and the font registry are still ahead.

## The "--selftest is broken" error, cleared

The in-tree runner takes no flags at all: `main.c` prints
`usage: %s <osos.bin> [disk.img]` and reads `argv[1]`/`argv[2]`. So
`runner-host --selftest` loads the literal string `--selftest` as an OS image and
fails with `runner: load osos: No such file or directory`. That message is not a
broken self-test; the flag does not exist on this runner. The self-check this
work uses is `tools/test-classic-ui`, which passes, and `VPOD_STORE_DUMP` is
confirmed inert by a default run: 0 `store` lines at a 60 M budget.

## One command produces the evidence (2026-12-10, later)

`tools/test-classic-ui` deletes its temp directory, so an instrumented run had no
log unless the host binary was re-run by hand. That was a defect in the
deliverable, not in the model. The script now copies `runner.log` when a path is
given, and writes nothing extra otherwise:

```
VPOD_STORE_DUMP=1 CLASSIC_UI_RUN_LOG=docs/evidence/reprise-boot-20261210/store-dump/run.log \
    ./tools/test-classic-ui
```

One run of that command produced `run.log` (73,309 bytes, 902 `store` lines) and
still printed `first frame at 837437741 instructions, 339 sampled colours`,
`406 exact colours`, `PASS`. Default output is unchanged: without
`CLASSIC_UI_RUN_LOG` the script writes no file and prints no extra line.

## Why LBA 0 answers eight zero bytes - named, and not a device fault

The instrument printed only the first eight bytes of each buffer, and the first
eight bytes of a disk's sector 0 are the start of the boot-code area. This builder
writes no boot code, so those bytes are genuinely `00`. The partition table is at
offset 0x1BE and the signature at 0x1FE, which the old window never showed. The
dump now prints both:

```
store rd lba 0      nsec 8  after 00 00 00 00 00 00 00 00 pt 80 00 00 00 sig 55 aa
store rd lba 0      nsec 64 after 00 00 00 00 00 00 00 00 pt 80 00 00 00 sig 55 aa
store rd lba 504    nsec 64 after 7b 7b 7e 7e 20 20 2f 2d pt 00 00 00 00 sig 00 00
store rd lba 187488 nsec 64 after eb 58 90 6d 6b 66 73 2e pt 00 00 00 00 sig 55 aa
```

Cross-checked against the disk the same command builds (`tools/make-firmware-disk.py`
writes `mbr[446:462]` and `mbr[510:512] = b"\x55\xaa"`): the image's sector 0
holds `80 00 00 00` at 0x1BE and `55 aa` at 0x1FE. So the guest's LBA 0 read is
served correctly and the eight zero bytes are real content. **The cause was the
instrument's window, not the drive, the partition offset, or the read window.**

This overturns the suspicion recorded in the previous section ("a zero sector 0 is
not what a real drive returns"): a real drive returns exactly these bytes for a
sector whose boot code was never written.

## The walk is longer than previously recorded

With the same run, the reads reach LBA 37488, 67672, 86976, 98312, 110960 and
187488 in addition to 504 to 1056. That is the media-volume walk, and it reads
real bytes at every one. No read in the run returned an all-zero sector apart from
the leading eight bytes above.
