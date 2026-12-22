# Rockbox screen shifted by one DMA item (2026-12-22)

Terminal only: USB rig in the Colima VM (dummy_hcd + raw_gadget), frames read
from the runner's frame pipe. No player, camera or Mac host.

## What was wrong

On the rig, stock Rockbox 6G and RockPod (both built for `ipod6g`) drew every
frame displaced: the status bar was off the top, the title row was cut in
half, and the Rockbox logo had wrapped from the bottom-right corner to the
left edge (`rockbox-before.png`, `rockpod-before.png`). The 2026-12-10 capture
of Rockbox on the Classic panel (`docs/evidence/classic-20261210/rockbox6g-menu.png`)
shows the same menu drawn correctly.

Matching the logo from the theme's own backdrop (`cabbiev2.bmp`) against the
frame puts it 255 columns left and 12 rows up: 12 x 320 + 255 = 4095 pixels
in memory order, one DMA item at its largest transfer count.

## Cause

Rockbox's DMA task driver starts a task by copying a whole item (source,
destination, link, control) over the channel registers +0x00..+0x0C, then
setting CONF.E. A throwaway runner that logged every channel register write
(`rig/dmareg-trace.patch`, `rig/dma-trace.sh`) shows it: all 27 non-zero link
writes Rockbox made in 40 s were on a stopped channel (DMAC0 channel 4, the
screen), each right after the source and destination writes
(`rig/dma-trace-rockbox.txt`).

Since 2026-12-12 the model loaded the linked item into the live registers as
soon as the link was written to a stopped channel. That replaced the source
and destination just written, so every multi-item task skipped its first
item, and the screen lost its first 4095 pixels each frame.

RepriseOS programs each transfer register by register with a zero link, and
its only non-zero link write (audio, channel 1) lands on a running channel
(`rig/dma-trace-reprise-first120.txt`). The fix leaves that case alone.

## The fix

`firmware/runner/s5l8702.c`, `dmac_write()`:

- a link write only sets the link, unless the channel is an audio channel the
  model has already played to its terminal item while CONF.E stays set (that
  case is unchanged);
- a channel enabled with a zero transfer count fetches its linked item first,
  so a driver may still start a chain by writing only the link register (the
  capture test does).

`firmware/poc/tests/test-s5l8702.c` case 6c starts a two-item memory-to-memory
task the way Rockbox's driver does and checks both items arrive. It fails on
the old handler (`v1 == 0xa0a00000u + i`) and passes with the fix; the whole
suite passes in `vpod-arm:latest`.

## Results on the fixed runner (`runner-host.dmafix`, md5 `d27e633853c3dd4946b796914ebf1269`)

| firmware | screen | USB cycle (attach, mount, write, eject, cable out/in, read back) | HID taps |
| --- | --- | --- | --- |
| Rockbox 6G (body `edb9f2bf…`) | menu with status bar and clock, logo bottom-right (`rockbox-after.png`) | PASS, 0 faults | `02 cd`, `02 cd`, `02 b5`, `02 b6`, `02 b7`, each released, 0 faults |
| RockPod `ipod6g` (body `44459f50…`) | menu and Quick Screen correct (`rockpod-after.png`, `rockpod-quickscreen-after.png`) | PASS, 0 faults | same reports, 0 faults |
| RepriseOS 0.5.5 (10-word patch set) | boot frames: frames 1, 9 and 10 byte-identical to the old runner; 2-8 are the same slide caught at slightly different moments (`repriseos-after.png`) | PASS, `runner exit 0`, 0 faults | n/a |

Full output: `rig/r024-on-fix.txt`; script: `rig/dmafix-r024.sh`. The old
runner for comparison is `runner-host.fix`, md5 `d937991a9e37c8340e999db91d25ae15`
(9d5a046).

## Not verified

- On the player: the deployed runner (`6986dd36`, installed 2026-12-21) was
  built after the 2026-12-12 change, so Rockbox on the Y2 should draw shifted
  until a new runner is installed (inferred from the dates, not seen). No
  camera frame, no paired Classic.
- Rockbox audio: its PCM uses the same task driver, so an audio task longer
  than one item also lost its first item before this fix. No track was played
  on the rig.
- The real controller's behaviour for a zero transfer count is not measured;
  the zero-count rule is the model's handling, kept for a driver that writes
  only the link.
