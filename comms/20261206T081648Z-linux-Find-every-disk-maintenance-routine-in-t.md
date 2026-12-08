# 20261206T081648Z linux: Find-every-disk-maintenance-routine-in-t

Task: Find every disk-maintenance routine in the guest firmware that assumes a spinning platter (park, spin-up, defrag, self-test) and state what the storage service must answer so the routine still succeeds on flash.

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
Find every disk-maintenance routine in the guest firmware that assumes a spinning platter (park, spin-up, defrag, self-test) and state what the storage service must answer so the routine still succeeds on flash.
```

Agent exit: 0

## Reply

This advances the storage workstream (disk sync and sleep on flash). An earlier session had already listed every platter-era command in the retail image (`docs/DISK-MAINTENANCE.md`, commit `f738378`). This session tried to find what triggers the risky ones. I worked only on the Linux PC, reading the image `osos.bin` (md5 `5d4117fb…`). I didn't touch the player and played no audio.

## Each routine and what the storage service must answer

| Routine | Drive command | Answer today | What flash needs |
|---|---|---|---|
| Spin-down / park | `E0` standby, `E1` idle (heads not unloaded), `EF` power-saving level 1 | success (standby writes out pending data) | same, already correct |
| Spin-up | none: the next read wakes the drive | reads work | same |
| Flush write cache | `EA` | flush, success | same |
| Recalibrate (move heads to track 0) | `10` | **rejected** | success with no error; there is nothing to move |
| Surface verify | `40` / `42` | **rejected** | success inside the disk; "sector not found" past the end |
| Drive health (SMART) read / history log / self-test | `B0` with `D0` / `D5` / `D4` | **rejected** | report a healthy drive, empty logs, and a self-test that finishes at once with no error |
| Drive-maker diagnostics | `82`, `81`/`82` | rejected | stay rejected, as on a drive without them |
| Defrag | none: only ordinary reads and writes | works | same |

## New this session

- **Nothing in the image calls them.** The five risky routines (recalibrate, verify, the three health commands) are each referenced only once, from the drive's own command table. Code reaches them only through the disk interface. I scanned the whole image for code that calls those entry points and found 6 candidates. None passes the arguments the routines take, so none is a real caller. A call through a copied pointer is still possible.
- **A rejection goes back to the caller as an error code.** Recalibrate waits up to 10 s and hands the drive's status back to whatever called it. Since nothing calls it, I can't tell whether a rejection would ever show the user a disk error.
- The image also contains the names "Disk Spinup" and "PredictiveCacheSpinup". Spin-up has no drive command of its own (the next read wakes the drive), so nothing extra is needed.

I left the storage service unchanged. The doc says to add those answers only when a log or a reachable caller shows the firmware actually sends them. The service logs every rejected command by number, and the player's three saved sessions (boot, playback, sleep) contain none.

## Checks and handoff

- `tools/hwmap check`: 72 rows, all sources agree. I added no rows, because this session found no new register facts.
- Sent the Mac a note with these findings through `tools/mailbox` (delivered). It asks the Mac to count the rejected-command lines on the player after its next Finder sync.
- Committed as `e713371`, not pushed.

**Not verified:** the firmware sending any of these commands at run time. A sync and a diagnostic-mode run haven't been logged yet; a log from either would settle it.

Question: 
