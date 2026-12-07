# Video pipeline of the guest firmware

Which code in the retail firmware plays a movie, where each step runs, and
where a host decoder can take over without changing what the panel shows.

- **Guest:** `osos.bin`, retailOS for the iPod 5.5G (PP5022 + BCM2722), md5
  `5d4117fbd3d43c74ed960fa62e7115d1`. Offsets are file offsets, which are
  also guest addresses (the image runs from its 0 alias).
- **Resource volume:** the `rsrc` image of the same firmware update
  (`Firmware-25.6.3`, at byte `0x73b000`; its FAT16 volume "iPodResources"
  starts `0xe00` into that image). The guest names its VideoCore program
  folder with `set_vll_dir /Resources/VideoCore/Library`.
- **Evidence grade:** static, from disassembly and the resource volume's
  files (2026-12-05, Linux workstation), plus one live fact: the panel
  captures of 2026-12-05 14:13 (`docs/evidence/media-20261205-141342/`). No
  movie has been played in Iridium yet, because the library holds none.

## Summary

| Step | Runs on | Evidence | Status in Iridium |
|---|---|---|---|
| Videos / Movies menus | ARM (retail UI) | live panel: Videos lists Video Playlists, Movies, Music Videos, Video Podcasts, Video Settings | **works**, but every list is empty |
| Choosing the file, transport controls | ARM, text commands to the VideoCore | `mp_*` senders below | commands are refused by the model |
| MP4 container demux | ARM keeps atom tables; samples are handed to the VideoCore on request | atom tables `0x1c955c`, `0x1ca110`; `passthruhandler.vll` exports `pds_m_mp_get_frame` | not traced |
| H.264 / MPEG-4 decode | **VideoCore** (`h264dec.vll`, `mpg4dec.vll`) | resource volume, below | **does not exist**: the model runs no VideoCore code |
| Movie audio (AAC) | VideoCore (`aacdec.vll`) | `mp_get_stats audio`, `mp_setvol` | does not exist |
| Audio/video sync | VideoCore (`mplayer.vll`) | its stats: `last_frame_time`, `lost_frame_assert_*` | does not exist |
| Scaling to panel or TV | VideoCore (`mp_region ... mode=letterbox/fill`) | `0x163b98`, `0x164bd0`, `0x1f9354` | does not exist |
| TV out | VideoCore DAC (`display_control %d dac=1 encoding=%d`) | `0x163b98` | not modelled |

**Decode rate of the ARM model for a 320x240 file: not measured.** On
2026-12-05 the library had no movie entry. Since 2026-12-06 `podium-library`
lists `.m4v`/`.mp4` files as movies (media type 2 at `mhit+0xd0`, movie flag
at `+0xb1`; libgpod 0.8.3 parses the entry), so the fixture exists. The run
itself is still owed: at 15:26Z the player came up on USB only as the MediaTek
preloader (`0e8d:2000`) and stayed there, with no SSH on Wi-Fi or USB. What the code says the run
would show: the ARM side does not decode video at all, and the model refuses
the command that starts playback (`firmware/runner/dev_bcm.c`
`vc_gencmd_names` has no `mp_*` entry, so `mp_selectplay` gets
`error=1 error_msg="Command not registered"`). That is a prediction from code,
not the measurement the task asked for; see "Next step".

**Narrowest interface for a host decoder:** the VideoCore media-player
service, i.e. the `mp_*` text commands on the VideoCore command channel plus
the passthru sample handler. Every decoded pixel, the A/V clock and the scaling
live behind it; the ARM only names a file, asks for a region and polls status.
A host service that answers those commands (FFmpeg decode on the Y2's CPU,
present into the overlay region) stands where the VideoCore stood, with no
firmware patch. The 2D display channel (`RENDERING-PATHS.md`) stays as it is:
movie frames never pass through it.

## 1. The VideoCore programs (resource volume)

`/Resources/VideoCore/Library` on the resource volume:

| File | Bytes | md5 | What its symbols/strings show |
|---|---|---|---|
| `mplayer.vll` | 51,620 | `466ba02ee477497c1ce3075ffac7ca9d` | the `mp_*` command set (`mp_play`, `mp_stop`, `mp_seek`, `mp_step`, `mp_pause`, `mp_ff`, `mp_rewind`, `mp_paint`, `mp_region`, `mp_set_ap`), `letterbox`, `error_msg="no video stream"`, A/V stats |
| `passthruhandler.vll` | 6,528 | `280742b1d4256a5d88febbd591b8b194` | `passthru_message_handler`, `pds_m_mp_selectplay`, `pds_m_mp_seek`, `pds_m_mp_get_frame`, `pds_m_mp_stop` |
| `h264dec.vll` | 106,960 | `c58cffcb08e2cd7f75bb935b90018592` | `H264DecodeFrame`, `decode_one_frame`, `vc_DeblockFrameOneLine`, frame store |
| `mpg4dec.vll` | 147,232 | | MPEG-4 part 2 decoder (`mpeg4dec_*` DMA symbols) |
| `aacdec.vll` | 52,664 | | AAC decoder (`aacdec_sync`) |
| `slideshow.vll` | 47,940 | | photo slideshow (photo pipeline, not this document) |

`/Resources/VideoCore/Boot` holds `vmcs.bin` (201,376 bytes, the VideoCore
firmware the model replaces) and `RenderServer.bin` (104,540).

The stats `mplayer.vll` reports are the A/V sync record: `last_frame_time`,
`num_frame_buffers`, `last_displayed_frame`, `framenum_checksum` and five
`lost_frame_assert_*` counters (discards, overflow, decoding, starvation,
packet order). So frame pacing and drop decisions are made on the VideoCore,
against its own audio clock; the ARM only reads them.

## 2. The ARM side (osos.bin)

Every command below is formatted into a buffer and sent by `0x287664`, the
VideoCore text-command sender in the chip driver (`0x286a00`-`0x289700`, see
`RENDERING-PATHS.md` §1); it has 35 call sites.

| Function | Command it sends | Evidence (string, reference) |
|---|---|---|
| `0x1fa394` | `mp_selectplay passthru:%s %d` (open a stream through the passthru handler; `%s` from the player object at `+41`) | `0x1fa450`, `add r1, pc` at `0x1fa410`, sent at `0x1fa428` |
| `0x1f8e84` | `mp_play` | `0x1f8ee0`, ref `0x1f8ec8` |
| `0x1fa5b4` | `mp_pause` | `0x1fa618`, ref `0x1fa5c0` |
| `0x1fa470` | `mp_seek %d` | `0x1fa4b8`, ref `0x1fa48c` |
| `0x1fa4c4` | `mp_step %d`; also tests the reply for ` no_video` | `0x1fa534` / `0x1fa540` |
| `0x1f91bc`, `0x1fa54c` | `mp_stop` | `0x1f9244`, `0x1fa580` |
| `0x1f90f4` | `mp_setvol 0` (movie audio volume is the VideoCore's) | `0x4fc2c0`, literal pool `0x1f91ac` |
| `0x1f9404` | `mp_get_status` → `duration`, `elapsed`, `paused`, `state` (`idle`, `eof`, `suspended`, `playstill`) | `0x1f96a8` |
| `0x1f9754` | `mp_get_stats video` / `mp_get_stats audio` | `0x1f996c` / `0x1f9980`, sent at `0x1f97b0` |
| `0x1f92f4`, `0x1f9354`, `0x164bd0` | `mp_region display=%d dest="%d %d %d %d" [mode=%s]` | `0x1f9328`, `0x1f93d4`, `0x164c4c` |
| `0x163b98` | `mp_region display=%d dest=fullscreen mode=%s` with `letterbox` when the setting byte at `+12` is set, else `fill`; then **TV out:** `display_control %d dac=1 encoding=%d`, encoding 1 when the byte at `+14` is 1, else 5 | `0x163c10`, `0x163bfc`/`0x163c08`, `0x163c40` |
| `0x1afb60` | `set_vll_dir %s` | `0x1afc94` |

The ARM also carries MP4 atom-name tables (`tkhd edts elst mdia mdhd minf
stbl stsd stco co64 stsc stsz stts stss` at `0x1c955c`; `trak … mp4v avc1`
at `0x1ca110`; `moov mvhd trak mdia hdlr` at `0x1cdf64`) and a codec-name
table (`VideoCodecs`, `H.264`, `H.264LC`, `MPEG4` from `0x177128`, referenced
at `0x176d64`). Their readers were not followed; with `pds_m_mp_get_frame` on
the VideoCore side, the likely split is that the ARM walks the sample tables
and serves compressed samples on request. That split is **unproven** until a
trace shows the passthru messages.

### The screen handover (photo viewer, video player)

Both bugs the owner reports - the panel going black when Center is pressed on
a full-screen photo, and when a video is selected - come from the same
handover, and the handover is to code that does not exist here.

| Step | Address | What it does |
|---|---|---|
| photo module | `0x16e8e8` | the only caller of `set_mode`; sets `[r4+0xa0/0xa1/0xac] = 1`, then `0x16d740`, `set_mode`, `0x16ebf4`, `0x16ced8`, `0x16f010`, `0x16d4b8(r4,1)` |
| `set_mode` | `0x1c77b8` | modes 1/2/3 = 320x240 LCD, 720x480, 720x576 (display 0/2/3) |
| slideshow start | `0x1c7874` | `[obj+24]` set: skip; else `load_lookup(9)` (`0x2890f0`), and if that is -1 `load_application(9)`; a failure returns at `0x1c78f8` |
| black region | `0x1c7840` | `set_mode` sends `ss_selectplay i:black?width=%d&height=%d` **unconditionally**, even after the load failed |
| video select | `0x164bd0` | `0x1f9158` first, then `mp_region display=%d fullscreen mode=%s` (`0x164c4c`, `letterbox`/`fill`) |
| video start | `0x1f9158` | `load_lookup(4)`; if -1 `load_application(4)`; on -1 it returns at `0x1f91a0`, so no `mp_*` command is sent and nothing plays |
| `load_application` | `0x28921c` | sends `load_application %s`, parses the reply with `0x287250` for the key `task` (`0x2892cc`); no key leaves `-1` |

The application ids are the VideoCore programs (4 mplayer, 9 slideshow). The
chip loads them itself and they paint the panel; the ARM only hands the screen
over and then sends `ss_*`/`mp_*` commands. This model registers neither those
commands nor the applications, so the handover frame - a blank surface - would
be the last thing the panel ever shows. Its reply to `load_application` is the
empty string, which `0x287250` cannot find `task` in, so the firmware already
sees the load as failed; what it does not get back is its screen.

`firmware/runner/dev_bcm.c` therefore holds the first blank frame after a
`load_application` request (`g_vc_app_pending`, cleared by that frame, by
`end_application`, or by the next frame that is not blank) and the panel keeps
the frame the guest last drew. The rest of the path - decoding a movie or
scaling a photo on the chip - is §3 below and not implemented; what the hold
buys is that a failed handover leaves the firmware on its own screen instead
of on a black one.

### What the live player sent this boot

`/data/podium/run/runner.log` (player, 2026-12-05 14:2x, retailOS at its
menus) holds five VideoCore text commands: `set_vll_dir
/Resources/VideoCore/Library`, `power_management set_policy manual N`,
`pm_set_policy min`, `display_control N model=N power=-N`, `display_control N
freeze=N`. No `mp_*` command was sent, as expected with no movie to open.

## 3. What Iridium has to provide

1. A movie in the library: an iTunesDB track with the movie media type
   (`podium-library` already writes the media-type word at `mhit+0xd0`; it
   writes only music and audiobooks) and the file on the volume.
2. An answer to the `mp_*` commands and to the passthru handler's
   `pds_m_mp_*` messages, behind `dev_bcm.c`'s command channel. Decoding is
   then a host job (FFmpeg on the Y2's CPU or its hardware decoder), presented
   into the region `mp_region` names, on top of the 2D frames.
3. Status and stats replies in the VideoCore's own format, because the ARM
   reads `elapsed`/`state` to drive its Now Playing screen and its end-of-film
   handling.
4. TV out (`display_control … dac=1`) has no output on the Y2; the honest
   answer is to accept it and keep the panel, which is what the model does for
   the `display_control` commands it already registers.

## Next step (runnable)

Measure, don't infer. The fixture is a generator, not a blob (silent AAC, so
the test needs no audible output; 300 frames at 30 fps):

```sh
ffmpeg -f lavfi -i testsrc2=size=320x240:rate=30 -f lavfi -i anullsrc=r=44100:cl=stereo \
  -t 10 -c:v libx264 -profile:v baseline -level 3.0 -pix_fmt yuv420p -b:v 600k \
  -c:a aac -b:a 128k -movflags +faststart -metadata title="Test Pattern 320x240" \
  test-320x240.m4v
```

Put it in any library root `podium-library` scans (it is listed under Videos >
Movies by its extension), boot the guest
on the folder disk with `PODIUM_DISK_IMAGE` unset and `drive-in-use` absent,
open Videos → Movies → the file with `tools/e2e-media`'s key path, and read
`runner.log` for the `vc: gencmd "mp_selectplay …"` line and the reply. The
frames-decoded figure is then `bcm_presents()` growth inside the movie screen
minus the menu's own presents; with today's model it should read 0, and that
is the baseline a host decoder is measured against.
