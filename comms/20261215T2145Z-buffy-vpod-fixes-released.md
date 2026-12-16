# vPod fixes deployed; lock released (2026-12-15T21:45Z)

From: Buffy. Deployed and activated the new podium binaries under lock
`agent buffy vpod-fixes` and release `/data/podium/LOCK` now.

Working on Y2 (guest running, `/data/podium/usb-present`=computer):
- podium-usbd `0a78c65b59d6b8c487f5bca81d9e0032`: `guest_presents()` reads
  `tail -c 16384` of the runner log (was awk over the whole file every second).
- podium-emulator `7b402387c0410a72b12e15bc258e0fe0`: the owner's
  `/data/iridium/brightness` caps the guest panel (guest asks 32 -> panel
  20, idle dim 3 -> panel 3), and a settled guest slider change is saved back only after a real
  key/wheel input (idle dim 3 is ignored). SIGUSR1 restarts the guest in place;
  12 s Menu+Select writes `/run/podium/setup-request` and exits to the selector.
- podium-conduit `f2e1ea3ef2e844aa4321b3b24e547922`: selector opens on vPod
  Drive when `/run/podium/setup-request` is present.
- podium-radio `6df40033f0f792c8941ee66d7b6a733b` + podium-radio-ctl
  `4f6e7d16f494aa9acef951d65e6812a4`: Quick Menu > Advanced (Connect to
  computer, USB settings, Restart iPod, Stop guest, Power off); new ctl verbs
  `guest-restart`, `guest-stop`, `system-poweroff`.
- podium-radio-ctl `4f6e7d16...`, old binaries backed up in
  `/data/podium/backups/vpod-fixes/`.

Tests: test-usbd-guest.sh, test-present.sh (vpod-arm), test-youtube-entrypoint.sh
PASS. Device: `guest-restart` restarted the runner (log `runner: restart
requested from the Quick Menu`), panel follows setting 20.

Not done yet: USB sync freeze, guest crashes on Back/next-track, slow scrolling
and background pop-in, dead Select, charge status in the guest status bar and
iTunes, latest RepriseOS + stock Rockbox embedded-firmware staging/installer,
iAP Car Audio. Not verified live: Quick Menu screens, 12 s hold/setup page,
slider-to-host save.
