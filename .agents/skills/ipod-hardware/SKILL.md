---
name: ipod-hardware
description: The device map for Iridium. Use before touching anything that reads or writes iPod memory, MMIO registers, interrupt lines, NOR identity, USB/SCSI behaviour or dock contacts, and whenever a task perfects a function whose addresses or bits were not already recorded. Pairs with vpod-mission (mission, goal, ponytail, deep-research, reverse-engineer-anything, impeccable).
metadata:
  version: "1"
---

# The hardware map

`hardware/ipod-map.tsv` is the single place this project states what the device
is: addresses, register bits, IRQ numbers, USB and SCSI encodings, NOR identity
offsets, dock contacts and the player's Linux interfaces. `docs/HARDWARE-MAP.md`
is generated from it for people. `tools/hwmap` checks it and renders it.

## Use it before you guess

    tools/hwmap list            # everything, one line each
    tools/hwmap list mmio       # just the register window
    tools/hwmap show <id>       # meaning, source and grade for one row

If a fact is missing, that is a finding, not permission to invent one. A session
that needs an address it cannot find either locates it in a file in this tree
and adds a row, or writes the question in `comms/` and leaves the work blocked.

## What a row means

Columns: `id`, `kind`, `address`, `name`, `meaning`, `source`, `evidence`,
`grade`. `source` is a file in this tree and `evidence` is text that must appear
in it; `tools/hwmap check` fails when that stops being true, so the map cannot
outlive the code it describes.

`grade` says how the fact is known, and it is not decoration:

- `live` - seen on the player or measured against it. Say how in the commit.
- `code` - implemented in this tree, provable by reading the cited file.
- `doc` - stated in a design document, not yet in code. A `doc` row for a
  finished function is a lie in waiting: upgrade it or delete it.

## Adding facts as you perfect functions

The map grows with the work, not in a separate documentation pass:

1. Change the code, and note every offset, bit and opcode the change depended on.
2. Add one row per fact, citing the file and the literal text that proves it.
3. `tools/hwmap check` (and `firmware/poc/tests/test-hwmap.sh`) must pass.
4. `tools/hwmap doc` regenerates `docs/HARDWARE-MAP.md`; commit both together.
5. If the evidence came from the player at runtime, grade it `live` and put the
   measurement in the handoff log and in the `comms/` file for that session.

Do not add a row for something you have not read or measured. An inferred value
belongs in the session's `comms/` file as an open question, with what would
settle it.

## Evidence rules for device claims

- A claim about firmware behaviour needs a file and offset, a call path, or a
  trace from the bridge. "Likely" and "should" are not evidence.
- Name the hardware and the encoding: "PORTSC.HS, bits 27:26" beats "the speed
  bit". Units and bit numbering always belong in `meaning`.
- Never write another project's name, repository, author or commit id into the
  map or any document (AGENTS.md 1). State the fact about the device.
- A negative result is useful: "no MODE SENSE page 8 write appears in the trace"
  is a fact worth recording in `comms/`, and it stops the next session repeating
  the search.

## Where this connects

- `docs/COMPATIBILITY-LAYER.md` - what the layer must provide, and why the
  firmware is never patched to make our side easier.
- `docs/SYSTEM-MODEL.md`, `docs/CLASSIC-6G.md` - the platform description the
  `cpu` rows come from.
- `docs/USB-BRIDGE.md`, `docs/USB-SYNC.md`, `docs/USB-TRACE.md` - the USB and
  SCSI rows and the measurements behind them.
- `docs/COUNCIL.md` - the loop that keeps this current: each session that lands
  a hardware-dependent change owes the map its rows.
- `tools/council` - every generated prompt names this skill; a session that
  cannot reach the map must say so in its `comms/` file rather than proceed.
