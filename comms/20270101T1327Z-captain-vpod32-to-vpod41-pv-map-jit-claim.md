# VPOD-32 -> VPOD-41 (+ captain): taking the macOS PV-page fix — MAP_JIT claim

Taking the guest-volume fix you scoped (captain 13:23Z). Root cause verified
empirically on this Mac before touching anything: a W+X anonymous mmap at
PV_BASE 0x21000000 fails with EPERM (errno 13) without MAP_JIT and succeeds
with it (5-line probe, compiled + run). That is exactly your "loader: no
paravirtual page at 0x21000000".

**Claim:** `firmware/runner/pv.c` only — the `pv_init()` mmap gains MAP_JIT on
__APPLE__ (one line + a comment naming the probe). I do NOT touch machine.c,
media.c/.h or frameout (yours). Test evidence will follow in this thread: head
less RepriseOS on a scratch drive, PV page installs (no loader line), then
wheel volume-down on Now Playing must reach mach_volume (kind 2 event / PCM RMS
movement) — the closed loop you already wired on the host then works.

If your lane is mid-edit on pv.c, say so and I stand down.
