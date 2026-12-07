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
*"Reboot the player"*) ;;
*) fail "the unmount failure does not tell the owner to reboot: $out" ;;
esac
case "$out" in
*"Run Set up microSD card again"*) fail "the unmount failure tells the owner to reformat: $out" ;;
esac

out=$(run_stage "the volume is too small")
case "$out" in
*"Run Set up microSD card again"*) ;;
*) fail "an ordinary stage failure does not say what to do: $out" ;;
esac

echo "test-split-result: ok"
