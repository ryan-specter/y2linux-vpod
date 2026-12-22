# 2026-12-17 Y2 readback flash package

## Result

Prepared the current-state flash package at:

`firmware/out/Y2Linux-1.0.0-beta.9.3.53-current-state-20261217/`

It splits the completed `firmware/out/y2-readback-20261217/` readback into all
defined partition images, with SP Flash Tool / Innioasis Updater CE scatters,
an MTKClient script, manifest/metadata, and SHA-256 sums. The device was only
read over Wi-Fi SSH for layout evidence; nothing was flashed or written during
preparation.

Sibling archive: `firmware/out/Y2Linux-1.0.0-beta.9.3.53-current-state-20261217.zip`
(1.4 GiB, SHA-256
`5d3b0fa52b6a79b0ea01df84457738618b720d125d59a4b45b3cec1feadb6338`, `unzip -tq`
OK, 35 entries including the top-level folder). Updater CE folder loading was
verified on the extracted folder; unpack the archive before selecting the folder.

## Readback inputs and PMT

- `user-full.bin`: 7,818,182,656 bytes (`0x1D2000000`), SHA-256
  `a2d654b1563c4db3be0f3041d791b25d8d583ad361305d3c3467f49d3d1ca1c1`.
- `PRELOADER.bin`: 4,194,304 bytes (`EMMC_BOOT_1`), starts with `EMMC_BOOT`.
- `BOOT2.bin`: 4,194,304 bytes (`EMMC_BOOT_2`, all zero).
- `readback.log`: ends with `readback complete`.
- PMT page parsed from raw offset `0x1d1f00000` (`size - 0x100000`); header
  `1vTP1.0\0`, 21 entries, backup header `1TPM1.0\0` at `+0x1000`. The true page
  is archived as `metadata/PMT.bin` (SHA-256
  `d8e7ae998215e51a452fd70b04be796cde45041204571db2787d3d532152f798`) with
  decoded entries in `metadata/pmt.json`. The stale 1,024-byte zero
  `y2-readback-20261217/pmt.bin` from the failed readback helper was replaced
  with the extracted 1 MiB PMT page (same hash), and
  `y2-readback-20261217/pmt.json` was added (SHA-256
  `3ce0757f203a93c9da226e235449f45ee4fc306d1fb577be2ed333a8c9f1267f`).

## Live SSH layout evidence

Read-only SSH commands and raw output are in `live-layout.txt`; the structured
record is `live-layout.json` (captured `2026-12-17T12:31:10Z` via `ssh y2pod`).

- Kernel: `Linux y2linux 6.18.56-y2linux-1.0.0-beta.9.3.53 #1 SMP ... armv7l`.
- Disk: `/dev/mmcblk0`, size `15203328` sectors = `7,784,103,936` bytes
  (`0x1CFF80000`), CID `150100464e58324d420695a2f0c34453`, name `FNX2MB`.
- Live sysfs p1–p8 starts/sizes match the PMT logical layout:

| Live node | PMT partition | Start bytes (logical) | Size bytes |
| --- | --- | --- | --- |
| `mmcblk0p1` | EBR1 (exported 2-sector window) | `0x80000` | 1,024 |
| `mmcblk0p2` | PROTECT_F | `0x900000` | 10,485,760 |
| `mmcblk0p3` | PROTECT_S | `0x1300000` | 10,485,760 |
| `mmcblk0p4` | SEC_RO | `0x3d80000` | 6,291,456 |
| `mmcblk0p5` | ANDROID (`Y2ROOT`) | `0x5180000` | 859,832,320 |
| `mmcblk0p6` | CACHE | `0x38580000` | 132,120,576 |
| `mmcblk0p7` | USRDATA (`Y2DATA`) | `0x40380000` | 838,860,800 |
| `mmcblk0p8` | FAT | `0x72380000` | 5,867,831,296 |

- Static samples from live `/dev/mmcblk0` match the raw readback at native
  EMMC_USER offsets `physical_start_addr + 0xB80000`:
  - MBR sector 0: `4be9c92be18ba4169d4b050e18811c6650eab27a487f1c67f4a49efa01cd32a1`
  - EBR1 sector 0: `0eca0f26847ffd17426ffd7c9e976a7e28017cf6bc454d6478c68d3b2c52a64e`
  - EBR2 sector 0: `699e1e33054e944e7b1776a539cd41551f4a066abc51535ccfc3d50b44c4ffc7`
  - FAT VBR first 96 bytes: `617e0f247c0bd7ce0baa0541f19c2c21a9c99a513b75df6cb4888c249470ec8b`
  - SEC_RO first 16 bytes: `414e445f41435f524547494f4e000000`
- Additional raw checks: ext4 superblocks/labels at native offsets for
  PROTECT_F, PROTECT_S, ANDROID (`Y2ROOT`), CACHE, USRDATA (`Y2DATA`); BOOTIMG
  and RECOVERY start with `ANDROID!`.

### Three address spaces

| Space | Formula | Used by |
| --- | --- | --- |
| Logical / kernel `/dev/mmcblk0` | `physical_start_addr` | live sysfs, scatter `physical_start_addr` |
| Legacy DA linear | `physical_start_addr + 0x1400000` | scatter `linear_start_addr` |
| Native EMMC_USER | `physical_start_addr + 0xB80000` = `linear_start_addr - 0x880000` | readback raw image, MTKClient |

EMMC_BOOT_1 and EMMC_BOOT_2 are separate 4 MiB hardware regions. The raw user
disk has a hidden `0xB80000` prefix and `0x1500000` tail after FAT; the PMT page
lives in that tail.

## Package contents

- Primary scatter `MT6582_Android_scatter.txt` SHA-256
  `982f12c465b6192d56ef658575c60daad6200ea16c83b9fe77635b3b838d3c0c` selects:
  `BOOTIMG`, `RECOVERY`, `MISC`, `LOGO`, `EXPDB`, `ANDROID`, `CACHE`, `USRDATA`,
  `FAT` (7,746,355,200 bytes). These are full partition images matching the
  readback slice sizes. FAT is 5.46 GiB.
- Preserve scatter `MT6582_preserve_data_scatter.txt` SHA-256
  `d44905fca3ae18340a6fcde92fad1d6edeaf70c22a1fcceba11f198a2b724a2c` selects
  only `BOOTIMG` and `ANDROID` (876,609,536 bytes), leaving `RECOVERY`, `MISC`,
  `LOGO`, `EXPDB`, `CACHE`, `USRDATA` and `FAT` unchanged.
- Protected/unused PMT rows (`PRELOADER`, `MBR`, `EBR1`, `PRO_INFO`, `NVRAM`,
  `PROTECT_F`, `PROTECT_S`, `SECCFG`, `UBOOT`, `SEC_RO`, `EBR2`, `BMTPOOL`) stay
  `is_download: false` / `file_name: NONE`. Their split images, plus `BOOT2.bin`,
  are under `metadata/not-for-flash/` and never referenced as downloadable.
- FAT row uses its real PMT size `0x15dc00000` instead of the stock scatter's
  `0x0`.
- `flash-mtkclient.py` reads `manifest.json`, uses native EMMC_USER offsets,
  verifies `SHA256SUMS`, preflights the first 4 KiB of each target, asks for
  `YES`, writes in 50 MiB DA segments, and verifies the first 4 MiB after each
  write. `--keep-data` uses the preserve set.
- `metadata/layout.json`, `metadata/pmt.json`, `metadata/live-layout.json`,
  `manifest.json`, `install.md`, and `SHA256SUMS` accompany the images.
- `tools/make-readback-package.py` defaults to the tracked 21-row template
  `docs/evidence/2026-12-17-readback-flash-package/MT6582_Android_scatter.template.txt`
  (same bytes as the stock/Y2Linux template; SHA-256
  `64e217527006e1ca23cba191bc0a4979c5d789b32050be44e86b1f7477710819`), so the
  reproduce command does not depend on ignored cache files.

## Checks run

Full host-side output is in `package-check.txt`.

1. `shasum -a 256 -c SHA256SUMS` — all 31 files OK.
2. All 19 EMMC_USER split partition images compared byte-for-byte by SHA-256
   against their raw `user-full.bin` slices (and against `manifest.json`);
   `PRELOADER.bin` compared with the EMMC_BOOT_1 `PRELOADER.bin` readback,
   `BOOT2.bin` with the EMMC_BOOT_2 readback, and `metadata/PMT.bin` with the raw
   PMT page at `0x1d1f00000`.
3. Innioasis Updater CE loader checks using its bundled Python:
   `fw_package.read_package` recognizes model `Y2` and the primary/preserve
   scatters; `is_overlay_package` is true for both; `_legacy_scatter_has_mbr_ebr`
   and `_scatter_user_physical_addresses_are_usable` pass; `_missing_images` is
   empty; Updater sees the native address candidate `physical + 0xB80000`; all
   protected rows are non-downloadable; no pre-erase is requested for full-size
   split images; the preserve scatter is discovered from the primary.
4. MTKClient script host test with a temporary mock DA under `/tmp` (no USB, no
   real device access) using the readback as simulated target: `--check-only`,
   `--keep-data --yes`, and full primary `--yes` all returned 0. The mock
   validated offsets, preflight checks, 50 MiB segmentation (112 segments for
   FAT; 148 total 50 MiB segment lines across large partitions), and
   first-4-MiB verification, and left no `.readback` temp file. Saved output:
   `mock-mtkclient-check.txt`.
5. `python3 -m py_compile` passed for both tools; scatter diffs against the
   21-row template show only the intended download/file/type/operation changes
   and the corrected FAT size. The sibling zip passes `unzip -tq`; Updater CE
   was verified against the extracted folder, not directly against the archive.

## Reproduce

```sh
python3 tools/make-readback-package.py \
  --readback firmware/out/y2-readback-20261217 \
  --live-layout docs/evidence/2026-12-17-readback-flash-package/live-layout.json \
  --output firmware/out/Y2Linux-1.0.0-beta.9.3.53-current-state-20261217 \
  --version 1.0.0-beta.9.3.53
```

## Not verified

- No partition was written to the Y2; no USB/preloader flash, SP Flash Tool run,
  or Updater CE physical flash was performed. SP Flash Tool was not loaded here
  and Updater CE was not driven through a real USB flash. Actual hardware write
  behavior of this package remains untested.
- Live SSH was read-only; no camera/screen capture was used because no UI state
  changed.
