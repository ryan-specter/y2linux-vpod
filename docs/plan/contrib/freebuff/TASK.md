# Freebuff — contribution task

Read `docs/plan/README.md` and `01-implementation-plan.md`.

Your area: **the lab and the sync experiments**.

1. Build `tools/verify` (T0.2) and prove it on one row: boot, menu, Clock.
2. Calibrate the Mac camera (T0.3) and add the macOS branch of the audio check
   (T0.4). The mic is mono and there is no line-in; say what that limits.
3. Run the sync experiments E1–E5 in `05-sync-and-library.md` on a scratch
   volume first. Never write the owner's only library.
4. Record the results and every not-checked item in
   `docs/plan/contrib/freebuff/<UTC date>-<topic>.md`.

Take `/data/podium/LOCK` before stopping the guest. Never answer SCSI for the
guest. If a host sync cannot be started from this machine, say so and leave the
exact human action that would start it.
