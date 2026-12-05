#!/bin/sh
# test-usbd-audio: a sound-card role this build cannot offer must not hold the
# port.
#
# Why: /data/podium/usb-present=audio asks the daemon to present Linux's USB
# sound card, which needs the uac1 gadget function. On a build where that
# function cannot be loaded the request failed on every poll, the port stayed on
# the platform's own gadget (ecm + MTP), and a running Rockbox guest never got
# its drive to the computer - a computer saw MTP where the iPod's disk should
# be. Availability cannot be predicted from the module's presence (it can be
# there and still refuse to load), so the daemon tries the role once and, on
# failure, pins the session to the computer role. This test runs the daemon's
# own presentation helpers, extracted from the installed script, against
# fixture files.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
src=$here/../podium-usbd
fail() { echo "FAIL: $*" >&2; exit 1; }

# The functions and the retry window as the daemon runs them, not copies.
awk '/^AUDIO_RETRY=/ { print }' "$src" > "$tmp/present.sh"
for fn in audio_role_blocked present_mode present_effective; do
    awk -v name="$fn" '$0 == name "() {" { p = 1 } p { print } p && /^\}$/ { exit }' \
        "$src" >> "$tmp/present.sh"
done
[ "$(grep -c '^present_mode() {' "$tmp/present.sh")" = 1 ] ||
    fail "present_mode is not in podium-usbd"
grep -q '^present_effective() {' "$tmp/present.sh" ||
    fail "present_effective is not in podium-usbd"
grep -q '^audio_role_blocked() {' "$tmp/present.sh" ||
    fail "audio_role_blocked is not in podium-usbd"
log() { :; }

PRESENT_FILE=$tmp/present
PRESENT_FALLBACK=$tmp/fallback
AUDIO_FAILED=$tmp/audio-failed
# shellcheck disable=SC1090
. "$tmp/present.sh"

# The daemon resolves the stored role with present_mode and passes it to
# present_effective; the test must use the same two-step contract.
effective() { present_effective "$(present_mode)"; }

# The owner asked for the sound card and it has not been tried yet: offer it.
printf '%s\n' audio > "$PRESENT_FILE"
[ "$(effective)" = audio ] || fail "an untried sound-card request must be offered"

# A failed attempt is remembered: the marker holds its time, and the port
# falls back to the computer role until the retry window passes.
date +%s > "$AUDIO_FAILED"
[ "$(effective)" = computer ] ||
    fail "a sound-card role that failed to start must fall back to the computer role"

# The retry window expires: an old failure lets the role be offered again and
# the marker is removed.
printf '%s\n' "$(( $(date +%s) - AUDIO_RETRY - 1 ))" > "$AUDIO_FAILED"
[ "$(effective)" = audio ] || fail "an expired sound-card failure must be retried"
[ ! -e "$AUDIO_FAILED" ] || fail "an expired sound-card marker must be removed"

# Other roles are unaffected, an absent file means the computer role, and an
# unknown value is never passed through.
rm -f "$AUDIO_FAILED"
for want in computer charge dock serial; do
    printf '%s\n' "$want" > "$PRESENT_FILE"
    [ "$(effective)" = "$want" ] || fail "$want was not kept"
done
printf '%s\n' nonsense > "$PRESENT_FILE"
[ "$(effective)" = computer ] || fail "an unknown role must read as computer"
rm -f "$PRESENT_FILE"
[ "$(effective)" = computer ] || fail "no stored role must read as computer"

# The daemon must try the role, remember a failure, and log it once.
grep -q 'podium-usb audio on' "$src" || fail "the sound-card role is never started"
grep -q 'presenting as a computer' "$src" || fail "the fallback is not logged"
grep -q 'AUDIO_FAILED' "$src" || fail "a failed attempt is not remembered"
grep -q '\[ "\$present" != audio \]' "$src" ||
    fail "the guest bridge must not run while the sound card is really on"

echo "test-usbd-audio: ok"
