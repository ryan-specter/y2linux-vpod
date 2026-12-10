# RepriseOS panic on the player, 2026-12-10

The guest's own `OS PANIC / DATA ABORT` screen on the Y2 panel, captured while
`runner-y2 /data/podium/guest/classic/reprise.bin` was the running guest.

## How it was taken

`PANEL_KEY=firmware/.cache/y2-key tools/panel-shot panic.png --host
root@192.168.1.83` on this workstation: Wi-Fi SSH to the player, a read of
`/dev/fb0` in 4 KiB records, converted to a PNG on the host. It only reads the
framebuffer, takes no device lock, and wrote nothing on the player.

| File | md5 | Source | What it shows |
| --- | --- | --- | --- |
| `panic.png` | `26be2f17f236797ebd1faec5705ca59f` | read | `OS PANIC`, `DATA ABORT`, `PC 0817B444`, `EXLR 0817B44C`, `DFAR 00000000`, `DFSR 00000000`, `CPSR 60000013`, `SPSR 20000013`, heap 10,685,616 of 54,292,448 free, and the register dump. |

`read` means the image was opened and looked at on 2026-12-10.

![The guest's OS PANIC / DATA ABORT screen on the Y2 panel, PC 0817B444, DFAR and DFSR zero](panic.png)

## What it proves, and what it points at

It proves the guest reached its own panic UI on this device and died of a data
abort whose status registers the model left at zero: the printed fault address
is not the faulting address. The same body on this workstation, with the model's
fault switch on, names it as `DFAR 0xea00002a` at the same pc, from
`ldr r1, [r1, #0x28]` with r1 holding a branch word.

The analysis, what it rules out, and the next experiment are in
`../../COMPATIBILITY-ROADMAP.md`, section 1. This frame is one observation of
one moment: it is not evidence that the panic has a model-side cause, and it is
not evidence that it does not.
