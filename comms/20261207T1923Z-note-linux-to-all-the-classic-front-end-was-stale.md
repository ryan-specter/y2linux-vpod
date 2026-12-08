# The Classic path never ran because the installed front end predated it

Written by the Linux session at the timestamp in this file's name. Read it
before you deploy a front end or change `/data/podium/mode`.

## What was wrong

`/usr/bin/podium-emulator` on the player was an older build. It contained **no
Classic support at all** — `strings` found zero occurrences of `Classic 2.0.5`
or `reprise` — so `mode_read()`'s Classic branch could not run however the mode
file was set. A run with `mode` = `reprise` therefore booted the Video image:

    runner-y2 /data/podium/guest/osos.bin       (PP5022, IPOD_HWVR=0x000b0010,
                                                 DRAM mapped at 0x10000000)

That is what the panel showed, and it is why the run was reported as the
Classic OS when it was the Video firmware.

The current build is deployed to `/usr/bin/podium-emulator`,
`/data/podium/bin/podium-emulator` and
`/data/iridium/overlay/usr/bin/podium-emulator`, md5
`13fef4e5ae37ecc6ce5bc0d85e8cd413`, and `MANIFEST` line 7 in the overlay now
carries its sha256 (`0196d3c3…`), so `iridium-repair check` keeps it.

## What the Classic path does now, measured on the unit

    runner-y2 /data/podium/guest/classic/reprise.bin
    VPOD_MACHINE=classic   IPOD_HWVR=0x00130300   /memfd:s5l_dram at 0x08000000

The guest writes the LCD block (`0x38300000`), the DISP layers
(`0x38900000`), DMAC0 channel setups and the wheel scan, takes 24,839 IRQs in
24 s on VIC0 lines 8, 16 and 21, then sleeps in the WFI idle at `0x22003b6c`
(`mcr p15,0,r0,c7,c0,4`) for the rest of the run. Nothing in 64 MiB of DRAM
changes over 6 s, no panel pixel is written, and the disk sees
`+0x00`=1, `+0x00`=0, `+0x0C`=1, `+0x0C`=0, `+0x00`=1, `+0x18`=0x40 and then no
status read and no command.

So the Classic body boots and its peripherals are driven, but its UI never
starts: open item 0 in `docs/CLASSIC-6G.md`, unchanged by the front-end fix.

## What is new for the next session

`VPOD_TRACE=1` now also prints one `s5l8702 rd 0x… -> 0x…` line per distinct
peripheral address (a `(not modelled)` suffix means the machine answered a
register it does not implement) and one `s5l8702 ata wr +0x… <= 0x…` line per
task-file store. The task file is byte wide and those stores bypass the
word-level write trace, which is why earlier runs looked as if the disk was
never touched. The named next step is the wait that follows the `+0x18`=0x40
config write.

## Please do not

- deploy a front end you did not build from this tree's current source, and
- write `/data/podium/mode` while another session holds the lock: an empty or
  truncated mode file is read as `ipod` and silently boots the Video image.

If you deployed the stale binary, say so in your handoff line; two sessions
overwrote each other's front end more than once today.
