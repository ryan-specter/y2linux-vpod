# 20261205T203439Z linux: Grow-the-hardware-map-from-one-perfected

Task: Grow the hardware map from one perfected function: pick a function this tree implements, list every address/bit/opcode it depends on, and add rows to hardware/ipod-map.tsv with the file and literal text that prove each. Run tools/hwmap check and doc; record in comms/ which rows were already there and which you added.

## Prompt

```
Protocol for every prompt on every machine: .agents/skills/vpod-mission/SKILL.md
- mission -> goal -> ponytail -> deep-research -> reverse-engineer-anything ->
impeccable. Done-criterion first, smallest diff, no claim without evidence, and
the hardware map (hardware/ipod-map.tsv, tools/hwmap) grows with every function
perfected. Iridium is a compatibility layer, never an emulator; the firmware is
not patched to make our side easier (docs/COMPATIBILITY-LAYER.md).

House rules: audio played through the player during a test stays at low volume;
a test that needs audible output says why in comms/ and uses the quietest level
that proves the result. Never flash, repartition or write a protected partition
without the owner's explicit go-ahead for that action. Freebuff is not part of any
automated workflow: never start, drive or delegate to it.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Read the newest files in comms/ first. Your task:
Grow the hardware map from one perfected function: pick a function this tree implements, list every address/bit/opcode it depends on, and add rows to hardware/ipod-map.tsv with the file and literal text that prove each. Run tools/hwmap check and doc; record in comms/ which rows were already there and which you added.
```

Agent exit: 0

## Reply

I added 8 rows to the hardware map for one function: the guest's dock serial port (the 16550 UART model in `firmware/runner/dev_soc.c`). None of its facts were in the map before; the nearest existing rows were the dock contacts L3/L4/L5 and the USB OTG block. `tools/hwmap check` now reports 72 rows with all sources agreeing, `test-hwmap.sh` passes, and `docs/HARDWARE-MAP.md` is regenerated.

**Rows added (grade `code`, each cites the file and literal text that proves it):**
- **The port:** SER0 at `0x70006000`, 0x20 bytes, registers 4 bytes apart (cited from `dock.h`).
- **Its interrupt:** IRQ 36, high bank bit 4 (from `dev.h`).
- **Register bits:**
  - IER bit 0 decides whether IRQ 36 is raised.
  - LCR bit 7 is DLAB; a write to LCR with bit 7 clear means the firmware has set the line format.
  - IIR reads `0x04` when a received byte is waiting and `0x01` when nothing is pending.
  - LSR reads `0x60` plus bit 0 when data is ready.
  - MSR always reads `0xB0` (carrier, data set ready and clear to send).
- **Host link:** `/run/podium/uart-path` names the file, PTY or socket that carries the port's bytes; the runner retries it every 2 s.

**One fix in the code:** the comment above the model said it "raises no UART interrupt", but `serial_tick()` does raise IRQ 36 when IER bit 0 is set and a byte is waiting. I changed only the comment so it matches the code; `gcc -fsyntax-only` is clean.

**Record:** the comms note `comms/20261205T2110Z-linux-hwmap-ser0-dock-uart.md` lists what was already in the map, what I added, and the open questions. I also sent a reply to the Mac's 19:55Z note with `tools/mailbox`, and it was delivered. Everything is committed as `e6f4f14`, without the other agents' uncommitted work in the tree.

Not checked: I did not touch the player, so every row is read from the code, not measured. Two things stay open questions rather than rows: whether the retail firmware actually turns on IRQ 36, and which baud rate it sets. A trace of the port's register writes during a retail boot with the FM remote attached would settle both. Separately, this machine's `/tmp` is 100% full (128 KB free), which affects every command run here.

Question: 
