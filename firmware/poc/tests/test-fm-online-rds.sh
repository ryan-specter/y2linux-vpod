#!/bin/sh
# Unit test for online FM RDS station lookup in podium-radio-ctl.
# Uses a local Python mock HTTP server so no real network access is needed.
#
# Usage: sh firmware/poc/tests/test-fm-online-rds.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
ctl="$here/../podium-radio-ctl"
tmp=$(mktemp -d)
server_pid=
trap '[ -n "$server_pid" ] && kill "$server_pid" 2>/dev/null || :; rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

PY=$(command -v python3 || command -v /opt/homebrew/bin/python3.12 || true)
[ -n "$PY" ] || fail "python3 is required for the mock HTTP server"

mkdir -p "$tmp/config" "$tmp/acc" "$tmp/fm" "$tmp/run"
printf '1\n' > "$tmp/fm/power"
printf '95100\n' > "$tmp/fm/frequency"

"$PY" - "$tmp/port" <<'PY' &
import json, sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer as HTTPServer
from urllib.parse import parse_qs, urlparse

class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass
    def do_GET(self):
        u = urlparse(self.path)
        qs = parse_qs(u.query)
        if u.path == "/geo":
            body = json.dumps({"status": "success", "countryCode": "GB", "regionName": "England", "city": "London"}).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(body)
        elif u.path == "/slow":
            import time
            time.sleep(2.5)
            self.send_response(404)
            self.end_headers()
        elif u.path == "/geosearch":
            nm = qs.get("name", [""])[0]
            if nm == "london":
                res = [
                    {"name": "London", "admin1": "England", "country": "United Kingdom", "country_code": "GB"},
                    {"name": "London", "admin1": "Ontario", "country": "Canada", "country_code": "CA"},
                ]
            elif nm == "new york":
                res = [{"name": "New York", "admin1": "New York", "country": "United States", "country_code": "US"}]
            elif nm == "toronto":
                res = [{"name": "Toronto", "admin1": "Ontario", "country": "Canada", "country_code": "CA"}]
            else:
                res = []
            body = json.dumps({"results": res} if res else {"generationtime_ms": 0.1}).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(body)
        elif u.path == "/stations":
            nm = qs.get("name", [""])[0]
            if nm == "95.1":
                data = [
                    {"name": "Fake 195.1 MHz", "state": "Wales", "tags": "pop", "url": ""},
                    {"name": "Capital 95.1 London", "state": "England", "tags": "pop,hits,top40", "url": ""},
                    {"name": "Other 95.1", "state": "Scotland", "tags": "news", "url": ""},
                ]
            elif nm == "98.3":
                data = [
                    {"name": "Classic 98.3", "state": "England", "tags": "classical", "url": ""},
                    {"name": "CBC 98.3", "state": "Ontario", "tags": "news", "url": ""},
                ]
            else:
                data = []
            body = json.dumps(data).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(body)
        else:
            self.send_response(404)
            self.end_headers()

srv = HTTPServer(("127.0.0.1", 0), H)
with open(sys.argv[1], "w") as f:
    f.write(str(srv.server_address[1]))
srv.serve_forever()
PY
server_pid=$!

for _ in $(seq 1 40); do
    [ -s "$tmp/port" ] && break
    sleep 0.05
done
port=$(cat "$tmp/port" 2>/dev/null) || fail "mock HTTP server did not start"
[ -n "$port" ] || fail "mock HTTP server port empty"

run_ctl() {
    PODIUM_MODE=ipod \
    PODIUM_CONFIG_ROOT="$tmp/config" \
    PODIUM_CONFIG_DIR="$tmp/config" \
    PODIUM_ACCESSORY_DIR="$tmp/acc" \
    PODIUM_FM_SYSFS="$tmp/fm" \
    PODIUM_FM_MODE_FILE="$tmp/fm-mode" \
    PODIUM_FM_FREQ_FILE="$tmp/fm-freq" \
    PODIUM_FM_STATIONS_FILE="$tmp/fm-stations" \
    PODIUM_FM_LOCATION_FILE="$tmp/fm-location" \
    PODIUM_FM_GEO_CACHE="$tmp/fm-geo.tsv" \
    PODIUM_FM_RDS_PID="$tmp/run/fm-rds.pid" \
    PODIUM_FM_RDS_HW_PID="$tmp/run/fm-rds-hw.pid" \
    PODIUM_RDS_FILE="$tmp/acc/rds" \
    PODIUM_GEO_URL="http://127.0.0.1:$port/${geo_path:-geo}" \
    PODIUM_GEO_SEARCH_URL="http://127.0.0.1:$port/geosearch" \
    PODIUM_RADIO_API_URL="http://127.0.0.1:$port/stations" \
    PODIUM_FM_RDS_SYNC="${rds_sync:-1}" \
        "$ctl" "$@"
}

# 1. Auto geo + exact frequency match (must choose London 95.1, not 195.1 or Scotland).
run_ctl fm-tune 95100 > /dev/null || fail "fm-tune 95100 failed"
[ -s "$tmp/acc/rds" ] || fail "online RDS file not written"
grep -qx "psn Capital 95.1 London" "$tmp/acc/rds" || fail "wrong psn: $(cat "$tmp/acc/rds")"
grep -q "^rt Capital 95.1 London - pop, hits" "$tmp/acc/rds" || fail "wrong rt: $(cat "$tmp/acc/rds")"
grep -qx "source online" "$tmp/acc/rds" || fail "missing source online"
grep -qx "GB	London	England" "$tmp/fm-geo.tsv" || fail "geo cache mismatch: $(cat "$tmp/fm-geo.tsv")"
pass "auto geo resolution and exact city-scored frequency match"

# 2. Unknown frequency clears stale online RDS.
run_ctl fm-tune 101500 > /dev/null || fail "fm-tune 101500 failed"
[ ! -e "$tmp/acc/rds" ] || fail "stale online RDS was not cleared: $(cat "$tmp/acc/rds")"
pass "stale online RDS cleared when tuning to unmatched frequency"

# 3. Hardware RDS is never overwritten or cleared by online lookup.
printf 'psn HW-RADIO\nrt Live broadcast\nsource hardware\n' > "$tmp/acc/rds"
run_ctl fm-tune 95100 > /dev/null || fail "fm-tune 95100 with hw RDS failed"
grep -qx "psn HW-RADIO" "$tmp/acc/rds" || fail "hardware RDS was overwritten"
run_ctl fm-tune 101500 > /dev/null || fail "fm-tune 101500 with hw RDS failed"
grep -qx "psn HW-RADIO" "$tmp/acc/rds" || fail "hardware RDS was cleared"
pass "hardware RDS preserved over online lookup"

# 4. Off disables lookup and clears online RDS.
rm -f "$tmp/acc/rds"
run_ctl fm-tune 98300 > /dev/null || fail "fm-tune 98300 failed"
grep -qx "psn Classic 98.3" "$tmp/acc/rds" || fail "expected Classic 98.3 before off"
run_ctl fm-location off > /dev/null || fail "fm-location off failed"
[ ! -e "$tmp/acc/rds" ] || fail "fm-location off did not clear online RDS"
run_ctl fm-tune 95100 > /dev/null || fail "fm-tune 95100 while off failed"
[ ! -e "$tmp/acc/rds" ] || fail "lookup still wrote RDS while off"
pass "fm-location off disables lookup and clears online RDS"

# 5. Offline mode skips lookup without blocking or failing fm-tune.
run_ctl fm-location auto > /dev/null || fail "fm-location auto failed"
(PODIUM_FM_ONLINE_OFFLINE=1 run_ctl fm-tune 95100 > /dev/null) || fail "offline fm-tune failed"
[ ! -e "$tmp/acc/rds" ] || fail "offline fm-tune unexpectedly wrote RDS"
pass "offline mode skips lookup cleanly"

# 6. Location search: matching places come back as rows the picker can show,
# and a query with a space is encoded for the service.
run_ctl fm-location-search london > "$tmp/search.txt" || fail "fm-location-search london failed"
[ "$(wc -l < "$tmp/search.txt" | tr -d ' ')" -eq 2 ] || fail "wrong search row count: $(cat "$tmp/search.txt")"
grep -qx "$(printf 'London, England\tUnited Kingdom\tLondon, England, GB')" "$tmp/search.txt" ||
    fail "search missing the England row: $(cat "$tmp/search.txt")"
grep -qx "$(printf 'London, Ontario\tCanada\tLondon, Ontario, CA')" "$tmp/search.txt" ||
    fail "search missing the Ontario row: $(cat "$tmp/search.txt")"
run_ctl fm-location-search "new york" > "$tmp/search2.txt" || fail "fm-location-search with a space failed"
[ "$(cat "$tmp/search2.txt")" = "$(printf 'New York\tUnited States\tNew York, US')" ] ||
    fail "search with a space mismatch: $(cat "$tmp/search2.txt")"
pass "location search lists matching places and encodes the query"

# 7. A picked place ("City, Region, CC") is stored and read back for the
# station lookup. Toronto, Ontario, CA must resolve to country CA and region
# Ontario: the CBC 98.3 station in Ontario wins over the earlier Classic 98.3
# in England, which would win if only the city were read.
run_ctl fm-location-search toronto > "$tmp/search5.txt" || fail "fm-location-search toronto failed"
grep -qx "$(printf 'Toronto, Ontario\tCanada\tToronto, Ontario, CA')" "$tmp/search5.txt" ||
    fail "search missing the Toronto row: $(cat "$tmp/search5.txt")"
run_ctl fm-location "Toronto, Ontario, CA" > /dev/null || fail "fm-location picked value failed"
rm -f "$tmp/acc/rds"
run_ctl fm-tune 98300 > /dev/null || fail "fm-tune after picking a place failed"
grep -qx "psn CBC 98.3" "$tmp/acc/rds" ||
    fail "picked City, Region, CC did not resolve to region Ontario: $(cat "$tmp/acc/rds" 2>/dev/null)"
pass "a picked City, Region, CC location resolves to country, city and region"

# 8. A place with no matches fails with an error the menu can show, and a
# search without a network does not try the service.
if run_ctl fm-location-search zzzz > "$tmp/search3.txt" 2>&1; then
    fail "an unknown place did not fail"
fi
grep -q "^error" "$tmp/search3.txt" || fail "unknown place gave no error: $(cat "$tmp/search3.txt")"
if (PODIUM_FM_ONLINE_OFFLINE=1 run_ctl fm-location-search london > "$tmp/search4.txt" 2>&1); then
    fail "offline search did not fail"
fi
grep -q "No internet connection" "$tmp/search4.txt" ||
    fail "offline search gave the wrong error: $(cat "$tmp/search4.txt")"
pass "location search reports unknown places and the offline state"

# 9. The pid files name the background workers, so the next tune and a
# power-off stop them. $$ there named the finished podium-radio-ctl call.
# live_pid FILE: print the recorded pid once it is a running process.
live_pid() {
    for _ in $(seq 1 40); do
        p=$(cat "$1" 2>/dev/null) || p=
        [ -n "$p" ] && [ "$p" != "${2:-}" ] && kill -0 "$p" 2>/dev/null && { echo "$p"; return 0; }
        sleep 0.05
    done
    return 1
}
# gone PID: wait up to 2 s for the process to end.
gone() {
    for _ in $(seq 1 40); do
        kill -0 "$1" 2>/dev/null || return 0
        sleep 0.05
    done
    return 1
}
run_ctl fm-location auto > /dev/null || fail "fm-location auto failed"
rm -f "$tmp/fm-geo.tsv" "$tmp/acc/rds"
printf 'pi=1234\nps=\nrt=\n' > "$tmp/fm/rds"
rds_sync=0 geo_path=slow
run_ctl fm-tune 95100 > /dev/null || fail "fm-tune with background workers failed"
hw1=$(live_pid "$tmp/run/fm-rds-hw.pid") || fail "the RDS watcher pid is not a live worker"
bg1=$(live_pid "$tmp/run/fm-rds.pid") || fail "the RDS lookup pid is not a live worker"
run_ctl fm-tune 98300 > /dev/null || fail "second fm-tune failed"
gone "$hw1" || fail "the previous RDS watcher is still running"
gone "$bg1" || fail "the previous RDS lookup is still running"
hw2=$(live_pid "$tmp/run/fm-rds-hw.pid" "$hw1") || fail "no new RDS watcher"
bg2=$(live_pid "$tmp/run/fm-rds.pid" "$bg1") || fail "no new RDS lookup"
run_ctl fm-power off > /dev/null || fail "fm-power off failed"
gone "$hw2" && gone "$bg2" || fail "fm-power off left an RDS worker running"
pass "a new tune and power-off stop the background RDS workers"

echo "test-fm-online-rds: ok"
