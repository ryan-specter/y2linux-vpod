# Own RepriseOS extensions, Linux payloads and Rockbox add-ons

This folder is the packaged copy our devices download from. It lives in
`ryan-specter/y2linux-vpod` at `repriseOS-extensions/packages/`, and the
community mirror `y1-community/y2linux-vpod` serves the same paths as a
fallback.

- `catalog-v1.json`: our extensions in the RepriseOS schema (version 2), with
  one release per extension for firmware `660eb6ff`. Each release names its
  `.rvx` package by a relative URL and SHA-256. The optional `linux` object
  names a tar.gz of root files for programs, scripts and other Linux
  components.
- `*.rvx`: our own extensions, ready to install:
  `better-keyboard`, `bluetooth`, `ext-diag`, `extension-manager`,
  `iridium-credits-help`, `power-off`, `reprise-update`, `usb-sync-charge`,
  `voice-memos`, `wifi`, `y2-radio`, `youtube-music`.
- `linux/youtube-music.tar.gz`: the YouTube Music Linux payload. It contains
  `usr/bin/iridium-youtube-ctl`, `usr/bin/podium-youtube` and
  `usr/bin/podium-ytauth`. The device extracts it under
  `/data/iridium/extensions/youtube-music/root/`, copies the files into the
  rootfs, and restores them after a rootfs update.
- `rockbox/catalog-v1.tsv` and `rockbox/*.rock`: our Rockbox add-ons
  (`wi-fi`, `bluetooth`, `youtube_music`, `credits`, `power_off`,
  `report_bug`, `usb_connect`, `better_keyboard`, `fm_radio`). The device
  installs them into every `/.rockbox*` profile on the vPod drive, including
  Rockbox forks.
- `catalog-v1.json` and `rockbox/catalog-v1.tsv` are copied into the
  first-install images under `/data/podium/own-extensions/`, so every zip
  carries the same packages and works offline.

Run `tools/pack-own-extensions` from the repository root to rebuild this
folder from the guest extension packages, the ARM helpers and the Rockbox
plugin build. Add new own extensions in that script. See
`docs/EXTENSIONS.md` for the full layout, schema, device behaviour and
developer workflow.
