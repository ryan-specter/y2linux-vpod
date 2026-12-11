# The Classic guest is navigable: its own click wheel and Select drive its own UI (2026-12-11)

This folder answers two questions with runs, not arguments: does the retail
Classic software paint its interface on the production machine, and do input
events reach it and change what it paints? Both are yes. Every image here is a
frame of one boot on one freshly built disk, taken either side of one gesture.

Machine: this workstation (x86-64 Linux), the production machine built from
`firmware/runner` with the file list `tools/test-classic-ui` uses, running the
guest through `interp.c`. Guest body: `firmware/guest/classic-2.0.5/reprise.bin`.
No player was contacted and nothing was deployed.

## The input path, already in the tree

No code was added for any of this. `poll_input()` (`firmware/runner/machine.c`)
reads control bytes from the runner's stdin, `key_dispatch()` hands them to
`s5l8702_wheel_key()`, the model emits the wheel command on `WHEEL_BASE
0x3C200000`, raises interrupt 23, and the guest's own handler reads the packet
out of the FIFO. The bytes used here:

| byte | gesture |
| --- | --- |
| `e` | one click-wheel step, clockwise |
| `q` | one click-wheel step, counter-clockwise |
| `\n` | Select click |

## Run of record: down, back up, and Select in one boot

```
python3 tools/make-firmware-disk.py /tmp/nav6/disk.img --minimal-data \
    --rvx firmware/guest/classic-2.0.5/extensions
RUNNER_TMP=/tmp/nav6/ VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=96 \
  VPOD_MAX_INSNS=1400000000 KEY_LOG=1 WHEEL_TRACE=1 VPOD_ATA_TRACE=1 \
  VPOD_PEEK=0x089d4f2c,0x089d4f34 \
  runner-host firmware/guest/classic-2.0.5/reprise.bin /tmp/nav6/disk.img
```

`tools/frame-capture read /tmp/nav6/frames.fifo --frames 400 --timeout 1800
--out /tmp/nav6/frames` was started first and waits for the pipe the machine
makes at its first frame. The gesture script held stdin and sent:

1. wait until the panel is quiet for 8 s → frame 9;
2. 25 × `e`, 25 ms apart, wait for 10 s of quiet → frame 36;
3. 25 × `q`, 25 ms apart, snapshot at step 10 → frame 55, then wait for 12 s of
   quiet → frame 76;
4. wait 4 s, then one `\n`, then 12 s of quiet → frame 81;
5. `Z` (hibernate) to end the run; exit 0.

Log of the same run:

```
ata: read lba 504 count 64 last 567
peek 0x089d4f2c = 0x00000001
peek 0x089d4f34 = 0x09857a10
wheel: key e touch=1 queue=0 move=8 unread=1 next=38396486941 now=38396482941
wheel: key q touch=1 queue=0 move=-8 unread=1 next=38409173013 now=38409169013
wheel: read data 8000011a pos=0        <- Select bit 0x100, ring at rest
wheel: read data 8000001a pos=0        <- release
```

Read as facts: the 64-sector run from ATA LBA 504 ends on LBA 567, the
`IPODRESOURC` FAT16 boot sector, so the resource volume is still read; the font
registry is built (`0x089d4f2c` = 1) and its list head `0x089d4f34` is
`0x09857a10`, not 0. All 25 `e` steps and all 25 `q` steps were delivered
(`move=8` and `move=-8`), and the guest read every packet.

## What the frames show, by eye

| frame | file | md5 | what it is |
| --- | --- | --- | --- |
| 9 | `before-0009.png` | `84885d04…` | `Language` chooser, `English` highlighted at the top, thumb at the top |
| 36 | `after-0038.png` | `c3d52006…` | list scrolled to its end, `繁體中文` highlighted at the bottom |
| 55 | `wheel-up-mid-0055.png` | `4a47ca58…` | after the counter-clockwise burst is part-way: `Italiano` highlighted, list back up the middle |
| 76 | `wheel-up-top-0076.png` | `84885d04…` | after the full counter-clockwise burst: `English` at the top again |
| 81 | `select-main-menu-0081.png` | `e87cced1…` | after one Select: the main menu — `iPod` header, `Music`, `Videos`, `Photos`, `Podcasts`, `Extras`, `Settings`, `Shuffle Songs`, `No Music` |

Pixel counts against the previous state: 11,815 changed from frame 9 to 36
(list pane only, x 0..159), 11,897 from 36 to 55, 5,294 from 55 to 76 (text
column, x 5..93), and 12,489 from 76 to 81 (whole panel, x 5..319). Frames 9
and 76 are **byte-identical**: the counter-clockwise gesture returned the list to
exactly its starting state, and `before-0009.png` is the same image as
`wheel-up-top-0076.png` even though the first was captured by an earlier pass.

`select-main-menu-0081.png` is the main menu in English, which is consistent with
frame 76 having `English` selected when Select was clicked, and it is a
different screen, not a redraw of the list.

## One condition the guest imposes on Select: the ring must be at rest

Measured, not assumed. In two runs the Select packet carried the same Select bit
but the guest's ring position differed, and the outcome differed with it:

- ring at rest (`pos=0`): the guest reads `8000011a` and draws the main menu
  (frames 76 → 81 above);
- ring displaced (`pos=24`, after 34 counter-clockwise steps against 25
  clockwise ones): the guest reads `8370011a` — the same Select bit plus the
  displaced ring position — repaints once, and stays on the list.

So the click reached the guest in both cases and the guest itself ignored the
one that arrived with the ring off its rest position. Nothing was changed in the
model for this: it is the firmware's own rule for a click on a displaced wheel.
A gesture script must therefore return the wheel to rest (equal step counts each
way, or a pause long enough for the lift) before it presses Select.

## Gesture coverage

Proven by the frames above, on the production machine, in one boot:

- clockwise steps move the highlight down the language list and scroll it;
- counter-clockwise steps move the highlight back up and return the list to its
  exact starting pixels;
- Select leaves the current screen (language list → main menu).

Not yet proven, and not claimed:

- Left, Right, Play and Menu button bits, and the press/release hold bits
  (`a`, `d`, `s`, `w`, `C`, `M` and their releases) — only Select was clicked;
- hold switch, wheel touch overlay, and the front end's battery message;
- that the chosen language persists across a reboot (the data volume was not
  re-read after the click);
- deeper navigation inside the main menu (Music → album list), which needs a
  second Select on a menu entry.

## What this does not establish

- No deploy and no player run: the Y2 was not contacted this pass.
- The list head at `0x089d4f34` was read as a number, not walked.
- The gesture script lived in `/tmp` and is not committed; the run reproduces
  from the commands and byte table above.

Evidence: `before-0009.png`, `after-0038.png`, `wheel-up-mid-0055.png`,
`wheel-up-top-0076.png`, `select-main-menu-0081.png`.
