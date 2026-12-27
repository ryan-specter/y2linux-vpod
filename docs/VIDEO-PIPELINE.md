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
  files (2026-12-05, Linux workstation), plus live traces: the 2026-12-05
  menu captures (`docs/evidence/media-20261205-141342/`) and the 2026-12-07
  movie runs (`docs/evidence/video-20261207/`). The movie decodes on the host
  and reaches the panel; the select names a passthru stream, not a file, so the
  host learns the file from the guest's own disk read (see below).

## Summary

| Step | Runs on | Evidence | Status in Iridium |
|---|---|---|---|
| Videos / Movies menus | ARM (retail UI) | live panel: Videos lists Video Playlists, Movies, Music Videos, Video Podcasts, Video Settings | **works**, but every list is empty |
| Choosing the file, transport controls | ARM, text commands to the VideoCore | `mp_*` senders below | **works for the guest's own selection**: the model answers `mp_selectplay`/`mp_play`/`mp_pause`/`mp_stop`/`mp_get_status`/`mp_get_stats`, resumes after a pause (host-tested), and plays the movie the guest opened (`media.c`, 2026-12-07); seek/ff/rewind are accepted no-ops |
| MP4 container demux | ARM keeps atom tables; samples are handed to the VideoCore on request | atom tables `0x1c955c`, `0x1ca110`; `passthruhandler.vll` exports `pds_m_mp_get_frame` | **observed**: the ARM sends `mp_selectplay passthru:N 0` (a stream index, no path) and then opens the movie; the host plays that file |
| H.264 / MPEG-4 decode | **VideoCore** (`h264dec.vll`, `mpg4dec.vll`) | resource volume, below | **works through the host**: `podium-video` (FFmpeg/libavcodec) decodes the card's H.264 and sends 320x240 RGB565 frames to the front end (2026-12-07) |
| Movie audio (AAC) | VideoCore (`aacdec.vll`) | `mp_get_stats audio`, `mp_setvol` | **not yet**: the host decoder emits video only; `mp_setvol` is accepted and the movie is silent |
| Audio/video sync | VideoCore (`mplayer.vll`) | its stats: `last_frame_time`, `lost_frame_assert_*` | **host clock**: `video_elapsed_ms` feeds `mp_get_status`; the once-playing helper reaches `state=eof` with `elapsed=1133` and the guest restarts the movie, but the guest's own end screen was not captured |
| Scaling to panel or TV | VideoCore (`mp_region ... mode=letterbox/fill`) | `0x163b98`, `0x164bd0`, `0x1f9354` | **host scaling**: the decoder emits 320x240; the front end scales it to the 480x360 panel; `mp_region` is accepted but not applied |
| TV out | VideoCore DAC (`display_control %d dac=1 encoding=%d`) | `0x163b98` | not modelled |

**The movie selection: measured on 2026-12-07.**
The card held seven named movies, all H.264 640x360, 3.0 s, visually distinct:
row 1 (`F03/HQSC.m4v`) is a solid red clip and row 4 (`F08/HQSE.m4v`) is a
solid blue one (the other five are red). The card was mounted read-only at
`/mnt/ipod` (loop offset 16,777,216), and the guest ran the runner with md5
`65fdb50faec97a8bafe628137ce323ed`.

Selecting the **first** row played its own red clip and selecting the
**fourth** row played its own blue clip, in the same guest session. The runner
log (`docs/evidence/video-20261207/selection-trace.txt`; panel captures
`evidence/video-20261207/selection-row1-list.png`, `evidence/video-20261207/selection-row1-list2.png`, `evidence/video-20261207/selection-row1-play.png`, `evidence/video-20261207/selection-row1-red2.png`, `evidence/video-20261207/selection-row4-blue2.png`, `evidence/video-20261207/selection-row4-list.png`, `evidence/video-20261207/selection-row4-list2.png`, `evidence/video-20261207/selection-row4-play.png`):

```
media: guest selected "passthru:0 0"
video: waiting for the guest's movie read
vc: gencmd "mp_selectplay passthru:0 0" -> ""
media: the guest read iPod_Control/Music/F03/HQSC.m4v -> /mnt/ipod/iPod_Control/Music/F03/HQSC.m4v
video: decoding /mnt/ipod/iPod_Control/Music/F03/HQSC.m4v (pid 13416)
podium-video: /mnt/ipod/iPod_Control/Music/F03/HQSC.m4v: h264 640x360, duration 3000 ms
video: frame 1 on the panel (320x240, seq 1)

media: guest selected "passthru:1 0"
video: waiting for the guest's movie read
vc: gencmd "mp_selectplay passthru:1 0" -> ""
media: the guest read iPod_Control/Music/F08/HQSE.m4v -> /mnt/ipod/iPod_Control/Music/F08/HQSE.m4v
video: decoding /mnt/ipod/iPod_Control/Music/F08/HQSE.m4v (pid 14153)
podium-video: /mnt/ipod/iPod_Control/Music/F08/HQSE.m4v: h264 640x360, duration 3000 ms
video: frame 1 on the panel (320x240, seq 1)
```

The select payload names a passthru **stream**, not a file: its first number
rose from 0 to 1 for the second movie played in the session, both rows have
the same payload shape, and the second number is the start position. The
identity is therefore the guest's own disk read: the retail player opens the
movie it chose right after the select, and the host follows the FAT volume
through the guest's IDE reads (`media.c` records the movie whose first cluster
is read) and only then starts the decoder. `video_start` arms a short wait
(300 ms); the guest's read, not the select, starts the film. A guest that
reads no movie file falls back to the first movie on the mounted tree with an
explicit log line (`media: the guest opened no movie; falling back to ...`),
tagged `shortcut:` in `media.c`; that path is not the selection path. The
folder's own cluster chain is followed from the FAT sectors the guest reads
while resolving it, so a movie whose entry sits in a later cluster of a full
`Music` folder is still the guest's own choice (`media.c` keeps those FAT
sectors; `test-video-find.c` builds a three-cluster folder and checks it).

An earlier build with the same parser started the decoder on the select,
before the guest's read arrived: row 4 played a red first-hit clip (F17) even
though the guest went on to open the blue F08 file, and the same red picture
is the before capture `evidence/video-20261207/selection-before-fallback.png`. The wait closes that
race; the trace of the corrected run is the one above. The passthru stream
number is not used as an identity, and no directory scan decides the file
when the guest reads one.

**The second run: the audit-fix build (2026-12-07 04:46-04:52 UTC).** The
same card and the same two clips, with the runner at
`/data/podium/guest/runner-y2` md5 `a4b49cfc617d3f1524488a9f7980d8ee` (the
build carrying the audit's media-owner fixes). The player's own vPod share
mount (`/media/internal/music`) exists only while no iPod system runs (the
one-writer rule in `iridium-vpod`'s help), so with the guest running the
host read a fresh read-only mount of the data volume at `/mnt/ipod` (loop
at the volume's 16,777,216-byte offset, `mount -t vfat -o ro`). Selecting
row 4, then returning and selecting row 1, gave:

```
media: guest selected "passthru:1 0" (stream, not a file)
video: waiting for the guest's movie read
media: the guest re-read iPod_Control/Music/F08/HQSE.m4v -> /mnt/ipod/iPod_Control/Music/F08/HQSE.m4v
media: the guest re-read iPod_Control/Music/F08/HQSE.m4v -> /mnt/ipod/iPod_Control/Music/F08/HQSE.m4v
media: the guest re-read iPod_Control/Music/F08/HQSE.m4v -> /mnt/ipod/iPod_Control/Music/F08/HQSE.m4v
media: the guest re-read iPod_Control/Music/F08/HQSE.m4v -> /mnt/ipod/iPod_Control/Music/F08/HQSE.m4v
video: decoding /mnt/ipod/iPod_Control/Music/F08/HQSE.m4v (pid 14375)
podium-video: /mnt/ipod/iPod_Control/Music/F08/HQSE.m4v: h264 640x360, duration 3000 ms
video: frame 1 on the panel (320x240, seq 1)

media: guest selected "passthru:2 0" (stream, not a file)
video: waiting for the guest's movie read
media: the guest read iPod_Control/Music/F03/HQSC.m4v -> /mnt/ipod/iPod_Control/Music/F03/HQSC.m4v
video: decoding /mnt/ipod/iPod_Control/Music/F03/HQSC.m4v (pid 27310)
podium-video: /mnt/ipod/iPod_Control/Music/F03/HQSC.m4v: h264 640x360, duration 3000 ms
video: frame 1 on the panel (320x240, seq 1)
```

The panel showed the row 4 clip's solid blue (`evidence/video-20261207/selection-row4-blue2.png`)
and the row 1 clip's solid red (`evidence/video-20261207/selection-row1-red2.png`); the Movies lists
with the highlighted rows are `evidence/video-20261207/selection-row4-list2.png` (HQSE, fourth) and
`evidence/video-20261207/selection-row1-list2.png` (HQSC, first); the trace is
`docs/evidence/video-20261207/selection-trace2.txt`.

**The chain build on the player (2026-12-07 05:25 UTC).** The build that
follows a folder's cluster chain (runner md5
`925686c9e78a338f617212e353bd968a`) was booted once on the player and played
Movies row 1 (HQSC, F03). With no platform share mount while the guest ran,
the host read the fresh read-only volume at `/mnt/ipod` again:

```
media: the guest re-read iPod_Control/Music/F03/HQSC.m4v -> /mnt/ipod/iPod_Control/Music/F03/HQSC.m4v   (x8)
video: decoding /mnt/ipod/iPod_Control/Music/F03/HQSC.m4v (pid 1312)
podium-video: /mnt/ipod/iPod_Control/Music/F03/HQSC.m4v: h264 640x360, duration 3000 ms
video: frame 1 on the panel (320x240, seq 1)
...
video: decoder ended after 60 frames
```

The panel is the clip's solid red (`evidence/video-20261207/chain-run-row1-red.png`), the list is
`evidence/video-20261207/chain-run-movies-list.png`, and the trace is
`docs/evidence/video-20261207/chain-run-20261207.txt`. The card's `Music`
folder is one 32 KiB cluster (51 entries; 1024 entries per cluster), so this
run covers the ordinary single-cluster path on the new binary; a
later-cluster selection is covered by the host test's three-cluster fixture,
not by this card. The guest hit the known movie-teardown hang and was
stopped; the player was restored (mode `ipod`, drive-in-use, share mount,
selector on screen). The row 1 step is the
identity path with no fallback: the guest read F03 after the select and the
host decoded that file. In the row 4 step the guest read F08's first cluster again
after the select: `media_disk_read()` counts a repeat read of the same movie
as a read for the select guard (the serial advances even though the path is
unchanged), so the identity was the guest's repeat read of F08 and the
decode followed it. The first session's trace (`selection-trace.txt`) shows
the same shape with the first read after the select; the `media: the guest
re-read ...` line was added in the pass after the audit, and the trace2
excerpt shows it from the replay. The fallback remains only for a guest
that reads no movie after its select; its file is the host `readdir`'s
first, which depends on the mount's directory order, so the docs name no
specific film for it.

The ARM never touches a decoded pixel: it names a passthru stream and polls the
status, exactly as the decoding table above says. The helper's source is
`firmware/poc/podium-video.c`; it builds against
libavformat/libavcodec/libswscale and runs from `/data/podium/bin/podium-video`
on the player. It cross-builds with the Y2 toolchain and the host's FFmpeg
9.1 headers (`arm-none-linux-gnueabihf-gcc -O2 -idirafter /usr/include -o
podium-video firmware/poc/podium-video.c -lavformat -lavcodec -lswscale
-lavutil -Wl,--allow-shlib-undefined`), linking against the player's ARM
libraries copied into a local `-L` directory.

The helper plays the movie once and exits; the runner then reports
`state=eof` with `elapsed` clamped to the duration, and the retail player
restarts the movie by itself (the 1.1 s fixture makes that visible). The host
pause is SIGSTOP/SIGCONT; `mp_pause` parses its argument and `mp_play`
resumes, but the on-panel pause key did not produce an `mp_pause` in this
pass, so the guest's key mapping is not proven. The OSD surfaces the movie
player presents (33x33) are held or skipped while the host service owns the
panel, so the movie is full-screen and the iPod overlay (progress bar, chapter
markers) is **not composited yet**.

One runtime fact found on the way: the conduit points `RUNNER_TMP` at
`/media/sd/.vpod/run/ipod`, which refuses `mkfifo`, so the video service first
fell back to the runner's own `/data/local/tmp` before it could start. The
card mount is a manual test step for now; the conduit does not mount it.

### Classic/OSOS host decode and the Linux-side alternative mode (2026-12-27)

On the S5L8702 (iPod classic, OSOS, RepriseOS) `podium-video` decodes the
film and its frames go into the guest's own planar-YUV video plane
(`s5l8702_video_write_yuv`), under the guest's own OSD, scrubber, subtitles
and controls. The old path went YUV -> RGB565 in the helper and RGB565 -> YUV
in the runner; the helper now emits planar YUV420 ("IPV2") when the runner
passes `yuv` as the sixth argument, and the runner writes it straight into the
guest plane. IPV1/RGB565 remains supported for older helpers and non-Classic
VideoCore paths.

Iridium's Y2 Control Center has a **Video** tab: **Video playback: Linux
decoder** (default, the alternative mode above) or **iPod video chip** (the
S5L8702 VPU-B model in `vpu.c`, experimental baseline H.264 only). The
choice is `/data/iridium/video-alt` (`1`/absent on, `0` off); the runner reads
it in `video_mode.h` and `s5l8702_vpu_on()`. `VPOD_VPU=1|0` overrides it for a
bench. It applies when the iPod next starts.

Alternate Audio: the MP4 AAC sample table (`video.c` `mp4_prepare`) now reads
every audio trak and stores each sample's track sample rate, so when the
guest's Alternate Audio setting switches tracks the picture follows that
track's AAC clock and the movie output rate follows its rate. The guest still
draws SubtitleView/subtitles, the OSD, fit/fullscreen and volume itself above
the plane; the host only writes the plane.

Seek hold: the movie player reallocates or double-buffers its planar-YUV
buffer when it seeks. `s5l8702_video_write_yuv()` now keeps the last decoded
frame, and `disp_video_restore_held()` writes it into the moved same-layout
plane when `s5l8702_video_frame_valid()` or the compose path next asks for the
plane, so the picture holds while the restarted helper decodes its first frame
instead of the cleared buffer showing green or black. A different layout (the
guest leaving the player) is never written; the cache is freed when the
decoder releases the plane. Host-tested in `test-s5l8702.sh` and described in
`docs/evidence/2026-12-27-video-seek-hold/README.md`; not yet verified on a Y2.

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

`firmware/runner/dev_bcm.c` therefore holds the first present after a
`load_application mplayer.vll` request (`g_vc_app_pending`, cleared by that
frame or by `end_application`) and the panel keeps the frame the guest last
drew. Every other `load_application` fails with an empty reply: the guest sees
a failed load and returns instead of handing the screen to an application that
would never draw. The `ss_selectplay` handler was removed on 2026-12-07 and
the `ss_*` commands are not registered, so the photo slideshow fails its
commands rather than pretending to run. **The photo slideshow still goes
black**: the photo module presents the black region before the handover, and
with no `slideshow.vll` service there is nothing to paint the photo again;
the hold cannot catch a frame that precedes the request. The 33x33 handover
held on the player was seen (2026-12-07), but it does not fix the photo case.

### What the live player sent this boot

`/data/podium/run/runner.log` (player, 2026-12-05 14:2x, retailOS at its
menus) holds five VideoCore text commands: `set_vll_dir
/Resources/VideoCore/Library`, `power_management set_policy manual N`,
`pm_set_policy min`, `display_control N model=N power=-N`, `display_control N
freeze=N`. No `mp_*` command was sent, as expected with no movie to open.

The movie run on 2026-12-07 sent, in order: `load_application mplayer.vll`
(`task=1`), the handover present (33x33, held), `mp_selectplay passthru:0 0`,
then `mp_get_status` polls. The guest **does not** send `mp_play` after the
select; the retail player expects the VideoCore to start decoding on the
select, so the host service arms the decode there and starts it when the
guest's own movie read arrives (a 300 ms wait, then the tagged fallback).
`mp_stop` arrives when the player exits. `audio_enable` is the ARM's, not the
movie's.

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

## What remains after the 2026-12-07 run

1. **Compose the movie OSD.** The host service paints the full panel, so the
   guest's progress bar and chapter markers are not shown. The next step is a
   second overlay layer: keep the guest's small surfaces (they arrive as
   ordinary presents while the service is active) and draw them over the
   decoder's frame instead of skipping them. That is the visible half of
   "iPod UI elements appear as they normally would."
2. **Movie audio.** `podium-video` decodes video only; a silent track is the
   current result. The AAC path needs the host decoder's audio frames into
   the same player output.
3. **The photo slideshow's `slideshow.vll` service.** The `ss_*` commands
   (selectplay, transition, stop) are the photo pipeline's interface to the
   VideoCore; until the host answers them and paints the photo, Center on a
   photo blackens the panel. The slideshow is a separate VideoCore program,
   not the movie path.
4. **Give the decoder a read-only mount while the guest runs.** The
   player's own share mount (`/media/internal/music`) is mounted only while
   no iPod system runs - the one-writer rule - so with a guest running the
   runner's media roots (`/media/internal/music`, then `/mnt/ipod`, then the
   folder disk) find nothing until a reader mount exists. The live proof
   used a manual read-only mount (`losetup -o 16777216 -r /dev/mmcblk1p2`,
   `mount -t vfat -o ro`) at `/mnt/ipod` while the guest ran; the audit's
   normal-state check failed on the platform share mount's cached view after
   the guest's writes, which is the same hazard from the other side (a reader
   of a volume whose directories the writer changed under it). The conduit
   owns the drive lifecycle: it should mount the data volume read-only for
   the decoder when the guest starts and release it when the guest stops, so
   the host always reads a current view without ever becoming a second
   writer.
5. **The Rockbox side.** The Rockbox movie path already rendered
   (`evidence/video-20261207/panel-rockbox-video1.png`,
   `evidence/video-20261207/panel-rockbox-video2.png`); the current folder disk reports "Installation incomplete"
   for the selector's Rockbox builds, so PictureFlow and the 3D demos were not
   re-run in this pass.
6. **The retail movie teardown can hang the guest.** After the second movie
   ended in the 2026-12-07 run, the guest's CPU sat at `0xa0598` with keys
   ignored (the same class as the photo viewer's exit freeze) although the
   runner and decoder were healthy. The movie selection is not involved; a
   recovery path in the runner or a teardown model is open.
7. **Folders that span several clusters: resolved for the guest's reads.**
   `media.c` keeps the FAT sectors the guest reads while it follows a folder
   and walks that folder's cluster chain (up to 64 clusters), so an entry in
   a later cluster of a full `Music` folder resolves to its own file, not the
   fallback. The host test builds a three-cluster `Music` whose chosen folder
   entry is in the last cluster and, inside it, a two-cluster `Extra` whose
   movie entry is in the second; the movie is two folders below `Music`, out
   of the one-level fallback's reach. A flat `ZZZ.m4v` in Music's own last
   cluster is what the fallback plays, and the test asserts the guest's read
   beats it to the exact deep host file and that a pre-select read cannot
   claim the identity. What remains fallback-only: an HFS+ (Mac-formatted) volume has
   no FAT folder table; a folder whose chain FAT sectors the guest never
   read, or whose chain runs past the 64-cluster walk bound, stays unknown
   beyond its first cluster (the 8-sector cache noted in `media.c`); and a
   guest that reads no movie after its select gets the first movie on the
   tree, tagged `shortcut:`.
