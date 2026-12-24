#!/bin/sh
# Onboarding copy: Wi-Fi is optional, Skip / Use this version never fetches,
# and a failed update names the cause instead of a generic release-server line.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
fail() { echo "FAIL: $*" >&2; exit 1; }

c="$poc/podium-conduit.c"
u="$poc/iridium-reprise-update.sh"
r="$poc/iridium-rbupdate"

grep -q 'UG_BACK, "Don'\''t connect"' "$c" || fail "onboarding Wi-Fi does not offer Don't connect"
grep -q 'Choose a Network' "$c" || fail "onboarding Wi-Fi does not name Choose a Network"
grep -q 'keep the version already on this Y2' "$c" || fail "onboarding Wi-Fi copy hides the packaged version"
grep -q 'UG_BACK, "Use this version"' "$c" || fail "onboarding firmware does not offer Use this version"
grep -q 'Using the %s already on this Y2' "$c" || fail "offline onboarding does not say it is using the packaged firmware"
grep -q 'Press {OK} to continue' "$c" || fail "offline onboarding does not draw the OK button glyph"
grep -q 'UG_OK, "Try Again"' "$c" || fail "a failed onboarding download does not offer Try Again"
grep -q 'could not reach the RepriseOS release server' "$u" &&
    fail "update script still dies with the generic release-server line"
grep -q 'Wi-Fi is not connected' "$u" || fail "update script does not name a missing Wi-Fi link"
grep -q 'cannot reach the internet' "$u" || fail "update script does not name a missing internet path"
grep -q 'release server could not be reached' "$u" || fail "update script does not name an unreachable server"
grep -q 'update listing is empty' "$u" || fail "update script does not name an empty listing"
grep -q 'download failed' "$u" || fail "update script does not name a failed download"
grep -q 'Check your Wi-Fi and try again' "$r" &&
    fail "rbupdate still uses the generic Wi-Fi download error"
grep -q 'download failed' "$r" || fail "rbupdate does not name a failed download"
grep -q 'You.re all set' "$c" && fail "setup finish still shows an all-set page"
grep -q 'To add music, connect it to your computer' "$c" &&
    fail "setup finish still tells the owner to connect to a computer"
grep -q 'onboarding_next = idx;' "$c" || fail "setup finish does not start the prepared guest"
grep -q 'iridium-profile prefs' "$c" ||
    fail "guest start does not seed the valid Preferences"
grep -q 'inputs_drain(in);' "$c" || fail "onboarding pages no longer drain leftover keys"
grep -q 'n == 1' "$c" || fail "one-choice pages lost the Menu/Back rule"

echo "test-onboarding-offline: PASS"
