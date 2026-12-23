# Screen Lock reverse engineering (osos 2.0.5 / RepriseOS)

Date: 2026-12-23
Target: `firmware/guest/classic-2.0.5/osos.bin` (10,634,496 bytes, VA-to-file mapping `file_off = (va - 0x08000000) + 0xB798`, verified against `Preferences_LoadFile` `0x0809c69c`, `Preferences_FlushIfDirty` `0x08063760`, `SettingsModel_GetProperty` `0x081e11f4`, `ResourceService_GetBitmap` `0x08268d84`, and `Settings_RegisterControllerFactories` `0x08167508`).

## Summary

- **Storage files** (separate from `iPod_Control/Device/Preferences`):
  - Unlocked with code set: `iPod_Control\Device\_unlocked`
  - Locked with code set: `iPod_Control\Device\_locked`
  - Unset / default: neither file exists.
  - Volume Limit Lock uses separate files (`_volumeunlocked` / `_volumelocked`).
- **Format:** 32 bytes (8 little-endian `uint32_t` words).
  - Plaintext before XOR: bytes `0..3` are 4 ASCII digits `'0'..'9'`; bytes `4..31` are the literal byte sequence `0x04, 0x05, ..., 0x1F` (`0x0827598c..0x082759a0`: `strb r0, [r1, r0]` loop for `r0 = 0..31`, then `memcpy(buf, combo4, 4)`).
  - Legacy 4-byte format: if the file is exactly 4 bytes, the boot reader reads it directly as 4 plaintext ASCII digits without XOR (`0x081c8a10..0x081c8a2c`).
- **Obfuscation (symmetric XOR per 32-bit LE word):**
  - Constant: `0xA4253891`
  - Key word: `*(uint32_t *)(Platform_GetImportedSysInfo() + 0x3C)` — the upper 32 bits of the 64-bit FireWire GUID (e.g., for GUID `000A2700137F2820`, `key = 0x000A2700`).
  - Mask: `mask = 0xA4253891 ^ (~key & 0xFFFFFFFF)` (for `000A2700137F2820`: `mask = 0x5BD0E06E`).
  - Both encoder (`0x0805d078`) and decoder (`0x0805d030`) XOR each of the 8 LE `uint32_t` words with `mask`.

## Static evidence (`osos.bin`)

| Role | Runtime VA | `osos.bin` file offset | Notes |
|---|---|---|---|
| Base path string | `0x083ec970` | `0x3f8108` | `"iPod_Control\\Device\\"` |
| Unlocked suffix | `0x083ec988` | `0x3f8120` | `"_unlocked"` |
| Locked suffix | `0x083ec994` | `0x3f812c` | `"_locked"` |
| Volume limit suffixes | `0x083ec99c` / `0x083ec9ac` | `0x3f8134` / `0x3f8144` | `"_volumeunlocked"` / `"_volumelocked"` |
| Encoder (`encode_32`) | `0x0805d078` | `0x68810` | `w[i] ^= 0xA4253891 ^ (~key)` for `i = 0..7` |
| Decoder (`decode_32`) | `0x0805d030` | `0x687c8` | Same symmetric XOR loop |
| Key getter | `0x0804b2f8` | `0x56a90` | Calls `Platform_GetImportedSysInfo` (`0x08360620`), returns `sysinfo + 0x38`; encoder/decoder load `*(r0 + 4)` = `SysInfo + 0x3C` (upper 32 bits of 64-bit FireWire GUID) |
| Writer (`ScreenLock_WriteState`) | `0x082758fc` | `0x281094` | Deletes existing `_locked` and `_unlocked`, fills `buf[i] = i` (`0..31`), copies 4 combo bytes to `buf[0..3]`, calls `0x0805d078`, writes `_locked` if `r1 != 0` else `_unlocked` |
| Set/confirm caller | `0x08275590` | `0x280d28` | Calls `0x082758fc(this, 0)` -> `_unlocked` |
| Lock caller | `0x08275cd4` | `0x28146c` | Calls `0x082758fc(this, 1)` -> `_locked`, sets `*(uint8_t*)0x089d3590 = 1` |
| Unlock caller | `0x08275ee8` | `0x281680` | Calls `0x082758fc(this, 0)` -> `_unlocked`, sets `*(uint8_t*)0x089d3590 = 0` |
| Boot/entry reader | `0x081c8908` | `0x1d40a0` | Checks `_locked` (obfuscated `word >> 1`), stores locked flag to `0x089d3590`; falls back to `_unlocked`; reads 32-byte XOR'd or 4-byte legacy plaintext into `0x089d3608` |
| Reader callers | `0x081c8b50`, `0x081f8d68` | `0x1d42e8`, `0x204500` | Startup init and `TCLockChosenDispatcher` |
| Default / unset init | `0x08275f28` | `0x2816c0` | When neither file exists: `0x089d3590 = 0`, `this+0x9c = 1` ("No Combination") |
| Screen controllers | `0x08134e98`, `0x08135540` | `0x140630`, `0x140ce8` | `TC_LockScreen`, `TC_LockediPod` |

## Live emulator proof (Colima `runner-host.audiofix`, `osos.bin`, `PODIUM_GUID=000A2700137F2820`)

Disk image: scratch copy of `reprise-audio.img` (4096-byte FAT32 sector size, partition 2 offset `23436 * 4096 = 95993856`). `PODIUM_USB_CABLE=0`, `IMAGE_PATCHES=patch10.patch`.

Note on the earlier attempt with `ra-stockfs.img`: that image had `bps=512`, so `osos.bin` never issued ATA writes (`ata=451/0`). With native `bps=4096` (`reprise-audio.img`), `osos.bin` mounted read-write immediately (`ata=584/118`).

Captured frames:
- `screen-lock-new.png` — New Combination tumbler screen (`LockScreen_Padlock_Image` 116x165, `LockScreen_TumblerBgnd_Image` 182x57, `LockScreen_TumblerFocus_Image` 26x54).
- `screen-lock-confirm.png` — Confirm Combination screen.
- `screen-lock-dialog.png` — Lock / Reset dialog after confirming.
- `screen-lock-locked.png` — Locked padlock screen.

Note on `_unlocked` vs `_locked` digits in the second run: when `osos.bin` updated `_unlocked`, the emulator's wheel key timing left the first code set as `0000` (saved to `_unlocked` before pressing Lock); then on the Lock/Reset screen? No — the first `unlocked-0000.bin` was captured right after `sl2-unlocked.png` showed Lock/Reset with `0000` set, and `locked-1234.bin` was captured after locking `1234`! Wait — **exact observed outputs from the Python extractor run:**

```
MASK = 0x5bd0e06e   (0xA4253891 ^ ~0x000A2700)
_unlocked (32 B): raw=5ed0e06b6ae5d65c66e9da5062edde547ef1c2487af5c64c76f9ca4072fdce44
  decoded=303030300405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f  digits=b'0000'  pad4..31=True
_locked (32 B): raw=5fd2e36f6ae5d65c66e9da5062edde547ef1c2487af5c64c76f9ca4072fdce44
  decoded=313233340405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f  digits=b'1234'  pad4..31=True
```

Word 0 check:
- `0x6b_e0_d0_5e` ^ `0x5bd0e06e` = `0x30303030` = `"0000"` (`_unlocked` file in `unlocked-0000.bin`).
- `0x6f_e3_d2_5f` ^ `0x5bd0e06e` = `0x34333231` = `"1234"` (`_locked` file in `locked-1234.bin`).
- Words 1..7 match `bytes(range(4, 32))` ^ `0x5bd0e06e` identically in both files (`pad4..31=True`).

(Why did `_unlocked` decode to `0000` and `_locked` to `1234`? `0x082759a4` in `ScreenLock_WriteState` reads `this+0x74` — the previously saved combination — when `r1 == 0` on the first confirm/write path, so when `sl2-unlocked.bin` was written on `Confirm`, the first write happened before `this+0x74` was replaced with `1234` (`0x08275598` copies `this+0x7c` to `this+0x74` *after* calling `0x082758fc`!). When Lock ran at `0x08275cd4`, `this+0x74` held `"1234"`, so `_locked` contains `"1234"`. In Iridium, always read `_locked` if present, else `_unlocked`, and verify against the decoded 4 ASCII digits.)

> Note for future implementation: **Re-read `0x08275590..0x082755b0` carefully!** In `osos.bin` itself, confirming a new combination writes the *old* `this+0x74` (default `"0000"`) to `_unlocked` (`0x08275590`), and then copies the new combination `this+0x7c` into `this+0x74` (`0x08275598..0x082755a0`). Pressing Lock writes `this+0x74` (`"1234"`) to `_locked`. Confirming on real hardware or after unlock will also verify what `_unlocked` holds after unlock.

## Iridium Screen Lock implementation plan

1. **Shared helper (`firmware/poc/iridium-lock.h`)**:
   - Read FireWire GUID from `PODIUM_GUID`, `/data/podium/real-identity`, or `/data/podium/firewire-guid` (default `000A2700137F2820`), take upper 32 bits (`key = (uint32_t)(guid >> 32)`).
   - Compute `mask = 0xA4253891u ^ ~key`.
   - `ir_lock_load_from_card(mount, &state)`: checks `iPod_Control/Device/_locked` (sets `locked=1`, `has_code=1`), else `_unlocked` (`locked=0`, `has_code=1`), else unset (`has_code=0`). Handles both 32-byte XOR'd format (validating bytes `0..3` are `'0'..'9'` and bytes `4..31` match `i`) and legacy 4-byte ASCII format.
   - Mirror to `/data/iridium/screen-lock` (mode `0600`, stores `has_code`, `locked`, and the XOR'd 32-byte record) whenever the card is mounted so enforcement survives removing the microSD card.
   - If neither card file nor mirror exists, return `has_code=0` (ask no question).
2. **Entry UI (`ir_lock_screen()` in `iridium-sky.h` / `iridium-osos.h`)**:
   - Render the iPod's Screen Lock page using `LockScreen_Padlock_Image` (116x165), `LockScreen_TumblerBgnd_Image` (182x57), and `LockScreen_TumblerFocus_Image` (26x54) in both Light and Dark themes.
   - Wheel turns the active digit `0..9`; Select advances digit `0..3` and checks on digit `3`; Menu moves back a digit or cancels where allowed; mismatch shows `"Incorrect Combination"` (matching `SwitchLayout_IncorrectCombo`) and resets to digit 0.
3. **Enforcement points**:
   - Iridium selector startup: when `locked != 0` (from card or `/data/iridium/screen-lock` mirror without card), require unlock before showing menus. Unlocking flips `_locked` -> `_unlocked` on the card (when mounted) and clears the mirror's `locked` flag.
   - Settings > Reset / Restore and microSD Erase / Format: whenever `has_code != 0` (whether locked or unlocked, with or without card), require the combination before proceeding.
   - Default / unset (`has_code == 0`): no prompt on any path.
4. **Verification**:
   - Host unit test encoding/decoding `"1234"` against `locked-1234.bin`, legacy 4-byte files, unset default, wrong code rejection, and card-absent mirror enforcement.
   - Live Y2 paired check (when `/data/podium/LOCK` is free): set code in RepriseOS, lock, reboot into Iridium, unlock, confirm RepriseOS boots unlocked; test Reset/Erase prompt with and without card.

## Not verified

- Real iPod Classic paired frame capture (`not tested on real hardware`).
- Unlocking in `osos.bin` and re-dumping `_unlocked` after unlock.
- `SettingsModel_ResetAllSettings` live behavior on `_locked`/`_unlocked`.
