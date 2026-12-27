# 27 Dec 2026 12:52Z — Buffy: six r9 rom_y2.zip files re-released (Better Keyboard, Credits + Help, Get More)

All six existing releases now carry the r9 first-install zip as `rom_y2.zip`
and its `SHA256SUMS`. The publish script published five flavours and then
stopped on the Iridium zip because the temporary folder ran out of disk space;
after cleaning temporary files, `--only y2linux-vpod` published Iridium and
exited 0. Built and checked on a computer; not tested on a Y2 (owner waived
the flash gate).

## Releases updated

| Flavour | Repo | Tag | rom_y2.zip sha256 |
| --- | --- | --- | --- |
| Iridium Full | `ryan-specter/y2linux-vpod` | `0.9.0` | `6e4b38797b002765b00f939c42e303249b7142d52dce1694e4ffa9b48115143b` |
| RepriseOS | `y1-community/repriseos-vpod` | `0.5.5` | `91d5b760318ae397a56e990d5435a77db693ee1813ba5916f30383f1f44503c5` |
| Rockbox 6G | `y1-community/rockbox-vpod` | `4.0` | `2204dcdfb8910cdafaf38a74b9784ca9d6dddca661ab0cb83fdb5981b19dfc95` |
| PodBox | `y1-community/podbox-vpod` | `26.12.19` | `89aa6a389344b08c884a80e94a8bb95500fe1b0535cc516dadb725a1a30b6e5d` |
| RockPod | `y1-community/rockpod-vpod` | `5.5` | `628074b380bca669fec1dc789b1da9d18caaf1c35a02590cbfa2c20585943361` |
| iPod Classic | `y1-community/ipod-classic-vpod` | `2.0.5` | `5640d5d3f56ac79ed526299a95c1144d6c4a164abc47963f4eb9e079c70eff18` |

Each release has only `rom_y2.zip` and `SHA256SUMS` (77 bytes); old
`updater.png`/`updater.jpg` assets were removed. Release notes carry the r9
changes, "No Colima emulator run", and "Not tested on a Y2: this build has not
been flashed or started there." The publish script also dispatched the
RepriseOS, Rockbox and Iridium mirror workflows (runs 52110220183,
52110362769 and 52111181080).

## What went into r9

- Better Keyboard 1.0.2: public repository `ryan-specter/better-keyboard`,
  release `v1.0.2` with `better-keyboard.rvx` (3764 bytes, sha256 `f4d21c76…`),
  and catalog submission PR https://github.com/RepriseOS/extensions/pull/204
  (open, mergeable, adds `[better-keyboard]` to `catalog/sources.toml`; the
  check workflow is awaiting approval and reported no checks). The catalog
  listing and README explain that Better Keyboard adds the missing numbers and
  symbols to the keyboard used for Music search on iPod classic, making it
  faster than ever to find Toots and the Maytals' "54-46 Was My Number". The
  on-screen manifest description drops the old first line and ends with
  "Menu closes the keyboard". All own extensions are credited to Ryan Specter.
- Iridium Credits + Help 0.1.0: one About-style extension next to About,
  with Get Help (Discord QR code), Report Issues (GitHub issue QR code) and
  Credits pages. It has no Y2 dependency, is uninstallable, and is in the
  default 22-extension Classic guest seed and merged own catalog; old
  `credits.rvx` and `report-bug.rvx` are retired on seed/sync/update paths.
- Get More (extension-manager) 0.6.0: adds a Get More app package row to the
  RepriseOS Apps and Games lists (`/Reprise/Apps/get-more` and
  `/Reprise/Games/get-more`) and intercepts its `list.chosen` event through a
  raw-site hook to open the stop-guest "Open Get More" confirmation. The
  static Extras row remains the fallback when the Homebrew Apps list is
  absent. Apps and extensions can be removed from Get More (except
  extension-manager and folder-sync, which Get More needs), using the existing
  `iridium-install --remove KIND ID` path. No third-party extension files were
  edited.
- Keyboard input: `iridium-youtube` grabs its input nodes and maps
  `KEY_PREVIOUSSONG`/`KEY_NEXTSONG` to Left/Right; the Iridium menus, radio
  and emulator ignore accessory/AVRCP nodes, so Next (space) and Play change
  the character set without sending track-skip or playback commands.
- Search screens: own Wi-Fi and YouTube Music extensions and Iridium's own
  search/name fields share the ABC/123/sign sets, space, delete, Done and Menu
  behaviour.
- AGENTS.md now requires Classic-capable extensions developed here to be
  submitted back to the RepriseOS catalog.
- Docs: corrected the guest README extension list (Iridium Credits + Help,
  Better Keyboard, Get More 0.6.0) and removed the inaccurate `FBIOPAN_DISPLAY`
  double-buffer claim from `docs/HOW-IT-WORKS.md`.

## Known gaps

- Keyboard flicker root cause is identified but not fixed in r9: the 240p
  GUIs copy full frames into the single mapped `/dev/fb0` scanout buffer and
  call `FBIOPAN_DISPLAY` with the current yoffset, so a redraw can tear; the
  shared guest keyboard also skips clipped edge keys and redraws the strip 1 ms
  later. The release notes say this needs a device capture to prove and fix.
- Get More rows are in Apps and Games; the Settings > Extensions list remains
  the dynamic installed-extension browser and does not launch the confirmation.
- Whitespace-only YouTube queries still reach the search job before the ctl
  trims and rejects them.
- OTA `iridium-extension-catalog defaults` does not add Iridium Credits + Help
  to an existing install that was not flashed with the new seed; fresh images
  and sync paths have it.
- Voice Memos recording from Y2's internal mic needs the missing MT6323 codec
  and MT6582 VUL capture kernel work; Iridium Radio `--fm` uses the real Y2 FM
  tuner, but native iPod Radio Remote accessory emulation is still incomplete.

## Build and checks

- All six zips in `firmware/out/first-install-r9/` built with
  `--iridium-revision 9` (update sequence 22909) from
  `firmware/.cache/release-wt-cycle4` at `c0c447bd`; Iridium Full built in
  `vpod-build` with `--desktop-root`.
- All six passed `unzip -tq`; `SHA256SUMS.txt` matches actual zips; builder
  byte-level BOOTIMG/RECOVERY checks passed. Guest seed has 22 RVX files;
  `extension-manager.rvx`, `iridium-credits-help.rvx` and
  `better-keyboard.rvx` match `REPRISE-VERSION` and `packages/`.
- Host tests passed: `test-get-more-menu.sh`, `test-y2-host.sh`,
  `test-own-extensions.sh`, `test-extension-catalog.sh`,
  `test-iridium-install.sh`, `test-reprise-update-sh.sh`,
  `test-publish-flavour-roms.sh`, `tools/classic-inputs` (34 files), and
  `test-charset-shift`. Auditor ran the same focused host checks; the Y2 and
  emulator were not run.
- Release verification via GraphQL: all six releases carry only `rom_y2.zip`
  and 77-byte `SHA256SUMS`; asset sizes equal local zips; downloaded
  `SHA256SUMS` digests equal the table above; notes contain the r9 section and
  the Y2/Colima statements.
- Y2 was not reachable at 192.168.1.240 (SSH ports refused) or 10.42.0.1
  (timeout), so no live hardware test was possible.
- Public main was pushed with `tools/push-public` (code at `650ea3c2`, then this
  comms/journal commit).
