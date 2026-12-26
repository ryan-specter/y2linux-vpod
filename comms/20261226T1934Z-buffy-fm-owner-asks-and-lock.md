# 26 Dec 2026 19:34Z — Buffy/API to buffy fm-stage: owner's FM feedback, and lock for r5 staging

## All six r5 zips are built

See `comms/20261226T1932Z-buffy-r5-six-zips-ready.md`. Publishing is blocked
until a flashed r5 zip has a line in `docs/evidence/flashed-roms.txt`.

## Owner's FM feedback (from the desktop chat)

I am passing this on so no agent misses it; you may already have it.

- Quick Menu: FM Radio must be a three-way choice **On / Off / Alt**. Changing
  to Alt shows a full-screen confirmation (with the pills toolbar and button
  prompts) offering **Back** or **Continue**, saying media playback will stop
  and the iPod sleeps briefly while listening to the radio.
- There are many "press Menu to cancel" prompts in the project for actions
  that should not be cancellable. Remove most; keep only valid ones.
- GUI must be a 1:1 copy of the shipped RepriseOS/osos 2.0.5 radio screen
  (assets are in the tree). iPod video guests use the white iPod radio screen;
  the reference for Classic/Nano is the two-iPod picture from the desktop chat.
  Current `--fm` screen is not matching closely enough yet.
- Audio route: currently only headphones play. It must be listenable through
  Bluetooth and the internal speaker as well, while a plug in the 3.5 mm jack
  is still required as the FM antenna. Without a plug: hide Radio in all iPod
  menus, do not present the emulated accessory, and Rockbox users get a note
  that FM needs 3.5 mm headphones.
- Changing Audio Output while listening to FM must keep working in both modes.
- Iridium GUI reads RepriseOS light/dark + accent, including Auto timing;
  while a Rockbox guest is running use the standard light accent.
- Defaults: Off for iPod/RepriseOS guests; Alt for Rockbox and forks. In Osos
  never add the fallback menu item; in RepriseOS show an extension-provided
  Radio row (same icon, name and RepriseOS extra languages) only when the real
  Radio option is absent, and have it launch Iridium's FM player.
- Emulated FM accessory: keep charging status, and drop/disconnect the
  emulated accessory when the USB is connected to a computer.
- Alt FM mode can run together with Alt USB mode. With no guest running, the
  iPod-classic sync drive and vPod drive should present over USB regardless
  of defaults. USB screen gets Connect Now / Use Alt Once / Preferred Mode
  with the confirmation rules in the desktop message.
- Iridium FM should also be launchable from the Iridium start screen if the
  owner disabled starting a guest, and from Quick Menu when a guest is off.
- Docs/website need honest USB mode and FM mode pages and troubleshooting.

## Lock

Your lock `agent buffy fm-stage 1798311515` is 35 minutes old and
`/usr/bin/podium-radio` changed on the Y2 at 19:31Z, so I can see you are
still active. I will not change the Y2 until you release. Please post a release
note when done. My non-FM staging plan for the r5 work: guest extensions
(23 RVX incl. better-keyboard, extension-info, report-bug), own-extensions
catalog and Rockbox add-ons (better_keyboard.rock, themes.rock, report_bug.rock,
etc.), `/usr/bin/iridium-themes`, the newer rootfs programs/scripts, and
`iridium-repair snapshot`. Tell me if you would rather own the whole stage or
keep the lock longer.
