# Player storage images taken before any write, 2026-12-10

The guest can erase the drive when it rejects what it finds at LBA 0, so the
regions it has ever read or written were copied off the player before any run.

Command, on the workstation, over Wi-Fi SSH (`root@192.168.1.83`):

```sh
ssh -i firmware/.cache/y2-key root@192.168.1.83 'dd if=/dev/mmcblk1p2 bs=512 count=2048' \
    > /tmp/y2-storage-image/p2-sectors-0-2047.bin
ssh -i firmware/.cache/y2-key root@192.168.1.83 'dd if=/dev/mmcblk1p2 bs=512 skip=131000 count=3000' \
    > /tmp/y2-storage-image/p2-sectors-131000-133999.bin
```

| File | Bytes | md5 |
| --- | --- | --- |
| `p2-sectors-0-2047.bin` (sectors 0..2047) | 1,048,576 | `c43ddf2c15721773591dea783522edf3` |
| `p2-sectors-131000-133999.bin` (sectors 131000..133999) | 1,536,000 | `1ec4b71680cd7ac5ed4ca8a24b66d69b` |

The drive is `/dev/mmcblk1p2`, 103,594,065,920 bytes (96.5 GiB):
`blockdev --getsize64 /dev/mmcblk1p2` printed that number on the same session.

## What these images cover, and what they do not

- They cover every sector this guest has read or written in any measured run:
  the header it reads at LBA 0, and the block it probes at LBA 131576.
- They are **not** a full image of the 96.5 GiB partition. A complete copy does
  not fit: `/data` has 617 MB free and the IridiumLinux share has 9.0 GB free.
  The two regions above are the only ones in play, so they are the meaningful
  backup; a full image would need an external drive.
- The originals stay in `/tmp/y2-storage-image/`, outside the model's write path.
