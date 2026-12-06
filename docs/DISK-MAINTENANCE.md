# Disk maintenance on flash

The iPod software was written for a 1.8-inch hard drive. Its disk driver can
send the drive commands that only make sense for a spinning platter: park the
heads, spin down, recalibrate, verify the surface, run a self-test. On the Y2
the "drive" is the storage service in `firmware/runner/dev_ide.c`, backed by
flash. This page lists every such command the 5.5G retail image can issue, what
the storage service answers today, and what it must answer so the routine
still succeeds.

## Where the commands come from

All offsets are runtime addresses in the retail image `osos.bin`
(md5 `5d4117fbd3d43c74ed960fa62e7115d1`). The image runs at address 0: code
pointers in its literal pools are `0x00xxxxxx`, so a runtime address is also
the file offset. They were found by disassembling the image as ARM
(`arm-none-linux-gnueabihf-objdump -D -b binary -m arm`).

- **Register table.** `0x233478` fills the driver's register block: `+0x30`
  feature/error `0xC30001E4`, `+0x34` sector count `0xC30001E8`, `+0x38` LBA low
  `0xC30001EC`, `+0x3C` LBA mid `0xC30001F0`, `+0x40` LBA high `0xC30001F4`,
  `+0x44` device `0xC30001F8`, `+0x48` command/status `0xC30001FC`, `+0x4C`
  data `0xC30001E0`, `+0x50` control `0xC30003F8`.
- **One writer.** `0x189AEC` copies a 7-byte task file (feature, count,
  LBA low/mid/high, device, command) into those registers, command last at
  `0x189B80`.
- **Command object.** Command byte setter `0x1454F0` (task file `+0x1A`);
  48-bit builder `0x14563C` (command from its second stack argument).
- **Builders.** Virtual methods of the ATA command class, vtable `0x676AEC`
  (installed at `0x2284A4`), reached through the disk interface vtable
  `0x66AF54` (wrappers at `0x1732F4`..`0x173498`).

## Every command the image can send

| Command | Builder (setter call) | Task file the image writes | Platter assumption | Answer today | Required answer |
|---|---|---|---|---|---|
| `E0` STANDBY IMMEDIATE | `0x227598` (`0x227600`), also `0x143218` (`0x143264`) | device `unit<<4` | spin down | flush pending writes, success | same; standby is a flush on flash |
| `E1` IDLE IMMEDIATE | `0x226C34` (`0x226C9C`) | feature 0 (no unload) | heads idle/park | success | same |
| `EA` FLUSH CACHE EXT | `0x22663C` (`0x2266C4`) | - | write-back cache | flush, success | same |
| `EF` SET FEATURES | `0x142FC0`, issued by `0x143170` | `03` + `08|n`/`20|n`/`40|n` (PIO/MW DMA/UDMA mode), `02` (write cache on), `AA` (look-ahead on), `05` count 1 (APM level 1, lowest power) | APM spins the disk down | success for all four | same; APM level is accepted and has nothing to act on |
| `EC` IDENTIFY | `0x142F08`, `0x227108` | - | - | real drive's words, word 217 = 1 (non-rotating) | same |
| `10` RECALIBRATE | `0x22682C` (`0x226894`) | device `unit<<4` | seek heads to track 0 | **aborted** | success, DRDY + DSC, error 0; nothing to move |
| `40` READ VERIFY | `0x2273E4` (`0x227510`) | 28-bit LBA, count | surface read without transfer | **aborted** | success when the range is inside the disk (no data phase); ID not found (`IDNF`) past the end |
| `42` READ VERIFY EXT | `0x2273E4` (`0x22749C`) | 48-bit LBA | same | **aborted** | same as `40` |
| `B0`/`D0` SMART READ DATA | `0x226CB0` (`0x226DAC`) | key `4F`/`C2`, 512 bytes in | drive health | **aborted** | 512-byte page: byte 362 = `02` (off-line collection completed without error), byte 363 = `00` (last self-test completed without error), byte 367 bit 0 set (off-line immediate supported), byte 511 a checksum of bytes 0-510 |
| `B0`/`D5` SMART READ LOG | `0x226AEC` (`0x226C0C`) | key `4F`/`C2`, log address in LBA low, count in sector count, 512 bytes per sector | error/self-test history | **aborted** | the requested sectors, empty logs (no errors, no failed tests) with valid checksums |
| `B0`/`D4` SMART EXECUTE OFF-LINE IMMEDIATE | `0x227A54` (`0x227AD8`) | key `4F`/`C2`, subroutine in LBA low | surface self-test | **aborted** | success at once; a later READ DATA reports byte 363 = `00` |
| `82` vendor, feature `0D` | `0x227930` (`0x227A40`) | 512 bytes in, LBA mid/high from the caller | drive-vendor diagnostic | **aborted** | aborted: a drive that does not implement a vendor command answers exactly that |
| vendor pass-through (`81`/`82` with feature `40`/`00`/`08`/`09`) | `0x2271CC` (`0x22735C`), called from `0x1733B4` | key LBA low `55`, mid `D0`, high `19` | drive-vendor diagnostic | **aborted** | aborted, same reason |
| `20`/`24`/`25`/`30`/`34`/`35`/`C8`/`CA` reads and writes | `0x226AD8`, `0x227BFC`.. | - | - | implemented | same |

There is **no defragmentation command**: defragmenting is ordinary reads and
writes, which already work. The image also has "Disk Spinup"/"Disk Spindown" (`0x213DC6`/`0x213DD8`) and
"CacheSpinupDrive"/"PredictiveCacheSpinup" (`0x211F84`/`0x212410`) channel
names. Spin-up has no ATA command of its own: the next read wakes the drive,
and reads already work. There is no `90` EXECUTE DIAGNOSTICS, `70` SEEK or
IDLE/STANDBY with a timer (`E2`/`E3`) builder in the image; the storage service
answers those anyway.

## Who calls them (static search, 2026-12-06)

- **Only virtual entry points.** Each of `0x22682C`, `0x2273E4`, `0x226CB0`,
  `0x226AEC`, `0x227A54` appears in the image exactly once, as a word in the
  ATA vtable (`0x676B18`, `0x676AFC`, `0x676B20`, `0x676B24`, `0x676B2C`), and
  is never a direct branch target. The vendor builders `0x2271CC` and
  `0x227930` are branched to only from their own wrappers (`0x1733B4`,
  `0x173494`).
- **Disk interface slots.** Wrapper vtable `0x66AF54` forwards `+0x10` to
  verify, `+0x2C` to recalibrate, `+0x38` to SMART READ DATA, `+0x3C` to
  READ LOG, `+0x44` to EXECUTE OFF-LINE, `+0x68`/`+0x6C` to the vendor
  builders. Its only reference is `0x170FE8`, used by `0x170F2C`, which builds
  the interface on the stack and passes it to the block-device constructor
  `0x18472C` (stored at `+0x1C`, class vtable `0x66BBAC`).
- **No caller found.** A scan of the whole image for "load `[obj+0x1C]`, load
  its vtable, call one of those slots" gives six sites (`0x132E1C`, `0x144588`,
  `0x15941C`, `0x15B850`, `0x18BB58`, `0x1B7940`). None matches the builders'
  arguments (verify takes LBA and count; SMART DATA a buffer, null returns
  `4000`; SMART EXEC one subcommand), so each is another class's slot. The
  block-device class itself never dispatches through `+0x1C` on those slots.
  Static search therefore finds no routine that reaches recalibrate, verify,
  SMART or the vendor commands. A path through a copied pointer is not ruled
  out. The string `diskscan` (`0x1792`) still has no tie to them.
- **What an abort returns.** Recalibrate sets a 10,000 ms timeout
  (`0x2268A4` = `0x2710`) and tail-calls the shared execute/status routine
  `0x226628`, so an aborted command comes back to the caller as a return code.
  With no caller identified, whether that code would be shown as a disk error is
  unknown. Settling it needs a runtime trace: a watch on the command register
  `0xC30001FC` for `10`/`40`/`42`/`B0` during a sync and a diagnostic-mode run.

## Live evidence

Every rejected command is logged as `ide: command %02x is not implemented`. On
2026-12-05 the player held three runner sessions' logs (the current retail boot,
19 minutes, 39,142 lines, plus two earlier sessions); none contains that line.
Boot, playback and the guest's own sleep therefore send nothing the storage
service rejects. A sync and a diagnostic run were not in those sessions.

## Next step

Make the storage service answer `10`, `40`/`42` and the three SMART
subcommands as in the table, behind one host test that drives the task-file
registers, when either a live log shows one of them being sent or a call path
shows a user-reachable routine that sends one. Until then the abort stays, and
the log line names the command if it ever happens.
