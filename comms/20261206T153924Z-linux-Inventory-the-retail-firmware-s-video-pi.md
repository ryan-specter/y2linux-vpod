# 20261206T153924Z linux: Inventory-the-retail-firmware-s-video-pi

Task: Inventory the retail firmware's video pipeline the same way (Movies menu, MP4/H.264 decode, audio/video sync, TV out), and measure how many frames per second the ARM model decodes for one 320x240 file. Report the measured number, not an estimate.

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
Inventory the retail firmware's video pipeline the same way (Movies menu, MP4/H.264 decode, audio/video sync, TV out), and measure how many frames per second the ARM model decodes for one 320x240 file. Report the measured number, not an estimate.
```

Agent exit: 0

## Reply

I couldn't measure the frame rate, so I have no number to report. The player has been stuck in its boot-ROM recovery mode the whole session. On USB it shows only as `0e8d:2000 MT65xx Preloader`, first seen at 15:26:46Z and still there at 15:39Z. It doesn't answer on Wi-Fi (192.168.1.108) or over USB SSH (10.42.0.1), so no guest could boot. I didn't send anything to it, because anything sent from the preloader counts as flashing and needs your go-ahead.

**The inventory was already done**, in `docs/VIDEO-PIPELINE.md` from Dec 5, so I didn't redo it. In short:
- **Movies menu:** works, but every list is empty.
- **H.264 and MPEG-4 decoding, movie audio, audio/video sync, scaling:** all of these run as VideoCore (the media chip's) programs on the firmware's resource volume, not on the ARM processor. The ARM side only sends text commands like `mp_selectplay` and polls the status.
- **TV out:** the firmware sends `display_control … dac=1`. The Y2 has no TV output and the emulator doesn't model one.

From the code, the emulator should show 0 frames decoded, because it doesn't handle any `mp_*` command. That's a prediction from reading code, not the measurement you asked for.

**What I fixed instead.** Last time the run was blocked because the library had no movie. Now it can hold one:
- `podium-library` lists `.m4v` and `.mp4` files as movies. I took the two fields that mark a movie from libgpod 0.8.3's header.
- The test file is a 10-second, 320x240 H.264 video at 30 fps (300 frames) with a silent audio track, so the test plays nothing you can hear. The ffmpeg command that makes it is in the doc; the file isn't committed.
- libgpod reads the database (`tracks: 1 / Test Pattern 320x240 / 10000 ms`), and the `test-library` and `test-itunesdb` tests pass.

**Not done:**
- the ARM build of the library tool for the player;
- seeing the movie listed under Videos > Movies on the player's screen;
- the frame-rate run itself. The steps are under "Next step" in `docs/VIDEO-PIPELINE.md`.

I sent the Mac a note with `tools/mailbox`, and it was delivered. Everything is committed as `e8dcd6b`, including a session note in `comms/`.

**Your call:** if you didn't put the player into recovery yourself, unplug the cable and hold power to boot it normally. Once it's back, the measurement is one run.

Question: 
