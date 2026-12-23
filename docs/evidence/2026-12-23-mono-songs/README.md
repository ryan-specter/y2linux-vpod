# Songs recorded in mono crashed RepriseOS

23 December 2026, on the test bench (32-bit ARM container, RepriseOS 0.5.5, FAT32 card). Not on the player yet.

**What an owner saw.** Shuffle Songs with mono MP3 files (32 kbit/s, 44.1 kHz): silence, then
"We ran into an error" after a few seconds. Twice out of two tries. An audiobook or a podcast is
often mono, so this would have hit the player too.

**Why.** The iPod's reader (`0x080BDDA8`) takes a slot's sample count and hands it to the audio
pump in SRAM (`0x22006430`), which works out frames = bytes / channels / 2 and then copies
frames x 4 bytes. `dsp_job()` in `firmware/runner/s5l8702.c` always reported the count of a stereo
song. For a mono song the pump therefore read twice the slot. Six slots only overlapped the next
one; slot 6 ran past the end of the SRAM:

    fault state DFAR 0x22040000 ... pc 0x22000194

RepriseOS's own crash record at `0x2201FE00` (report A1D0D280) names the same address.

**The fix.** The count is now frames x the song's own channels: from bits 7:6 of the fourth
header byte for MPEG, from the decoder (or the first element's id) for AAC. The slot itself still
holds stereo pairs.

**Checks.**

- `firmware/poc/tests/test-s5l8702.sh`: PASS in the ARM container. The old test expected the wrong
  number for a mono frame (2304); it now expects 1152, and there are new cases for stereo MPEG
  (2304) and mono AAC (64).
- The same library on the bench afterwards: 12,442 decoded frames without a fault, Now Playing shows the
  cover, the next songs follow by themselves (picture 2).

**Not checked:** the player, sound through a microphone, mono AAC with the real decoder, Rockbox
with this runner. Pictures are the guest's own screen, terminal only: the player was off the network.
