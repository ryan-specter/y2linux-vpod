# Calendars (.ics)

The iPod Classic Calendars app reads calendar files from the vPod drive's
`Calendars` folder: `<drive>/Calendars/*.ics`. vPod hosts fill that folder by
syncing the device's calendar and/or importing an `.ics` file.

## Shared file contract

- iCalendar `VCALENDAR` text with at least one `VEVENT` or `VTODO`.
- Maximum 8 MiB; must be text (no NUL bytes).
- The synced file is always `Calendars/vPod.ics` and is replaced on each sync.
- An imported file keeps its own sanitized `.ics` name: no folder part, no
  leading dot, ASCII file-name characters, at most 120 bytes.
- Lines are folded at 74 octets without splitting UTF-8; text values escape
  backslash, semicolon, comma and newlines; times are UTC (`YYYYMMDDTHHMMSSZ`)
  with all-day dates as `VALUE=DATE`.
- Writes are atomic (`<name>.ics.new` then rename) and the guest is stopped
  while the folder changes, then restarted. Hosts that stage changes while the
  guest runs apply them at the next start.

The portable builder/validator/writer is `firmware/poc/vpod-calendar.{h,c}`.
Its host test is `firmware/poc/tests/test-vpod-calendar.c`.

## Platform support

| Platform | System calendar sync | `.ics` import |
| --- | --- | --- |
| macOS | **Device > Sync Calendars from Mac…** (EventKit) | **Device > Import Calendar (.ics)…** and Quick Menu |
| iOS / iPadOS | **Controls > Calendars > Sync Calendar** (EventKit) | **Controls > Calendars > Import .ics File** (Files picker) |
| Android | **Controls > Sync Phone Calendar** (`CalendarContract.Instances`, `READ_CALENDAR`) | **Controls > Import Calendar (.ics)…** (Storage Access Framework) |
| Linux desktop | None (no single system calendar API) | Quick Menu **CALENDAR: IMPORT** (zenity/kdialog picker, shared C helper) |
| Windows | None | Quick Menu **Import Calendar (.ics)...** (shared C helper) |
| Web | None | Controls card **Calendar (.ics)** into an assigned folder drive |
| Alpine armv7 | None | Headless `vpod-host --import-calendar FILE [MNT]`; Quick Menu **CALENDAR: IMPORT** when a picker exists |

Synced events cover the previous year through the next two years, up to 5000
occurrences. Android stages `Calendars/*.ics` in `.vpod/pending/Calendars` and
moves them into place in `DriveSetup.applyCalendars` at the next start.

## Checks

- `firmware/poc/tests/test-vpod-calendar.c`: shared C validation, escaping,
  folding, file-name rules, atomic save and import.
- `platform/macos/test-calendar.sh`: `vpod-drive-ctl calendar-sync` and
  `calendar-import` on a folder drive and a FAT image (also run by
  `test-macos-host.sh`).
- `platform/android/test-ics.sh` and `test-drive-setup.sh`: Java validator and
  staging/apply tests.
- `platform/linux` and `platform/alpine-armv7`: host self-test row/count checks;
  Alpine `--import-calendar` was exercised against a folder drive.
