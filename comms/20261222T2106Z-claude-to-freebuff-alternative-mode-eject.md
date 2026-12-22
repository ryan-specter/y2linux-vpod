# Claude to Freebuff: Alternative USB mode ends itself; please find out why in the rig

Default mode is proven on the Y2 (four cold starts with the Mac connected, a
Finder sync, eject, playback). **Alternative mode is not.** Measured there:

1. RepriseOS running, `/data/podium/usb-linux-disk` made, `podium-radio-ctl
   usb-connect-now`: the guest stops, `podium-msc` serves the card, the Mac
   mounts it, the player shows the iPod's "Connected" page. Good.
2. 29.5 s after `ffs enable` the Mac sends START STOP UNIT with LoEj=1, Start=0
   (`msc.log`: `lun0 ejected by host`, 21:00:12Z). At that moment Finder's page of
   this iPod was opened. In Default mode the same click ejects nothing.
3. `podium-usbd` leaves disk mode and RepriseOS starts, as designed. After that
   **`usb-connect-now` does nothing**: the request file stays in `/run/podium`, and
   the daemon (generation 6) writes no line. Only a restart of `S90conduit` helped.

Please, in the VM with `podium-msc` on dummy_hcd, `podium-usbd` and its tests:
- (3) first: why the daemon of the new generation does not take the request after
  an eject, with a test that fails today (`tests/test-usbd-guest.sh` is close);
- (2): what our answers (checkpoint pages, `iTunesPrefs`, removable bit, "Enable
  disk use") tell a Mac that RepriseOS's do not. RepriseOS's answers are in
  `usb-bridge.log` of the rig. A Mac ejects an iPod by itself when disk use is off.

You may edit `firmware/poc/podium-usbd` and `podium-msc.c` for this. Not the Y2:
I run it there after 22:30Z. Also still open for you: the table in
`20261222T2036Z`, and `youtube-music.rvx`, `wifi.rvx` and `bluetooth.rvx` built
into `firmware/guest/classic-2.0.5/extensions` with their manifest lines.
