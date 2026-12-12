# Adapting the Classic guest the way the Video guest was built

The owner's steer is to model the Classic runner on the Video runner and work
from the inside out. That is already the shape of the tree, and this note says
exactly which parts are shared, which are per-machine, and which service has
been measured to fail for Classic. Read the table first; the evidence column is
the only thing that differs from a wish list.

## The runner is one machine with two SoC models

`machine.c` and `cpu.c` hold a machine-neutral spine and branch once per
service on `s5l8702_enabled()`. The Video side is PP502x (`dev_*.c`,
`usb_bridge.c`, `bcm`); the Classic side is the Samsung S5L8702 (`s5l8702.c`,
`dev_dwc2.c`, `usb_classic.c`). Both sides feed the same front end.

    cpu.c       plat_irq_pending(), plat_timers_tick(), plat_dev_status(), ...
    machine.c   mach_mem_read(), mach_backlight(), key_dispatch(), mach_housekeeping()
    frameout.c  one frame pipe and one backlight/volume state channel
    dev_i2s.c   one audio sink, i2s_out(), used by the Video DMA and by s5l8702.c

So "model Classic on Video" is not a rewrite: it is finishing each shared service
on the Classic branch until it behaves like the Video one. The order that pays
off is the same order the Video machine was built in, because each step is what
makes the next one observable.

## Status per service, with the evidence in this tree

| Service | Video guest | Classic guest | Evidence |
| --- | --- | --- | --- |
| Wheel input into the guest | works | **works, but slow** | moved the selector in the keystroke ladder; `tools/classic-fps.sh` (device) and `Key to present` log; guest repaint is the limit, not the wheel |
| Frame out and backlight | works | works | `s5l8702_frame_poll()` and `mach_backlight()` in `machine.c`; `backlight: level 0` seen from the guest's own PMU write |
| Audio sink | works | **unmeasured** | `s5l8702.c:2129` and `:3773` call `i2s_out()`; no host or device run has yet shown real music from a Classic guest |
| USB device side | `usb_bridge.c` services the guest's controller | present and scheduled | `usb_classic_service()` is called from `dev_dwc2.c:950` on guest access; `usb=R/W` counters show the guest touching the DWC2 window |
| Cable state into the guest | works | **live, both directions** | 2026-12-11 on the player (`PMU_TRACE=1`, reprise, `/run/podium/usb-cable-sim`): out -> `pmu edge out: 4b=00 12=e1` then the guest reads `57 -> 80`, `55 -> e9`, `4b -> 00`, `12 -> e1`; in -> `pmu edge in: 4b=03 12=e5 03=10`, the guest takes the interrupt (`03 -> 10`) and reads `12 -> e5`, `57 -> 83`, `55 -> ff`, `4b -> 03`. The boot-only reads were the model, not the guest: `pmu_vbus()` defaulted the cable to 1 and never changed; it now follows `usb_bridge_cable()` |
| Charging screen | works | **not shown** | on the setup (Language) screen the battery icon is full with no charging mark, cable in or out, and the panel is pixel-identical across the in/out/in run (`docs/evidence/classic-cable-live-20261211/`), so the guest takes the new values but draws nothing from them. GPIO 12.3 (USB inserted) and 11.4 (charger status) now follow the cable as well; what the retail UI reads to draw its charging mark is still open |
| iTunes / disk sync | works | unmeasured | mass-storage path exists (`usb_classic.c` CSW/SENSE and `s5l8702_disk_read/write`); no host has completed a sync |

## The first gap to close, and why it is first

The cable register is the smallest observable loop that the whole USB and
charging story depends on. Measured on the player (`PMU_TRACE=1`, mode
`reprise`, 65 s of guest time), the loop already closes **at boot**: the guest
reads `4b -> 03` (cable bits), `12 -> e5`, `57 -> 83` (battery voltage ADC), `55
-> ff` (charge current), plus `67..6a`, `1a` and `87`, and the model answers all
of it from the front end's `%NNN` frame. So the power-chip contract is not the
problem, and neither is the front end.

What is missing is the **second** read. Twelve reads happen once, around boot,
and none afterwards. A real device tells the firmware about a cable by changing
the chip's interrupt output; the guest then re-reads. The model already has that
edge machinery (`pmu_cable_edge()`, `pmu_latch_next()`, `s5l8702_pmu_tick()` and
the EIC group 3 bit 3 line), so the question is narrow: when the cable state
changes while the guest runs, does the edge reach the guest and does the guest
ask again?

The measurement that answers it needs a real cable change (or a second
`%NNNu` frame) during a run, with `PMU_TRACE=1` on: the expected evidence is a
new `pmu read 4b` after the change and, if the UI is on the menu, a redraw that
shows the charging state. Nothing else in this note depends on that answer.

A caution learned here: `VPOD_I2C_READS` belonged to the model that no longer
exists, so a run with it prints nothing and looks like "the guest never reads
the chip". `PMU_TRACE=1` is the instrument that exists today; use it.

## Order of work after that

1. Cable and charge: guest reads `0x4b`/`0x12`, then shows the charging screen.
2. USB enumerate and sync: the guest's controller reaches `configured` and a
   host completes one SCSI transfer through `usb_classic.c`.
3. Audio: a Classic guest plays one real track through `i2s_out()`.
4. Wheel speed: only after the above, because a slow repaint and a stalled power
   task look the same from the outside until the guest is otherwise healthy.

Each step is done when its own host or device check prints the result, not when
the code compiles.
