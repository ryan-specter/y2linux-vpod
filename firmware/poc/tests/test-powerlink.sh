#!/bin/sh
# podium-powerlink: wifi_ssh_guest keeps Wi-Fi up on guest idle; without it,
# an idle guest still sleeps Wi-Fi as a hardware iPod would.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
script="$here/../podium-powerlink"
tmp=$(mktemp -d)
pid=
trap 'kill "$pid" 2>/dev/null || :; rm -rf "$tmp"' EXIT

mkdir -p "$tmp/bin"
# A guest is running, and Wi-Fi is up even when the host has no wlan0.
cat > "$tmp/bin/pidof" <<'EOF'
#!/bin/sh
case "${1:-}" in
runner-y2|wpa_supplicant) exit 0 ;;
esac
exit 1
EOF
chmod 755 "$tmp/bin/pidof"
# No Bluetooth adapter or connected device is part of a hermetic test; a real
# hci0 link on the build host is a radio guard, not the case under test.
cat > "$tmp/bin/bluetoothctl" <<'EOF'
#!/bin/sh
exit 1
EOF
chmod 755 "$tmp/bin/bluetoothctl"
mkdir -p "$tmp/bt"

cat > "$tmp/y2-radio" <<'EOF'
#!/bin/sh
printf '%s %s\n' "$1" "$2" >> "$PODIUM_TEST_RADIO_LOG"
EOF
chmod 755 "$tmp/y2-radio"
: > "$tmp/radio.log"
echo idle > "$tmp/power"
: > "$tmp/tcp"
: > "$tmp/tcp6"

run() { # $1 = yes|card|no (switch location), $2 = on|off|protected (expected)
    rm -f "$tmp/flag" "$tmp/cardflag" "$tmp/diskflag" "$tmp/pid"
    case "$1" in
    yes) : > "$tmp/flag" ;;
    card) : > "$tmp/cardflag" ;;
    disk) : > "$tmp/diskflag" ;;
    esac
    : > "$tmp/radio.log"
    rm -f "$tmp/log"
    PATH="$tmp/bin:$PATH" \
    PODIUM_POWERLINK_STATE="$tmp/power" \
    PODIUM_POWERLINK_OFF="$tmp/off" \
    PODIUM_POWERLINK_LOG="$tmp/log" \
    PODIUM_POWERLINK_PID="$tmp/pid" \
    PODIUM_POWERLINK_POLL=0.2 \
    PODIUM_POWERLINK_TCP="$tmp/tcp" \
    PODIUM_POWERLINK_TCP6="$tmp/tcp6" \
    PODIUM_WIFI_GUEST_FLAG="$tmp/flag" \
    PODIUM_WIFI_GUEST_CARD="$tmp/cardflag" \
    PODIUM_WIFI_GUEST_DISK="$tmp/diskflag" \
    PODIUM_Y2RADIO="$tmp/y2-radio" \
    PODIUM_BT_SYSFS="$tmp/bt" \
    PODIUM_TEST_RADIO_LOG="$tmp/radio.log" \
    "$script" &
    pid=$!
    sleep 1
    kill "$pid" 2>/dev/null || :
    wait "$pid" 2>/dev/null || :
    pid=

    case "$2" in
    on)
        grep -q "Wi-Fi kept up" "$tmp/log" ||
            { echo "FAIL switch on: no keep-up entry"; cat "$tmp/log"; exit 1; }
        if grep -q "^wifi off" "$tmp/radio.log"; then
            echo "FAIL switch on: Wi-Fi was powered off"
            cat "$tmp/radio.log"
            exit 1
        fi
        ;;
    off)
        grep -q "^wifi off" "$tmp/radio.log" ||
            { echo "FAIL switch off: Wi-Fi did not sleep"; cat "$tmp/log" "$tmp/radio.log"; exit 1; }
        ;;
    protected)
        # A connected Bluetooth device owns the radios: no sleep and no
        # keep-up decision, whatever the switch says.
        if grep -q "^wifi off" "$tmp/radio.log"; then
            echo "FAIL BT guard: Wi-Fi was powered off while a device was connected"
            cat "$tmp/radio.log"
            exit 1
        fi
        if [ -f "$tmp/log" ] && grep -q "Wi-Fi kept up" "$tmp/log"; then
            echo "FAIL BT guard: the keep-up path ran despite a connected device"
            cat "$tmp/log"
            exit 1
        fi
        ;;
    esac
}

run yes on
run card on
run disk on
run no off
mkdir -p "$tmp/bt/hci0" && : > "$tmp/bt/hci0/hci0:1"
run no protected
rm -rf "$tmp/bt/hci0"
echo "powerlink wifi guest: 5 cases pass"
