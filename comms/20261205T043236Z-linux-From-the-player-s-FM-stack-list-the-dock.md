# 20261205T043236Z linux: From-the-player-s-FM-stack-list-the-dock

Task: From the player's FM stack, list the dock-connector accessory messages a firmware expects for an FM radio, with the source of each message, and say which ones the stack can already answer.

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

Read the newest files in comms/ first. Your task:
From the player's FM stack, list the dock-connector accessory messages a firmware expects for an FM radio, with the source of each message, and say which ones the stack can already answer.
```

Agent exit: 0

## Reply

I have the list from the player's FM stack. Two parts could not be done: the disassembler and the host test both needed your approval, which wasn't granted. So **nothing below has been checked against the retail firmware's own code**. It is what our accessory, `firmware/runner/dock.c`, implements and expects.

**Mission and goal:** this is the accessory workstream. The goal was to find out what a retail firmware needs from the radio accessory before its **Radio** menu appears, and which of those messages we already answer. That criterion is half met: the stack side is complete, the firmware side is not.

**What the firmware has, from a string scan of `firmware/.cache/ipod/osos.bin`** (offsets are file offsets): an accessory-protocol stack (`CIapIncomingProcessThread` @0x1d6410, `CIapOutgoingProcessThread` @0x1d7520, `AccessoryDetectTask` @0x25d70c), a radio UI in every language ("Radio" @0x2b4694, "Radio-Region" @0x2bae60, "RDS ist deaktiviert" @0x2bb0a8), and `iPod_Control/Device/radio` @0x242a50. So the firmware does have a radio app. Which messages it sends is not yet proven from its code.

## The handshake (General lingo 0x00)

| Message | Sent by | Where in our stack | Answered? |
|---|---|---|---|
| StartIDPS 0x38 | accessory | `dock.c:493` | **Sent** |
| IdentifyDeviceLingoes 0x13 (mask 0x8D, options 0x0E, device ID 3) | accessory | `dock.c:502-535` | **Sent** |
| EndIDPS 0x3B | accessory | `dock.c:543` | **Sent** |
| ACK 0x02 | firmware | `dock.c:899-906` (moves to the next step) | **Yes** |
| RequestLingoVersion 0x0F → ReturnLingoVersion 0x10 | firmware | `dock.c:929-941` (General and RF Tuner, version 1.0) | **Yes** |
| GetAccessoryInfo 0x27 → RetAccessoryInfo 0x28 | firmware | `dock.c:943-957`, but only info type 0x03 (lingo version) | **Partly**: every other type gets "bad parameter" |
| Authentication, 0x14–0x1F | firmware | `dock.c:966` only logs them when tracing; `dock.c:959` then refuses them as a bad parameter | **No** |

## Radio commands (RF Tuner lingo 0x07, all in `dock_tuner`, `dock.c:741-893`)

| ID | Message | Answered? |
|---|---|---|
| 0x01→0x02 | GetTunerCaps / RetTunerCaps | Yes (`:743`): FM EU/US, power, notifications, 100 kHz steps, seek, RDS, signal level, stereo |
| 0x03→0x04 | GetTunerCtrl / RetTunerCtrl | Yes (`:753`) |
| 0x05 | SetTunerCtrl | Yes (`:757`); raw RDS is refused |
| 0x06→0x07, 0x08 | Get / Ret / SetTunerBand | Yes (`:768`, `:771`) |
| 0x09→0x0A, 0x0B | Get / Ret / SetTunerFreq | Yes (`:781`, `:784`), 87.5–108 MHz |
| 0x0C→0x0D, 0x0E | Get / Ret / SetTunerMode | Yes (`:799`, `:802`) |
| 0x0F→0x10, 0x11 | Get / Ret / SetTunerSeekRssi | Yes (`:811`, `:815`) |
| 0x12 → ACK + 0x13 | TunerSeekStart / TunerSeekDone | Yes for analog seeks 0x01–0x08 (`:687-736`); HD seeks are refused |
| 0x14→0x15 | GetTunerStatus / RetTunerStatus | Yes (`:824`) |
| 0x16→0x17, 0x18 | Get / Ret / SetStatusNotifyMask | Yes (`:830`, `:834`) |
| 0x19 | StatusChangeNotify (sent unprompted) | Yes (`dock_notify`, `:1041`) |
| 0x1A→0x1B | GetRdsReadyStatus | Yes (`:838`): RadioText and station name |
| 0x1C→0x1D | GetRdsData / RetRdsData | Yes for those two types (`:847`); any other type fails |
| 0x1E→0x1F, 0x20 | Get / Ret / SetRdsNotifyMask | Yes (`:875`, `:880`) |
| 0x21 | RdsReadyNotify (sent unprompted) | Yes (`:1016-1037`) |

Anything else on this lingo is refused as a bad parameter (`:889`).

## The gaps

1. **Authentication is the blocker.** The accessory now identifies as Apple's Radio Remote with "authenticate immediately" (`dock.c:520-534`), but it refuses every authentication command. A firmware that enforces authentication will therefore drop the radio commands, and the Radio menu won't appear. The commands can't be answered properly without Apple's authentication chip.
2. **The doc is out of date.** `docs/FM-RADIO.md` still says the identification names General and RF Tuner only and uses the unauthenticated option with device ID 0. The code now sends mask 0x8D (adding Simple Remote and Display Remote), options 0x0E and device ID 3. I did not fix it, because that wasn't the task.
3. **Two declared lingos are silently dropped.** Because the mask includes Simple Remote (0x02) and Display Remote (0x03), the firmware may send packets on those lingos. `dock_dispatch` drops them without any reply (`dock.c:976`).

Not checked:
- The disassembly of the firmware and the run of `test-dock.sh` both needed approvals that weren't given. Approve them and I can trace which commands the firmware actually sends from its accessory-protocol threads.
- The player is offline, so there is no live trace.
- The table numbers cited in the code (3-93, 3-99, 3-109 and so on) were not checked against a dated copy of the protocol spec. Without the firmware check, none of the hardware map rows are backed, so I added none.

Question: 
