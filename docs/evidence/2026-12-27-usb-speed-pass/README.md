# USB passthrough IN segment pass, 2026-12-27

## Change

`firmware/runner/usb_bridge_dwc2.c`: the DWC2 IN segment cap, `IN_SEGMENT_MAX`, went from 16384 to
131072 bytes. A whole SCSI data stage up to 128 KiB now runs as one worker job instead of eight
16 KiB pieces. The host worker still writes 16 KiB raw-gadget chunks to keep order-2 allocations
stable for the USB request path. The OUT path is unchanged. No guest or host ABI changed.

`firmware/poc/tests/test-usb-bridge-dwc2.c`: the mock endpoint stream is larger and new cases cover
one 128 KiB IN segment and a 192 KiB stage split into 128 KiB + 64 KiB segments.

## Checks run

Ran in Docker image `vpod-build` on 27 December 2026:

- `test-usb-bridge-dwc2.sh` PASS (includes the new 128 KiB and 192 KiB cases)
- `test-usb-reset-state.sh` ok
- `test-usb-bridge-loss.sh` ok
- `test-usb-bridge-shutdown.sh` PASS
- `test-iridium-240p.sh` PASS (53 frames through the shared scaler)

## Not verified on the Y2

The Y2 was unreachable from this Mac on 27 December 2026 (`ssh root@192.168.1.214` timed out and
`tools/council doctor` failed). No SSH throughput run, no sequential or random transfer measurement
and no camera proof were possible. The change is built and passes its host tests; whether it raises
peak sequential or random speed on a real Y2, and whether stability holds under repeated transfers,
is unverified.
