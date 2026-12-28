#!/bin/sh
# test-time-sync: exercise iridium-time-sync with a stub S43 and network.json.
# Online: stop then start ntpd so a fresh daemon steps at once. Offline: stop
# the old daemon only, so the platform starts a fresh one when Online.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

cp "$here/../iridium-time-sync" "$tmp/iridium-time-sync"
chmod +x "$tmp/iridium-time-sync"

calls=$tmp/calls.log
network=$tmp/network.json
log=$tmp/time-sync.log
cat > "$tmp/S43y2-time" <<'SH'
#!/bin/sh
echo "$1" >> "$CALLS_LOG"
exit 0
SH
chmod +x "$tmp/S43y2-time"

run_sync() {
    rm -f "$calls" "$log"
    CALLS_LOG="$calls" IRIDIUM_TIME_S43="${SYNC_S43:-$tmp/S43y2-time}" \
    IRIDIUM_NETWORK_JSON="$network" IRIDIUM_TIME_LOG="$log" \
    "$tmp/iridium-time-sync"
}

# 1. Online: fresh ntpd now.
printf '{"schema":1,"state":"Online"}\n' > "$network"
run_sync
[ "$(cat "$calls")" = "$(printf 'stop\nstart')" ] || fail "online call order: $(cat "$calls")"
grep -q 'clock set; restarted ntpd for an immediate network sync' "$log" || fail "online log"

# 2. Online with a space after the colon (the other JSON shape).
printf '{"state": "Online"}\n' > "$network"
run_sync
[ "$(cat "$calls")" = "$(printf 'stop\nstart')" ] || fail "spaced online call order: $(cat "$calls")"

# 3. Offline: stop only; the platform starts ntpd when the network is Online.
printf '{"schema":1,"state":"Offline"}\n' > "$network"
run_sync
[ "$(cat "$calls")" = "stop" ] || fail "offline calls: $(cat "$calls")"
grep -q 'clock set while offline; stopped ntpd so a fresh one starts when Online' "$log" || fail "offline log"

# 4. Missing network file is offline, not a crash.
rm -f "$network"
run_sync
[ "$(cat "$calls")" = "stop" ] || fail "missing network calls: $(cat "$calls")"

# 5. Missing S43 script is a quiet success.
SYNC_S43="$tmp/none" run_sync
[ ! -e "$calls" ] || fail "missing S43 ran a call"

echo "time-sync tests passed"
