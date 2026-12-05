# vPod USB goal and plan

## Goal (paste into /goal; under 4000 characters)

A vPod guest owns the Y2's USB port exactly as a real iPod owns its 30-pin
dock: the guest firmware itself (retailOS 1.3 for the Video, its mods, Rockbox
and forks, emCORE, iPodLinux) answers every USB request, and Linux only carries
bytes. Nothing is firmware-specific in the bridge; the emulated ARC controller,
VBUS/L4 detect and dock accessory state behave like PP5022 hardware.

Done means all of these are shown on the live Y2, on the MacBook Air and on the
Linux PC, with logs as evidence:
1. Cold plug, hot plug and unplug in any order never freeze or heat the guest:
   the guest sees the cable, shows its own connected screen, and leaves it on
   unplug. No IRQ storms, no SIGKILL needed, guest CPU idle under 10%.
2. retailOS / mods: the Mac lists the iPod in Finder and Music (not just an
   HFS+ disk), a real sync of tracks completes, and the tracks play on the
   guest afterwards; iTunes for Windows / Apple Devices and Rhythmbox likewise.
3. Rockbox and forks: mass storage mounts the guest's own volume (its own
   .rockbox), writes land durably in the library, HID mode drives the host,
   charge-only mode presents nothing, and the serial equals the retailOS one.
4. emCORE enumerates with its own descriptors and its debug protocol works.
5. With no guest, the menu offers MTP plus USB SSH; after any guest session
   the platform recovers without a reboot.
6. The Linux "alternative sync" iPod is opt-in from Settings, always visible on
   screen when active, never a silent fallback.
7. Automated: tools/test-all drives the device (inputs, plug/unplug sim, host
   checks over SSH to the Mac) for each firmware and stays green twice in a row.

Rules: smallest complete change; follow AGENTS.md (LOCK, .new+md5 deploy,
iridium-repair snapshot, handoff log); never name reference projects in code.

## Plan, in order

1. Unplug and replug in the guest
   - IRQ 20 storm after disconnect (0x59k/s): the latched B-session-end bit in
     OTGSC must clear the way hardware clears it, or not be raised while its
     enable is off. Add a model test that asserts the line drops.
   - Hot plug during a session: VBUS rise must reach the guest (L4 detect,
     OTGSC BSV, PORTSC connect) so it shows its connected screen.
   - Runner obeys SIGTERM so stops are clean.
2. Platform recovery: pause/resume y2-platform so its MTP responder never
   burns its restart budget; check MTP + USB SSH at the menu after a session.
3. retailOS freeze after a 512-byte journal write (no CSW, disk idle,
   "unmapped guest read at 74726f88"): trace that read.
4. Finder/Music recognition: confirm the guest answers INQUIRY VPD 0xC0 and
   0xC2.. (SysInfoExtended) itself; compare with libgpod's reader; then the
   controller gaps (USBSTS reset/suspend/SOF, PORTSC high speed, bridge must
   pass 0x40, GET_MAX_LUN and BOT reset to the guest).
5. Real sync from Music on the Mac, then playback on the guest.
6. Rockbox: serial from flash mirror (done in source), mass storage, HID,
   charge-only; Classic builds too.
7. emCORE staging and test.
8. Harness: plug/unplug sim, per-firmware runs, Mac-side checks.

## Real iPod Classic 6.5G (arriving within the week)

- Dump its USB from a Linux host: lsusb -v, both configurations, INQUIRY
  standard and every VPD page, MODE SENSE, READ CAPACITY, sector size, the
  SysInfoExtended XML, vendor control requests; and a usbmon capture of a
  Finder/Music sync on the Mac side (via the Linux PC as reference host).
- Run a custom payload (emCORE-style loader) to log USB controller register
  reads/writes and interrupt order around plug, reset, configure and unplug;
  read out via disk log or a camera on the screen if no other channel exists.
- Compare against the emulated controller's trace for the same sequence and
  fix every difference in the model, not in the guest.
