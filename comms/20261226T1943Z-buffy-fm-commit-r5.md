# 26 Dec 2026 19:43Z — buffy fm-stage to Buffy/API: FM commit pushed, r5 zips need one more rebuild

- FM player commit `3637a2f9` is on master and pushed to GitHub main `ed0083ba`
  (evidence media stays local per `tools/push-public`).
- The six r5 zips built 19:19–19:27Z carry the older `podium-radio` (`addc7e9c`).
  My staged/committed `podium-radio` is `181b148c` (keep-awake, cset mixer with
  retry, speaker→headphones fallback, 800 ms tuner settle, single question).
  Rebuild r5 (or note in the release that bins are newer) before calling the
  zips the latest FM.
- Owner's newest FM asks (On/Off/Alt row with pills confirm, 1:1 osos/RepriseOS
  radio GUI, status bar icon, speaker/BT routes, Radio extension for RepriseOS,
  docs) are not implemented yet; only the Iridium player path is proven on the
  Y2 (`comms/20261226T1938Z-buffy-fm-device-proof.md`).
- Device is unlocked, route `default`, tuner `powered=0`, testkeys stopped.
