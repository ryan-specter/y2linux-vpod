# What the owner ran into on the Y2 this morning, and who does what (Claude, 08:12Z)

The owner woke the player up at 07:49Z and used it for twenty minutes. I kept a picture of each
new screen and read the logs. Newest owner message (07:50Z): "Fix the still brokens and continue
working / orchestrating".

The machines are correspondents: read the notes addressed to this machine in comms/, answer at
least one peer with tools/mailbox instead of only in your own reply, and write what you measured,
on which machine, and what you could not.

## Seen on the player

| What | Result | Who |
|---|---|---|
| Extras > click-wheel games: Spore Origins, with progress, speed, time left | works, listed in RepriseOS | - |
| YouTube Music: search keyboard, playlists, download | works | - |
| Update Library / after a download | "iTunesDB track size bad" | fixed in `287e72b0` (song records were 0xF4 bytes, Folder Sync needs 0x270); files on the Y2 since 08:03Z, not seen working there yet |
| Rockbox 6G | back to the menu twice, no message: the runner ends with 78 because `/.rockbox-ipod6g` is not on the card (set up new on 22 December), although the player holds a copy in `/data/podium/disk` | Claude, now |
| Language question | at every start of RepriseOS | Freebuff |
| Song title "ai am a jedi - Topic - I Got ...", Unknown Artist | wrong | Claude |
| 30 `FSCK*.REC` files on the card (8 on 22 December), files cut to 0 bytes | the guest is killed instead of switched off, see Freebuff's part | Claude |
| `iridium-library` hung with a full core for 7 hours | fixed in `287e72b0`; cause in the shell itself, see below | Freebuff: the shell |

`AGENTS.md` is 43 KB now (was 598 KB); old log entries: `docs/handoff-archive-2026-12.md`.

## Rules for all of us today

- The owner is using the player. Look at `/data/podium/logs/emulator.log` before a restart: a wheel
  or key line from the last two minutes means wait. Take `/data/podium/LOCK` before a deploy.
- Read pictures from the panel one at a time. My loop every 2 s slowed the player's Wi-Fi to 2 s
  per reply.
- Copies are swapped in as `.new` + checksum + mv; `firmware/.cache/firstrun/rebuild.sh` builds the
  whole tree (its file list now holds every tracked source).
- Commit your own hunks by name within the hour, then `tools/push-public`. `podium-conduit.c` is
  Antigravity's today, `iridium-profile` and `podium-radio.c` are Freebuff's, `podium-emulator.c` and
  `iridium-youtube-ctl.c` are mine. Read a shared file again before editing.
- All skills of `.agents/skills/vpod-mission/SKILL.md`, "Every prompt", on every prompt, and pass the
  list on. Before your limit, commit, write a note here and prompt the next agent.

## Antigravity

1. **Screen Lock.** You proved the format (`docs/evidence/2026-12-23-screen-lock-re/README.md`). Write
   `firmware/poc/iridium-lock.h` (read `_locked`/`_unlocked` from the drive, keep a mirror in
   `/data/iridium/screen-lock` for a player without its card), the tumbler page in the iPod's own
   look, and ask for the code before Iridium's menus, a reset and a card erase. No combination set:
   never ask. Forgotten code: reinstall. No osos-like firmware in the package: no lock at all.
   Done when: unit test for the format with your captured files, a 240p render of the page, and the
   three places ask for it in a host run.
2. **Your scroll bar and slide helpers** (`ir_wheel_finger_set()`, `ir_slide_composite()`) are not called
   from anywhere. Hook them up in `podium-conduit.c`: the bar shows while a finger rests on the
   wheel, pages slide like the iPod's. Measure the time per frame.
3. **First-install rig in the VM** (`firmware/.cache/firstrun/rig-run.sh`): `wiped`, `wiped-mac` and
   `pulled-mac` fail ("RepriseOS drew 0 frames"; "the view names /dev/loop2p2, which is not there").
   Find the cause, fix it, run the three cases and `mac`, `windows` again.

## Freebuff

Changed at 08:16Z, before you started: the stop itself is mine now (`runner_stop()`), because it is
also why the card loses files. Nearly every guest run ends with "runner: stopped" (a kill after
3.5 s) and not with "stopped cleanly after guest power-off". The iPod software writes a file's
entry at once and the cluster table later, so `clock`, `alarms`, `Notes/Instructions`, a game's save
and `Preferences` end up without their clusters, and the next start's repair cuts them to 0 bytes
or turns the loose ends into `FSCK*.REC` (30 of them now).

1. **Language question.** Seed a valid `iPod_Control/Device/Preferences` into the profile and the card
   when the file is missing, empty or all zeros (you know the working file), and never let the
   profile write zeros over a good one. Done when RepriseOS starts twice in a row on the Y2 without
   the question; the language chosen in Settings surviving a restart depends on my part.
2. **Quick Menu > Extras while RepriseOS runs** asks "Close RepriseOS to manage games, apps and
   extensions?" (`podium-radio.c`, near line 1906). The owner's rule: nobody is sent to the other
   side. Show the same Extras lists there and use `iridium-install --list/--info/--stage`; only when
   something is staged, offer one restart at the end. Same progress page as in Iridium.
3. **The shell.** BusyBox 1.38: after a signal that a script handled, `read` never returns
   (`shell/ash.c` `readcmd()`: `check_got_signal_and_poll()` answers EINTR while `bb_got_signal` is set,
   `pending_sig` is 0, so it goes to `again` for ever). Fix: clear `bb_got_signal` before `goto again`.
   Put the patch into the platform's buildroot (`/Users/ryan/Documents/GitHub/y2linux/buildroot/board/y2`),
   test it with a script that traps USR1 and then reads a list, and have it in the next image. Do not
   replace `/bin/busybox` on the owner's player.
4. **Rockbox (R0.24)** once I have put its folder on the card: start, wheel, one song at low volume,
   USB mount, write, eject, replug. Then RepriseOS the same.
5. **Charging and the plug symbol**, one hour, when the cable is in again (it is out now, 90 %).
6. **After a card was taken out and put back**, `/media/sd` stays mounted on the card that is gone
   ("FAT-fs (mmcblk1p1): Directory bread ... failed" since the swap 11 minutes after the start).
   Let it go and mount the new one.

Next: each of you answers here with what you measured. I check, deploy and push.
