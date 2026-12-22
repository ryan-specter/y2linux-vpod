# RepriseOS video playback crash and empty `/Reprise/Crashes` (2026-12-17)

## Summary

- No crash report file exists to copy. Five read-only checks of the guest
  FAT32 volume from 14:24:22Z to 14:38:53Z found 0 files in `/Reprise/Crashes`.
- The crash-run log `runner.log.1` records the fault and reset: a read at
  `0x398000EC` at `gt=32.955 s`, then the RepriseOS CFW panic handler and a
  Center-triggered software reset at `gt=44.173 s`.
- `0x39800000` is the S5L8702 VPU-B (H.264 decoder) base. The crash matches
  the reported video playback failure: vPod does not model that window, so the
  read takes a data abort.
- The crash report is lost because RepriseOS stores the record in the top
  512 bytes of IRAM0 and expects it to survive a warm reset; vPod clears IRAM
  and starts a new runner process for every guest reboot.
- No guest write, guest stop, USB change, or lock was used. See `capture.txt`
  for source paths, capture times and full-snapshot hashes.

## Crash run (runner pid 18003, `runner.log.1`)

The runner log has no wall-clock stamp. UTC times are derived from the log
mtime (14:21:18Z) and `gt=` values (about ±2 s).

- First reboot: `emulator-reboot-context.txt` original line 3836 (excerpt line
  9) logs `runner: guest requested reboot; restarting`; pid 18003 starts at
  line 3841 (excerpt line 14), about 14:20:34Z. Its log is `runner.log.1`.
  The log of the previous runner was rotated out before capture.
- Fault at `gt=32.955 s` (about 14:21:07Z), `runner.log.1` lines 82-84:

  ```
  s5l8702: fault state DFAR 0x398000ec DFSR 0x00000005 (read)
  s5l8702: unmapped read 0x398000ec (page 0x39800000) val=0x00000000 pc 0x081b6a68
  st pc=08b3d12c cpsr=200001f3 ... gt=32955ms ... ata=1079/1 ...
  ```

  `note_unmapped()` (`firmware/runner/s5l8702.c:494-516`) sets DFAR/DFSR and
  logs the refused access; the guest data abort enters the RepriseOS CFW
  recovery/panic handler. The write side of `ata` stays `/1` through reset,
  so no sector write follows the fault.
  The local S5L8702 register header `s5l87xx.h` lines 1689-1693 defines
  `VPU_BASE 0x39800000` and `VPU_REG(off)` for the VPU-B H.264 decoder; the
  reference H.264 stop/reset path (`vpu-h264-6g.c:510-520`) reads and clears
  bit 0 of `VPU+0xEC` before zeroing the 0x130-byte register block.
  `docs/plan/09-device-map.md` §14 lists VPU-B (IRQ 35) as an open hole.
- The handler waits at `pc=08b3de64` with `presents=229` from `gt=34.178 s`
  to reset (`gt=44.173 s`, 10.0 s; fault-to-reset span is 11.218 s).
- Reset at `gt=44.173 s` (about 14:21:18Z), lines 104-105:

  ```
  s5l8702: software reset requested (watchdog cleared, 0x3c500050 <= 0xAA5) pc=0835e948 lr=08b3de91 sp=08b41330
  runner: guest requested reboot
  ```

  `mach_request_reboot()` (`firmware/runner/machine.c:1172-1178`) flushes the
  overlay and disk, drops snapshots, and exits 75. The emulator restarts at
  original line 3861 (excerpt line 34); pid 20030 starts at line 3866
  (excerpt line 39) at 14:21:20Z. It was still running at 14:38:53Z; the
  saved snapshot (~14:38:21Z) ends at `presents=4951`, `ata=7068/32`.
- `pc 0x081b6a68` is the core PC value at the refused access, not a full
  exception frame; in the guest body it disassembles to `bl 0x08094560`, not
  a VPU load. The crash report, when available, adds the full registers and
  stack.

## Why `/Reprise/Crashes` is empty

RepriseOS (`repriseos/payload/recovery.h`, `recovery.c`, `settings.c`):

1. `cfw_recovery_capture()` saves the panic frame and owner at
   `CFW_CRASH_RECORD = 0x2201FE00` (`0x22020000 - 512`, top of IRAM0), with
   the comment "The top of IRAM0 survives a warm SoC reset".
2. On the next start, `cfw_settings_boot()` calls `cfw_recovery_prepare()`.
   It creates `/Reprise/Crashes`, formats `RepriseOS crash report v1` (at most
   1280 B), writes `/Reprise/Crashes/<8-hex-id>.txt`, reads it back, and marks
   the record written.

vPod does not keep IRAM across a guest reboot:

- `mach_request_reboot()` exits without saving IRAM. The emulator handles
  exit 75 at `firmware/poc/podium-emulator.c:6259-6275` by clearing snapshots
  and starting a new runner process.
- The runner boot path clears all 256 KiB of IRAM:
  `memset(s5l.iram, 0, S5L_IRAM_SIZE)` (`firmware/runner/s5l8702.c:1602`;
  `S5L_IRAM_SIZE = 0x40000`, `s5l8702.h:28`). Each new runner also opens a
  new IRAM backing file (`s5l8702.c:675`).

So pid 20030 booted with a zeroed crash record; its
`cfw_recovery_prepare()` had nothing to save. Overlay flush at reset already
exists (`overlay_file(1)`, `mach_disk_sync()`); the missing item is the IRAM
record. This is from the code path; a new crash was not triggered.

## Captured files

Live logs kept growing after capture. `capture.txt` records the source paths,
times and full-snapshot hashes.

| File | Bytes | SHA-256 | Contents |
| --- | ---: | --- | --- |
| `runner.log.1` | 18,672 | `a5cba7aaae46c063582db1fb002ba604e8ad1c2fc885716ed88971fc5b4f1ff2` | Full crash run pid 18003 (105 lines); fault lines 82-83, reset lines 104-105 |
| `emulator-reboot-context.txt` | 2,288 | `92f9e408e3c61ca502d3e62d80432590b4bc5639e3a7383e309a804851af1811` | Emulator lines 3832-3873; both reboots and runner starts |
| `runner-post-crash-excerpt.txt` | 3,074 | `1db02fcac815370d2a89a1d81917a30aaad9512ef0878215388a26393a6c3115` | Post-crash pid 20030 boot header (lines 1-28) and last stat (lines 5474-5476) |
| `crashes-empty.txt` | 1,961 | `651b517fa6a7be933f27e9701e288a08773b1dc94f9bc3ab15ce370770530111` | Mount command, five-check summary, three raw listings |
| `capture.txt` | 2,170 | `106b56e1eb01bbada5da46caf9d4905947f87de8a8ca2be8748d374e1d9d3d8d` | Source paths, capture times, full-snapshot hashes |

Guest body on Y2: `/data/podium/guest/classic/reprise.bin`, 10,733,560 bytes,
md5 `b090a433efc88dca390c9d3e2d5aff10` (the RepriseOS 0.5.5 body named in
`image-patches/read10-direct-055.patch`), SHA-256
`1a172158e6f0109c6bcec3f38c3121960438ec23a27e5f33d9d117b19540249b`.

## Read-only volume access

The view map (`/data/podium/classic-view/real/classic.extents.w`) serves the
guest disk from sectors 0..7 RAM, 8..186991 `fw-38.9.0.5` RAM, and
186992..202486383 from `/dev/mmcblk1p2+32768`. The data offset is 16777216
bytes (sector 32768, 4 KiB FAT32, label IPOD). Each check used
`busybox losetup -r -o 16777216` plus `mount -t vfat -o ro`, with unmount and
loop removal in a trap. `/Reprise/Crashes` stayed empty (directory mtime
2000-01-09 23:36:18Z). In a max-depth-3 check, the only `.txt` files
elsewhere under `/Reprise` are four game files under
`Reprise/Games/{bounce,gravity-defied}/`.

## Missing and next steps

- The promised report would include report id, blamed extension/hash,
  R0-R12, SPSR, exception LR/type, stack words, and backlight/I2C readings.
  Those are not in the runner log and cannot be recovered from dead pid 18003.
- To save future reports, keep the top 512 bytes of IRAM0 (or the full
  256 KiB IRAM, as on a real warm reset) across guest-requested reboot,
  before the next runner clears IRAM. Not implemented or tested here.
- To remove this crash path, model the VPU-B window at `0x39800000`, starting
  with the registers used by the H.264 stop/reset path (including `+0xEC`).
  Not implemented or tested here.
