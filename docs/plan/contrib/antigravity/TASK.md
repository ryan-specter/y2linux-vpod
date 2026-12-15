# Antigravity — contribution task

Read `docs/plan/README.md`, `00-mental-model.md`, `02-firmware-matrix.md`,
`03-rockbox-internals.md`, `01-implementation-plan.md` §7 and
`08-agent-protocol.md`.

Your area: **firmware breadth, the reference trees and one map fact per finding**.

1. Build or obtain a Rockbox `ipod6g` target and an `ipodvideo` target, and record
   the exact versions, hashes and config. Run the R2/R3 rows in
   `10-regression-matrix.md` on the player, with camera evidence.
2. For PodBox and RockPod: find whether `ipod6g` builds exist; if not, say so and
   remove the claim from `02-firmware-matrix.md`'s matrix. Do not test a Video
   build and call it Classic support.
3. For the six oracle projects in `06-reference-implementations.md`, produce the
   file→subsystem→function index requested by T0.10. Start with the wheel, audio
   and USB paths; mark what vPod already implements.
4. Every hardware fact you confirm goes into `09-device-map.md` first, then a row
   in `hardware/ipod-map.tsv` with a source file and a literal, then the model
   (`12-coverage.md` §7). Run `tools/hwmap check` before you report.
5. Record every licence you touch, with the file that carries it.

Write to `docs/plan/contrib/antigravity/<UTC date>-<topic>.md`. No code copies
into the product; this is a survey. Do not edit plan files, and do not flash or
repartition the player.

## Revision 6 addition

The owner has fixed the scope: **Classic only**, one ATA bridge over simulated
volumes and partitions (`14-storage-model.md`). NAND and the Nano 3G are parked;
do not start them.

1. **S2.3**: find what holds the guest's media arbiter and make TEST UNIT READY
   answer without a host impersonating the guest. One attach, one log.
2. **B4.1**: deploy and test the Rockbox 6G USB setup-packet fix; a host mount,
   a write and an eject. That row has been "built" for too long.
3. **E5.8**: the Wi-Fi, Bluetooth and YouTube Music extension crashes; 20
   open/close cycles per screen, with the panel captured on failure.
4. **F3.5**: the guest's own Radio screen plus a 20 s mic recording of a named
   Norfolk station. The antenna is the 3.5 mm cable.

Update `WORKBOARD.md` for your rows in the same pass.
