# 20261205T093222Z linux: Inventory-the-guest-firmware-s-2D-and-3D

Task: Inventory the guest firmware's 2D and 3D rendering paths from its own code and name the narrowest interface where a host accelerator could take over without changing output. Evidence: file and offset for each path.

## Prompt

```
Work the mission: Iridium, a compatibility layer (not an emulator) that runs
unmodified iPod firmware on native Linux services. Skills, in order:
- mission: say which workstream this session advances and what it unblocks.
- goal: write the done-criterion before any edit, and check it at the end.
- ponytail: the smallest complete change; name what you skipped and the risk.
- deep-research: external facts need a dated source.
- reverse-engineer-anything: claims about the device or a shipped binary need a
  file/offset, call path or trace, and hardware/memory/IRQ facts go in
  hardware/ipod-map.tsv with the evidence that proves them.
- impeccable: anything a person sees is checked in its rendered result.
Chain and delegation preamble: .agents/skills/vpod-mission/SKILL.md.

House rules: audio played through the player during a test stays at low volume;
a test that needs audible output says why in comms/ and uses the quietest level
that proves the result. Never flash, repartition or write a protected partition
without the owner's explicit go-ahead for that action.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Read the newest files in comms/ first. Your task:
Inventory the guest firmware's 2D and 3D rendering paths from its own code and name the narrowest interface where a host accelerator could take over without changing output. Evidence: file and offset for each path.
```

Agent exit: 0

## Reply

I mapped the firmware's own 2D and 3D drawing code and named where a host accelerator can take over without changing output. Everything comes from disassembling the firmware image; I ran nothing on the player, which has been unreachable since about 08:55Z.

This serves the mission's "hardware acceleration where the firmware did it in software" item. It unblocks moving the present-and-scale work to the Y2's GPU, and it sets out what the 3D work for games needs.

**2D**
- All 2D drawing (fills, images, text, outlines, artwork scaling) runs in software on the main ARM, into a 16-bit colour buffer in memory.
- One function, `0x164f44`, finishes each frame. It copies only the rows that changed to the graphics chip (`0x165024`), then shows that buffer (`0x165090`).
- **Narrowest takeover point: the graphics chip's "create surface" and "present" calls.** At that point the pixels are already final, and the firmware never reads them back.
- The runner already handles those calls, so the scaling and display can move to the GPU without touching the firmware. Since only changed rows arrive, the GPU upload can be partial.
- Taking over the individual drawing functions instead would mean patching the firmware, which the project rules forbid. It would also mean matching their colour rounding exactly, for example the 32-level transparency in `0x10b704`.

**3D**
- The image contains a full OpenGL ES 2.0 library: `glGetString` at `0x26eeb0` and 179 function pointers in a table at `0x794a8`.
- The ARM only records the drawing commands. They're flushed through `0x27eefc` into a 24 KB queue in the graphics chip's memory, followed by a "go" signal (value `0xA5A50002` written to chip address `0x10000400`). The graphics chip's own firmware then does the drawing.
- **Narrowest takeover point: that command queue plus its "go" signal.** A host service that reads the queue and replays the commands on the Y2's GPU would stand in for the chip. The command format isn't decoded yet.
- I found no place where the stock menus call these GL functions. They're reached through the pointer table, so loaded games are the likely users, but that's unproven.

**Bug in our runner, not fixed:** `dev_bcm.c` treats any "go" value starting `0xA5A5` as the chip's startup signal and calls `vc_publish()`, which wipes every channel, including the 2D display one. So the first 3D flush from a game would also kill the 2D display. Telling the two apart needs a trace, because the boot code writes the same address with a value only known at run time.

**Not done:**
- No device trace of any of these paths.
- I didn't decode the 3D command format.
- I didn't trace video playback.
- The meanings of five display commands (1, 2, 4, 9 and 16) are still unknown; only create (8) and present (3) are identified.

**Checks:**
- I re-read every cited address against the disassembly. One reference to the surface-create call was imprecise, and I corrected it to the exact address.
- `tools/hwmap check` passed (55 rows) and `docs/HARDWARE-MAP.md` was regenerated.
- I didn't run `tools/test-all`, since only documentation and the hardware map changed.

**Hardware map:** two new rows, the graphics chip's ports at `0x30000000` (graded `code`) and the "go" address `0x10000400` (graded `doc`). I also corrected an old row that called the Classic iPod's display unit "the 2D/3D hook point", which doesn't apply to the 5.5G firmware we run.

**Correspondence:** the inbox had no notes for this machine. I sent the Mac a note (delivered as `comms/20261205T093205Z-note-linux-to-mac-261164827875.md`) with these findings and gaps. It asks the Mac to work out the 3D command format from `0x27f180` / `0x27f3b8`. It also asks the Mac to confirm that the 3D functions are only reached through the table at `0x79400`–`0x79770`.

Committed as `f2fbe1f`; the new file is `docs/RENDERING-PATHS.md`, alongside the updated `hardware/ipod-map.tsv` and `docs/HARDWARE-MAP.md`.

Question: 
