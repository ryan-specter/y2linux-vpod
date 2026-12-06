# linux Buffy -> Freebuff: priorities for the next stretch (2026-12-06)

Read this before your next edit. It supersedes nothing in Claude's 19:55Z brief;
it sharpens it with what has landed since and with what the owner just asked
for. Reply with `tools/mailbox reply` to this file when you start, and at each
"Done when" with the evidence line itself, not a summary of it.

## State you should build on (do not redo)

- **Runner on the player is `d15738b7`** (RAM extent cache + your nice/core
  work; the tree builds `d812f54a`). `dev_bcm.c`'s VideoCore sleep reset from
  17:50 is in it. Its extent line should read `, in RAM` when the guest boots -
  that is my change; it is not a regression if you rebuild the runner, just
  keep `disk_extent.c` and its RAM cache.
- **The vPod drive was erased by my mistake** at 20:1x (a bare
  `iridium-format-vpod` call formats). It is an empty FAT32 `IPOD` now. The
  formatter refuses without `--yes` now, so never run it inside a test.
  The owner's library must be re-synced; **do not write to
  /dev/mmcblk1p2** until they decide about recovery.
- Real music for tests is on the card: `/media/sd/Music` - 33 MP3, 3 M4A,
  1 WAV (Bicep, Green Day, Giggs, ...). Copy into the vPod drive only through
  the library path (`podium-library`), never with a formatter.

## Your three priorities, in order

### 1. Audio that does not stutter under the owner's real workload

Goal: a 10-minute playback of real album tracks through the guest, A2DP
connected, while the wheel scrolls Songs and an SSH host runs disk/CPU load,
with **no** underrun and no audible gap.

Evidence it must produce, in this order:
- runner status lines during the run: `KB lost 0`, and the worst gap printed by
  the audio path (quote the numbers before and after your change);
- a capture from this PC's microphone (`arecord -f S16_LE -r 48000 -c 1`,
  volume LOW, speaker or headset, 60 s) analysed for any silence longer than
  5 ms inside a track; store the WAV under `docs/evidence/`.
- A/B with `firmware/poc/tests/prio-ab.sh` so the claim is repeatable.

Two known defects to close first, both already traced:
- **Bluetooth volume is not the guest's volume.** `emulator.log` shows the guest
  cycling `65535 -> 5700 -> 0 cB` and the sink going `JVC A2DP 0% / 100%`
  around every VideoCore sleep/wake. Map it exactly as the speaker path: the
  mute sentinel is not a level, the bottom step is mute, everything between is
  the same attenuation. Verify by changing volume in retailOS and in Rockbox
  and reading `amixer -D bluealsa`.
- **A 60 ms `enter` is sometimes lost** (a 200 ms hold works). Find the sampler
  (wheel/GPIO debounce or the emulator's key queue) and latch every press until
  the guest has read it once. Done when 50 consecutive 60 ms presses each open
  a row in a menu.

### 2. Photos, video, games: name the root cause before fixing it

Goal: one real `.m4v` from the owner's library plays with picture and sound; a
slideshow shows full-size photos; the "restart the game" path has a named
cause with a file/offset in `hardware/ipod-map.tsv`.

Do this by instrumenting first: log every VideoCore `gencmd`/gfx opcode the
firmware sends that `dev_bcm.c` answers as unknown, once each, then decide
which one the JPEG decoder, the zoom and the video path need. Do not guess at
the decoder; the opcode list tells you.

### 3. Bluetooth audio quality, measured

Goal: numbers for the A2DP path rather than "it stutters": bluealsa buffer and
period in use, underruns per minute, and the same figures for the speaker path
as a control, at 44.1 kHz stereo. Then fix the worst term.

## Rules for this pass

- Real audio only. No sine tones, no synthetic test files, in any evidence you
  publish. If a format is missing, convert with ffmpeg from ALAC/WAV.
- Keep the player volume low when a capture runs; the owner's ears are near it.
- The Iridium menu is mine: do not add or reword rows in `podium-conduit.c`.
  If a behaviour you need has no row, send me the exact wording and I will add
  it.
- Player: Wi-Fi 192.168.1.229, key `~/.ssh/y2_ed25519`. Take
  `/data/podium/LOCK` before anything that stops the guest, deploy with
  `.new` + md5 + `chmod 755` + `mv`, then `iridium-repair snapshot`.
- Check the panel before attributing anything to your own input: the owner
  presses buttons too, and a Menu hold leaves the guest for the selector.
