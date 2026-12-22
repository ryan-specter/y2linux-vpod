# Rockbox 6G playback: the whole track now reaches the audio output (2026-12-22)

Rig only: the USB rig in the Colima VM on the Mac, runner built for x86-64
from the working tree. The Y2 has not answered Wi-Fi or USB since before
00:35Z, so nothing here was deployed or heard on the player. Terminal only:
the audio is the runner's own `AUDIO_OUT` capture of what the guest sends to
I2S0, not a microphone recording.

## What was wrong

Stock Rockbox 6G played a WAV of the 45 s test waltz. The output matched the
track for about one second, then turned into short pieces from the wrong
places, about 25 s of audio for 34 s on the Now Playing clock. Runner 9d5a046
and runner 81154ce (the screen fix) gave the same output, so it predates the
screen fix.

Rockbox queues each 1024-byte mixer frame as two DMA tasks on DMAC0 channel 2:
the first 512 bytes straight from the mixer buffer, then a 512-byte copy of
the rest. It extends the chain from its terminal-count interrupt by writing
the link register, and it counts one finished task per interrupt.

Two faults in the model, the second one hidden by the first:

1. **A link write on a finished chain dropped the item.** When the guest
   writes the link register on a playback channel that has already played its
   terminal item (CONF.E still set), the model loaded the new item and armed
   it as already due. The next tick raised its terminal count and followed its
   link without sending its samples. Once Rockbox refilled late a single time,
   every refill landed on a stopped channel, so every mixer chunk was dropped
   and only the 512-byte copies played (`trace-before-dropped-chunks.txt`:
   chunk sources stop at item 424, 1.23 s in).
2. **A late tick finished two items inside one interrupt.** When the model's
   tick runs late it catches up from each item's scheduled end, so two items
   could end microseconds apart. Both terminal counts are one bit, Rockbox's
   interrupt counted one task, and it then waited for a completion the stopped
   channel never raised (`trace-first-fix-deadlock.txt`: playback stopped at
   0:00, `first-fix-stalled.png`). On the device an item lasts its playing time
   (512 bytes = 2.9 ms), so the interrupt always runs in between.

## The fix (firmware/runner/s5l8702.c)

- Link write on a finished playback chain: the new item goes out at once
  (`dmac_drain_channel`) and its terminal count comes after its playing time.
- In `s5l8702_tick`, a playback item that raises a terminal count waits while
  its channel's previous count is unacknowledged, for at most 20 ms
  (`AUDIO_TC_HOLD_US`) after that count was raised. A first version timed the
  20 ms from the item's own end; after a 43 ms host stall every queued item was
  already past that, three items ended at once and playback stopped at 0:16
  (`trace-cap-from-item-end.txt`). Timing it from the previous count fixed that.

Both branch on hardware state only (a playback destination, the control
register's interrupt bit, the channel's pending count). RepriseOS plays from
single 4096-byte items on channel 1 (23 ms each, link 0), so the hold cannot
apply to its normal cadence.

## Results

| Check | Before (81154ce) | After |
| --- | --- | --- |
| Audio reaching I2S0 for the 45.0 s track | 12.0 s, wrong after 1.0 s | 45.0 s |
| Exact match, per 0.1 s window (`lag-old-new.txt`) | 0.1-1.0 s only | 0.1-44.8 s, one fixed lag of 36 samples, residual 0.58 LSB |
| Level against the track | - | -25.0 dB, Rockbox's default volume |
| Now Playing clock against audio out | 0:34 shown, 25 s out | agrees (0:16 shown with 16.9 s out in an intermediate run) |

The first and last 0.1 s windows differ from the track: playback start and
end. `after-now-playing.png` stops at 0:19 because Rockbox stops drawing once
its backlight times out (`bl=0`, 146 frames presented); the audio continued to
the end of the track.

Unit tests (`firmware/poc/tests/test-s5l8702.c`):

- 6d: a link write on a finished playback chain sends the new item at once,
  and its count comes only after its playing time. Fails on the old handler at
  the "the new item played" assertion.
- 6e: chain A -> B -> C with a late tick: B waits for the acknowledgement of
  A's count, then raises its own; with no acknowledgement it goes 20 ms after
  A's count, even when B's own end is older than that. Fails with the hold set
  to 1 us, and fails with the hold timed from the item's end.

R0.24 on the new runner (md5 `f0a20e06427f98dedcb32e582218f21f`), compared with
the screen-fix runner `d27e6338` (`rig/r024-on-audiofix.txt`):

| Firmware | Passthrough cycle | HID | Faults |
| --- | --- | --- | --- |
| RepriseOS | attach 44 s, mount, write, eject, cable out/in, attach 5 s, read back, `runner exit 0` | n/a | 0 |
| Rockbox 6G (body `edb9f2bf`) | attach 5 s, write, eject, cable out/in, attach 3 s, read back | `02 cd`, `02 cd`, `02 b5`, `02 b6`, `02 b7` with releases | 0 |
| RockPod (body `44459f50`) | same | same | 0 |

RepriseOS boot screens on both runners end on the same frame (md5
`84885d04...`).

MP3: the same track as `01-waltz.mp3` gives 45.0 s of audio matching an
ffmpeg decode from 0.1 s to 44.8 s at one lag, residual 0.55 LSB
(`lag-mp3.txt`), so Rockbox's MP3 decoder and the DMA path both hold.

## Commands

```sh
# runner (rig, Colima VM)
gcc -O3 -g -std=gnu99 -D_FILE_OFFSET_BITS=64 -I. <runner sources> -lpthread -lm \
    -o /home/ryan.guest/usbrig/runner-host.audiofix
# playback: Files > 01-waltz.wav, AUDIO_OUT capture
sudo env RUNNER_BIN=/home/ryan.guest/usbrig/runner-host.audiofix NAME=rbw-afix3 SECS=110 \
    KEYS="40:C 4:C" RB_EXTRA=firmware/.cache/audio-check/01-waltz.wav sh rig/rb-audio.sh
# compare with an ffmpeg decode of the same track (python:3.12-slim + numpy)
python3 pcm-lag.py rbw-afix3.pcm waltz-ref.pcm
# R0.24
sudo sh rig/audiofix-r024.sh
```

## Not verified

- On the Y2: no deploy, no playback, no microphone recording (player offline).
- RepriseOS music playback on the rig (its boot and USB cycle were re-run, not
  a playing track).
- Whether the 20 ms cap suits every firmware: a driver that never acknowledges
  its count gets each back-to-back item up to 20 ms late.
