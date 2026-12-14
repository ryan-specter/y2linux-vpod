# Antigravity — contribution task

Read `docs/plan/README.md`, `00-mental-model.md`, `02-firmware-matrix.md`,
`03-rockbox-internals.md` and `08-agent-protocol.md`.

Your area: **firmware breadth and the reference trees**.

1. Build or obtain a Rockbox `ipod6g` target and a `ipodvideo` target, and record
   the exact versions, hashes and config. Run the R2/R3 rows in
   `10-regression-matrix.md` on the player, with camera evidence.
2. For PodBox and RockPod: find whether `ipod6g` builds exist; if not, say so and
   remove the claim from `02-firmware-matrix.md`'s matrix. Do not test a Video
   build and call it Classic support.
3. For the six oracle projects in `06-reference-implementations.md`, produce the
   file→subsystem→function index requested by T0.10. Start with the wheel, audio
   and USB paths; mark what vPod already implements.
4. Record every licence you touch, with the file that carries it.

Write to `docs/plan/contrib/antigravity/<UTC date>-<topic>.md`. No code copies
into the product; this is a survey. Do not edit plan files, and do not flash or
repartition the player.
