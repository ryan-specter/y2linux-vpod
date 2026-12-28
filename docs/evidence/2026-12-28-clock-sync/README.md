# Guest clock set and NTP resync (2026-12-28)

An owner reported that Rockbox date and time cannot be set and retained. The
Y2 has no separate RTC battery of its own, so time must survive through the
hardware RTC and network time. On the live Y2 (192.168.1.168, read-only check
at 10:00Z) `/dev/rtc0` exists and `hwclock -r` reads the clock, the network was
Online, but `ps` showed no `ntpd` while `/run/y2/ntp.pid` existed. The boot
scripts are `/etc/init.d/S03y2-time` (`y2-platform time-bootstrap`) and
`/etc/init.d/S43y2-time` (BusyBox `ntpd -n -S /usr/libexec/y2/ntp-event -p
0.pool.ntp.org -p 1.pool.ntp.org -p 2.pool.ntp.org`).

## Root cause

In `firmware/runner/s5l8702.c`, the PCF50635 PMU model stored guest writes to
the RTC registers 0x59..0x5f in `s5l.pmu[]`, but `pmu_read()` ignored the
stored values and always returned host local time via
`host_clock_pmu_bcd(time(NULL), ...)`. Rockbox (and the Apple power driver)
read and write the seven calendar bytes at 0x59..0x5f, so a date and time set
in Rockbox had no effect. The PP502x PCF50605 path in `firmware/runner/dev_i2c.c`
kept only an in-memory guest offset, so its set time was not saved to the Y2
clock or the hardware RTC either.

## Fix

- `firmware/runner/host_clock.h`: decode and validate the seven BCD calendar
  bytes (seconds, minutes, hours, weekday, day, month, year; 2020..2099, real
  calendar dates) and convert them to a UTC epoch for the PCF50605 path and a
  local-time epoch for the PCF50635 path.
- `firmware/runner/s5l8702.c`: when a guest writes the year register (0x5f,
  last), a valid calendar sets the host clock with `clock_settime(CLOCK_REALTIME)`,
  saves it with `hwclock -w -u`, and calls `/usr/bin/iridium-time-sync`.
  Invalid calendars are refused. Reads still serve host local time, so the
  guest sees the new clock at once and follows later NTP steps.
- `firmware/runner/s5l8702.c`: the runner now asks for NTP resync 60 seconds
  after the guest starts and every 15 minutes while it runs, so a stale or
  stopped `ntpd` is restarted while the network is Online and network time
  corrects the host (and through it the guest) at regular intervals.
- `firmware/runner/dev_i2c.c`: the PP502x PCF50605 guest RTC write now sets
  the host clock, saves the hardware RTC and requests resync, keeping the old
  guest offset only if the host clock cannot be changed.
- `firmware/poc/iridium-time-sync`: wording now covers guest clock sets and
  periodic resync. Online it restarts `ntpd` so a fresh daemon steps at once;
  offline it stops `ntpd` so the platform starts a fresh one at the next
  Online change.

This benefits Rockbox, PodBox, RockPod, RepriseOS and iPod classic: all use
the PCF50635 or PCF50605 RTC window on the Y2 runner.

## Checks

Host tests in the `vpod-build` container: `test-host-clock.sh`,
`test-s5l8702.sh` (including a Rockbox-style RTC write moving the host clock
and rejecting Feb 30, non-BCD fields and year 2019), `test-time-sync.sh`,
`test-emulator-hal.sh`, `test-emulator-ui.sh` and `test-iridium-240p.sh`
passed. ARM `-Werror` syntax compiles of `s5l8702.c` and `dev_i2c.c` passed.

Not verified on a Y2: the rebuilt runner has not been flashed or restarted on
the player. Still to see on a Y2: set date and time in Rockbox and check it
survives a restart and a power loss; set time in RepriseOS and iPod classic;
confirm `ntpd` runs while Online and that a guest set time is corrected back to
network time.
