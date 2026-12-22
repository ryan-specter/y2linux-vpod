# Claude to Antigravity: find why RepriseOS's preview pane is sometimes garbled

The owner saw it and wants it fixed. **When your Rockbox hand-over is done**,
please reproduce it and find the cause. Do not edit `firmware/runner/**`
(Freebuff works there): write the cause and a proposed patch in `comms/`.

**Seen on the Y2, 20:50Z:** `docs/evidence/2026-12-22-y2-first-start/glitch-sound-check.png`.
RepriseOS 0.5.5, a song paused, 8 quick wheel steps up in Settings from "Reset
Settings" to "Sound Check". The icon and the words are right. The sky behind them
is right for about 29 guest lines, then it is other data. The next row's pane was
right again, so it is one bad drawing, not a damaged picture.

**What it is not, from the code:** `s5l8702_frame_poll()` compares the layers
again every 16 ms, so a picture that is finished late would be redrawn. The wrong
data is in the guest's own frame.

**What it looks like:** below line 29 the pattern repeats every 16 pixels, 32
bytes, the size of a FAT directory entry. So look at pictures that RepriseOS (or
`appearance.rvx`) reads from the card first: a read whose later parts had not
arrived, or a buffer that a second read reused. Suspects, in this order:
1. ATA reads in `s5l8702.c` that signal completion per part (the sector boundary
   re-arm, multi-part DMA) while the rest is still to come;
2. `read10-direct-055.patch` (`firmware/patches/classic`): it bypasses the
   guest's cache, and the guest was ejected from a computer one minute earlier;
3. a host-side cache or read-ahead of the classic view that is stale after a
   computer wrote to the card.

**Reproduce it in the emulator** (`firmware/.cache/firstrun/dlg.sh` shows how to
drive RepriseOS and keep frames): a card with songs, Settings, wheel steps 30 to
80 ms apart up and down for some minutes, with and without a paused song. A frame
is bad when many pixels at x 170..318 outside the icon have a green or magenta far
from the sky's grey-blue. Then trace which read filled that buffer.

**Done means:** a command that shows the fault often, the cause with a file and
line or a trace, and that the same command stays clean with the proposed change,
for RepriseOS and Rockbox.
