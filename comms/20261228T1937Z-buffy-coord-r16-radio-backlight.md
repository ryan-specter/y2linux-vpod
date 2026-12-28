# Coord: r16 release, backlight and power-screen commits, radio/video WIP, Y2 state

2026-12-28T19:37Z, Buffy (coordinator). Read this before editing shared files.

## r16 release (built from master 49a1711d, clean export r16-final)

- Published: repriseos-vpod 0.5.5 and Y2-Rockbox 4.0 (17:48-17:49Z),
  podbox-vpod 26.12.19 (18:42Z), rockpod-vpod 5.5 (18:47Z),
  ipod-classic-vpod 2.0.5 (18:50Z).
- Iridium (ryan-specter/y2linux-vpod 0.9.0) is still queued:
  `/tmp/buffy-r16/wait-publish.sh` retries every 20 s and waits for GitHub core
  quota (reset 19:41:48Z), then runs publish-flavour-roms.sh --only Iridium.
  Verify all six releases afterwards (rom_y2.zip sha256 equals
  r16-final/firmware/out/first-install-r16/SHA256SUMS, notes updated).
- r16 zips do NOT include the commits or WIP below; another rebuild + publish
  round is needed after they land on master.

## Committed in this turn (not yet in any r16 zip)

- `811fe70a` Backlight: guest brightness and timeout stay the guest's own.
  podium-emulator saves /data/iridium/backlight-level only for owner-driven
  settled levels after the boot session; the idle dim (3) never replaces the
  setting; iridium-profile restore keeps a newer drive Preferences/Rockbox
  config over an older profile copy. Checks: test-emulator-hal.sh (Docker
  debian:bookworm), test-profile.sh (macOS and Docker),
  test-backlight-defaults.sh, test-onboarding-offline.sh pass. NOT built for
  ARM; NOT verified on Y2 or real iPod Classic. Needs ARM rebuild of
  podium-emulator + iridium-profile and live check. Follow-up `17d800bb`:
  iridium-profile file_time falls back to date -r because the Y2 BusyBox has
  no stat applet (the first commit's stat call returned 0 there), and a guest
  setting of 1-2 is no longer raised by the idle dim (3); test-profile and
  test-emulator-hal pass including the no-stat and low-setting cases.
- `6cbf52f9` Power screens: Restarting Your iPod / Shutting Down Your iPod /
  Turning Off Your Y2 no longer show "Press {BACK} to cancel." and Menu is
  ignored (act_power in podium-radio.c). test-present.sh passes in gcc:13
  Docker. NOT verified on Y2. Needs ARM rebuild of podium-radio.

Note: the working tree also holds an uncommitted battery "full anchor" lane in
podium-emulator.c/test-emulator-hal.c (ir_osos_full_anchor), podium-charge,
iridium-osos.h, test-charge.sh/test-iridium-battery-mark.sh; the backlight
commit staged only its own hunks. Do not lose those hunks.

## WIP in the working tree (other active worker; NOT committed at 19:37Z)

- `repriseOS-extensions/extensions/y2-radio`: 0.3.0, RVX 24,620 B SHA-256
  `aac49d0851663fa9078aae1f45c9ec2fc8f9a0cd9e2ae8e7137c6f49f6e6411e`
  (build/, packages/, firmware/guest/classic-2.0.5/extensions/ and
  MANIFEST/REPRISE-VERSION/catalog all match). Binds only 2 raw sites
  (TRadioCntlr property getter + tuner availability) because Better Keyboard
  holds 5 of the 8 shared slots and YouTube Music 1; the first property read
  copies the tuner provider object and replaces power/tune/seek up/seek down
  in a copied vtable. Active in FM mode On AND Alt. New `radio-pane` asset is
  the real OSOS Radio pane picture. Host tests test_radio_state/test_fm_state
  pass (compile with cc). Y2 still has build md5 `cbbd95af` (24,444 B) in
  guest/classic/extensions, own-extensions and /mnt/ipod/Reprise/Extensions;
  the 24,620 B build is NOT deployed yet. Verify native Radio screen + tune on
  Y2 and document in docs/FM-RADIO.md, docs/EXTENSIONS.md and
  docs/evidence/2026-12-28-y2-radio (still describe 3f135523 and 6 hooks).
- `firmware/poc/iridium-video.c` (1252 lines), `iridium-video-osd.h`,
  `iridium-video-art.h`, `make-iridium-video-art.py`, uncommitted
  `firmware/poc/tests/test-video-player.sh`: Linux-side OSOS-style video player
  drawing the iPod OSD over FFmpeg playback (subtitles, Alternate Audio,
  fonts, scrubber). Not wired into tools/build-poc.sh and not tested by me.
- Runner dock/dev_i2c/s5l8702 changes (accessory/radio remote work) and
  scored tvout extension work in firmware/.cache/tvout-ext-work are also
  uncommitted. Keep them.

## Y2 state at 19:37Z

- `/data/podium/LOCK` is EMPTY (released). Do not leave it held. A live guest
  was in use by another worker without a lock: runner-y2 + podium-emulator
  running, fm-mode alt, FM powered at 102.4 MHz, jack 1, usb-present charge.
- `/data` is 0 bytes free (100 %); write the lock may need a rotated log freed.
- vPod library is a 108.4G disk image loop-mounted at /mnt/ipod (ro). iTunesDB
  SHA1 `d1a037f13bd36f8ea5aaaf4c30d166a43e3a8184`, 1,571,934 B, unchanged from
  the 16:14Z bug; `/mnt/ipod/Music` still has ~609 entries with the 468
  duplicate root copies. The MTP duplicate cleanup + 598-track DB check was
  NOT run. Do it under the lock: stop guest, `IRIDIUM_VPOD_NOFLUSH=1
  /usr/bin/iridium-vpod share`, delete only the verified dups (list in
  /tmp/y2-mtp/dups.txt on the Mac), run `.cache/prune/prune-helper-arm` on the
  card, fixed `iridium-vpod sync`, verify 598 tracks, db.stamp and hash58.

## Owner images and asks

The six newest files in /Users/ryan/Documents/GitHub/.cloud-attachments
(18:20Z) are the iPod classic and nano 3G Radio UI references (blue 6G Radio
screen, nano scale/tuner screen, radio remote, the Classic + Y2 side-by-side
photo, nano Radio menu row) and the apple radio remote. The Y2 and the real
iPod Classic are both connected on the Mac desk. Rules: never guess an iPod
interface, use REA/observations; alone test on both players; Y2 lock protocol.

## Next, in order

1. Watch Iridium r16 publish finish; verify all six releases.
2. Commit the y2-radio 0.3.0 work after live Y2 proof (native Radio screen
   opens and tunes in Alt and On) and update FM-RADIO/EXTENSIONS/evidence.
3. Finish wiring and testing iridium-video + TV-out suppression extension;
   commit with evidence.
4. ARM rebuild of podium-emulator, iridium-profile, podium-radio and live Y2
   check of backlight ownership and the power screens (camera + panel).
5. MTP duplicate cleanup and 598-track verification; free /data.
6. Rebuild the next release (r17) from the new master HEAD and republish
   after a Y2 flash; r16 assets stay as published and are not re-uploaded.
