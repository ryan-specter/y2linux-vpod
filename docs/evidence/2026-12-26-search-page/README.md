# YouTube Music on RepriseOS: the iPod's own Search page (2026-12-26)

Where: RepriseOS 0.5.5 on osos 2.0.5 in the test machine (Colima, our runner), with a
stand-in for the YouTube Music service. Extension builds: `youtube-music.rvx` md5
`c490bf609eea0384828826a947630f23`, `wifi.rvx` md5 `692d3b5868395f6bd8c83a55675b86d1`.

**Real iPod Classic: not tested on real hardware. Y2: not looked at with a camera** (the
player is with its owner; an earlier build of the same page runs there since 09:13 UTC).
The iPod's side of every comparison is Apple's own Search page, running in the same machine.

| Picture | What it shows |
| --- | --- |
| `ipod-and-ours.png` | Music > Search of the iPod beside our page, in six states |
| `states.png` | empty, end of the letters, typing, results, signs, tray away, rows, tray back, emptied, left |
| `long-title-error-progress.png` | a long title slides, what went wrong, a download |
| `signs-and-return.png` | the signs behind Play, and the same row with a tick after a download |
| `letters.png` | Cyrillic, Greek, Polish, German and Japanese titles |
| `playlists.png` | a playlist with its Download Playlist row |
| `wifi-password.png` | the same tray on the Wi-Fi password page, and the list of networks |
| `ipod-menu-leaves.png` | the iPod's page: Menu leaves at once while nothing is typed |

Measured on the pictures, pixels that differ by more than 40 of 255 (iPod against ours):

| Part | Pixels | Differ |
| --- | --- | --- |
| Title bar, all states | 2000 | 0 |
| First row, with and without the blue bar | 17600 | 0 |
| Tray over an empty page | 22400 | 17, all of them the blinking cursor |

On purpose not the same: one step of the wheel moves one letter or one row (the iPod's
tray moves one or two), SPC and the digits stand on the same strip, Play shows the signs.

Known gap: the iPod has no Arabic, Hebrew or Thai letters, so such names stay empty.

How it was run: `firmware/.cache/vpu-rig/libtest/run.sh set9 k2` (and `k3` to `k7`, `w1`),
pictures with `firmware/.cache/yt-rig/guest/sheet.sh`. Unit tests: `test.c` of the two
extensions, both pass.
