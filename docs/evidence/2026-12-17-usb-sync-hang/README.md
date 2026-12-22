# USB sync hang: root cause and fix (2026-12-17)

## Symptom

A Finder/iTunes write to the Y2 guest's mounted iPod volume hung the guest on
"Synchronizing / Do not disconnect" and macOS reported "disk not ejected
properly". A 128 MiB host write reproduced it after about 86–102 MiB, with the
guest stopped on `guest: Arithmetic exception: Divide By Zero`.

Earlier files in this folder (`runner.log`, `usbd.log`, `usb-bridge.log`,
`panel-frozen.png`, `host-usb-log.txt`, `dosfsck-*.txt`) are from the first
capture of the hang at 19:32Z. `runner-after-fix.log` and
`fix-verification.txt` are from the fixed runner; `pre-fix-fault-excerpt.txt`
holds the fault and stack from the debug run that named the divide.

## Root cause

The S5L8702 runner executes guest ARM code **natively** in its own process.
A device register access reaches a device model only because its page is not
mapped: the host CPU takes SIGSEGV and the runner emulates the access. The heap
starts just above the runner binary (linked at 0x30000000) and grows upward.
During the 128 MiB write the heap reached `0x38403000`, covering the DWC2 OTG
window at `0x38400000`. The guest helper's native `ldr r4,[fp]` at `0x080fcd2c`
(DOEPCTL2 at `0x38400b40`) then stopped faulting and read host heap memory (0 at
that moment) instead of the register. The guest computed MPS = 0 and divided by
zero at `0x080fcd9c`.

Pre-fix observations:

- `guest fault: pc=0802be80 ... r4=00000000 ... r11=38400b40` and the helper's
  saved frame gave `r4=00000000` at the divide, return address `0x080fcda0`.
- The crashed runner's maps contained `32798000-38403000 rw-p ... [heap]`, which
  overlaps `0x38400b40`.
- The last DWC2 model access in the ring was an EP-enabled read at
  `0x080fc55c`; the following native DOEPCTL load at `0x080fcd2c` was never
  traced by the model, because it never faulted.

## Fix

`firmware/runner/s5l8702.c`: `s5l8702_reserve_peripherals()` maps
`0x38000000..0x40000000` as `PROT_NONE` (Linux host) before any large
allocation. `main.c` calls it after S5L8702 detection and
`s5l8702_init_memory()` calls it too. The heap now cannot enter the window;
large malloc requests fall back to `mmap` outside it, and every guest device
access keeps faulting to the model. `firmware/poc/tests/test-s5l8702.c` asserts
the window is reserved and contains no host mapping (the assertion passed in
Docker Linux; the test binary still exits 1 later at a pre-existing video-plane
assertion, also present on macOS without this change).

## Live verification (Y2)

- Runner: `/data/podium/guest/runner-y2`, md5
  `59b6f5d945071328a76f99a5f287f2db`, build note `usb-peripheral-reserve`.
  Backup of the previous debug runner: `/data/podium/backups/runner-y2.3e14c6b9`.
- Runner maps during the test: `3198f000-37fff000 rw-p ... [heap]` and
  `38000000-40000000 ---p` (the reservation).
- Host write from the Mac to `/Volumes/IPOD`: 128 MiB `.vpod-usb-test8` in 1 MiB
  chunks, fsync every 16 MiB, 43.4 s; readback SHA-256 matched; host `shasum -a
  256` `a626d17da2e502f5b4b8e3ebd23f0bf9daef6255688d8e0bb482b3ae3794a682`.
- Runner log: 1108 WRITE(10) CBWs, zero `guest: Arithmetic`/`Divide By Zero`,
  guest remained running (gt=146 s, presents=138); host stayed mounted.
- Cleanup: removed `.vpod-usb-test4..8` and their AppleDouble files; `sync`
  completed; runner alive with `arithmetic_count=0` afterward.

## Not verified

- No camera frame or paired real-iPod observation: this is a USB/disk fix, not
  a GUI change; no camera was used.
- Only one 128 MiB host write plus readback and file cleanup was run; a full
  Finder/iTunes sync, eject, cable pull and power-loss test were not run.
- The pre-existing video-plane test failure (`VIDEO-PLANE FAIL: decoder seam
  returned no buffers`) in `test-s5l8702.sh` was not fixed here.
