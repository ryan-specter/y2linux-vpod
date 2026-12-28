#!/bin/sh
# Drive podium-radio's Quick Menu with scripted keys and prove its YouTube
# Music row starts the native screen. The override avoids writing /usr/bin on
# the build host; production always uses /usr/bin/iridium-youtube.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/frames"
log="$tmp/entry.log"
cat > "$tmp/iridium-youtube" <<'STUB'
#!/bin/sh
echo started >> "$RADIO_YT_LOG"
exit 0
STUB
chmod +x "$tmp/iridium-youtube"

cc -std=gnu99 -O2 -Wall -Wextra -I"$here/.." \
    "$here/../podium-radio.c" -lm -lpthread -o "$tmp/podium-radio"
# In the test environment there is no radio control helper, so no FM row:
# USB, Wi-Fi, Bluetooth, Output, Wireless Audio, YouTube Music, Get More, then
# the power rows and Advanced. Five downs reach YouTube Music; the final s
# selects it. Keep this count in step with the row order: a shifted row would
# otherwise run another action and the entry-point test would silently stop
# testing the native screen.
PODIUM_RADIO_TEST="$tmp/frames" PODIUM_RADIO_KEYS=ddddds \
IRIDIUM_YOUTUBE_BIN="$tmp/iridium-youtube" RADIO_YT_LOG="$log" \
    "$tmp/podium-radio"

grep -q '^started$' "$log" ||
    { echo "FAIL: the YouTube row did not start the native screen" >&2; exit 1; }
echo "test-youtube-entrypoint: ok"
