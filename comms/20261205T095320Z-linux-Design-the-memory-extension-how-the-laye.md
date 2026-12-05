# 20261205T095320Z linux: Design-the-memory-extension-how-the-laye

Task: Design the memory extension: how the layer satisfies a page fault above the firmware's 64 MB ceiling, which structures must stay below it, and what breaks first. Cite the firmware's own allocator.

## Prompt

```
Follow .agents/skills/vpod-mission/SKILL.md for this whole session. The six
steps, all of them, every time: mission (which workstream and what it unblocks),
goal (done-criterion written before editing), ponytail (smallest complete diff,
skipped parts and risks named), deep-research (dated source for an outside
fact), reverse-engineer-anything (file/offset, trace or call path for anything
claimed about the device; new addresses and bits become checked rows in
hardware/ipod-map.tsv), impeccable (the rendered result meets the interface
floor). Evidence over assertion: quote the command output or line you relied on.

House rules: audio played through the player during a test stays at low volume;
a test that needs audible output says why in comms/ and uses the quietest level
that proves the result. Never flash, repartition or write a protected partition
without the owner's explicit go-ahead for that action.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Read the newest files in comms/ first. Your task:
Design the memory extension: how the layer satisfies a page fault above the firmware's 64 MB ceiling, which structures must stay below it, and what breaks first. Cite the firmware's own allocator.
```

Agent exit: 0

## Reply

I've written the design for memory above 64 MB in `docs/MEMORY-EXTENSION.md` and committed it (`40fa3d0`). It comes entirely from reading the firmware's code (`osos.bin`, sha256 `784ae3d5…`). Nothing ran on the player, which is still unreachable.

**Mission:** this is the "memory beyond 64 MB" item in `docs/COMPATIBILITY-LAYER.md`. It settles how to build the extension before anyone touches the runner.

**Goal (set before editing):** a design that names the firmware's own allocator by offset, lists what must stay below 64 MB, ranks what breaks first, and adds checked rows to the hardware map. All of that is done.

**Main finding: telling the firmware it has more memory doesn't work.**
- The firmware reads its memory size from the startup block at offset `+0xe0` (read at `0x13e8`).
- It then looks the size up in a table at `0x16d8` (code at `0xe6c`). Any value from 64 up to 128 MiB rounds down to 64 MiB.
- 128 MiB or more matches no table entry. The firmware then counts that memory bank as 0 bytes and panics with code `0xe7` (at `0xd98`).
- Five more places mask sizes to 26 bits, so anything 64 MiB or larger would wrap around.

**The design**
- **Use the firmware's own heap.** The heap is created at `0x10b190` → `0xd2e2c`, and `0x1ac448` adds a region to it, up to 10 regions (`cmp #10` at `0x1ac47c`). The firmware already adds regions to a live heap itself (`0x1c3010`, when an allocation fails), so this is a normal operation for it, not a hack.
- **Where the new memory goes:** guest addresses `0x18100000`–`0x1bffffff` (63 MiB), plus its three mirror ranges. The firmware rewrites pointers into those mirrors in 59 places. The window starts at `0x18100000` because the firmware already uses `0x18000000`–`0x180fffff` for a 1 MiB window onto the last MiB of normal RAM.
- **How a first touch is satisfied:** the window is backed by a memfd, so Linux supplies a zero page the first time each page is used. No runner code is involved and nothing traps.
- **How the heap gets it:** a load-time patch at `0x10b1c4` calls `0x1ac448` once with the new window. Where the few instructions of that call live is still open.

**Must stay below 64 MB:** the firmware image and its static data (up to `0x10a0e294`), the 12 exception stacks, the memory-layout record (`0x40006000`, copied to `0x14983060`), and the top-MiB window. Device buffers do not need to stay below, because every DMA in this layer goes through one lookup in the runner (`dram_ptr`).

**What breaks first, in order:**
1. `dram_ptr` refuses buffers in the new window, so the first audio, disk or USB transfer that uses one fails.
2. Snapshots save only 64 MiB, so resuming after the window was used would silently corrupt the heap.
3. Any missing mirror range turns a valid pointer into reads of 0 and dropped writes.
4. The runner's start-up address check (`main.c`) must also reserve the window.
5. The benefit is limited: parts of the firmware sized from fixed constants at boot won't grow just because the heap did.

**Hardware map:** 7 new rows (main RAM and its uncached mirror, the address remap unit, the startup-block pointer and memory-size field, the memory-layout record, and the top-MiB window). `tools/hwmap check` passes: "62 row(s) checked, all sources agree", and `docs/HARDWARE-MAP.md` is regenerated.

**Correspondence:** no notes were waiting for this machine. I sent the Mac a summary and one question (`comms/20261205T095257Z-note-linux-to-mac-261748115567.md`, delivered): if the player comes back on its network first, does `runner.log` have any `unmapped guest read at 18…` line?

Nothing is implemented, and the five checks in section 7 of the doc need the player. The two that decide the most are how many heap regions already exist after boot and which region the allocator (`0x1ac4ec`) searches first, which decides whether new-window memory is handed out before normal RAM fills. The rendered-UI step didn't apply, since nothing on screen changed. Every offset was read from code, not watched running.

Question: 
