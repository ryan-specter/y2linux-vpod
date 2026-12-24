#!/bin/sh
# test-usbd-adopt: a new podium-usbd takes over a disk export it inherited.
#
# Why: entering disk mode stops the selector, and every S90conduit start runs a
# new podium-usbd. The new copy therefore always begins with the selector gone
# and the port already exporting. If it ignores that export it has no disk
# state, so an eject is never noticed: the computer keeps the drive and the
# panel keeps "Do not disconnect" forever. The daemon's own adoption function
# and its panel-notice helpers are extracted here and run against a stub disk
# and a stand-in podium-radio.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
src=$here/../podium-usbd
fail() { echo "FAIL: $*" >&2; exit 1; }

sed -n '/^# >>> adopt-export/,/^# <<< adopt-export/p' "$src" > "$tmp/adopt.sh"
sed -n '/^# >>> panel-notice/,/^# <<< panel-notice/p' "$src" > "$tmp/panel.sh"
[ -s "$tmp/adopt.sh" ] || fail "the adoption block is not marked in podium-usbd"
[ -s "$tmp/panel.sh" ] || fail "the panel-notice block is not marked in podium-usbd"
grep -q 'adopt_export$' "$src" || fail "podium-usbd never calls adopt_export"

export PODIUM_FAKE_LOG=$tmp/radio.log
mkdir "$tmp/bin"
cat > "$tmp/bin/podium-radio" <<'EOF'
#!/bin/sh
echo "$*" >> "$PODIUM_FAKE_LOG"
sleep 30
EOF
chmod 755 "$tmp/bin/podium-radio"
PATH=$tmp/bin:$PATH
export PATH

STATE=$tmp/state
DISK_MODE_STATE=$tmp/mode
SCREEN_PID=$tmp/screen.pid
log() { echo "$*" >> "$tmp/log"; }
LINKED_RC=0
disk_linked() { return "$LINKED_RC"; }
in_disk=0
guest=
seen_config=0
gone=0
screen=

# shellcheck disable=SC1090
. "$tmp/panel.sh"
# shellcheck disable=SC1090
. "$tmp/adopt.sh"

# ---- nothing to adopt ------------------------------------------------------
adopt_export && fail "an absent record must not adopt an export"
[ "$in_disk" = 0 ] || fail "a daemon with no export must not be in disk mode"
[ ! -s "$PODIUM_FAKE_LOG" ] || fail "an absent export started a panel notice"

# ---- an export is adopted, not re-entered ---------------------------------
echo /dev/mmcblk1p2 > "$STATE"
echo ipod > "$DISK_MODE_STATE"
adopt_export || fail "an exported disk was not adopted"
[ "$in_disk" = 1 ] || fail "an adopted export did not set disk mode"
[ "$guest" = ipod ] || fail "the adopted system was not read (got '$guest')"
grep -q "already on the port; adopting it" "$tmp/log" ||
    fail "the adoption was not logged"
grep -qx -- "--usb ipod" "$PODIUM_FAKE_LOG" || fail "the panel notice was not started"
pid=$(cat "$SCREEN_PID" 2>/dev/null || :)
[ -n "$pid" ] || fail "the notice's pid was not recorded"
is_screen "$pid" || fail "the started notice is not recognised as podium-radio"

# A second copy must not paint a second notice over the first.
start_screen ipod
[ "$(wc -l < "$PODIUM_FAKE_LOG" | tr -d ' ')" = 1 ] ||
    fail "a second copy started a second panel notice"

stop_screen
i=0
while is_screen "$pid" && [ "$i" -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
is_screen "$pid" && fail "the panel notice survived disk mode"
[ ! -e "$SCREEN_PID" ] || fail "the notice's pid file survived disk mode"

# ---- the system is optional in the record ---------------------------------
echo /dev/mmcblk1p2 > "$STATE"
rm -f "$DISK_MODE_STATE"
in_disk=0
adopt_export || fail "an export without a recorded system was not adopted"
[ "$guest" = ipod ] || fail "an unrecorded system must default to the iPod ($guest)"
stop_screen

# ---- a record with no disk function is not an export ----------------------
echo /dev/mmcblk1p2 > "$STATE"
echo ipod > "$DISK_MODE_STATE"
: > "$PODIUM_FAKE_LOG"
LINKED_RC=1
in_disk=0
rc=0
adopt_export || rc=$?
[ "$rc" = 2 ] || fail "a record with no linked disk must ask for the port back"
[ "$in_disk" = 0 ] || fail "a record with no linked disk entered disk mode"
[ ! -e "$STATE" ] || fail "the stale record was left behind"
[ ! -e "$DISK_MODE_STATE" ] || fail "the stale mode was left behind"
[ ! -s "$PODIUM_FAKE_LOG" ] || fail "a stale record started a panel notice"

echo "test-usbd-adopt: ok"
