# The retail guest reads real image data on the production machine

2026-12-10, host only, nothing deployed. `VPOD_STORE_DUMP=1` added in
`firmware/runner/s5l8702.c` (opt-in, default run unchanged), at the one place a
DMA transfer becomes a disk access.

Measured, one run (902 lines):

```
rd lba 187488 nsec 64 after  eb 58 90 6d 6b 66 73 2e   (FAT32 boot sector)
rd lba 504    nsec 64 after  7b 7b 7e 7e 20 20 2f 2d   (firmware partition)
rd lba 568/576/600/648/672/888/920/928/1056            (directory walk)
rd lba 0      nsec 8 and 64  after  00 00 00 00 00 00 00 00
```

**Withdrawn for this machine:** "the image device returns an unfilled page and
issues no device read". That is a property of the duplicate model removed by
`e007cfb`, not of the retail firmware. The production machine performs the read
and the bytes are non-zero.

**Also measured:** `VPOD_ATA_TRACE` (PIO) prints zero lines while the machine
reports `ata=451/0`, which is `ata_dma_reads/ata_dma_writes`; this guest uses DMA
only.

**Open:** `lba 0` returns zeros before and after both reads; the guest continues
past it to LBA 504, so it is not the refusal, but it is the next thing to name
from bytes. The run stops at the 900 M instruction budget, short of the
application stage.
