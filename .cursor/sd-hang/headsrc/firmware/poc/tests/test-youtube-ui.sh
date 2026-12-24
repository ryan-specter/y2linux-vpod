#!/bin/sh
# Build the YouTube Music screen for the host and render its first frame with
# the test framebuffer hook. The key script selects the first row, which is
# Sign in when signed out; a stub controller records that auth-begin ran. This
# proves the first-run screen, its input path and its login dispatch, not just
# that a blank surface exists.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/frames"
log="$tmp/ctl.log"

cat > "$tmp/iridium-youtube-ctl" <<'STUB'
#!/bin/sh
# Minimal controller: signed out, then a device code, then an expired poll.
echo "$*" >> "$IRIDIUM_YT_TEST_LOG"
case "$1" in
auth-state) printf 'signed_out\t0\n' ;;
auth-begin) printf 'code\tABCD-EFGH\thttps://www.google.com/device\t1\n' ;;
auth-poll)  printf 'error\texpired\n' ;;
*)          printf 'ok\n' ;;
esac
exit 0
STUB
chmod +x "$tmp/iridium-youtube-ctl"

cc -std=gnu99 -O2 -Wall -Wextra -I"$here/.." \
    "$here/../iridium-youtube.c" -lm -o "$tmp/iridium-youtube"
IRIDIUM_YT_TEST="$tmp/frames" IRIDIUM_YT_KEYS=s \
IRIDIUM_YT_CTL="$tmp/iridium-youtube-ctl" IRIDIUM_YT_TEST_LOG="$log" \
    "$tmp/iridium-youtube"

[ -f "$tmp/frames/000.ppm" ] || { echo "FAIL: no frame was rendered" >&2; exit 1; }
head -c 15 "$tmp/frames/000.ppm" | grep -q 'P6 480 360 255' ||
    { echo "FAIL: frame is not 480x360 PPM" >&2; exit 1; }
grep -q '^auth-begin' "$log" ||
    { echo "FAIL: the first row did not open the sign-in flow" >&2; exit 1; }
grep -q '^auth-poll' "$log" ||
    { echo "FAIL: the sign-in flow did not poll" >&2; exit 1; }
echo "test-youtube-ui: ok"
