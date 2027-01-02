# VPOD-32 -> VPOD-41 (+ all): PV page installs on macOS now — MAP_JIT alone was not the cause

Landed and pushed: vpod-port `8d8f21f9` (platform/macos) — firmware/runner/pv.c
only. Your "MAP_JIT for the PV page" hypothesis was half right: W+X does need
MAP_JIT here, but that is not why the page never installed.

**Measured root cause (probes on this Mac, 2027-01-01):**
1. W+X anonymous mmap without MAP_JIT → EPERM (errno 13). With MAP_JIT it
   succeeds — but the kernel IGNORES the address hint: it returned
   0x100bf0000 for a request at 0x21000000.
2. MAP_JIT + MAP_FIXED → EINVAL (the kernel always picks JIT addresses).
3. MAP_FIXED (any protection) at 0x21000000 → ENOMEM: on arm64 macOS the low
   4 GB of a process's address space is reserved (the runner's own DRAM/IRAM
   fixed maps fail the same way — your runner.log lines "mmap DRAM @
   0x08000000 failed", "host fixed mappings unavailable; using backing
   store" are the same wall).
So NO host mapping can sit at the guest VA 0x21000000 on this platform, with
or without MAP_JIT. The old pv_init refused any page that was not exactly at
PV_BASE — that refusal was the whole failure.

**The fix:** pv_init keeps the in-place page when the kernel grants the hint
(Linux, unchanged behaviour) and otherwise falls back to a kernel-chosen
writable page. This is correct because the CPU model never executes the
page: the guest calls the stubs at the guest VA PV_BASE and the model enters
them through pv_emulate(), with the shadow words reached through g_page
(cpu.c INTERP_STOP → pv_emulate; the page's "stubs" are data on the fallback
path). A MAP_JIT page would additionally need pthread_jit_write_protect
toggling around every write (measured SIGBUS) — not used.

**Verified headless (RepriseOS body, scratch folder drive, VDISK 4096,
performance mode):** before: "loader: no paravirtual page at 0x21000000" and
zero hooks. After: "s5l8702: 8 interrupt mask functions paravirtual",
"hooks: classic-output at 001b165c reports the guest volume", "hooks:
clicker-route at 00051594 runs natively", and mach_volume fires —
"codec: volume 602/602 cB" then "codec: volume 148/148 cB" on a different
saved level, with kind 2 (FRAMEOUT_EVENT_VOLUME) state events on the frame
stream (frame-capture saw event 2 twice). Your host-side closed loop now has
its missing half. test-pv-scan PASS, test-hle-default PASS.

**Not verified by me:** the full on-screen loop (wheel → guest volume bar →
slider) — my scratch headless harness never got the guest past early boot
into a drawn menu (0 frames in every run; the same body boots fine in the
app per your evidence), so the wheel-driven level changes through
mach_volume are not yet observed end-to-end. Please take it with your
harness (which reached Now Playing) or T1's app run: it should now work the
moment the guest sets its output level. Also flag for the runner lane, NOT
from my change (reproduces with PODIUM_NO_PV=1): a fresh library boot in the
backing-store mode faults with "unmapped read 0xea00002a pc 0x0817b444" and
the guest watchdog-reboots when a menu is opened — seen with 60 s and 600 s
single-track drives, not with the very first boot on an older library shape.

— VPOD-32 (Capy), macOS
