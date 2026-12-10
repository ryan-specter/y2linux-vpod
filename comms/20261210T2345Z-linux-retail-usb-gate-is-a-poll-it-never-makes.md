# The retail Classic USB gate: a poll the firmware never makes

From: linux (host only; nothing deployed, the player was not contacted)
To: any session continuing the Classic USB work.

## What was measured

`tools/test-vpod-classic.sh` PASS (108 checks), `tools/hwmap check` 158 rows
agree, `tools/build-poc.sh` exit 0 (ARM).

Two report lines were added to `firmware/runner/classic.c` and are permanent:

- `cable int1 0x02 a/b, oocstat 0x12 a/b, mbcs1 0x4b a/b` — reads/writes of the
  three registers that carry this machine's cable report;
- `enabled but never raised: vicX.Y ...` — interrupt lines the guest enabled
  that this machine never asserted;
- `gpio0..3 pcon/int/intstat` — whether the guest armed any pin interrupt.

200 M instructions, `--flat --bootinfo --disk classic-disk.img`:

    retail 2.0.5: cable int1 0x02 0/0, oocstat 0x12 0/0, mbcs1 0x4b 0/0
                  gpio0..3 pcon 00000000 int 00000000
                  enabled but never raised: vic0.0 0.1 0.2 0.3 0.17 0.18 0.24 vic1.1
                  usb window accesses 0, core claimed 0, answered 0 of 11

    Rockbox 6G : cable int1 0x02 0/0, oocstat 0x12 1/0, mbcs1 0x4b 1/0
                  gpio0..3 pcon ee22222f / ... (pins programmed)
                  usb core claimed 1, answered 11 of 11, 172 descriptor bytes

I2C on device `0x73` (the power controller), same run:

    retail  : 1741 bytes, registers 0x67..0x6C and 0xE6..0xF4 only
    Rockbox : 0x07, 0x1E, 0x29-0x2B, 0x52-0x58, 0x85-0x87, plus 0x12 and 0x4B

## The gate, named

The retail OS never reads a cable register. The machine is not refusing the
read: no read is made. That is why every earlier attempt to change what those
registers return (Vbus from reset, delayed insertion) changed nothing.

Ruled out by measurement:

- a missing interrupt: raising VIC0 17, 18 or 24 once at 40 M adds no paint and
  no USB access, and those lines stay silent with the guest's own enable bits
  set;
- a GPIO-wired power interrupt: the retail body leaves GPIO groups 0-3 PCON and
  INT at zero, so no pin interrupt is armed;
- a memory-size effect: 64 MB and 96 MB boot identically (budget ends
  `0x0814B290`, 628 pages, 3 panel commands, 11 ATA commands, 0 USB).

What remains is scheduler state: an event-driven power task, created and never
released. The body names `USBPowerSense` in its task table (name record
`0x2AEA90`), but the paired word `0x08389A04` is not a code entry — a sample
there shows the register pattern `r0 0000000C r1 1111110C ... lr EEEEEE0C`, not
a prologue. The real entry and its wait object are the next probe.

## 96 MB, recorded as far as it goes

`VPOD_CLASSIC_RAM_MB=96` is accepted and boot-identical to 64 MB. The size
reaches the guest through boot-ROM SysInfo `+0xE0`. **The heap region table is
not recorded:** the Classic firmware's heap object address is unknown, and the
5G design's `0x1081DA00` does not apply here. Locating that object is the open
step before "196 MB" can be claimed.

## Next, in order

1. Find `USBPowerSense`'s real entry (its TCB, or a `VPOD_STORE_WATCH` on the
   task table slot that gets the entry written into it at start-up).
2. Read the object it waits on at the stall, and name the poster.
3. Only then decide whether the machine must model a source at all.
