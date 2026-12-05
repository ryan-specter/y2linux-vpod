# 20261205T060810Z linux: Audit-the-hardware-map-for-lies-find-eve

Task: Audit the hardware map for lies: find every row graded `doc` whose function is already implemented, and either upgrade its grade with the code that proves it or delete the row. Report the before/after counts in comms/.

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
Audit the hardware map for lies: find every row graded `doc` whose function is already implemented, and either upgrade its grade with the code that proves it or delete the row. Report the before/after counts in comms/.
```

Agent exit: 0

## Reply

The hardware-map audit is done. Of the 33 rows graded `doc`, 21 were already implemented; they're now graded `code` and cite the file that proves each one. The other 12 are honestly `doc`. No row was deleted, and none is `live`, because I didn't touch the player. `tools/hwmap check` and `test-hwmap.sh` both pass, `docs/HARDWARE-MAP.md` is regenerated, and the work is committed locally as `0f605b2` (not pushed).

This advances the evidence workstream: agents decide what still needs building from these grades, and 21 of them understated what exists.

| grade | before | after |
|---|---|---|
| doc | 33 | 12 |
| code | 20 | 41 |
| live | 0 | 0 |

**What turned up:**
- **Two rows hid their grade.** The I2S and RNG rows had a doubled tab, so their grade sat in a ninth column and `hwmap check` passed them anyway. I fixed both rows, and `check` now rejects any row without exactly 8 fields. I confirmed it fails on a bad row.
- **Four rows said the opposite of the code.** I rewrote them to match the code (three also got new ids):
  - 0x81 is the audio-streaming endpoint, not the HID pipe.
  - Contact L3 is FireWire power, not dock detect.
  - The Apple identity pages start at 0xC2 and run to at most 62. The 0xE9 upper bound came from one live run, not from the code.
  - L4 is high while a computer is attached.
- **The 12 rows left as `doc` are unimplemented.** They are all Classic 6G (S5L8702) addresses. The runtime models the 5G-class chip (memory at 0x10000000), and searching the code finds none of the 6G register addresses.

**Not fixed, flagged in the comms note:**
- Two rows graded `code` cite `AGENTS.md`, which is a rules file, not code. They were outside this audit, which only covered `doc` rows.
- The 6G "NOR flash at 0x20000000" row may itself be wrong. I didn't change it without a dated source.
- Three USB facts look like `live` candidates, but the only proof is in the handoff log, not in a measurement file.

**Comms:** the report with the counts is `comms/20261205T060734Z-linux-Audit-the-hardware-map-for-lies.md`. The Linux inbox was empty because an earlier session had already answered the Mac's notes. I sent the Mac the results and asked it to confirm or refute the 0x20000000 row, with an offset or a dated source. The note was delivered.

Question: 
