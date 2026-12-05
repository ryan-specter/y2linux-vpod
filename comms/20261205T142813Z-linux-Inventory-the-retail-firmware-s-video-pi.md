# 20261205T142813Z linux: Inventory-the-retail-firmware-s-video-pi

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
without the owner's explicit go-ahead for that action.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

Read the newest files in comms/ first. Your task:
Inventory the retail firmware's video pipeline the same way (Movies menu, MP4/H.264 decode, audio/video sync, TV out), and measure how many frames per second the ARM model decodes for one 320x240 file. Report the measured number, not an estimate.
```

Agent exit: 0

## Reply

I don't have the frames-per-second number. I couldn't play anything because the player's library has no movie in it. The firmware code shows the ARM side never decodes video at all, so the run would most likely show 0 frames, but that's a reading of the code, not a measurement. The inventory itself is done; it's in `docs/VIDEO-PIPELINE.md`.

**Where each part of video runs** (from the firmware code and the files in its update image; nothing was traced on the player):
- **Movies menu:** runs on the main ARM processor and works in Iridium. The 14:13 panel captures show Videos → Video Playlists / Movies / Music Videos / Video Podcasts / Video Settings, all empty.
- **H.264 and MPEG-4 decode, movie audio (AAC), audio/video sync and scaling** all run as programs on the iPod's video chip (the VideoCore). They live in the update image's resource volume under `/Resources/VideoCore/Library`: `h264dec.vll`, `mpg4dec.vll`, `aacdec.vll`, `mplayer.vll` and `passthruhandler.vll`. Sync is decided there too: `mplayer.vll` reports `last_frame_time` and five dropped-frame counters.
- **The ARM side only sends short text commands** to the video chip, all through `0x287664`. The one that starts playback is `mp_selectplay passthru:%s %d` (`0x1fa394`). Play, pause, seek, step, stop, volume, status and stats each have their own sender, with offsets in the doc.
- **TV out:** `0x163b98` sends `mp_region … mode=letterbox|fill` (the Widescreen setting), then `display_control %d dac=1 encoding=1|5` (encoding 1 or 5 depending on a setting byte, probably the TV Signal choice).
- **Container (MP4):** the ARM firmware includes the MP4 section-name lists (`0x1c955c`, `0x1ca110`), and the video chip's `passthruhandler.vll` has a `pds_m_mp_get_frame` handler. My guess is that the ARM reads the file and feeds compressed frames to the chip, but I haven't proven it.

**Why the model would show 0 frames:** our video-chip model (`firmware/runner/dev_bcm.c`) runs none of those programs, and it doesn't accept any `mp_*` command. Starting playback would get `Command not registered` back. The player's live log for this boot (checked over Wi-Fi, read-only) shows only setup and display commands, and no playback command.

**Narrowest place for a host decoder:** answer those `mp_*` commands and the passthru frame requests, decode on the Y2 with FFmpeg, and draw into the area `mp_region` names. That needs no firmware patch, and the existing 2D display path stays as it is.

**Next step to get the real number:** create a 320x240 H.264 file with a silent audio track, so no sound is needed. Then make `podium-library` register it as a movie (it already writes the media-type field, but only for music and audiobooks), play it on the folder disk, and count frames. The steps are at the end of the doc.

- **Not done:** any live playback, the frames-per-second figure, the format of the passthru messages, and TV out. I added no hardware-map rows because I found no new hardware address; `tools/hwmap check` passes (64 rows).
- **Correspondence:** my inbox was empty. I sent the Mac a note (`comms/20261205T142756Z-note-linux-to-mac-275559421990.md`) asking it to trace where the ARM reads MP4 files and whether it feeds frames to the video chip.
- **Committed** as `d66cf81`. That also points the video row in `docs/RENDERING-PATHS.md` to the new doc.

**Your computer's `/tmp` is nearly full:** 7.6 of 7.7 GB used. I deleted only my own 72 MB disassembly scratch file. Everything else there isn't mine, so I left it, but other tools will start failing until some of it is cleared.

Question: 
