# The Classic guest is navigable: a click-wheel gesture moves its own selection (2026-12-10)

This pass answers the question the UI pass left open: the retail Classic software
paints its interface on the production machine, but does an input event reach the
guest and change what it paints? It does. `before-0009.png` and
`after-0038.png` in this folder are two frames of **one** boot on **one** freshly
built disk, either side of a single click-wheel gesture.

Machine: this workstation (x86-64 Linux), the production machine built from
`firmware/runner` with the file list `tools/test-classic-ui` uses, running the
guest through `interp.c`. Guest body: `firmware/guest/classic-2.0.5/reprise.bin`.
No player was contacted and nothing was deployed.

## The disk

```
python3 tools/make-firmware-disk.py /tmp/nav2/disk.img --minimal-data \
    --rvx firmware/guest/classic-2.0.5/extensions
```

## The run

The reader waits on the pipe the machine makes at its first frame, so no frame is
lost to a pipe that is not there yet; the wheel bytes go in on the runner's stdin,
which `poll_input()` (`firmware/runner/machine.c`) consumes once per byte.

```
RUNNER_TMP=/tmp/nav2/ VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=96 \
  VPOD_MAX_INSNS=1400000000 KEY_LOG=1 WHEEL_TRACE=1 VPOD_ATA_TRACE=1 \
  VPOD_PEEK=0x089d4f2c,0x089d4f34 \
  runner-host firmware/guest/classic-2.0.5/reprise.bin /tmp/nav2/disk.img
```

`tools/frame-capture read /tmp/nav2/frames.fifo --frames 60 --timeout 1500
--out /tmp/nav2/frames` was started first. The boot settled at 9 presented
frames (`presents 9` in the status line); the gesture was 25 `e` bytes 25 ms
apart, then 6 s of quiet; the run ended with `Z` (hibernate), exit 0. 38 frames
in total, so 29 of them are after-workspace redraws caused by the gesture.

## The log, as read

```
ata: read lba 504 count 64 last 567
peek 0x089d4f2c = 0x00000001
peek 0x089d4f34 = 0x09857a30
```

- The same proven bring-up: the 64-sector run from ATA LBA 504 ends on LBA 567,
  the `IPODRESOURC` FAT16 boot sector, so the resource volume is read.
- The font registry is built (`0x089d4f2c` = 1) and its list head `0x089d4f34` is
  `0x09857a30`, not 0. It is a different head from the UI pass (`0x09857a38`)
  because this boot took a different path through bring-up; both are non-empty.

Every one of the 25 steps was delivered, and the guest read every packet:

```
wheel: emit c000001a pos=0 touch=1 queue=0
wheel: irq=1 enable=00000001 status=00000001 t=37444089985
wheel: vic23 raw=1 en=1 fiq=0 wfi=0 t=37444089986
wheel: key e touch=1 queue=0 move=8 unread=1 next=37444093978 now=37444089978
wheel: read data c000001a pos=0 t=37444090071
wheel: irq=0 enable=00000001 status=00000000 t=37444090072
...
wheel: emit 8010001a pos=8 touch=0 queue=0
wheel: read data 8010001a pos=8 t=37444110353
```

Read as facts: `poll_input()` turns `e` into `s5l8702_wheel_key()`; the model
emits the wheel position command on `WHEEL_BASE 0x3C200000`, raises interrupt 23,
the guest's handler reads the command out of the FIFO and the status clears. The
`touch=0` packet after the steps is the wheel lift. The event path is the
production one from stdin to the guest's own click-wheel handler; no code was
changed for this pass.

## What the frames show

`before-0009.png` (md5 `84885d0496a8563a473be87985d1a204`): the `Language`
chooser, `English` highlighted at the top, scrollbar thumb at the top of the
list, `Welcome` / `Bienvenue` / `Willkom…` on the right.

`after-0038.png` (md5 `c3d520065d62eeb1693690d74064e3ac`): the list has scrolled
to its end and the highlight is on `繁體中文` at the bottom, scrollbar thumb at
the bottom. 11,815 of 76,800 pixels differ, all inside the list pane
(x 0..159, y 20..239); the `Welcome` panel is untouched.

A single step is below one row: with one `e`, the guest repaints only the
6-pixel-wide scrollbar strip (412 px) and the list springs back to the top, so
the run of record uses a gesture of 25 steps. This is the guest's own wheel
acceleration behaving as its list model expects, not a dropped event.

## The suite this replaces: `tools/test-vpod-classic.sh`

The script is not a casualty of an index juggling. It was **retired on purpose**
when the duplicate Classic model was deleted:

- `e007cfb` — "classic: the UI gate fails closed, and the duplicate model is
  gone": `firmware/runner/classic.c` and its `vpod-classic` CLI are deleted; the
  production `s5l8702.c` + `machine.c` path is the only Classic machine, and
  `tools/test-classic-ui` becomes the gate that fails closed.
- `6b497dc` — "classic: remove the restored duplicate files again": a parallel
  session had put `classic.c` and `test-vpod-classic.sh` back into the shared
  index; this commit removes them again so the production machine stays the only
  Classic model.

The old script was 768 lines bound to the deleted binary: its `--selftest` drove
the model's own ATA/I2C/PMU/timer/PL080 entry points, its `walk` asserted the
model's USB presentation, and its run gate parsed `vpod-classic: budget ended at
pc …` out of that binary's report. Restoring it against current `HEAD` is not
possible and would not test anything that exists. Its checks are carried by:

| old script | now |
| --- | --- |
| `--selftest` device contracts (ATA, I2C/PMU, timer, PL080, store-watch) | `firmware/poc/tests/test-s5l8702.c`, run by `tools/test-all` as `test-s5l8702` |
| USB presentation walk (identity, one configuration, one LUN, FAT32 first block) | `test-msc`, `test-dwc2` in `tools/test-all` |
| guest reaches its interface in a budget | `tools/test-classic-ui` (boots to a painted frame — strictly past the old startup gate) |
| sustained frames over a window | `tools/classic-ui-cadence` |
| volume + FAT32 identity of the attached disk | `test-classic-disk`, `test-classic-capture` |

Not carried over, and deliberately so: the scatter-model floor of 151,533
instructions, the flat-run identity-section counts and the interrupt-rate ceiling,
which were numbers of the deleted host model. No suite is left in an "unmet by
absence" state.

## What this does not establish

- No deploy and no player run: the Y2 was not contacted this pass.
- Only clockwise movement was exercised. Counter-clockwise (`q`) shares the same
  emit/IRQ path but was not run in this pass.
- The moved selection was not confirmed to persist (no Select click, no reboot).
- The list head at `0x089d4f34` was read as a number, not walked.
- A raw `.ppm` capture and a 25-step gesture script lived in `/tmp` and are not
  committed; the run is reproducible from the commands above.

Evidence: `before-0009.png`, `after-0038.png`.
