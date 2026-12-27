# Power-on hold gesture, 2026-12-27

## Boot path

- Stock PRELOADER/LK are untouched (AGENTS.md section 4). LK decides the boot
  mode: stock `is_force_boot` starts a normal boot for a held Power key, an
  alarm, META, or loader reason 4 or 6. Otherwise, with a charger attached, LK
  picks offline charging mode 8 (or 9); with no charger it powers off.
- Offline charging runs `/sbin/y2-offline-charge` from the BOOTIMG initramfs.
  That path already required a 2.0 s hold (`HOLD_MS 2000`) and shows the
  "Hold Power to Start" hint; a short press stays on the charging screen.
- A normal boot from off (cold Power press, loader `boot_reason=0`, or a
  power-on at plug-in/charger reset with Power held, reasons 1 and 3) also
  runs `/sbin/y2-offline-charge` from `/init`, before the splash and storage.
  It used to return immediately when `offline=0` and the battery was at least
  3.4 V. Linux was therefore already past the point where it could measure
  the press, and a quick press and release booted the player.
- Software restarts (OTA, Restart, watchdog) use loader reason 4. Reason 6,
  other loader reasons (alarm, META), and recovery images (`recovery_image=1`)
  must continue without waiting for a key.

## Change

- New `firmware/poc/iridium-power-gate.h`: the pure state machine and policy.
  - Gate only user power-on reasons 0, 1 and 3, and never a recovery image.
  - The gate completes after Power stays down for 1500 ms of Linux monotonic
    time, whether still held or released at or after 1.5 s. Linux monotonic
    time starts at kernel boot, after the physical press, so a completed gate
    means at least 1.5 s of physical hold. An earlier release fails.
  - A key already up at the first look was pressed and released before Linux
    could see it: that is a short press and fails.
- `firmware/poc/iridium-offline-charge.c`:
  - Normal boot with `offline=0` and battery at least 3.4 V now calls
    `power_on_gate()` before returning to init. The screen stays dark during
    the wait. Success logs `Y2CHARGE: power-on hold complete; normal boot` and
    lets init continue. Failure logs the short-press line and calls
    `power_off()`, which enters the kernel's charger power-off path (no charger:
    stays off; charger present: restarts into the charging screen).
  - Key state comes from `EVIOCGKEY` on `mtk-pmic-keys` (built into the kernel)
    and its evdev key events; `SYN_DROPPED` re-reads state. If the key device
    is missing or lost, the gate logs and lets the boot continue (fail-open,
    so a kernel without the device cannot become unbootable).
  - Charging screen `HOLD_MS 2000`, short-press hint and power-off on source
    removal are unchanged.
- `firmware/poc/tests/test-charge-boot.py`: adds a compiled host test of the
  gate header and policy, alongside the existing charging and boot-frame test.
- Rebuilt the ARM build artifact `firmware/poc/iridium-offline-charge` (not
  tracked; packages inject it into BOOTIMG/RECOVERY initramfs through
  `iridium_channel.patch_boot`).

Timing note: LK starts Linux on the press, so Linux cannot time the press
before `/init`. The gate reads the key at the first userspace look and measures
the hold against `CLOCK_MONOTONIC`, which starts at Linux boot: a key still down
at 1500 ms of uptime, or released at or after that, passes, and a release
before it fails. A key already released before userspace opens the input device
is treated as a short press and fails. Because the press precedes Linux, an
accepted hold is always at least 1.5 s physically and is about two seconds in
practice (the loader and kernel boot time before `/init` come first). Releasing
exactly 1.5 s after the finger goes down can still fail on a slow boot; the
promise "at least 1.5 s of holding" is met without ever accepting a shorter
physical hold.

Dmesg evidence from the Y2Linux boot logs in `Y2Linux-main/docs/hardware-evidence/2026-09-13-storage04-live/acm/raw.bin`:
`input: mtk-pmic-keys` probes at 0.290 s and `Run /init as init process` is at
0.698 s of kernel time, so the key input device is available well before the
gate and `/init` runs early in boot.

## Checks run

- `python3.12 firmware/poc/tests/test-charge-boot.py` -> `PASS test-charge-boot`
  (includes gate tests: quick press released before init fails, 2.499 s release
  fails, 2.5 s release completes, still held at 1.5 s completes, failure is
  terminal; policy skips reasons 2, 4, 5, 6, 7 and recovery images, gates 0, 1,
  3). This run also included the boot-throbber frame checks from the parallel
  boot-screen change.
- Host `cc` test of the boot-origin case (`ir_power_gate_start(&g, true, 0)`):
  held at 750 ms and 1499 ms, done at 1500 ms, release at 1499 ms fails,
  release at 1500 ms succeeds -> PASS.
- `iridium-offline-charge.c` cross-compiled for ARM Cortex-A7 (armhf, static)
  with the same flags as `tools/build-poc.sh` in the existing `vpod-armbox`
  container (GCC Debian 12.2.0-14, the compiler named in the previous
  binary's `.comment`); `firmware/poc/iridium-offline-charge` was rebuilt as a
  32-bit ARM static ELF and contains the `power-on hold complete` and
  `power-on key released before` strings. The only warning is the pre-existing
  `iridium-scaler.h` loop warning.
- `tools/site` checks are not affected by this change and were not run here;
  the progress-tracker row and controls guide copy are owned by the central
  docs/site pass.

## Not verified on the Y2

Not tested on a real Y2. The Wi-Fi SSH endpoint was not reachable with the
available key during this pass, so no press/hold timing or power-off/reboot
was observed on the player. To check on the device: quick press -> dark and
stays off; hold Power about 2 s and release -> normal boot; hold Power past
the hold without release -> normal boot; software Restart/OTA -> boots
without a Power hold; charger + Power-off -> charging screen and 2 s hold.
