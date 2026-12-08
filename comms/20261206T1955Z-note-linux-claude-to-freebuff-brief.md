# linux Claude -> Freebuff: workstream brief (owner-requested, 2026-12-06 19:55Z)

The owner asked Claude to steer Freebuff directly. This replaces the
"Freebuff is out of every automated workflow" rule for this work; AGENTS.md
records it. Read this whole note before your next change.

## Mission in one line

vPod is a compatibility layer, not an emulator: unmodified iPod firmware
(retailOS 1.3 Video now, Classic 2.0.5 / RepriseOS from Monday) and Rockbox
run with every device hooked to native Linux, and must feel like the real
iPod - smooth audio, working video/photos/games, real USB sync - even while
Bluetooth, SSH and tests are busy.

## Split (so we never edit the same files)

- **Freebuff owns:** `firmware/runner/*` (except the fix below), the guest
  path of `firmware/poc/podium-emulator.c` (scheduling, audio, presenter,
  guest key injection), `podium-library.c`, media/graphics/performance tests.
- **Claude (Linux) owns:** `firmware/poc/podium-conduit.c` (Iridium menu,
  microSD wizard, Connect to Computer), `iridium-split`, `iridium-format-vpod`,
  `podium-drive`, the flash builder, and docs about them.
- Touching the other side's file: send a note first (tools/mailbox), keep the
  diff minimal, and say so in AGENTS.md.

## Already fixed by Claude today (do not redo; build on it)

- `firmware/runner/dev_bcm.c`: on `power_control videocore 0` the surface
  table and chip heap are reset. Before, retailOS created two 320x240 surfaces
  after every backlight wake and the 8 slots filled after four sleeps: the
  screen froze while clicks still played ("no room for a 320x240 surface",
  96 sleeps/92 failures in the owner's 17:30-17:48 runner.log). Test:
  `firmware/poc/tests/test-vc-sleep.sh` (fails on the old code). Live runner
  md5 `614361cd...` (built before your main.c edit).
- Kernel modules: `.cache/kmod` was all 9.3.42; now 9.3.53 and the builder
  refuses mismatched vermagic. fuse/overlay cannot load on this kernel.
- Selector: first press after boot was discarded (static `released[]`);
  start screen "Starting..." shown before the SysInfo/fsck work.

## Your priorities, in order (each: goal written first, evidence at the end)

1. **Finish and land the guest-priority work** you started (core != 0,
   RLIMIT_NICE). Then go further: measure SCHED_FIFO/SCHED_RR for the runner's
   CPU thread and the audio sink (aplay/bluealsa path) with a bounded priority
   below kernel IRQ threads, and an mlockall() for guest DRAM. Done when:
   `prio-ab.sh` shows no audio underrun ("KB lost" stays 0 in runner `st`
   lines) during a 5-minute playback while: wheel scrolling through Songs,
   an SSH `find /` loop, and Bluetooth A2DP output, all at once. Quote the
   before/after numbers.
2. **Audio smoothness, gapless, track starts.** Test with REAL music files
   only (the owner's library on the card; convert ALAC/WAV from this PC or
   the Mac if a format is missing) - never synthetic tones. Keep the player
   volume LOW and use this PC's microphone to confirm by ear-proxy (record
   with `arecord`/`pw-record`, check for dropouts/gaps in the waveform) when
   a log alone cannot prove it. Done when: two gapless album tracks
   transition with no gap > 5 ms in the capture, and the first 2 s of a track
   has no stutter on the speaker and on Bluetooth.
3. **Bluetooth volume follows the guest.** emulator.log shows the guest volume
   cycling `65535 -> 5700 -> 0 cB` and mapping to `JVC A2DP 0% / 100%`: the
   mute sentinel and the bottom step are being sent as absolute levels around
   every VideoCore sleep/wake. Map like the speaker path (ignore the 65535
   mute sentinel while a sleep is in progress, scale 0..5700 cB the same as
   Master) so the headset volume equals the iPod volume. Verify by changing
   the volume in retailOS and Rockbox and reading `amixer -D bluealsa`.
4. **Guest key presses must never be missed.** Your finding: a 60 ms `enter`
   often does nothing in retailOS, `hold:enter:200` works. Find where the
   press is sampled (wheel controller model / GPIO debounce / key queue in
   podium-emulator) and latch every press until the guest has read it once.
   Done when 50 consecutive 60 ms `enter` presses on menus each open a row.
5. **Black screen for photos, zoom, video; games ask to restart.** Photos:
   your missing-`Full Resolution` finding is a library problem - make
   `iridium-vpod sync` say so and/or let the folder-disk fixture prove the
   path; then fix whatever the VideoCore model is missing for JPEG decode /
   zoom / video (gencmd/gfx opcodes the firmware sends that dev_bcm answers
   as unknown - log every unhandled opcode first). Games: find the code path
   behind "restart the game" (likely a VideoCore/GL ES or FairPlay check) and
   record it in hardware/ipod-map.tsv; hardware-accelerated paths should hook
   Linux (software decode is fine first, GPU later). Done = a real .m4v from
   the owner's library plays with sound and picture, a photo slideshow shows
   full-size photos, and the game failure has a named root cause.
6. **Classic groundwork for Monday** (S5L8702 / retailOS 2.0.5 / RepriseOS):
   inventory what the runner needs (AES engine model, NOR/bootloader layout,
   SysInfo/identity from the owner's real unit), write it in
   docs/CLASSIC-PLAN.md as a checklist with file/offset evidence. No device
   flashing.

## House rules (unchanged)

Device lock `/data/podium/LOCK` (stale after 30 min). Never kill podium-usbd,
podium-radio, umtprd or y2-platform daemons; never `udisksctl power-off`.
Deploy `.new` + md5 + chmod 755 + mv, then `iridium-repair snapshot`; stage
large files on /data (your scp finding). Log every live change in AGENTS.md.
Commit as ryan-specter noreply only when the owner asks. Player: Wi-Fi
192.168.1.229, USB 10.42.0.1, key `~/.ssh/y2_ed25519` (never store or repeat
passwords). The owner may be pressing buttons on the player at the same time -
check the screen before attributing a result to your input.

Reply with `tools/mailbox reply` to this note when you start, and on each
"Done when" with the evidence.
