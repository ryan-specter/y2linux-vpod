#!/bin/sh
# test-usbd-usb-host: the host-side guest USB screen state and Alternative
# Connect path.
#
# Why: the RepriseOS usb-sync-charge extension draws the Charge/Connect prompt
# and the 1:1 connected, syncing and ejecting pages from bridge op 49. This
# checks the guest-ui helpers that publish phase and progress, and that the
# daemon keeps the RepriseOS guest shown while Linux exports the card on
# Connect. It also guards the Default-mode selector path, which still exports
# the iPod identity with no guest running.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
src=$here/../podium-usbd
usb=$here/../podium-usb
tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

sh -n "$src" || fail "podium-usbd has a syntax error"
sh -n "$usb" || fail "podium-usb has a syntax error"

sed -n '/^# >>> guest-ui/,/^# <<< guest-ui/p' "$src" > "$tmp/ui.sh"
[ -s "$tmp/ui.sh" ] || fail "the guest-ui helpers are not marked in podium-usbd"
grep -q '^guest_ui_begin()' "$tmp/ui.sh" || fail "guest_ui_begin is missing"
grep -q '^guest_ui_tick()' "$tmp/ui.sh" || fail "guest_ui_tick is missing"
grep -q '^guest_ui_clean()' "$tmp/ui.sh" || fail "guest_ui_clean is missing"
grep -q '^card_written()' "$tmp/ui.sh" || fail "card_written is missing"

# ---- main-loop wiring ------------------------------------------------------
grep -q 'ENTER_KEEP=1' "$src" || fail "RepriseOS Connect does not ask to keep the guest"
grep -q 'the RepriseOS guest stays shown while Linux exports the card' "$src" ||
    fail "the kept-guest Connect is not logged"
grep -q 'PODIUM_KEEP_GUEST=1 podium-usb ipod on' "$src" ||
    fail "Connect does not share the card with a kept guest"
grep -q 'PODIUM_KEEP_GUEST=1 podium-usb disk on' "$src" ||
    fail "kept-guest Rockbox export path is missing"
grep -q 'guest_ui_begin' "$src" || fail "enter does not publish the connected phase"
grep -q 'guest_ui_tick' "$src" || fail "disk mode does not advance the guest phase"
grep -q 'guest_ui_clean' "$src" || fail "leaving disk mode does not clear the guest phase"
grep -q 'kept_guest=1' "$src" || fail "the kept guest is not remembered"
grep -q 'if \[ "\${kept_guest:-0}" = 1 \]; then' "$src" ||
    fail "leave does not stop the kept guest before a fresh boot"
grep -q 'if \[ "\$present" = computer \] && usb_host_attached &&' "$src" ||
    fail "Alternative mode does not ask a guest when the cable is already attached"
grep -q '\[ ! -e "\$CABLE_ASK" \] && podium-drive path' "$src" ||
    fail "the guest prompt is not guarded against a pending ask"
grep -q 'USB cable: Sync; entering disk mode' "$src" ||
    fail "the selector Sync path changed"
grep -q 'idle_mode=ipod' "$src" || fail "the Default-mode selector no longer exports the iPod identity"
grep -q 'PODIUM_KEEP_GUEST' "$usb" ||
    fail "podium-usb does not support sharing the card with a kept guest"
grep -q '\[ "\${PODIUM_KEEP_GUEST:-0}" = 1 \] ||' "$usb" ||
    fail "podium-usb does not skip stopping the guest when asked"

# ---- phase and progress against a fixture ---------------------------------
export PODIUM_USB_GUEST_PHASE="$tmp/run/phase"
export PODIUM_USB_GUEST_PROGRESS="$tmp/run/progress"
export PODIUM_CARD_STAT_FILE="$tmp/stat"
export STATE="$tmp/state"
export MSC_STATE="$tmp/msc"
mkdir -p "$tmp/msc"
disk_ejected() { [ -f "$MSC_STATE/ejected-lun0" ]; }
# shellcheck disable=SC1090
. "$tmp/ui.sh"
NOW=100
guest_ui_now() { echo "$NOW"; }
in_disk=1

printf '1 2 3 4 5 6 1000 0\n' > "$PODIUM_CARD_STAT_FILE"
guest_ui_begin
[ "$(cat "$PODIUM_USB_GUEST_PHASE")" = connected ] || fail "begin did not publish connected"
[ "$(cat "$PODIUM_USB_GUEST_PROGRESS")" = 0 ] || fail "begin did not reset progress"

# No write yet: still the connected page.
NOW=101
guest_ui_tick
[ "$(cat "$PODIUM_USB_GUEST_PHASE")" = connected ] || fail "quiet export left connected"
[ "$(cat "$PODIUM_USB_GUEST_PROGRESS")" = 0 ] || fail "quiet export changed progress"

# One MiB written: syncing with a filled bar, held three seconds past the last write.
printf '1 2 3 4 5 6 3048 0\n' > "$PODIUM_CARD_STAT_FILE"
NOW=102
guest_ui_tick
[ "$(cat "$PODIUM_USB_GUEST_PHASE")" = syncing ] || fail "a write did not start syncing"
[ "$(cat "$PODIUM_USB_GUEST_PROGRESS")" = 5 ] || fail "1 MiB progress is not 5 (got $(cat "$PODIUM_USB_GUEST_PROGRESS"))"
NOW=104
guest_ui_tick
[ "$(cat "$PODIUM_USB_GUEST_PHASE")" = syncing ] || fail "syncing ended before the quiet gap"
NOW=105
guest_ui_tick
[ "$(cat "$PODIUM_USB_GUEST_PHASE")" = connected ] || fail "syncing did not return to connected"
[ "$(cat "$PODIUM_USB_GUEST_PROGRESS")" = 0 ] || fail "connected did not reset progress"

# 33 MiB written in total: progress grows and caps at 95 until the host ejects.
printf '1 2 3 4 5 6 68584 0\n' > "$PODIUM_CARD_STAT_FILE"
NOW=110
guest_ui_tick
[ "$(cat "$PODIUM_USB_GUEST_PHASE")" = syncing ] || fail "a larger write did not start syncing"
[ "$(cat "$PODIUM_USB_GUEST_PROGRESS")" = 67 ] || fail "33 MiB progress is not 67 (got $(cat "$PODIUM_USB_GUEST_PROGRESS"))"

# Host eject: Ejecting with a full bar.
: > "$MSC_STATE/ejected-lun0"
NOW=111
guest_ui_tick
[ "$(cat "$PODIUM_USB_GUEST_PHASE")" = ejecting ] || fail "host eject did not publish ejecting"
[ "$(cat "$PODIUM_USB_GUEST_PROGRESS")" = 100 ] || fail "ejecting progress is not 100"

# Leaving disk mode removes both files.
guest_ui_clean
[ ! -e "$PODIUM_USB_GUEST_PHASE" ] && [ ! -e "$PODIUM_USB_GUEST_PROGRESS" ] ||
    fail "guest_ui_clean left a phase file behind"

# A bad stat file reads as no counter, not as garbage arithmetic.
printf 'not a stat line\n' > "$PODIUM_CARD_STAT_FILE"
[ "$(card_written)" = -1 ] || fail "a malformed stat file did not read as -1"
rm -f "$MSC_STATE/ejected-lun0"

# A daemon with no active export does not create files.
in_disk=0
guest_ui_tick
[ ! -e "$PODIUM_USB_GUEST_PHASE" ] || fail "an idle daemon published a phase"

echo "test-usbd-usb-host: ok"
