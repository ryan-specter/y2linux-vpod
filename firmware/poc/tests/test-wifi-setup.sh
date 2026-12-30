#!/bin/sh
# Host test for onboarding's Wi-Fi step: `podium-radio wifi-setup`.
#
# The contract (podium-radio.c wifi_setup_page): OK on onboarding's Wi-Fi
# prompt lands on a list of networks with the radio already on, and a
# connection shows Connected and waits for Select, then exits 0 so setup
# moves to its next step. Menu ends it with exit 1 ("set up later"). It never
# switches the radio off. A player that is already connected still shows
# Connected and waits for Select.
#
# A stand-in for podium-radio-ctl keeps a tiny radio state in a file: OFF until
# "wifi-power on", a two-network scan, and COMPLETED with an address after a
# join. Keys are scripted through PODIUM_RADIO_KEYS (s select, r finish text,
# d down, b/end Back) and frames land in PODIUM_RADIO_TEST, so no panel,
# radio or input device is needed. Runs on Linux (the page uses linux/input.h).
set -eu
# 32-bit ARMv7 hosts (the Y1/Y2): build with the product runner's Cortex-A7
# NEON/VFPv4 flags; tests also use 64-bit file offsets like the product build.
arm_flags=""
case $(uname -m) in
    armv7*|armv8l) arm_flags="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm" ;;
esac
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM
fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "ok: $*"; }

cc $arm_flags -O2 -Wall -Wextra -Werror -D_FILE_OFFSET_BITS=64 -I"$poc" \
    -o "$tmp/podium-radio" "$poc/podium-radio.c" -lm -lpthread ||
    fail "podium-radio does not build on the host"

cat > "$tmp/ctl" <<'EOF'
#!/bin/sh
st="$PODIUM_TEST_STATE"
printf '%s\n' "$*" >> "$PODIUM_TEST_LOG"
case "$1" in
wifi-state)
    cat "$st" 2>/dev/null || printf 'OFF\t\t\n' ;;
wifi-power)
    [ "$2" = on ] && printf 'DISCONNECTED\t\t\n' > "$st"
    [ "$2" = off ] && printf 'OFF\t\t\n' > "$st"
    echo ok ;;
wifi-scan)
    case "$(cut -f1 "$st" 2>/dev/null)" in ''|OFF) echo "Wi-Fi is off"; exit 1 ;; esac
    printf 'aa:bb\t-40\t1\tHome\nbb:cc\t-60\t0\tCafe\n' ;;
wifi-saved) : ;;
wifi-join)
    IFS= read -r psk || psk=
    printf 'join %s pwlen %d\n' "$2" "${#psk}" >> "$PODIUM_TEST_LOG"
    printf 'COMPLETED\t%s\t192.168.1.50\n' "$2" > "$st"
    echo ok ;;
*) echo ok ;;
esac
EOF
chmod 755 "$tmp/ctl"

# run KEYS NAME [STATE]: the page's exit status is printed, never fatal here.
run() {
    mkdir -p "$tmp/ui-$2"
    : > "$tmp/log-$2"
    if [ -n "${3:-}" ]; then printf '%b' "$3" > "$tmp/state-$2"; else rm -f "$tmp/state-$2"; fi
    set +e
    PODIUM_RADIO_TEST="$tmp/ui-$2" PODIUM_RADIO_CTL="$tmp/ctl" PODIUM_RADIO_KEYS="$1" \
        PODIUM_TEST_LOG="$tmp/log-$2" PODIUM_TEST_STATE="$tmp/state-$2" \
        "$tmp/podium-radio" wifi-setup
    echo $? > "$tmp/rc-$2"
    set -e
}

# 1. Radio off, open network: the radio is switched on before the scan, the
#    first list is drawn without a key, one Select joins, and the page ends 0.
run "ds" open
[ "$(cat "$tmp/rc-open")" = 0 ] || fail "joining an open network did not end the page with 0"
on=$(grep -n '^wifi-power on$' "$tmp/log-open" | head -n1 | cut -d: -f1)
scan=$(grep -n '^wifi-scan$' "$tmp/log-open" | head -n1 | cut -d: -f1)
[ -n "$on" ] || fail "the page never switched the radio on"
[ -n "$scan" ] && [ "$on" -lt "$scan" ] || fail "the scan did not follow power-on"
grep -qx 'join Cafe pwlen 0' "$tmp/log-open" || fail "the open network was not joined"
grep -q '^wifi-power off' "$tmp/log-open" && fail "the setup page switched the radio off"
[ "$(ls "$tmp/ui-open" | wc -l)" -ge 2 ] || fail "the page drew no network list"
pass "radio on, networks listed, open network joins and ends the step"

# 2. A locked network: Select opens it, nine Selects type nine characters,
#    Menu/Back dismisses the keyboard and shows the Connect / Change Password /
#    Back to List toolbar (Connect first), the key goes to the ctl on stdin
#    (never argv), and the connection ends the page.
run "ssssssssssbs" locked
[ "$(cat "$tmp/rc-locked")" = 0 ] || fail "joining a locked network did not end the page with 0"
grep -qx 'join Home pwlen 9' "$tmp/log-locked" ||
    { cat "$tmp/log-locked" >&2; fail "the locked network was not joined with its password"; }
pass "locked network asks for the password and ends the step"

# Next types a space on a text field, and Menu/Back then shows the toolbar.
run "ssssssssssrbs" nextspace
[ "$(cat "$tmp/rc-nextspace")" = 0 ] || fail "typing a space with Next then connecting did not end the page with 0"
grep -qx 'join Home pwlen 10' "$tmp/log-nextspace" ||
    { cat "$tmp/log-nextspace" >&2; fail "Next did not type a space on the password field"; }
pass "Next types a space on the Wi-Fi password keyboard"

# The confirm tray: Change Password reopens the keyboard with the text kept,
# and Connect then joins it.
run "ssssssssssbusbs" changed
[ "$(cat "$tmp/rc-changed")" = 0 ] || fail "changing the password then connecting did not end the page with 0"
grep -qx 'join Home pwlen 9' "$tmp/log-changed" ||
    { cat "$tmp/log-changed" >&2; fail "Change Password lost the typed password"; }
pass "Change Password keeps the text and Connect joins"

# Back to List joins nothing and returns to the network list.
run "ssssssssssbuus" back
[ "$(cat "$tmp/rc-back")" = 1 ] || fail "Back to List did not return to the list"
[ "$(grep -c '^join ' "$tmp/log-back")" = 0 ] || fail "Back to List joined a network"
pass "Back to List returns to the network list without joining"

# Menu/Back on an empty password field goes straight back to the network list.
run "sb" empty
[ "$(cat "$tmp/rc-empty")" = 1 ] || fail "an empty password did not return to the list"
[ "$(grep -c '^join ' "$tmp/log-empty")" = 0 ] || fail "an empty password joined a network"
pass "an empty password returns to the network list"

# 3. Menu at once: "set up later" is exit 1, and the radio stays on.
run "" later
[ "$(cat "$tmp/rc-later")" = 1 ] || fail "Menu did not end the page with 1"
grep -qx 'wifi-power on' "$tmp/log-later" || fail "the radio was not on for the list"
grep -q '^wifi-join' "$tmp/log-later" && fail "a network was joined without a Select"
pass "Menu sets Wi-Fi up later and leaves the radio on"

# 4. Already connected: straight through with 0, no power switch, no scan.
run "" joined 'COMPLETED\tHome\t192.168.1.9\n'
[ "$(cat "$tmp/rc-joined")" = 0 ] || fail "an already connected player did not pass through"
grep -q '^wifi-power\|^wifi-scan' "$tmp/log-joined" &&
    fail "a connected player was switched or scanned"
pass "an already connected player passes straight through"

# Settings Wi-Fi join and Bluetooth Connected show the RepriseOS result
# dialog: a Connected heading and name behind an OK button.
grep -q 'result_dialog("Wi-Fi", IR_SYM_WIFI, "Connected"' "$poc/podium-radio.c" ||
    fail "Settings Wi-Fi join does not show the Connected result dialog"
grep -q 'result_dialog("Bluetooth", IR_SYM_DONE, ok_heading' "$poc/podium-radio.c" ||
    fail "Bluetooth connect does not show the Connected result dialog"
grep -n 'message(IR_SYM_WIFI, "Wi-Fi", "Connected", 2000)' "$poc/podium-radio.c" &&
    fail "Settings Wi-Fi join still auto-dismisses Connected"
grep -n 'Music now plays through this device.", 2500' "$poc/podium-radio.c" &&
    fail "Bluetooth Connected still auto-dismisses"

# Waiting pages drain leftover keys. YouTube Music and Get More name Select.
grep -q 'Leftover Select from the last page' "$poc/podium-radio.c" ||
    fail "a waiting message does not drain leftover keys"
grep -q 'You need it for YouTube Music. Choose a network to continue.\\n\\nPress {OK} to continue' "$poc/podium-radio.c" ||
    fail "YouTube Music Connect to Wi-Fi does not tell the owner to press Select"
grep -q 'You need it to download from Get More.\\n\\nPress {OK} to continue' "$poc/podium-radio.c" ||
    fail "Get More Connect to Wi-Fi does not tell the owner to press Select"
grep -n 'Choose a network to continue.", 3500' "$poc/podium-radio.c" &&
    fail "YouTube Music Connect to Wi-Fi still auto-dismisses"
grep -n 'download from Get More.", 3500' "$poc/podium-radio.c" &&
    fail "Get More Connect to Wi-Fi still auto-dismisses"
grep -q 'add(it, &n, 0, 0, NULL, "No networks found")' "$poc/podium-radio.c" ||
    fail "No networks found should stay a short list row"

echo "test-wifi-setup: PASS"
