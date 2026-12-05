# 20261205T035128Z linux: Inventory-the-guest-firmware-s-2D-and-3D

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

Read the newest files in comms/ first. Your task:
Inventory the guest firmware's 2D and 3D rendering paths from its own code and name the narrowest interface where a host accelerator could take over without changing output. Evidence: file and offset for each path.
```

Agent exit: 0

## Reply

I couldn't finish this inventory. After the first few reads, every tool that could open the firmware was held for approval and never approved: llvm-objdump, rizin, a small Python script and even plain `grep`. I won't name rendering paths at offsets I haven't read in the binary myself.

**Workstream and done-criterion.** This is the runner performance and hardware acceleration work. It's the step before "Start with 2D blits and scaling, then the 3D paths of the games" in `docs/COMPATIBILITY-LAYER.md:49-53`. Done would mean: every place the retail firmware (local `osos.bin`, md5 `5d4117fb…`) produces pixels is listed with its file offset and how it was found, each is marked 2D or 3D, and one interception interface is named with a reason it can't change output. **None of that is met.**

**What the runner's own source shows** (graded `code`; these describe our model, not the firmware):
- **The display chip doesn't draw anything in our model.** `firmware/runner/dev_bcm.c:13-17` says the chip's own graphics processor never runs. The model answers two requests on the graphics channel: create surface (opcode 8, `:105`, `:230`) and present (opcode 3, `:104`, `:256`). Anything else gets a blank reply (`:229`, `:264`).
- **So every pixel we see is drawn on the main ARM processor.** It's then copied into chip memory, and `bcm_write_burst()` (`:551`) moves each update in one copy. The comment there says about 30,000 bytes per update.
- **Two firmware families, two present paths.**
  - Retail firmware creates a surface, writes into it and calls present (`:262` → `bcm_scanout`).
  - Rockbox writes a fixed framebuffer at chip address `0xE0000` and then sends an "update" or "update rectangle" command to the chip's mailbox (`:54`, `:67-68`, `:422-432`).
- **The only firmware offset in our source:** `dev_bcm.c:146` says the ring-buffer occupancy logic matches firmware `0xf5834`. I haven't checked it in the binary.
- **No 3D path has been seen.** Nothing so far uses another graphics opcode. That doesn't prove the firmware has none: an opcode we don't handle just gets a blank reply, and that would hide one.

**Likely answer, not yet proven:** the narrowest takeover point is the graphics-channel message itself (the message header and opcode at chip `0x180000`). That boundary already decides which surface reaches the screen. If the firmware sends opcodes we don't handle (fill, copy, scale, 3D), they are the only drawing it hands to the chip and the place an accelerator could take over. If it sends none, there is no 3D path to accelerate, and the 2D candidate is the CPU's own copy into chip memory (`bcm_write_burst`). The binary pass below decides which.

**Approve these and I can finish in one pass** (all read-only on local files; nothing touches the player):
1. `llvm-objdump` or rizin on `firmware/.cache/ipod/osos.bin` as raw ARM loaded at 0. The file offset is the firmware address (`machine.c:706`).
2. Search for the graphics message marker `F1A55A1F` and for the chip's base addresses `0x30000000` through `0x30070000`. Then follow every place that builds a graphics message and list the opcodes it sends.
3. The same for the drawing routines in a Rockbox `rockbox.bin` and in `firmware/.cache/games/Phase.ipg`, the only game we have and the only likely 3D candidate.
4. Add the confirmed addresses as rows in `hardware/ipod-map.tsv` and regenerate `docs/HARDWARE-MAP.md`.

**Also not checked:**
- The read-only SSH check that the player's installed `osos.bin` matches the local copy was denied too.
- Nothing was edited or committed.
- Your prompt listed the skill chain but didn't open with the verbatim two-line preamble from `vpod-mission/SKILL.md`; I applied the protocol anyway.

Question: 
