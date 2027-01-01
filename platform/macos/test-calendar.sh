#!/bin/sh
# test-calendar.sh: the macOS calendar helper writes valid iCalendar files to
# the folder drive's Calendars folder and refuses bad input before touching it.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
ctl="$here/vpod-drive-ctl"
tmp=$(mktemp -d /tmp/vpod-calendar-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

drive="$tmp/drive"
mkdir -p "$drive"
export VPOD_DRIVE_MODE=folder
export VPOD_ROOT="$here/../.."
export VPOD_DATA_DIR="$tmp/data"
export VPOD_STORE_BUILD=0

cat >"$tmp/sync.ics" <<'ICS'
BEGIN:VCALENDAR
VERSION:2.0
PRODID:-//vPod Test//EN
BEGIN:VEVENT
UID:one@test
DTSTAMP:20270101T000000Z
DTSTART:20270102T090000Z
DTEND:20270102T100000Z
SUMMARY:Dentist
END:VEVENT
END:VCALENDAR
ICS

python3 "$ctl" calendar-sync "$tmp/sync.ics" "$drive" >"$tmp/out.json"
python3 - "$tmp" <<'PY'
import json, sys
from pathlib import Path
t = Path(sys.argv[1])
out = json.loads((t / "out.json").read_text())
assert out["ok"] is True, out
assert out["file"] == "Calendars/vPod.ics", out
assert out["events"] == 1, out
saved = (t / "drive/Calendars/vPod.ics").read_text()
assert "SUMMARY:Dentist" in saved and "END:VCALENDAR" in saved
PY

# A second sync replaces the same file instead of piling up copies.
python3 "$ctl" calendar-sync "$tmp/sync.ics" "$drive" >/dev/null
test "$(ls "$drive/Calendars" | wc -l | tr -d ' ')" = 1

# Import keeps its own name.
cp "$tmp/sync.ics" "$tmp/Holiday Plan.ics"
python3 "$ctl" calendar-import "$tmp/Holiday Plan.ics" "$drive" >"$tmp/import.json"
test -f "$drive/Calendars/Holiday Plan.ics"

# Bad input is refused and leaves the drive alone.
printf 'not a calendar\n' >"$tmp/bad.ics"
if python3 "$ctl" calendar-import "$tmp/bad.ics" "$drive" >/dev/null; then
    echo "FAIL: non-calendar file accepted" >&2
    exit 1
fi
printf 'BEGIN:VCALENDAR\nEND:VCALENDAR\n' >"$tmp/empty.ics"
if python3 "$ctl" calendar-import "$tmp/empty.ics" "$drive" >/dev/null; then
    echo "FAIL: calendar with no events accepted" >&2
    exit 1
fi
printf 'BEGIN:VCALENDAR\nBEGIN:VEVENT\nEND:VEVENT\nEND:VCALENDAR\n' >"$tmp/notes.txt"
if python3 "$ctl" calendar-import "$tmp/notes.txt" "$drive" >/dev/null; then
    echo "FAIL: non-.ics file accepted" >&2
    exit 1
fi
test "$(ls "$drive/Calendars" | wc -l | tr -d ' ')" = 2

echo "test-calendar: PASS"
