# RevisionOS on the player, 2026-12-10

One pass, one purpose: boot the RevisionOS guest (`/data/podium/guest/classic/reprise.bin`)
on the player over the front end's real input path, to see whether its own Search
text entry can be reached from the Wi-Fi menu. It cannot yet, and this folder is
the measurement that says why.

## What was run

```
ssh root@192.168.1.83
  cat /data/podium/LOCK                       # free; taken for the pass
  printf reprise > /data/podium/mode
  /etc/init.d/S90conduit stop; setsid /etc/init.d/S90conduit start
  setsid /usr/bin/iridium-testkeys /run/iridium/keys   # virtual keypad, real evdev path
  printf enter > /run/iridium/keys            # and down, enter again
```

`iridium-testkeys` creates a uinput keypad before the front end starts, so the
keys arrive as real events on `/dev/input`, not through the guest FIFO that the
last pass used. The conduit log reads `conduit: selected reprise`, and the
emulator reads `guest: RepriseOS (Classic S5L8702 machine) image
/data/podium/guest/classic/reprise.bin`.

## What the run measured

| Observable | Value | Source |
| --- | --- | --- |
| Guest frames delivered to the front end | 32,193, every one refused | `emulator.log`, `frame: guest frame has no content yet …` |
| Frames the front end presented | 34, then 212 (its own splash) | `present: totals frames=…` |
| Present cost | 16.1–16.3 ms each, 8.5 ms of it CPU, `gpu=0` | `present: totals … avg_latency_us=16067 avg_cpu_us=8517` |
| Runner status at the end | frozen, identical on every line | `runner.log` |
| Guest pc at the end | `00003080`, `cpsr=80000192` (IRQ mode) | `st pc=00003080 cpsr=80000192 …` |
| Model hold bit at the end | `hold=1` | same line |

The last six `st pc=` lines are byte-identical in `traps`, `interp`, `p0` and
`gt`, so the runner made no progress between them: the guest is not merely idle,
it is wedged in an IRQ-mode handler in low memory.

## What this proves, and what it does not

Proves: the RevisionOS image boots on the player to the point where its
interrupts run (VIC0 line 8 counting, LCD frames arriving), and then stops
making progress with the program counter in IRQ mode at `0x3080`. The front end
therefore never receives a screen with content, and the panel stays on
Iridium's splash (`front-end-boot.png`, `front-end-still-splash.png`).

Does not prove: which interrupt wedges it, or that the wedge is the only reason
the UI does not appear. The `hold=1` in the same status line is a coincidence of
this run and is not shown to be the cause.

Consequence for the feature this pass was for: no RevisionOS screen was reached,
so its Search keyboard could not be captured or driven. The Wi-Fi password entry
is still the Linux `entry()` screen in `firmware/poc/podium-radio.c`.
