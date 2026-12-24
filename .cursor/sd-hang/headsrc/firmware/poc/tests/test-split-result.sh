#!/bin/sh
# Proves the one-line result S02iridium-split leaves for the menu after a
# failed stage. A volume that could not be unmounted must say "reboot": the
# card was set up and running the setup again would reformat it. An ordinary
# stage failure says the setup did not finish and a retry formats the card.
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
*"Settings > iPod Drive > Set Up microSD Card"*) ;;
*) fail "an ordinary stage failure does not say what to do: $out" ;;
esac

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
for want in "stage 80 mac=card_setup" "factory=card_erase" "70=card_space"; do
    printf '%s\n' "${want%=*}" > "$tmp/request"
    IRIDIUM_SPLIT_REQUEST="$tmp/request" IRIDIUM_SPLIT_RESULT="$tmp/result" IRIDIUM_SPLIT_PHASE="$tmp/splash/phase" \
    IRIDIUM_SPLIT_LOG="$tmp/log/split.log" IRIDIUM_SPLIT_TOOL="$fake" sh "$poc/S02iridium-split" start
    [ "$(cat "$tmp/seen")" = "${want#*=}" ] || fail "the start-up screen says '$(cat "$tmp/seen")' during '${want%=*}'"
    [ "$(cat "$tmp/splash/phase")" = start ] || fail "the start-up screen does not move on"
    grep -q "\"${want#*=}\"" "$poc/iridium-splash.c" || fail "iridium-splash does not know ${want#*=}"
done

echo "test-split-result: ok"
