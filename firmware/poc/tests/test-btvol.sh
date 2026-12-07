#!/bin/sh
# Checks that the player's Bluetooth volume helper asks BlueALSA for the right
# absolute level, on the host, with no headset and no Bluetooth stack.
#
# What it proves: the guest's percentage is scaled onto AVRCP's 0-127 range,
# both channels are written, the PCM object is found under whichever adapter
# the device is on, the PCM is put in software-volume mode before the level is
# written (so the headset does not have to obey AVRCP), "--open" raises the
# headset to full while it is still forwarded and only then switches modes, and
# the three failure shapes stay distinguishable (bad argument, no stream for
# the device, BlueALSA refused). The player shows "volume does nothing" or
# "Bluetooth is quiet" when these are wrong, and there is nothing to hear on a
# build machine, so the arguments are what has to be checked.
#
# gdbus is replaced by a stub that records its arguments, so the test needs no
# D-Bus, no bluealsa daemon and no Bluetooth hardware.
#
# Usage: sh firmware/poc/tests/test-btvol.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

mkdir -p "$tmp/bin"
cat >"$tmp/bin/gdbus" <<'STUB'
#!/bin/sh
echo "$*" >> "$STUB_LOG"
case "$1" in
introspect)
    [ "${FAKE_PCM:-0}" = 1 ] || exit 0
    # The shape bluealsa reports for an open A2DP source PCM: `gdbus
    # introspect -r` names each child node by its full object path.
    echo "node /org/bluealsa {"
    echo "  node /org/bluealsa/hci1 {"
    echo "    node /org/bluealsa/hci1/dev_4C_FE_2E_5D_0A_40 {"
    echo "      node /org/bluealsa/hci1/dev_4C_FE_2E_5D_0A_40/a2dpsrc {"
    echo "        node /org/bluealsa/hci1/dev_4C_FE_2E_5D_0A_40/a2dpsrc/sink {"
    echo "        };"
    echo "      };"
    echo "    };"
    echo "  };"
    echo "};"
    ;;
call)
    [ "${FAKE_REFUSE:-0}" = 1 ] && exit 1
    echo "()"
    ;;
esac
exit 0
STUB
chmod 755 "$tmp/bin/gdbus"
export STUB_LOG="$tmp/log"
export PATH="$tmp/bin:$PATH"
# The stub reports an open A2DP stream unless a case says otherwise.
export FAKE_PCM=1

# run ARGS...: prints the helper's exit status; its output is left in
# $tmp/out for the failure messages.
run() {
    : >"$tmp/log"
    "$poc/podium-btvol" "$@" >"$tmp/out" 2>&1 && rc=0 || rc=$?
    echo "$rc"
}

said() { cat "$tmp/out"; }

# Full volume is the top of AVRCP's scale on both channels.
rc=$(run 4C:FE:2E:5D:0A:40 100)
[ "$rc" = 0 ] || fail "100%: exit $rc ($(said))"
grep -q 'Volume <\[byte 0x7f, byte 0x7f\]>' "$tmp/log" ||
    fail "100% asked for $(tr ' ' '\n' <"$tmp/log" | tail -3 | tr '\n' ' ')"
grep -q '/org/bluealsa/hci1/dev_4C_FE_2E_5D_0A_40/a2dpsrc/sink' "$tmp/log" ||
    fail "100% did not use the device's own PCM path"
pass "100% -> AVRCP 127 on both channels"

# The level must be applied by BlueALSA (software mode), and the mode must be
# switched on before the level is written or the value goes to the headset.
sw=$(grep -n 'SoftVolume true' "$tmp/log" | head -n 1 | cut -d: -f1)
vol=$(grep -n 'Volume <' "$tmp/log" | head -n 1 | cut -d: -f1)
[ -n "$sw" ] || fail "100% did not switch the PCM to software volume"
[ -n "$vol" ] && [ "$sw" -lt "$vol" ] ||
    fail "100% switched to software volume after writing the level"
pass "software volume is on before the level is written"

# --open: forwarded full volume first (the headset's own level is raised),
# then software mode, and never a second AVRCP write.
rc=$(run --open 4C:FE:2E:5D:0A:40)
[ "$rc" = 0 ] || fail "--open: exit $rc ($(said))"
off=$(grep -n 'SoftVolume false' "$tmp/log" | head -n 1 | cut -d: -f1)
full=$(grep -n 'Volume <\[byte 0x7f, byte 0x7f\]>' "$tmp/log" | head -n 1 | cut -d: -f1)
on=$(grep -n 'SoftVolume true' "$tmp/log" | head -n 1 | cut -d: -f1)
[ -n "$off" ] && [ -n "$full" ] && [ -n "$on" ] ||
    fail "--open sent $(tr '\n' '|' <"$tmp/log")"
[ "$off" -lt "$full" ] && [ "$full" -lt "$on" ] ||
    fail "--open order was not native, full, software"
pass "--open raises the headset to full before software mode"

# --open has the same two failure shapes as the level form.
rc=$(FAKE_PCM=0 run --open 4C:FE:2E:5D:0A:40)
[ "$rc" = 2 ] || fail "--open with no stream: exit $rc, want 2 ($(said))"
rc=$(FAKE_REFUSE=1 run --open 4C:FE:2E:5D:0A:40)
[ "$rc" = 3 ] || fail "--open refused: exit $rc, want 3 ($(said))"
rc=$(run --open 4C:FE:2E:5D:0A:40 50)
[ "$rc" = 0 ] || fail "--open with an extra word: exit $rc ($(said))"
rc=$(run --open not-an-address)
[ "$rc" = 1 ] || fail "--open bad address: exit $rc, want 1"
pass "--open failures are distinguishable"

# Half of the scale is 63 (50 * 127 / 100), on whichever adapter is in use.
rc=$(run 4C:FE:2E:5D:0A:40 50)
[ "$rc" = 0 ] || fail "50%: exit $rc ($(said))"
grep -q 'Volume <\[byte 0x3f, byte 0x3f\]>' "$tmp/log" ||
    fail "50% asked for $(tr ' ' '\n' <"$tmp/log" | tail -3 | tr '\n' ' ')"
pass "50% -> AVRCP 63"

# Zero is silence, not a refused change.
rc=$(run 4C:FE:2E:5D:0A:40 0)
[ "$rc" = 0 ] || fail "0%: exit $rc ($(said))"
grep -q 'Volume <\[byte 0x00, byte 0x00\]>' "$tmp/log" || fail "0% was not written"
pass "0% -> AVRCP 0"

# A lowercase address still finds the node (BlueZ upper-cases it).
rc=$(run 4c:fe:2e:5d:0a:40 50)
[ "$rc" = 0 ] || fail "lowercase address: exit $rc ($(said))"
pass "lowercase address finds the same PCM"

# Nothing playing: reported as its own failure, and nothing is written.
rc=$(FAKE_PCM=0 run 4C:FE:2E:5D:0A:40 50)
[ "$rc" = 2 ] || fail "no stream: exit $rc, want 2 ($(said))"
grep -q 'Properties.Set' "$tmp/log" && fail "no stream: a Set was still sent"
pass "no stream -> exit 2, no write"

# A refused write is distinguishable from a missing stream.
rc=$(FAKE_REFUSE=1 run 4C:FE:2E:5D:0A:40 50)
[ "$rc" = 3 ] || fail "refused: exit $rc, want 3 ($(said))"
pass "refused -> exit 3"

# A malformed request never reaches D-Bus.
rc=$(run not-an-address 50)
[ "$rc" = 1 ] || fail "bad address: exit $rc, want 1"
rc=$(run 4C:FE:2E:5D:0A:40 120)
[ "$rc" = 1 ] || fail "percentage above 100: exit $rc, want 1"
rc=$(run 4C:FE:2E:5D:0A:40 loud)
[ "$rc" = 1 ] || fail "non-numeric percentage: exit $rc, want 1"
pass "bad arguments -> exit 1"

echo "test-btvol: ok"
