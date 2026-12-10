# What the guest reads after sector 0, measured one field at a time

Host runner, 2026-12-10. Guest `reprise.body`, `--flat --bootinfo --disk <image>`,
ATA trace on, 120-200 M instructions. Logs in this folder with their md5.

## The observations

The guest issues four reads: 64 sectors and 8 sectors at LBA 0, then 64 and 8
sectors at an address computed from the image. That second address is what
every earlier placement got wrong. Nine disks, one change each:

| disk | the one change | second address |
| --- | --- | --- |
| stock `classic-disk.img`, entry0 `0x0c`/16510/72406 | none | 131576 |
| `g1.log` `cdfa916c…` | real `]ih[` header and directory at 0, entry0 `0x00`/0/163904 | 1311232 |
| `e1.log` / `f1.log` (`../host-20261210-e/`) | `rsrc` devOffset `0x40000` | 1311232 |
| `h1.log` `2d3aa9fe…` | entry1 start 229440 -> 229441 | 1311232 |
| `i1.log` `2d3aa9fe…` | `rsrc` length `0x5000000` -> `0x1000` | 1311232 |
| `j1.log` `2d3aa9fe…` | image truncated to 711,336 sectors | 1311232 |
| `k1.log` `2d3aa9fe…` | directory offset at 0x104 `0x4000` -> `0x8000` | 1311232 |
| `l1.log` `5aad748b…` | entry0 type `0x00` -> `0x0c` | none: six reads at 0 |
| `m1.log` `4aa89d7e…` | entry0 start 64, size 8136 | **65600** |
| `n1.log` `c4c4498e…` | header placed at 65600, `rsrc` devOffset 200000 x 512 | 65600, `rsrc` address never read |

So the firmware directory does not steer this read: the `rsrc` devOffset, the
`rsrc` length, the directory offset field and the image size all leave it alone.
The partition entry does steer it, and its type byte decides whether the read
happens at all (`l1`).

## The open conflict, stated plainly

`g1` gives 1,311,232 and `m1` gives 65,600, which are exactly
8 x (entry0 start + entry0 size) in both cases. The decompiled partition scan
(`0x80a91b0`) reads the entry's **start** at `0x1C6 + 16i` and its size at
`0x1CA + 16i`, which would predict the start alone. The measurements say the
sum, times eight, is what reaches the disk. One of the two readings is wrong and
the next run has to settle it: an entry with a large start and a zero size, and
one with a zero start and a non-zero size, will separate "start", "size" and
"start + size" with two traces.

What is already certain either way: the address must be chosen *through the
partition entry*, and the firmware header has to sit at that address, not at
LBA 0.

## The two globals at every step

`0x089d4f2c` is `1` (no font registered) and `0x089d4f34` is `0` in the stock
image, in `e1` and in `n1`. The panel takes 3 commands and 8 pixel writes in all
of them: the guest is drawing its own panic screen, so nothing here is a boot.

`tools/make-firmware-disk.py` builds the layout the decompiled scan accepts.
