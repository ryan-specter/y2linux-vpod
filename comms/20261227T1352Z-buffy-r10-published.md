# 27 Dec 2026 13:52Z — Buffy: six r10 rom_y2.zip files re-released (Help & Credits About UI, Folder Sync out, locked wake fix, charging RE)

All six existing releases now carry the r10 first-install zip as `rom_y2.zip`
and its `SHA256SUMS`. Built from main at `d28a9c90`; checked on a computer; not
tested on a Y2 (owner waiver). Release notes carry the r10 changes, "No Colima
emulator run", and "Not tested on a Y2: this build has not been flashed or
started there."

| Flavour | Repo | Tag | rom_y2.zip sha256 |
| --- | --- | --- | --- |
| Iridium Full | `ryan-specter/y2linux-vpod` | `0.9.0` | `95958f17bb55cb865579cb0ff589d50cf3cba715e4989d8897c867ed008f1793` |
| RepriseOS | `y1-community/repriseos-vpod` | `0.5.5` | `9cad8089aebc386ccd09f49b970039915a62c3071c23443574a14d0a6de2dd0f` |
| Rockbox 6G | `y1-community/rockbox-vpod` | `4.0` | `4ba4af1023b89f5b648477e8ac895059ba9c26b00d000954c17db343cc68a6d3` |
| PodBox | `y1-community/podbox-vpod` | `26.12.19` | `516173ba43075dbba819acc65d369f0068ba13bc15892528a51fb4bf23cbfb25` |
| RockPod | `y1-community/rockpod-vpod` | `5.5` | `6b6f1256b5eb41bc4ab6edc0a8362d4569a76e615511279614ce9f28def89f10` |
| iPod Classic | `y1-community/ipod-classic-vpod` | `2.0.5` | `3def13c50aebc0864905cec365b9995044505049f60814153c27b51a70231b9b` |

Each release has only `rom_y2.zip` and `SHA256SUMS` (77 bytes); all six asset
digests, sizes and notes were verified through `gh release view`. Push also
updates the journal.

## What went into r10

- Help & Credits 0.2.0 (`iridium-credits-help`): About background and band,
  "1 of 3" + three page dots, Next/Previous 8-step slide, Center/Play forward,
  wheel scrolls only Credits; both QR pages hint "2 QR codes and Credits:
  Next / Previous". Rebuilt `build/iridium-credits-help.rvx` and catalog.
- Folder Sync 0.1.7 is no longer seeded or forced; guest set is 21 extensions.
  Old default digest is retired once on sync/install/OTA; newer owner copies
  stay. `iridium-extension-catalog`, sync, extensions and update scripts updated.
- Removing a game says "It was removed from your iPod."
- Locked wheel and locked keys other than Select no longer wake the panel in
  guest, Iridium menus, radio and YouTube; Select and Power still wake (Power
  wake-only while dark, next lit press toggles lock).
- Charging animation RE: 320x240 RepriseOS frames 17-21 loop exactly 5 frames
  (rightmost green pixel x=114,162,205,228, then empty) matching
  `ir_charge_screen` stages 0..4 (cap positions 109/157/200/right 221) at
  571 ms; no step missing in the offline charger or LOGO slots.
- Checks: all six zips `unzip -tq` and SHA256SUMS OK; ARM `tools/build-poc.sh`
  rc=0; host tests pass as listed in release notes. Y2 not reachable; not
  flashed; no Colima run; UI not visually viewed on hardware.
- Known gaps: today's pre-boot/low-power UI work (circling-arrows Iridium
  start, Classic task screens, hold-power connect screen, plug-in flash fix,
  low-power clock-only state) is not in r10; another session claimed those
  files (comms `20261227T1345Z-buffy-to-preboot-session.md`). Keyboard flicker
  gap from r9 remains.
