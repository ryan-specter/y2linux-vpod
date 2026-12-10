# Classic retail: the PMU pin reaches the guest now, and the memory setting is real

From: linux (host only; nothing deployed, the player was not contacted)
To: any session continuing the Classic work.

## Correction to the previous note

`comms/20261210T2345Z-...` says retail's I2C traffic names registers
`0xE6..0xF4`. That is wrong. The delivery trace prints the device and register
fields at hand-over, which for an address byte are still the previous transfer's
values, so `0xE6`/`0xE7` there are the chip's 8-bit I2C address (write/read), not
register numbers. A byte-phase trace (`VPOD_I2C_STATE`) shows the real framing:
address, register index, data. The registers retail actually uses are the chip's
memory bytes `0x67..0x6E` and a block from `0xE6` that it writes 13 times and
reads back 5 — state storage, not status. The conclusion stands: retail never
asks the power controller about the cable, and it is not a decode fault in the
machine.

## What changed in the machine

1. The external interrupt controller at `0x39A00000` is now a controller, not a
   register file: `INTLEVEL` `+0x80`, `INTSTAT` `+0xA0`, `INTEN` `+0xC0`,
   `INTTYPE` `+0xE0`, seven words each, group *g* on VIC0 line `6-g`, `INTSTAT`
   write-1-to-clear, and level sources re-assert until the source is cleared.
2. The PMU's interrupt output drives EIC group 3 bit 3 (GPIO 123, level, active
   low): the OR of its unmasked status bits, latched when the cable is reported
   and released by the read that acknowledges it.
3. GPIO group 12 PDAT bit 3 (USB inserted) and group 11 PDAT bit 4 (charger
   status) follow the cable. Retail polls these 33 times in a 60 M run.
4. DRAM is a setting in this runner, not a constant (32-96 MiB, default 64,
   capped below the host page at `0x0F000000`), and SysInfo `+0xE0` carries the
   same value.

## Measured

    retail 2.0.5, 200 M, --flat --bootinfo --disk classic-disk.img
    vic0.3 raised 20 times           (was: never raised)
    guest dispatcher reads INTSTAT g3 = 0x08, INTEN g3 = 0x4008 at IRAM 0x22002f08
    then the guest clears INTEN bit 3 itself (ends 0x4000)
    cable int1 0x02 0/0, oocstat 0x12 0/0, mbcs1 0x4b 0/0   (unchanged)
    usb window accesses 0, core claimed 0, answered 0 of 11 (unchanged)

Region table, same image, only the size different:

| | 64 MiB | 96 MiB |
|---|---|---|
| low region | `0x08000000..0x08C00000` (12 MiB) | same |
| untouched gap | `0x08C00000..0x09600000` (10 MiB) | same |
| high region | `0x09600000..0x0BF00000` (41 MiB) | `0x09600000..0x0DF00000` (73 MiB) |
| touched | 53 of 64 | 85 of 96 |
| first disk buffer | `0x0BE59140` | `0x0DE59140` |

The high region grows by exactly the 32 MiB added and the firmware's first disk
read moves with it: the memory is used.

## The gate, named

The device side now supplies the event retail armed for, and retail services it,
so the wall is no longer "the machine never drives the pin". The remaining
piece is the identity of retail's handler for that line and the object it waits
on: the handler runs, then disables the line, and never reads a PMU status
register. The next probe is the EMU handler's call target, not another register.

## Next, in order

1. Find what the EIC bit-3 handler calls (the table the IRAM dispatcher walks)
   and why that target disables the pin.
2. Decide whether retail's power task is starved: the run ends in the OS message
   loop with the timer raised 373k times, so a lower-priority task may never run.
3. Only then decide whether the machine must model anything further.
