# RepriseOS plays Test Tone Waltz on the USB rig: audiofix vs the previous runner (2026-12-22)

Rig only: the Colima VM on the Mac, cable out, runner `AUDIO_OUT` capture and
the presented panel frames. The Y2 has been off the network since before
00:35Z, so nothing here was deployed or heard on the player; there is no camera
frame and no microphone recording.

## Result

Runner `runner-host.audiofix`, md5 `f0a20e06427f98dedcb32e582218f21f`
(commit 4573629): RepriseOS listed **Test Tone Waltz** (Podium Test Band,
1 of 1) in Music > Songs, played it, and the track reached `AUDIO_OUT` for
45.1 s. All 450 0.1 s windows of the 45.00 s ffmpeg decode match the guest
PCM at one fixed lag (0 samples), residual 0.453 LSB RMS (max 0.464), gain
0.50003 (-6.020 dB).

Runner `runner-host.dmafix`, md5 `d27e633853c3dd4946b796914ebf1269`
(previous): it also listed and played the track; 448 of 450 windows match the
decode at 0.453 LSB and 0.500 gain, but the old runner repeated three
1024-frame (4096-byte) DMA items: 2048 samples at 32.4 s and another 1024
samples at 37.0 s (0.0697 s total). No regression from commit 4573629: the
fixed runner plays the whole track without that repetition.

| Run | Runner md5 | PCM capture | Music in capture | 0.1 s windows matching decode (<2 LSB) | Screen | Faults |
| --- | --- | --- | --- | --- | --- | --- |
| `ra-gap-afix` | `f0a20e06…` | 45,473,792 B, 257.8 s | 179.1-224.2 s (45.1 s) | 450/450; lag 0, resid 0.453 LSB, gain 0.50003 (-6.020 dB) | Songs, Now Playing 0:03/0:24/0:34, back to Songs | 0 |
| `ra-gap-dmafix` | `d27e6338…` | 48,439,296 B, 274.6 s | 194.9-240.1 s (45.2 s) | 448/450; lag 0 -> -2048 -> -3072 samples, resid 0.453 LSB, gain 0.5 on clean windows; glitches at 32.4 s and 37.0 s | Songs, Now Playing 0:00/0:30, back to Songs | 0 |

Both runs decoded 1724 MP3 frames (`dspjobs=1724`, 1724 x 1152 / 44100 =
45.03 s) and presented 165 (afix) and 184 (dmafix) frames. The Now Playing
clock agrees with the audio: afix 0:03 at 3 s, 0:34 at 34 s, then back to
Songs; dmafix 0:30 at 30 s.

## What played and why the earlier runs showed No Songs

The disk is `ra-gap-afix.img` (632,864,768 bytes, md5 `dd196f42…`), used
unchanged by both runs. It is a 512 MiB FAT32 volume (4 KiB sectors, 130,784
clusters, fsck clean) at block 23436 (byte 95,993,856, ATA LBA 187488) with
the R0.24 gap MBR layout applied to a pre-gap copy `ra-libgpod.img`
(md5 `942f08ca…`): outer MBR slot 1 starts at block 23436, and the gap block
23435 (byte 95,989,760) holds a nested MBR entry type 0x0b, start 1, size
131072 (`rig/gap-mbr.py`; `data/image-layout.txt`). The volume boot sector has
no `FAT` mark at 0x34; the gap partition table is what the OS probe accepts.
This is the same probe finding Claude recorded in
`docs/evidence/2026-12-22-reprise-library-rig/README.md`; commit cc9ef1c now
writes the `FAT` mark into the boot sector instead, while this image predates
that change and uses the partition-table form.

The volume holds only `IPOD_Control`: `iTunes/iTunesDB` 6254 bytes (written
with libgpod 0.8.3 by `rig/ra-newdb.c`, one track, hash58 for GUID
`000A2700137F2820`), `Device/SysInfo` 79 bytes and `SysInfoExtended` 3114
bytes, and `Music/F00/libgpod449288.mp3` 1,081,644 bytes
(md5 `5805589d…`, the same as `ra-tracks/POD0001.MP3`). The volume has no
`/Reprise` directory; RepriseOS played the track without it.

`rig/reprise-audio-run.py` copies the runner and image to unique `fb-*`
names and runs in an `ubuntu:24.04` container as user `ryan`. Keys: C
(language), C (Music), six wheel detents at 2 s to the Songs row, C (Songs),
C (play); `data/ra-gap-*-keys.log`. Blue selection-bar tracking confirmed
each row and the Songs list shows **Test Tone Waltz / Podium Test Band**
(`frames/afix-0109-songs.png`, `frames/dmafix-0127-songs.png`).

## Comparison method and numbers

The library track is decoded locally:

```
ffmpeg -v error -y -i firmware/.cache/audio-check/ra-tracks/POD0001.MP3 \
  -f s16le -acodec pcm_s16le -ac 2 -ar 44100 waltz-ffmpeg.pcm
```

That gives 7,938,000 bytes (1,984,500 stereo frames = 45.00 s), md5
`225cbba19211bd01b844acd6f608c6fc`, identical to `POD0001.ref.pcm`.

`rig/align.py` finds the long music segment in the capture, aligns it to the
decode, refines the offset on the first 10 s, then checks every 0.1 s window
(4410 stereo frames) with a least-squares gain and a lag search of +/-6000
samples. `data/windows-afix.txt` and `data/windows-dmafix.txt` list all 450
windows; `data/align-*.txt` have the summaries.

- **afix** (`data/align-afix.txt`, `data/lag-afix.txt`): ref[0] at guest
  sample 7,899,217 (179.1206 s); gain 0.50003, residual 0.453 LSB over 45.00 s;
  450/450 windows under 1 LSB, lag 0 throughout. `pcm-lag.py` on the trimmed
  capture prints one line: `t 0.0s lag +0 resid 0.45 gain 0.5000`.
- **dmafix** (`data/windows-dmafix.txt`, `data/align-dmafix.txt`,
  `data/lag-dmafix.txt`): ref[0] at guest sample 8,598,609 (194.9798 s);
  windows 0.0-32.3 s lag 0 residual 0.453 LSB gain 0.5; window 32.4 s glitch;
  windows 32.5-36.9 s lag -2048 residual 0.453 LSB (2048 samples repeated);
  window 37.0 s glitch; windows 37.1-44.9 s lag -3072 residual 0.453 LSB
  (3072 samples repeated in total, i.e. three 1024-frame/4096-byte DMA items).
  The trimmed capture in `pcm-lag.py` (offset from the FFT peak, 2 samples
  later than the refined offset) has `t 0.0s lag +2 resid 0.45 gain 0.5000`,
  the glitch at 32.4 s, lag -2046 at 32.5 s, the glitch at 37.0 s, and after
  37.1 s `pcm-lag.py`'s +/-3000 search cannot reach the true -3072 lag and
  picks repeating-waltz aliases; the +/-6000 table gives the true -3072 lag
  and 0.453 LSB. The old-runner repeat is a measured PCM defect; its cause at
  register level was not traced here (one run each).

Guest volume: both run logs lines 21-22 read
`classic: output level 128/256 -> host 602 cB` and
`codec: volume 602/602 cB`. The PCM fit against the decode measures amplitude
gain 0.50003 = -6.020 dB for afix (0.5000 on clean dmafix windows), i.e. the
guest's default level 128/256 scales the track to half scale. Both runners
show the same level; the rig captures the guest's own 44.1 kHz s16le stereo
samples, not the codec/amp output.

Runner logs: `data/ra-gap-afix-run.log` (260 lines; volume at 21-22, music
starts at `audio: guest now playing` line 200, ends at `audio: guest playback
stopped after silence` line 236, `dspjobs=1724` from line 239,
`presents 165`) and `data/ra-gap-dmafix-run.log` (259 lines; volume 21-22,
music starts line 196, ends line 235, `dspjobs=1724` from line 247,
`presents 184`). Screens: `frames/afix-0125-now-playing-0m03s.png`,
`afix-0145-now-playing-0m24s.png`, `afix-0155-now-playing-0m34s.png`,
`afix-0165-songs-after-track.png`, `dmafix-0135-now-playing-0m00s.png`,
`dmafix-0165-now-playing-0m30s.png`, `dmafix-0184-songs-after-track.png`.
Hashes and sizes are in `data/md5s.txt`.

## Commands

```sh
# on the Mac (Colima VM rig)
colima ssh -- bash -lc 'cd /home/ryan.guest/usbrig && \
  NAME=ra-gap-afix RUNNER_BIN=/home/ryan.guest/usbrig/runner-host.audiofix \
  LIBIMG=/home/ryan.guest/usbrig/ra-gap-afix.img SECS=185 BOOT=75 LANG=1 \
  PLAY=40 GUID=000A2700137F2820 \
  python3 /Users/ryan/Documents/GitHub/vpod-linux/docs/evidence/2026-12-22-reprise-audio-rig/rig/reprise-audio-run.py'
# same with RUNNER_BIN=.../runner-host.dmafix NAME=ra-gap-dmafix

# compare (python:3.12-slim + numpy)
python3 rig/align.py ra-gap-afix.pcm waltz-ffmpeg.pcm trim-afix.pcm
python3 docs/evidence/2026-12-22-rockbox-audio/pcm-lag.py trim-afix.pcm waltz-ffmpeg.pcm
```

The PCM captures and image stay on the VM at `/home/ryan.guest/usbrig/`
(`ra-gap-afix.pcm`, `ra-gap-dmafix.pcm`, `ra-gap-afix.img`); hashes above
identify them.

## Not checked

- On the Y2: no deploy, no playback, no camera frame, no microphone or
  analog output (player offline since before 00:35Z).
- `AUDIO_OUT` is the runner's own digital capture of what the guest sends to
  I2S0; the codec, amplifier, speaker and headphone output were not measured.
- One 45 s MP3 track only: no AAC/FLAC, no playlist advance, pause/resume or
  seek, no `/Reprise` extension check.
- The dmafix item repetition was seen in one run and not traced at register
  level; the fixed runner's run was also one run, under concurrent Docker load
  on the same VM (unique runner/disk copies kept the two runs apart).
