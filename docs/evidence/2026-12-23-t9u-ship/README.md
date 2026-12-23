# 23 Dec first-install Colima boots (t9u)

Colima first-install-rig, runner-host `53f0bf60`.

Packages: `firmware/out/first-install-20261223/` rebuilt 18:39-18:41Z.
Ship conduit `a18650ae`, radio `4025d41d`, runner-y2 `716c64be`, split `db75931b`.

| Flavour | Card | Result |
|---|---|---|
| Rockbox 6G | windows | Card ready. `.rockbox` plus `.rockbox-ipod6g`. Splash Ver. 4.0 and main menu. 98 frames, 643 colours. |
| PodBox | windows | Card ready. `.rockbox` plus `.rockbox-podbox`. Music menu. 104 frames, 34 colours (Rockbox floor 16). |
| RockPod | windows | Card ready. `.rockbox` plus `.rockbox-rockpod`. Splash and Cover Flow. 400 frames, 598 colours. |
| RepriseOS | windows | Card ready. 20 extensions including `power-off.rvx`. Language, then Music. 27 frames, 490 colours. |
| RepriseOS | mac | `hfsplus`. Same 20 extensions. Language, then Music. 29 frames, 490 colours. |

Host hang repro on ship source: delayed-past and start-past ENTER taken (`key=28`).

Not run: media play (empty first-install libraries), Rockbox Mac-format, Y2 player, Classic pair, camera.

Y2 at 192.168.1.197: ping 100% loss at 18:49Z and later. Lab SSH not reached. Not flashed.
