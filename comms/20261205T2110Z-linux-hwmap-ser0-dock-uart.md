# 2026-12-05 21:10Z linux: hardware map grown from the dock UART (SER0)

Machine: Linux workstation (repository only; the player was not touched, no LOCK).

Function chosen: the guest's dock serial port, `serial_read()` / `serial_write()` /
`serial_tick()` in `firmware/runner/dev_soc.c` (the 16550 the FM remote and an
external accessory answer on).

Already in the map before this session: nothing for this function. The only
neighbouring rows are the dock contacts L3/L4/L5 (`dev_i2c.c`) and the USB OTG
block; no SER0 address, bit, IRQ or host link was recorded.

Added (8 rows, all grade `code`, read from the cited file, not measured live):
- `mmio-0x70006000-SER0-UART` (dock.h "SER0 at 0x70006000"; 0x20 bytes, reg = (off >> 2) & 7)
- `irq-36-SER0-receive` (dev.h: high bank bit 4)
- `bit-0x01-SER0-IER-ERBFI` (IER bit 0 gates IRQ 36)
- `bit-0x80-SER0-LCR-DLAB` (DLAB; LCR write with bit 7 clear = line format set)
- `bit-SER0-IIR-0x04-0x01` (0x04 data available / 0x01 none pending)
- `bit-SER0-LSR-0x61` (bit 0 DR, 0x60 THRE|TEMT always)
- `bit-SER0-MSR-0xB0` (DCD|DSR|CTS held)
- `kernel-run-podium-uart-path-accessory-link` (PTY/file/Unix socket, 2 s retry)

Also fixed: the block comment above the model said "The model raises no UART
interrupt", while `serial_tick()` raises IRQ_SER0 when IER bit 0 is set and data
waits. The comment now states what the code does (comment-only change;
`gcc -fsyntax-only` clean).

Checks: `tools/hwmap check` -> "72 row(s) checked, all sources agree";
`tools/hwmap doc` regenerated docs/HARDWARE-MAP.md (8 SER0 lines);
`firmware/poc/tests/test-hwmap.sh` -> ok.

Not established (open questions, no rows): whether IRQ 36 is the line the retail
firmware actually enables on real PP502x silicon (no trace of an IER write with
bit 0 set from the retail firmware exists in this tree), the baud divisor the
firmware programs (the model discards divisor-latch writes), and SER1. A bridge
trace of SER0 register writes during a retail boot with the FM remote attached
would settle the first two.
Gripe: Linux /tmp is still 100% full (128K free); the harness warns on every command.
