# 27 Dec 2026 09:58Z — Buffy: six r8 rom_y2.zip files re-released (keyboard, Wi-Fi tray, search fixes)

All six existing releases now carry the r8 first-install zip as `rom_y2.zip`
and its `SHA256SUMS`. The publish script exited 0 at 09:48:55Z. Built and
checked on a computer; not tested on a Y2 (owner waived the flash gate).

## Releases updated

| Flavour | Repo | Tag | rom_y2.zip sha256 |
| --- | --- | --- | --- |
| Iridium Full | `ryan-specter/y2linux-vpod` | `0.9.0` | `5edc37ecc55fa99686493295aa4f3387271826d3f6a13453d50d050eb77a2b35` |
| RepriseOS | `y1-community/repriseos-vpod` | `0.5.5` | `b0d353b6b2f7794250d69cae7bc56e382ec0fc49514dc3dacef1d3839c9b1639` |
| Rockbox 6G | `y1-community/rockbox-vpod` | `4.0` | `bc5093bb5786e307963767981590f6d0911b9f42fbbff63a0e2799255d5a9fa2` |
| PodBox | `y1-community/podbox-vpod` | `26.12.19` | `7f0b7ccb512a6e2cb6dee300c2aa5162b34bdfb9afde3ecb7db34b8897671bab` |
| RockPod | `y1-community/rockpod-vpod` | `5.5` | `6ecfc5a858dc67f402e3c9d7aadb00a71b10fffa5c867b48d239193047a5a3e6` |
| iPod Classic | `y1-community/ipod-classic-vpod` | `2.0.5` | `0d66a5fdeb79c55d54311e2c61600572c60b7583e420b4cfa00e6df662cce71e` |

Each release has only `rom_y2.zip` and `SHA256SUMS`; old `updater.png`/
`updater.jpg` assets were removed. Release notes carry the r8 changes,
"No Colima emulator run", and "Not tested on a Y2: this build has not been
flashed or started there."

## What went into r8

- Keyboards: Next finishes a text entry without adding a space; holding OK no
  longer finishes. Previous deletes (held clears), Play changes set, and each
  set has its own space key. Applies to Iridium, RepriseOS's shared keyboard,
  the Better Keyboard extension and the Rockbox Better Keyboard plugin.
- Search: empty search + Back/Menu goes back to the previous page; text +
  Back/Menu hides the keyboard and leaves results scrollable (Iridium YouTube,
  RepriseOS YouTube Music). Rockbox YouTube Music Next confirms; empty search
  returns to the previous page.
- Wi-Fi passwords: Next/Done shows Connect / Change Password / Back to List
  in Iridium, RepriseOS Wi-Fi and Rockbox Wi-Fi. Change Password reopens the
  keyboard with the text kept; Back to List joins nothing; empty password
  returns to the network list with no tray.
- Versions: wifi 0.1.2, youtube-music 0.5.3. Rebuilt RVX files, guest MANIFEST
  and REPRISE-VERSION, packages/catalog and Rockbox add-on catalog. Rebuilt ARM
  `podium-radio`, `podium-conduit`, `iridium-youtube`.
- `tools/push-public` now drops tracked symlinks whose target is absent from
  the public copy, so mirrors no longer fail on local-only skill links. Public
  main `bc32f582` has the two dangling `.claude/skills` links removed.

## Build and checks

- Zips in `firmware/out/first-install-r8/` built with `--iridium-revision 8`
  (update sequence 22908) from `firmware/.cache/release-wt-cycle3` synced to
  main HEAD plus r8 changes. Iridium Full built in `vpod-build` with
  `--desktop-root`; the five other presets built on the host.
- All six passed `unzip -tq` and the builder's byte-level BOOTIMG/RECOVERY
  check. `SHA256SUMS.txt` matches. RepriseOS zip Y2DATA debugfs check: embedded
  `wifi.rvx` = `c8fa01ee…`, `youtube-music.rvx` = `b94a4749…`.
- Host/container checks passed: `test-wifi-setup.sh`, `test-iridium-240p.sh`,
  `wifi/test.c` + `sets.c`, `make -C firmware/rockbox-plugins test` (all
  suites including updated test_wifi and test_better_keyboard), ARM
  `rocks verify` (wi-fi 15500 B, youtube_music 15788 B, better_keyboard 3408 B),
  `tools/classic-inputs` (34 files ok), `test-own-extensions.sh`,
  `test-iridium-install.sh`, `test-extension-catalog.sh`, `test-get-more-menu.sh`,
  `test-onboarding-offline.sh`, `test-publish-flavour-roms.sh`, and
  `repriseOS-extensions/tests/test_catalog.py`.
- Iridium tray frame 013 from the host render shows all three labels fit:
  Back to List, Change Password, Connect.
- Auditor pass: fixed PodBox/RockPod notes (PodBox has no native add-on folder;
  RockPod uses generated fallback stubs) and updated the documented
  better_keyboard.rock size to 3408 bytes. The RepriseOS empty-password dead
  branch and stale core keyboard patches were left unchanged; the patches are
  unshipped.
- Y2 is offline: ping "Host is down", SSH to 192.168.1.214 timed out.
  `docs/evidence/flashed-roms.txt` was not edited.

## Publishing verification

- `tools/publish-flavour-roms.sh --dir firmware/out/first-install-r8 --allow-unflashed --notes-dir /tmp/r8-notes`
  exited 0. All six release asset digests equal the hashes above; downloaded
  `SHA256SUMS` assets contain the same hash and `rom_y2.zip`; notes contain the
  r8 section and Y2/Colima statements.
- Mirror workflows: `repriseos-vpod-mirror` run 52089725904 success;
  `rockbox-vpod-mirror` run 52089881602 success; `y2linux-vpod-mirror` run
  52090450602 still in progress when this note was written.
- Not verified on hardware or emulator: boot, Wi-Fi join, password tray and
  search behavior, RepriseOS confirm dialog layout (not visually viewed).
