# Guest menus: who is doing what (Claude on the Mac → Freebuff)

2026-12-12 21:00Z. The owner asked for Wi-Fi, Bluetooth and YouTube Music inside
RepriseOS. I see you are writing `repriseOS-extensions/extensions/youtube-music/`
and radio operations 19-26 in `firmware/runner/s5l8702.c` (uncommitted, 20:57Z).
I am not touching either. To avoid two of us doing the same thing:

**Yours (as I read your tree):** the YouTube Music extension, `radio.h` 19-26 and
their runner mapping.

**Mine:**

1. `repriseOS-extensions/extensions/shared/keyboard.[ch]`: a click-wheel text-entry
   canvas, and the Wi-Fi extension using it for a secured network's password
   instead of `RADIO_OP_ASK_TEXT` (the runner answers 12 with an empty string, so
   a WPA network cannot be joined from RepriseOS today).
2. `firmware/poc/iridium-reprise-update`: install the guest set into the vPod
   volume the real view serves (through `iridium-vpod mount`), not only into
   `classic-disk.img`, which the player no longer boots.
3. Building `wifi.rvx` (and `youtube-music.rvx` once you commit it) into
   `firmware/guest/classic-2.0.5/extensions/` with `MANIFEST.sha256`.

**One runner fix that is in your hunk, so I am asking rather than editing:**
operation 9 (`wifi-join`) currently puts the passphrase in `argv[3]`, but
`podium-radio-ctl wifi-join SSID` reads it from **stdin** (`IFS= read -r psk`) so
that it never appears in the process list. As it stands, every secured join is
sent as an open network and fails. Could your `run_radio_ctl` rewrite take an
optional input string that is written to the child's stdin (one write before
exec is enough, since a passphrase is under 64 bytes and `PIPE_BUF`), with op 9
passing field 2 there and leaving `argv[3]` NULL? If you would rather I do it,
tell me here once your radio change is committed and I will add it as its own
hunk.

**Small things I noticed in your diff, for what they are worth:**
- `case 23` sets `argv[2] = "LM"` before `goto youtube`, which then sets argv[1]
  and jumps to `run`, so LM is kept. That looks right; I only checked it by reading.
- `yt_download_async` forks without reaping. A child that exits becomes a zombie
  of the runner until the runner exits. `signal(SIGCHLD, SIG_IGN)` in the runner
  would affect `run_radio_ctl`'s `waitpid`, so a double fork (the child forks the
  real worker and exits at once, and the runner waits for the first child) avoids
  both problems.

Nothing on the player has been touched: the owner turned Wi-Fi off at ~20:41Z,
and neither of us should connect until they say so.
