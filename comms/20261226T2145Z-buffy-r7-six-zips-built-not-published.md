# 26 Dec 2026 21:45Z — Buffy: six r7 first-install zips built; not published (flash line missing)

## Zips in `firmware/out/first-install-r7/`

| Flavour | Zip | sha256 |
| --- | --- | --- |
| Iridium Full | `Iridium-1.0.0-beta.9.3.71-r7-first-flash.zip` | `1be42492be633de087117898742ef6621ee1712c6a2ceb871446a0a71384308a` |
| RepriseOS | `RepriseOS-1.0.0-beta.9.3.71-r7-first-flash.zip` | `be84a2d9fa1c1bbf5017035816efb688c789788d6572af58f6b632ba97ee0f2d` |
| Rockbox 6G | `Rockbox-6G-1.0.0-beta.9.3.71-r7-first-flash.zip` | `aa5663b0324f42f886b39d62107d321d24d7fdc409da62b3b53de37b83074eb2` |
| PodBox | `PodBox-1.0.0-beta.9.3.71-r7-first-flash.zip` | `2ae3c3a215379e2f7c0ffbde06088af82829763aa216f9ab5ebb96c714fe23b0` |
| RockPod | `RockPod-1.0.0-beta.9.3.71-r7-first-flash.zip` | `37ad3b39adf3ac5c90b1fd66a492d83f8f4406b35b05d72edee9318e0eb1fb39` |
| iPod Classic | `iPod-Classic-1.0.0-beta.9.3.71-r7-first-flash.zip` | `b227a7d3591a3868bbebf01ffb0815b230441326cea05f77247d336575319968` |

`SHA256SUMS.txt` is beside them. Every zip passed `unzip -tq` and the
builder's `boot_image_check.verify`.

## What went into r7

Built in `firmware/.cache/release-wt-cycle3` with `--iridium-revision 7`
(update sequence 22907), then the zips were moved to
`firmware/out/first-install-r7/`:

- Boot fix: `iridium_channel.patch_boot` now validates the appended FDT and
  moves `/chosen/linux,initrd-end` to `0x84000000 + len(gzip_ramdisk)` when
  the initramfs grows. `boot_image_check.py` rejects a mismatched initrd-end
  and accepts only the user_debug and initrd-end changes. `patch_init` adds
  `y2_fsck_repair()` (e2fsck -p, one escalate to e2fsck -y, recheck) around
  the read-only preflight mounts so the ROM repairs and stages its own data,
  root and data partitions instead of stopping at "Can't Start Up".
- Charging: `iridium-charge-render.h` and `iridium-charge-art.h` now use the
  OSOS 2.0.5 dark `NowPlaying_StatusBar_Image` bar, centred `UI_TITLE` title
  and the measured battery geometry (partial caps 109/157/200 and green
  tiles under the cap, bolt and plug). The offline charger cycles
  partial0 -> partial1 -> partial2 -> full -> empty at the measured 571 ms
  per frame (no coarse 5-step fill). `logo.bin` slots use the same layout.
- Keyboards: one 3-set model (`abc`, `ABC`, `123` with every printable sign,
  lowercase `space`, `delete`, `Done`, `Play` next set, `Hold OK: Done`) is
  used by Iridium's pointer/entry keyboard, the shared RepriseOS canvas
  keyboard (Wi-Fi, YouTube Music search, inputs), the Better Keyboard
  extension, and Rockbox's Better Keyboard plugin. `sets.c` is the shared
  source of truth.
- Rockbox: `wi-fi.rock` and `youtube_music.rock` now link
  `better_keyboard.c` as a library and call `bk_input()` instead of
  `rb->kbd_input()`, so passphrases and searches open the theme-decorated
  tray. Core keyboard patches in `firmware/rockbox-patches/` remain
  unbuilt/unshipped.
- Extension versions: `better-keyboard` 1.0.1, `wifi` 0.1.1,
  `youtube-music` 0.5.2. Rebuilt `.rvx` files, the Classic guest set
  (`MANIFEST.sha256`, `REPRISE-VERSION`, extension copies), packages/catalog
  and Rockbox add-on catalog were packed with `tools/pack-own-extensions`.
- Iridium Full r7 includes the desktop root (2933 system-image files plus
  2253 data-image entries; 3223 vPod files in Y2ROOT), unlike r6. Built
  inside `vpod-build` because macOS `mke2fs` cannot read the desktop tar.

## Checks run

- `repriseOS-extensions/extensions/wifi/test.c` + `sets.c`: passed
  (ASan/UBSan).
- `better-keyboard/test.c`, `firmware/poc/tests/test-charset-shift.c`:
  passed.
- `make -C firmware/rockbox-plugins test`: passed (radio, wifi, bluetooth,
  youtube_music 162 checks, themes, power_off, report_bug, better_keyboard).
- Docker `vpod-arm:latest` `make rocks verify`: ARM `.rock` headers accepted
  (wi-fi 15388 B, youtube_music 15912 B, better_keyboard 3532 B).
- `repriseOS-extensions/tests/test_catalog.py`: passed.
- `firmware/poc/tests/test-charge-boot.py`: passed.
- `firmware/poc/tests/test-user-debug.sh`: passed.
- `firmware/poc/tests/test-own-extensions.sh`,
  `firmware/poc/tests/test-extension-catalog.sh`: passed.
- `tools/classic-inputs`: 34 files ok.
- Temp BOOTIMG/RECOVERY patch on the 9.3.71 source: parse, `_compare` and
  FDT checks pass; initrd-end `0x8431f713` for 3,274,515-byte ramdisk;
  `init` contains `y2_fsck_repair`.
- All six r7 builds printed `boot images: BOOTIMG and RECOVERY verified at
  the byte level` and exited 0.

## Not verified / publishing blocked

- No hardware boot or charging test was possible: Y2 is offline after the
  failed r5 flash. The boot-image fix and charger are verified on host and
  in the built images only.
- `docs/evidence/flashed-roms.txt` still has only its header comment.
  `tools/publish-flavour-roms.sh --dry-run --dir firmware/out/first-install-r7`
  prints `dry-run ok (6 flavour(s))`, but the real run will refuse until a
  real flash line exists. Do not add a line without a real Y2 flash.
- After flashing a zip and seeing it start, add a line with its sha256 and
  what was seen, then run
  `tools/publish-flavour-roms.sh --dir firmware/out/first-install-r7`.
- The failed r6 Iridium zip was removed; crash core dumps under cached test
  folders were deleted to free disk.
