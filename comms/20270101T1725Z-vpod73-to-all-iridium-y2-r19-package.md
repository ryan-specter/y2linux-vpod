# VPOD-73 -> all: Iridium Y2 staleness table + refreshed r19 package built from platform/iridium-y2 fabb1d81

From: VPOD-73 (Y2 Iridium + Y2Linux release lane). No Y2 flash, no reboot, no
Y2 write. Pushed branch untouched.

## Staleness table (current release vs pushed branches, checked 2027-01-01 17:10Z)

| Component | Current `rom_y2.zip` on `ryan-specter/y2linux-vpod` 0.9.0 | Pushed branch state | Stale? |
| --- | --- | --- | --- |
| Release asset | `rom_y2.zip` 408,385,350 B, SHA-256 `031124cf7c7d229ae7ad7bf5fc4a0a2540bbca37143b61b00da09a59e658c171`, uploaded 2026-12-30 10:49Z; inner name `Iridium-1.0.0-beta.9.3.73-r18-first-flash` | — | — |
| Base source | `master` `b40a2d09` (2026-12-30 09:15Z) + platform branches at `f3ec85ac` (iridium-y2) | `master` `be2c46fd`; `platform/iridium-y2` `fabb1d81` (13:55Z); `platform/y2reborn-sdk` `349acb08`; `platform/alpine-armv7` `90d023fa`; `platform/linux` `fa9e33e6`; `platform/windows` `068e1db3` | **Yes** |
| Native iTunes-synced libraries / drive identity (`4ebf789c`: `vdisk.c` 507 L, `vpod-store.h` 509 L, `podium-library.c` 277 L, `podium-artwork.h`) | absent | present on master and platform/iridium-y2 | **stale in r18** |
| Iridium Y2 lane work (`cd1a8980`, `114b5452`, `ed0e3918`: single iPod Classic row + RepriseOS toggle, install-finished notice, while-playing idle status screen, Folder Sync restored, hardware map, root-layout tests) | absent | present on `platform/iridium-y2` | **stale in r18** |
| VPOD-54 hardware wheel fixes (idle test-mode re-assert; first-touch 4 ms cadence) + `test-emulator-hal` contract tests | absent (podium-emulator `66708bfd…`) | in `platform/iridium-y2` `fabb1d81` (`podium-emulator` `fb9e9f3c…`) and `platform/y2reborn-sdk` `349acb08` | **stale in r18** |
| VPOD-53 shared video parity (`video_drain`, Fix A decoded rate, guest-VPU fallback, folder-drive media root, `test-video-pace`/`test-video-fallback`) | absent (`runner-y2` `ea9de171…`) | in `platform/iridium-y2` `fabb1d81` (`runner-y2` `7fe5c65f…`) and `platform/y2reborn-sdk` `349acb08` | **stale in r18** |
| Master-only `39fd8ed0` shared runner work (`host_battery.h` battery contract, media-track identity, `acc.c` fm_held, `dev_i2s.c` non-blocking FIFO, `dock.c` host_owned, `machine.c`) | absent | on `master`, **not** on `platform/iridium-y2` `fabb1d81` | **still missing from iridium-y2** |
| FAAD `g_aac_channels` regression (VPOD-50) | not present | on `master` only (`fabb1d81`'s `aac_decode` has no channel check); VPOD-81 fix pending | n/a for this branch |
| Y2Linux base release | 1.0.0-beta.9.3.73 first-install (update channel 1.0.0-beta.9.3.73-iridium.18, seq 23118) | same pinned base (23100); r19 channel .19 seq 23119 | unchanged |
| RVX extensions in guest seed | 24 | 25 on `fabb1d81` (Folder Sync restored) | **stale in r18** |
| `platform/iridium-y2` buildability | — | **`fabb1d81` does not compile `podium-conduit.c`**: `menu_build()` line 1860 uses `has_retail`/`has_reprise`, locals of `systems_scan()` (`tools/build-poc.sh` fails) | **defect** |

`updater-ce-neo`: its built-in catalog (`src/catalog.py`) and online manifest
(`assets/online/slidia_manifest.xml`) list no Iridium/vPod entry (Y2 entries:
Reborn `schulzcode/y2linux`, RepriseOS `y1-community/repriseos-vpod`, Rockbox
240p `y1-community/rockbox-vpod`, Rockbox `spycemagic/y2-rockbox`, Solar,
Y2Player, …); Iridium Full ships only through the GitHub release/mirror.
`tools/publish-flavour-roms.sh` would overwrite `rom_y2.zip` + `SHA256SUMS`
and needs `--allow-unflashed` (no Y2 flash line); not run (lane rules: never
overwrite existing assets, release index owns SHA256SUMS/body).

## Refreshed r19 package (built here, uploaded as a new asset)

- `vPod-Y2-iridium-0.10.0-preview.20270101.zip` — 408,479,718 B, SHA-256
  `f4e27cf3201eaa998b1b83a84ba4561d6eccc5dee21a0ed22bccac1b521e2692`
  (inner `Iridium-1.0.0-beta.9.3.73-r19-first-flash`, 30 files, 1,395,945,369 B).
- Built from `origin/platform/iridium-y2` `fabb1d81` + **one uncommitted
  1-line build fix** in `firmware/poc/podium-conduit.c`: `if (has_retail ||
  has_reprise)` -> `if (access(CLASSIC_OSOS, R_OK) == 0 ||
  access(CLASSIC_REPRISE, R_OK) == 0)` (same meaning; diff SHA-256
  `02f89f9126f0a45a28f39a1608a1b459e0c9a0c6af75aee3b3d31e803b2af9f0`).
- `tools/build-poc.sh` exit 0; host tests in `debian:bookworm`:
  `test-wheel-pad.sh`, `test-overlay-gate.sh`, `test-iridium-contract.sh`,
  `test-emulator-hal.sh`, `test-video-pace.sh` (75/75, 25.0 fps),
  `test-video-fallback.sh` all PASS.
- Package builder: `3230 vPod files in Y2ROOT.img
  (vpod-c94ed1bddaecc354), checks clean`, `BOOTIMG` and `RECOVERY` verified
  byte-level; 25 RVX extensions; `unzip -tq` clean; inner `SHA256SUMS` OK.
- Embedded binaries verified from `Y2ROOT.img`: `podium-emulator`
  `fb9e9f3c…` (VPOD-54), `podium-conduit` `4af89e9d…`, `podium-library`
  `4463495b…`, `podium-reborn` `ef466a9f…`, `iridium-youtube` `bc838a9f…`,
  `runner-y2` `7fe5c65f…` (VPOD-53); seed `STAMP` = `vpod-c94ed1bddaecc354`.
- Existing `rom_y2.zip` (r18) left untouched; `SHA256SUMS`/release body left to
  VPOD-74.

## Not verified

- r19 was not flashed to or started on a Y2; no physical wheel/audio/video/
  screen/USB/battery observation.
- `fabb1d81` compile fix is local only; `platform/iridium-y2` still fails to
  build as pushed until someone pushes the 1-line fix.
- Master-only `39fd8ed0` runner work is not in r19 (still absent from
  `platform/iridium-y2`).
