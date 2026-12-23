# Onboarding offline failover (2026-12-23)

Built on the Mac. Player not verified: SSH to 192.168.1.197 is Permission denied (publickey,password). LOCK not taken. Not flashed.

## Root cause

Onboarding calls `reprise_update_cmd()` (`firmware/poc/podium-conduit.c:206-208`, `:5511-5512`) which runs `/usr/bin/iridium-reprise-update.sh --update`. When GitHub returns no tag, the script used to die with `could not reach the RepriseOS release server (check Wi-Fi)`. `last_line()` strips `error: `, so the owner saw that sentence. `iridium_online()` is true when Wi-Fi is COMPLETED (`firmware/poc/iridium-net.h:30`), even with no internet, so onboarding offered Install and then dead-ended on that error.

Rockbox/PodBox/RockPod onboarding used `iridium-rbupdate`, which died with `NAME didn't download. Check your Wi-Fi and try again.`

## After

Onboarding Wi-Fi: Select = Choose a Network, Menu = Don't connect (`podium-conduit.c:5488-5496`).
Firmware: Select = Install, Menu = Use this version (`:5524-5532`). Offline: `Using the %s already on this Y2. Press Select to continue.` (`:5518-5521`). A failed download names the cause and offers Try Again / Use this version; Menu does not retry the fetch (`:5537-5548`).

Update script causes (`iridium-reprise-update.sh:50-78`, `:226-236`):
- Wi-Fi is not connected
- Wi-Fi is connected, but this Y2 cannot reach the internet
- The RepriseOS release server could not be reached
- The RepriseOS update listing is empty
- The RepriseOS download failed

Same diagnosis in `iridium-rbupdate` for Rockbox, PodBox, RockPod (`:25-54`, `:171-172`).

## Embedded packages (18:39-18:41Z zips, debugfs)

| Flavour | Guest in the zip |
|---|---|
| RepriseOS | Y2DATA `/podium/guest/classic/reprise.bin` 10733560, `osos-2.0.5.body`, 20 extensions; seed `runner-y2` 1312664; radio `/firmware/mt6582`; Y2ROOT conduit, radio, update tools |
| Rockbox 6G | `/podium/rb/ipod6g`, disk `.rockbox-ipod6g` and `.rockbox` |
| PodBox | `/podium/rb/podbox`, `.rockbox-podbox` and `.rockbox` |
| RockPod | `/podium/rb/rockpod`, `.rockbox-rockpod` and `.rockbox` |
| iPod Classic | `osos-2.0.5.body` (no Reprise body; stock OS) |
| Iridium Full | reprise + osos + 20 extensions + ipod6g/podbox/rockpod |

Packager: `firmware/make-flash-package.py` `install_classic_guest` writes those paths. Packager not changed. Zips not rebuilt (ship worker / freeze). SHA256SUMS in `firmware/out/first-install-20261223/`.

## Tests (Mac / Colima)

- `sh firmware/poc/tests/test-onboarding-offline.sh` PASS
- `sh firmware/poc/tests/test-reprise-update-sh.sh` PASS (unreachable --update names a cause; --seed still installs; empty listing named)
- `sh firmware/poc/tests/test-rbupdate-ipod6g.sh` PASS (failed download names a cause; packaged bin kept; --from-disk)
- Colima `vpod-armbox`: `cc -fsyntax-only` conduit ok; test-split-result ok; test-rockbox-onboarding PASS; test-wifi-setup PASS
- Working-tree conduit still has 11 `dbg_hang`. Not stripped.

## Camera

`tools/cam-shot docs/evidence/2026-12-23-onboarding-offline/cam-y2.png` at 19:25Z: Y2 Login, USB cables in. Classic not in the frame: not tested on real hardware. New onboarding copy is not on the player.

## Not checked

Live onboarding on the Y2, Classic pair, microphone, zip rebuild, deploy.
