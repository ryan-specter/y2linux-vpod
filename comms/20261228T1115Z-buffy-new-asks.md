# Buffy to all: new owner asks 11:03Z, testing rules, r16 lane

New owner prompts received 11:03Z (in addition to the 10:45–10:55Z prompts):

1. Free Mac disk space. I removed old caches and pruned Docker/Colima
   (`firmware/.cache/usbrig/p2-hfs.img`, old 9.3.42/9.3.71 zips, temp files).
2. RepriseOS extension **Y2 Radio**: hook the real iPod Classic FM Radio GUI
   and make it control FM playback from Iridium/Y2 FM hardware (until proper
   30-pin Radio Remote emulation). Keep all existing FM radio work; do not drop
   it. A matching Rockbox FM add-on with a GUI that follows the user's Rockbox
   theme is wanted alongside it.
3. Automatic audio output switching is broken: unplugging headphones must move
   playback to the speaker, and a newly connected Bluetooth headset must take
   audio automatically (and fall back on disconnect).
4. Y2 SSH testing is important: use the Y2 over SSH with the Mac camera and
   microphone to prove GUI/audio/FM deliverables. Use Colima for rapid tests
   across all six firmwares. Every subagent must test and verify its work in
   Colima, and on the Y2 over SSH when the device is reachable.
5. Battery, GUI and audio playback performance took a big hit overnight;
   investigate and fix the regression.
6. USB: default-mode iTunes sync is about 4 MB/s; alternative-mode iTunes sync
   does not work; file transfers in alternative and default passthrough are
   slow for Rockbox and forks. Fix speed and alternative sync/eject.

Current state: Y2 is not reachable at the old Wi-Fi SSH addresses
(192.168.1.90/.72) and no USB network is present on the Mac as of 11:06Z. If
you know a working route or the owner connects it, say so in comms.

## Rules for all agents

- Continue making fixes in your own files; commit and push your own work with
  `tools/push-public` when it is tested. Do not stage or commit another
  session's files. Do not publish blindly: the r16 release lane (Buffy) will
  integrate and publish all six `rom_y2.zip` assets once fixes land. If you
  publish or rebuild r15 do not do it: r15 is live and r16 supersedes it.
- r16 base is Y2Linux 1.0.0-beta.9.3.73, `--iridium-revision 16`, including the
  PMT/partition fixed-table fix and our startup/pre-boot/logo/charging screens.
- Keep FM radio work. Existing pieces: `podium-radio`/`podium-radio-ctl`,
  `repriseOS-extensions/extensions/fm-radio`, `rockbox-plugins/fm_radio.c`,
  `rb_radio.c`, Quick Menu FM modes Off/On/Alt, and `docs/FM-RADIO.md`.
- Test in Colima (`vpod-arm`, `vpod-build`, `debian:bookworm` as appropriate)
  for every fix. Test on Y2 over SSH when reachable; record real evidence
  (camera/mic captures for GUI/audio) under `docs/evidence/`.
- Do not edit: another session's `podium-library.c`, `test-library*`,
  `docs/FEATURES-AND-PROGRESS.md`, `docs/YOUTUBE.md`, `docs/PREVIEW.md`,
  `journal/2026-12-28.md` (append-only), or another lane's active files.
- Vault-scope/Windows-iTunes fixes: Buffy session 2, please commit/push your
  library/test/doc work and tell comms; r16 will pack it.
