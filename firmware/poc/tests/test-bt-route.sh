#!/bin/sh
# Bluetooth audio route switching (podium-radio-ctl bt-route-sync):
# a headset that connects becomes the output; disconnect returns to the Y2.
# A manual output choice stays while the same headset remains connected.
set -eu
here=$(CDPATH= cd -- "$(dirname "$0")/../.." && pwd)
ctl="$here/poc/podium-radio-ctl"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-bt-route.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/bin" "$tmp/config" "$tmp/state"
cat > "$tmp/bin/timeout" <<'SH'
#!/bin/sh
shift
exec "$@"
SH
cat > "$tmp/bin/bluetoothctl" <<'SH'
#!/bin/sh
case "$1" in
devices)
    [ -f "$FAKE_BT_DIR/devices_fail" ] && exit 1
    while IFS= read -r addr; do
        [ -n "$addr" ] || continue
        case "$addr" in
        AA:AA:AA:AA:AA:AA) echo "Device $addr Headphones" ;;
        BB:BB:BB:BB:BB:BB) echo "Device $addr Speaker" ;;
        11:11:11:11:11:11) echo "Device $addr Keyboard" ;;
        esac
    done < "$FAKE_BT_DIR/connected"
    ;;
info)
    [ -f "$FAKE_BT_DIR/info_fail" ] && exit 1
    case "$2" in
    AA:AA:AA:AA:AA:AA|BB:BB:BB:BB:BB:BB)
        echo "Device $2"
        echo "Icon: audio-headphones"
        echo "UUID: Audio Sink (0000110b-0000-1000-8000-00805f9b34fb)" ;;
    11:11:11:11:11:11)
        echo "Device $2"
        echo "Icon: input-keyboard" ;;
    esac
    ;;
esac
SH
cat > "$tmp/bin/arecord" <<'SH'
#!/bin/sh
exit 1
SH
chmod +x "$tmp/bin/timeout" "$tmp/bin/bluetoothctl" "$tmp/bin/arecord"
FAKE_BT_DIR="$tmp"; export FAKE_BT_DIR
BT_ROUTE_STATE="$tmp/state/bt-route"
export BT_ROUTE_STATE
PODIUM_BT_ROUTE_STATE="$BT_ROUTE_STATE"
PODIUM_BT_PREF="$tmp/pref"
PODIUM_CONFIG_ROOT="$tmp/config"
PODIUM_BT_ROUTE_PID="$tmp/watch.pid"
PODIUM_BT_ROUTE_INTERVAL=1
export PODIUM_BT_ROUTE_STATE PODIUM_BT_PREF PODIUM_CONFIG_ROOT PODIUM_BT_ROUTE_PID
unset PODIUM_CONFIG_DIR || :
export PATH="$tmp/bin:$PATH"

sync() {
    env -u PODIUM_CONFIG_DIR PODIUM_MODE="${mode:-reprise}" \
        PODIUM_CONFIG_ROOT="$PODIUM_CONFIG_ROOT" PODIUM_BT_ROUTE_STATE="$BT_ROUTE_STATE" \
        PODIUM_BT_PREF="$PODIUM_BT_PREF" PATH="$PATH" \
        sh "$ctl" bt-route-sync >/dev/null
}
expect_route() {
    got=$(cat "$1" 2>/dev/null || :)
    [ "$got" = "$2" ] || { echo "FAIL route: got '$got' want '$2'"; exit 1; }
}

# 1. Connect headphones: audio goes to them in the ipod (RepriseOS) folder.
: > "$tmp/connected"
echo AA:AA:AA:AA:AA:AA > "$tmp/connected"
sync
expect_route "$tmp/config/ipod/audio-route" "bluealsa:DEV=AA:AA:AA:AA:AA:AA,PROFILE=a2dp"

# 2. Disconnect clears the Bluetooth route back to the Y2.
: > "$tmp/connected"
sync
[ ! -e "$tmp/config/ipod/audio-route" ] || { echo "FAIL route not cleared"; exit 1; }

# 3. Reconnect routes again.
echo AA:AA:AA:AA:AA:AA > "$tmp/connected"
sync
expect_route "$tmp/config/ipod/audio-route" "bluealsa:DEV=AA:AA:AA:AA:AA:AA,PROFILE=a2dp"

# 4. Manual Speaker choice is left alone while that headset stays connected,
#    and also after it disconnects.
printf 'speaker\n' > "$tmp/config/ipod/audio-route"
sync
expect_route "$tmp/config/ipod/audio-route" "speaker"
: > "$tmp/connected"
sync
expect_route "$tmp/config/ipod/audio-route" "speaker"
rm -f "$tmp/config/ipod/audio-route"

# 5. A connected keyboard is not an audio sink and does not take the route.
: > "$tmp/connected"
sync
echo 11:11:11:11:11:11 > "$tmp/connected"
sync
[ ! -e "$tmp/config/ipod/audio-route" ] || { echo "FAIL keyboard routed"; exit 1; }

# 6. Preferred audio headset wins when two audio devices are connected.
printf 'AA:AA:AA:AA:AA:AA\n' > "$tmp/pref"
printf 'AA:AA:AA:AA:AA:AA\nBB:BB:BB:BB:BB:BB\n' > "$tmp/connected"
sync
expect_route "$tmp/config/ipod/audio-route" "bluealsa:DEV=AA:AA:AA:AA:AA:AA,PROFILE=a2dp"

# 7. Switching fork while connected routes in the new fork's folder.
printf 'BB:BB:BB:BB:BB:BB\n' > "$tmp/pref"
mode=rockbox sync
expect_route "$tmp/config/rockbox/audio-route" "bluealsa:DEV=BB:BB:BB:BB:BB:BB,PROFILE=a2dp"

# 8. A manual output choice in another fork is not overwritten.
mkdir -p "$tmp/config/reborn"
printf 'speaker\n' > "$tmp/config/reborn/audio-route"
mode=reborn sync
expect_route "$tmp/config/reborn/audio-route" "speaker"

# 9. Disconnect clears the Bluetooth route in the other fork and leaves the
#    manual choice.
: > "$tmp/connected"
sync
expect_route "$tmp/config/ipod/audio-route" ""
expect_route "$tmp/config/rockbox/audio-route" ""
expect_route "$tmp/config/reborn/audio-route" "speaker"

# 9b. A stale state file with a literal backslash-t is ignored, so it does
#     not clear another fork's route when no headset is connected.
: > "$tmp/connected"
mkdir -p "$tmp/config/ipod"
printf 'golden\n' > "$tmp/config/ipod/audio-route"
printf 'AA:AA:AA:AA:AA:AA\\t%s\n' "$tmp/config/ipod" > "$BT_ROUTE_STATE"
sync
expect_route "$tmp/config/ipod/audio-route" "golden"
rm -f "$tmp/config/ipod/audio-route" "$BT_ROUTE_STATE"

# 8b. Bluetooth off in the radio daemon skips BlueZ and does not route.
echo AA:AA:AA:AA:AA:AA > "$tmp/connected"
printf '0\n' > "$tmp/enabled"
env -u PODIUM_CONFIG_DIR PODIUM_MODE=reprise PODIUM_CONFIG_ROOT="$PODIUM_CONFIG_ROOT" \
    PODIUM_BT_ROUTE_STATE="$BT_ROUTE_STATE" \
    PODIUM_BT_PREF="$PODIUM_BT_PREF" PODIUM_BT_ENABLED_FILE="$tmp/enabled" PATH="$PATH" \
    sh "$ctl" bt-route-sync >/dev/null
[ ! -e "$tmp/config/ipod/audio-route" ] || { echo "FAIL routed while Bluetooth off"; exit 1; }
printf '1\n' > "$tmp/enabled"
env -u PODIUM_CONFIG_DIR PODIUM_MODE=reprise PODIUM_CONFIG_ROOT="$PODIUM_CONFIG_ROOT" \
    PODIUM_BT_ROUTE_STATE="$BT_ROUTE_STATE" PODIUM_BT_PREF="$PODIUM_BT_PREF" \
    PODIUM_BT_ENABLED_FILE="$tmp/enabled" PATH="$PATH" \
    sh "$ctl" bt-route-sync >/dev/null
expect_route "$tmp/config/ipod/audio-route" "bluealsa:DEV=AA:AA:AA:AA:AA:AA,PROFILE=a2dp"

# 9c. A failed BlueZ query is not a disconnect: keep the routed headset.
: > "$tmp/devices_fail"
sync
expect_route "$tmp/config/ipod/audio-route" "bluealsa:DEV=AA:AA:AA:AA:AA:AA,PROFILE=a2dp"
rm -f "$tmp/devices_fail"
: > "$tmp/info_fail"
sync
expect_route "$tmp/config/ipod/audio-route" "bluealsa:DEV=AA:AA:AA:AA:AA:AA,PROFILE=a2dp"
rm -f "$tmp/info_fail"
# Once BlueZ confirms the list is empty, the route is cleared.
: > "$tmp/connected"
sync
expect_route "$tmp/config/ipod/audio-route" ""

# 10. Watch loop starts, follows a connect, and stops on signal.
rm -f "$BT_ROUTE_STATE" "$tmp/config/ipod/audio-route"
echo AA:AA:AA:AA:AA:AA > "$tmp/connected"
env -u PODIUM_CONFIG_DIR PODIUM_MODE=reprise PODIUM_CONFIG_ROOT="$PODIUM_CONFIG_ROOT" \
    PODIUM_BT_ROUTE_STATE="$BT_ROUTE_STATE" PODIUM_BT_PREF="$PODIUM_BT_PREF" \
    PODIUM_BT_ROUTE_PID="$PODIUM_BT_ROUTE_PID" PODIUM_BT_ROUTE_INTERVAL=1 PATH="$PATH" \
    sh "$ctl" bt-route-watch >/dev/null 2>&1 &
wpid=$!
i=0
while [ "$i" -lt 20 ]; do
    [ -f "$tmp/config/ipod/audio-route" ] && break
    sleep 0.2
    i=$((i + 1))
done
kill "$wpid" 2>/dev/null || :
wait "$wpid" 2>/dev/null || :
expect_route "$tmp/config/ipod/audio-route" "bluealsa:DEV=AA:AA:AA:AA:AA:AA,PROFILE=a2dp"
echo "test-bt-route: PASS"
