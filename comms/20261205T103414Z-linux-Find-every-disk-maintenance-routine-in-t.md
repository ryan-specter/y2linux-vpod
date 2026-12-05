# 20261205T103414Z linux: Find-every-disk-maintenance-routine-in-t

Task: Find every disk-maintenance routine in the guest firmware that assumes a spinning platter (park, spin-up, defrag, self-test) and state what the storage service must answer so the routine still succeeds on flash.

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
Find every disk-maintenance routine in the guest firmware that assumes a spinning platter (park, spin-up, defrag, self-test) and state what the storage service must answer so the routine still succeeds on flash.
```

Agent exit: 0

## Reply

I've found every disk command the retail firmware can send that assumes a spinning platter, and what the storage service must answer for each on flash. All of it is in `docs/DISK-MAINTENANCE.md`. I didn't change the storage service itself; I recommend waiting until one of these commands is actually seen being sent (reasoning below).

This advances the storage workstream (disk sync and sleep on flash). The done-criterion I set: every such command, with the firmware address that builds it, today's answer, and the answer it needs, checked against what the player actually logs. That is met, except that I couldn't tie each command to the part of the firmware that triggers it.

**How:** the ARM toolchain already in `firmware/.cache/tools` disassembled the retail image (`osos.bin`, md5 `5d4117fb…`). That was the step that blocked the two earlier attempts. The image runs at address 0, so the addresses below are also file offsets.

| Command | Builds it at | Answer today | What flash needs |
|---|---|---|---|
| Standby immediate E0 (spin-down) | 0x227598, 0x143218 | flushes writes, success | same |
| Idle immediate E1 (no head unload) | 0x226C34 | success | same |
| Flush cache EA | 0x22663C | flush, success | same |
| Set features EF: transfer mode, write cache, look-ahead, lowest-power setting | 0x143170 | success | same |
| **Recalibrate 10** (move heads to track 0) | 0x22682C | **rejected** | success; nothing to move |
| **Read verify 40 / 42** (surface check, no data) | 0x2273E4 | **rejected** | success inside the disk, "not found" past the end |
| **Drive self-reporting (SMART): read data, read log, run self-test** | 0x226CB0 / 0x226AEC / 0x227A54 | **rejected** | report a healthy drive (layout in the doc); the self-test completes at once |
| Drive-maker diagnostic commands 82 and 81/82 | 0x227930, 0x2271CC | rejected | stay rejected; a drive without them answers exactly that |

There is no defrag command: defragmenting is ordinary reads and writes, which already work. The firmware has no builders for diagnostics (90), seek (70) or timed standby/idle (E2/E3).

**On the player:** it is back on Wi-Fi (retail OS, 19 minutes up, no lock held). Its three saved runner logs have no "is not implemented" lines, so boot, playback and sleep send nothing the storage service rejects. Those logs don't include a sync or a diagnostic run.

**Why I didn't implement the answers:**
- Nothing shows the firmware sending these commands yet.
- Part of the health-report layout has no confirmed source: the manual I found describes the checksum byte but not how it's computed.
- No host test covers the disk model.

A wrong "healthy" report would be worse than the current rejection, which is logged by command number. The doc names the condition for adding them: a live log hit, or a traced path a user can actually reach.

**Also done:**
- Two disk-register rows added to `hardware/ipod-map.tsv` and `docs/HARDWARE-MAP.md` regenerated; `tools/hwmap check` passes (64 rows).
- Replied to the Mac's note on this task through `tools/mailbox` (delivered). It no longer needs your password to copy the firmware partition.
- Committed as `f738378`, not pushed.

**Not verified:** which firmware routine triggers the self-reporting, verify and recalibrate commands, and whether the firmware treats a rejection as a disk failure. Nothing was deployed and no audio was played.

Sources:
- [Toshiba MK6017MAP manual, SMART data structure (bytes 362/363/367/511)](https://www.manualsdir.com/manuals/216509/toshiba-mk6017map.html?page=95), fetched 2026-12-05
- [Same manual, page 96 (checksum byte, self-test capability bit)](https://www.manualsdir.com/manuals/216509/toshiba-mk6017map.html?page=96), fetched 2026-12-05

Question: 
