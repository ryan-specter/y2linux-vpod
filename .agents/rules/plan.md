# The plan, and the dogfood rule

Read `docs/plan/README.md` before any task. It carries the current truth
snapshot; an older claim elsewhere does not override it. The mental model is
`docs/plan/00-mental-model.md`; the work comes from
`docs/plan/01-implementation-plan.md`; the proof comes from
`docs/plan/10-regression-matrix.md`; the protocol is
`docs/plan/08-agent-protocol.md`.

**Dogfood every fix.** A change is not done because it builds, because a unit
test passes, or because a log looks right. Drive the affected feature on the
player, through the same input path an owner uses, and confirm the result the
way an owner perceives it: a camera frame for the screen, a microphone recording
for the sound, a real host for a sync, a real cable for USB. Keep the raw numbers
and the frames under `docs/evidence/<date>-<topic>/` with build hashes and
commands. Run the regression row for every firmware that shares the path.

If the player, camera, microphone or host is unavailable, the claim is "built,
not verified" — never "fixed". Say what you did not check in the same message as
what you did.

Take `/data/podium/LOCK` before stopping the guest, changing the USB gadget or
touching the disk. Stop only `podium-emulator`, `runner-y2` and `aplay`. No
reference-project name outside `docs/plan/`.
