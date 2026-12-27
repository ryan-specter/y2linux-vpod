#!/bin/sh
# Proves the one-line result S02iridium-split leaves for the menu after a
# failed stage. A volume that could not be unmounted must say "reboot": the
# card was set up and running the setup again would reformat it. An ordinary
# stage failure says the setup did not finish; it does not call the card
# broken, and it does not treat "isn't set up" as a ready heading.
#
# Usage: sh firmware/poc/tests/test-split-result.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/log"

fail() { echo "FAIL: $*" >&2; exit 1; }
fake="$tmp/split"
make_fake() {       # MESSAGE
    cat > "$fake" <<EOF
#!/bin/sh
echo "iridium-split: $1" >&2
exit 1
EOF
    chmod 755 "$fake"
}
run_stage() {       # MESSAGE -> the result file's line
    make_fake "$1"
    printf 'stage 50\n' > "$tmp/request"
    IRIDIUM_SPLIT_REQUEST="$tmp/request" IRIDIUM_SPLIT_RESULT="$tmp/result" \
    IRIDIUM_SPLIT_LOG="$tmp/log/split.log" IRIDIUM_SPLIT_TOOL="$fake" \
        sh "$poc/S02iridium-split" start
    cat "$tmp/result"
}

out=$(run_stage "the new volume could not be unmounted; reboot before using the card")
case "$out" in
*"Restart your Y2"*) ;;
*) fail "the unmount failure does not tell the owner to reboot: $out" ;;
esac
case "$out" in
*"Set Up microSD Card"*) fail "the unmount failure tells the owner to reformat: $out" ;;
esac

out=$(run_stage "the volume is too small")
case "$out" in
*"Setup didn't finish"*"not prepared"*) ;;
*) fail "an ordinary stage failure does not say the card was not prepared: $out" ;;
esac
case "$out" in
*"isn't set up"*|*"isn't working"*|*"can't be used"*)
    fail "an ordinary stage failure talks as if the card hardware failed: $out" ;;
esac
# First-run skip used to treat every "Your card is …" heading as ready, so
# "Your card isn't set up" hid the failure while onboarding answers were pending.
grep -q 'strncmp(text, "Your card is ready", 18)' "$poc/podium-conduit.c" ||
    fail "storage_result does not match the ready heading exactly"
grep -q 'strncmp(text, "Your card is ", 13)' "$poc/podium-conduit.c" &&
    fail "storage_result still treats every 'Your card is' heading as ready"
grep -q 'The card was not prepared' "$poc/podium-conduit.c" ||
    fail "pending setup does not say the card was not prepared"
grep -q 'Your Y2 may have lost power' "$poc/podium-conduit.c" &&
    fail "pending setup still blames a power loss after the setup restart"
grep -q 'return KEY_ENTER;' "$poc/podium-conduit.c" || true
# n==1 alerts must not map Menu/Back to ENTER (that skipped the next question).
awk '/asked.n == 1/,/if \(key == 0\)/' "$poc/podium-conduit.c" | grep -q 'KEY_BACK' ||
    fail "page_wait n==1 does not treat Menu/Back as Back"
awk '/asked.n == 1/,/if \(key == 0\)/' "$poc/podium-conduit.c" | grep -q 'return KEY_ENTER;' &&
    awk '/asked.n == 1/,/if \(key == 0\)/' "$poc/podium-conduit.c" | grep -q 'KEY_BACK ||' &&
    fail "page_wait n==1 still maps Menu/Back to ENTER"

# Erase microSD card: the request "factory" reaches the tool as its verb, and
# the result tells the owner what comes next (set-up) or what to retry.
printf '#!/bin/sh\necho "$*" > "%s/verb"\n' "$tmp" > "$fake"; chmod 755 "$fake"
printf 'factory\n' > "$tmp/request"
IRIDIUM_SPLIT_REQUEST="$tmp/request" IRIDIUM_SPLIT_RESULT="$tmp/result" \
IRIDIUM_SPLIT_LOG="$tmp/log/split.log" IRIDIUM_SPLIT_TOOL="$fake" \
    sh "$poc/S02iridium-split" start
[ "$(cat "$tmp/verb")" = factory ] || fail "the factory request ran '$(cat "$tmp/verb")'"
grep -q "Set it up to use it with your iPod again" "$tmp/result" ||
    fail "a finished erase does not point to the set-up: $(cat "$tmp/result")"
make_fake "mkfs.exfat failed"
printf 'factory\n' > "$tmp/request"
IRIDIUM_SPLIT_REQUEST="$tmp/request" IRIDIUM_SPLIT_RESULT="$tmp/result" \
IRIDIUM_SPLIT_LOG="$tmp/log/split.log" IRIDIUM_SPLIT_TOOL="$fake" \
    sh "$poc/S02iridium-split" start
grep -q "Settings > iPod Drive > Erase microSD Card" "$tmp/result" ||
    fail "a failed erase does not say what to do: $(cat "$tmp/result")"

# The start-up screen says what is being done to the card, then goes on.
mkdir -p "$tmp/splash"
printf '#!/bin/sh\ncat "%s/splash/phase" > "%s/seen"\n' "$tmp" "$tmp" > "$fake"; chmod 755 "$fake"
for want in "stage 80 mac=card_setup" "stage min windows=card_setup" "factory=card_erase" "70=card_space"; do
    printf '%s\n' "${want%=*}" > "$tmp/request"
    IRIDIUM_SPLIT_REQUEST="$tmp/request" IRIDIUM_SPLIT_RESULT="$tmp/result" IRIDIUM_SPLIT_PHASE="$tmp/splash/phase" \
    IRIDIUM_SPLIT_LOG="$tmp/log/split.log" IRIDIUM_SPLIT_TOOL="$fake" sh "$poc/S02iridium-split" start
    [ "$(cat "$tmp/seen")" = "${want#*=}" ] || fail "the start-up screen says '$(cat "$tmp/seen")' during '${want%=*}'"
    [ "$(cat "$tmp/splash/phase")" = start ] || fail "the start-up screen does not move on"
    grep -q "\"${want#*=}\"" "$poc/iridium-splash.c" || fail "iridium-splash does not know ${want#*=}"
done

echo "test-split-result: ok"
