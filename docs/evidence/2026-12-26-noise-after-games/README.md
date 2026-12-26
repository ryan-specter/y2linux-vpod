# Noise in every song after a game (2026-12-26)

**What the owner saw and heard, on the Y2 with RepriseOS:** after Spore Origins and
Asphalt 4 every song was loud static, until the next restart (`owner-noise-before.png`,
`owner-noise-spectrum.png`: flat noise from the first moment to the pause, 3.8 s).

**Cause.** The runner kept one AAC decoder for the whole session and only told it the next
song's rate. Spore's music is 22.05 kHz. It was decoded as 44.1 kHz (the rate of the I2S
output, not of the song), with twice as many samples a frame as the DSP makes, and that
stream left the decoder broken for everything after it.

Read from the player's memory at 09:41 UTC, while it was in that state: all seven slots of
the DSP's output ring held clipped noise (level 27500 of 32767, slot after slot), and the
rate the OS had written for the song (0x2203FF06) was right: 4, 44.1 kHz.

**Fix** (`firmware/runner/s5l8702.c`): a new decoder for every program start; the rate
comes from the DSP's own block at 0x2203FF00; 1024 samples a frame at every rate; a song
in one channel is counted as one channel.

| Check | Before | After |
| --- | --- | --- |
| ARM decoder, a song after Spore's own music (`15010_in`) | 34.9 % of samples clipped, -10 dB | same samples as without the game |
| `firmware/poc/tests/test-aac-songs.sh`: song, 22.05 kHz, song, one channel, song | fails | passes, at least 98 % tone |
| `firmware/poc/tests/test-s5l8702.sh` | passes | passes |

Not checked yet when this was written: the Y2 by ear, and the sound effects inside the games.
Real iPod Classic: not tested on real hardware.
