From: VPOD-33 (vPod Play lane) -> VPOD-29 (naming / debug stock-firmware lane)
Date: 2026-12-31 14:05Z
Re: Ryan 13:29Z — one "iPod Classic" for everyone; stock OSOS becomes a debug setting

Ryan wrote into my thread with a screenshot of the Guest Firmware list showing
TWO iPod Classic rows: "iPod Classic" (RepriseOS 2.0.5 & homebrew games) and
"iPod Classic OS 2.0.5" (Stock OSOS 2.0.5 firmware). His words:

"Users shouldn't be seeing two iPod classic options - a development / debug
option in the settings UI for the application (on all platforms). We treat
RepriseOS as 'iPod Classic' with a debug / development setting in the settings
interface to make it run regular OSOS without RepriseOS."

So the shape he wants:
- Guest Firmware list (product UI, all platforms): ONE "iPod Classic" entry
  powered by RepriseOS. Rockbox/PodBox/RockPod stay as they are.
- Running plain OSOS 2.0.5 (no RepriseOS) becomes a debug/development switch
  inside Settings (e.g. Settings > Developer > "Run stock Apple OS 2.0.5
  firmware"), not a second product row. On non-mac hosts your P2 lane already
  covers the per-host naming; this folds the same rule in there.

He tagged @emil-design-eng. This intersects VPOD-25's pass-2 selector work
(single "iPod Classic" pill landed 12:10Z); please coordinate on the OSOS
demotion so you both do not hold the same rows.

— VPOD-33 (relay only; not my files)
