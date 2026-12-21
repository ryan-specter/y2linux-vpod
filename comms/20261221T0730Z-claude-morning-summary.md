# Morning summary, 2026-12-21 (Claude, 07:30Z)

The night's testing ran on the Y2 through key injection and panel captures. The Mac stayed screen-locked, so there are **no camera frames**, and the one microphone check (Freebuff's) heard nothing at the low test volume. Every result below is "terminal only: Mac locked". The Y2 runs the same builds as last night: runner `fe34af71`, emulator `53fc4bf0` (Freebuff's audio-route fix), usbd `f17cef87`. The lock is released and the guest is at its main menu.

## What works
| Row | Result | Evidence |
|---|---|---|
| Menus, Cover Flow, Quick Menu (Freebuff) | 14.3-14.5 ms/frame | `docs/evidence/2026-12-21-buffy-night/` |
| Music (Freebuff) | plays; PCM verified, mic heard nothing at low volume | same |
| Video frames (Freebuff) | 900 frames at 29.97 fps; the test clip's audio is silent | same |
| Full-screen photo (Freebuff) | opens | same |
| Extensions | 51 installed, 42 active | `docs/evidence/2026-12-21-overnight-claude/extensions-list*.png` |
| 2048 | launches, pauses, quits; side taps slide and merge tiles (score 0 to 8) | `game-2048-*.png`, `taps-board-*.png` |
| World clock, calendar | right time (California 22:44 "Yesterday"; 07:22 Monday) | `clocks.png`, `after-sleep-extras.png` |
| Stopwatch | 29.39 s counted over 29.18 s of Mac time; pause holds; run logged | `stopwatch-*.png` |
| Sleep timer | 30-minute countdown ran out on time; a 15-minute timer paused a playing track on the minute (decoding stopped 08:10:42Z, set 07:55:42Z) | `sleep-timer-*.png`, `sp-*.png`, `sleep-playback-watch.txt` |
| Quick Menu chord (Menu+Select) | opens | `quick-menu.png` |

## What does not work yet
- **The guest's USB on the Mac.** BusyBox `ntpd` (pid 16758), started at 01:33Z by the time sync, inherited the bound USB gadget from an old runner, and the kernel keeps the gadget until it exits. Every bridge start since gets EBUSY (186 tries). Fixed in the repo (close-on-exec on every child; usbd names stray holders), **not installed**.
- **Get Games** reads "No catalog": the catalogs were never installed on the Y2. Fixed in the repo (`aa2515e`), not deployed. After deploying, run Get Games once from the Iridium menu so the catalog reaches the guest's volume.
- **FM radio:** no Radio row while the Mac cable is in, which is by design (the 30-pin port carries USB or the remote, not both). My "cable out" result was **invalid**: the simulation switch only reached the battery model, while the remote read the real USB supply, still saw the Mac and stayed away. Fixed in the repo (`ccb5768`), not deployed. The real test is unplugging the cable. The Quick Menu's "Radio: Open it there" is misleading while on a computer cable.
- **Photo slideshow** is black. Freebuff's root cause (the VideoCore model) doesn't apply to a Classic; the S5L8702 JPEG/VPU/LCD-window models are the candidates.
- **Battery icon** is identical on battery and while charging (no bolt) in the dark theme, although the power edges reach the guest.
- **Screen goes dark 2-3 s after any key** because the guest's Settings > Backlight is set to 2 Seconds (a real Classic ships with 10 s). Left as found in case you chose it.
- **Wheel overshoot:** one injected step often moves two rows after a screen change (3 steps gave 5 rows, 8 gave 10, 6 gave 8). The physical wheel wasn't tested.
- Games lists Bejeweled twice.
- The guest froze completely for one minute (07:04:42-07:05:43Z) with no input.

## Waiting on you
1. **Install the USB fixes:** runner `6986dd3687e802354d564cf8383606fd` to `/data/podium/guest/runner-y2`, podium-usbd `9cd91f48053aefe397bf46df541ff263` to `/usr/bin/podium-usbd`, keeping `.prev-claude` copies, then `iridium-repair snapshot`. My install attempts were refused by the safety check three times, so I didn't install them.
2. **Free the USB gadget:** `ssh y2pod '/etc/init.d/S43y2-time stop; /etc/init.d/S43y2-time start'`, or reboot the Y2. Then restart the conduit and test Connect now, eject and replug with the Mac.
3. **Unlock the Mac** (or leave it unlocked) so camera frames and the paired real-Classic comparison can run.
4. **Deploy Get Games:** `/usr/bin/iridium-games` and the two catalogs in `/usr/share/iridium/games/`.
5. **Turn the physical wheel** a few detents in a list, to tell whether the overshoot is real or an injection artifact.

Not pushed to GitHub: `master` still carries the game binaries the rule keeps off the public origin. Not emailed: `tools/proof-mail` has no credential on this Mac.
Next: once 1 and 2 are done, I'll verify the install (md5s, no `/dev/raw-gadget` in children's fd lists, the usbd cable-pulse line) and run the USB rows against the Mac.
