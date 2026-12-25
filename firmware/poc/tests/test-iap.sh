#!/bin/sh
# podium-iap: the accessory frame validator and the UART relay.
#
# Builds the bridge, runs its self test, then starts it for real and checks
# that bytes cross both ways between the guest's PTY and the accessory side
# unchanged, and that the frame counters see exactly the frames that were
# sent. The relay is what an adapted cable talks to, so a byte that arrives
# changed here would be a corrupted accessory message on a real dock.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
pid=
cleanup() {
    [ -n "$pid" ] && kill "$pid" 2>/dev/null || :
    [ -n "$pid" ] && wait "$pid" 2>/dev/null || :
    rm -rf "$tmp"
}
trap cleanup EXIT INT TERM

cc -std=gnu99 -Wall -Wextra -O1 -o "$tmp/podium-iap" "$root/podium-iap.c"

# The frame format's own checks: lengths, checksum, split reads, resync.
"$tmp/podium-iap" --selftest

export PODIUM_UART_PATH="$tmp/uart-path"
export PODIUM_IAP_STATS="$tmp/stats"
"$tmp/podium-iap" --listen 0 --path "$tmp/uart-path" --ready "$tmp/port" \
    --verbose 2>"$tmp/log" &
pid=$!

i=0
while [ ! -s "$tmp/port" ] && [ "$i" -lt 50 ]; do
    i=$((i + 1))
    sleep 0.1
done
if [ ! -s "$tmp/port" ]; then
    echo "test-iap: the bridge did not publish its endpoint"
    cat "$tmp/log"
    exit 1
fi
if [ ! -s "$tmp/uart-path" ]; then
    echo "test-iap: the bridge did not publish the guest's UART"
    cat "$tmp/log"
    exit 1
fi

python3 - "$(cat "$tmp/port")" "$(cat "$tmp/uart-path")" <<'PY'
import os, socket, sys, time, tty

port = int(sys.argv[1])
slave = sys.argv[2]

def frame(mode, cmd, params=b""):
    body = bytes([mode, cmd]) + params
    n = len(body)
    chk = (0x100 - (sum(bytes([n]) + body) & 0xFF)) & 0xFF
    return b"\xff\x55" + bytes([n]) + body + bytes([chk])

a = frame(0x00, 0x01, b"\x01\x02\x03")
b = frame(0x04, 0x02)

uart = os.open(slave, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
# On BSD/macOS the PTY slave resets to canonical mode on open, swallowing
# 0x04 (EOT); configure raw mode on the slave like any serial peer must.
tty.setraw(uart)
s = socket.create_connection(("127.0.0.1", port), timeout=5)

def read_n(fd, n, deadline=5.0):
    out = b""
    end = time.time() + deadline
    while len(out) < n and time.time() < end:
        try:
            chunk = os.read(fd, n - len(out)) if fd is uart else s.recv(n - len(out))
        except BlockingIOError:
            time.sleep(0.01)
            continue
        except OSError:
            time.sleep(0.01)
            continue
        if chunk:
            out += chunk
        else:
            time.sleep(0.01)
    return out

# Guest to accessory, byte for byte.
os.write(uart, a)
got = read_n(s, len(a))
assert got == a, "guest->accessory changed: %r != %r" % (got, a)

# Accessory to guest, byte for byte.
s.sendall(b)
got = read_n(uart, len(b))
assert got == b, "accessory->guest changed: %r != %r" % (got, b)

# Both were complete frames, so neither side counted a bad one.
time.sleep(0.2)
PY

kill "$pid" 2>/dev/null || :
wait "$pid" 2>/dev/null || :
pid=

if [ ! -s "$tmp/stats" ]; then
    echo "test-iap: the bridge wrote no frame counters"
    cat "$tmp/log"
    exit 1
fi
cat "$tmp/stats"

grep -qx 'guest 1 0' "$tmp/stats" || { echo "test-iap: the guest's frame was not counted"; exit 1; }
grep -qx 'accessory 1 0' "$tmp/stats" || { echo "test-iap: the accessory's frame was not counted"; exit 1; }
[ ! -e "$tmp/uart-path" ] || { echo "test-iap: uart-path left behind after exit"; exit 1; }

# --device mode must also remove uart-path on clean exit.
"$tmp/podium-iap" --device /dev/null --path "$tmp/uart-dev-path" \
    --ready "$tmp/dev-ready" 2>"$tmp/dev-log" &
pid=$!
i=0
while [ ! -s "$tmp/uart-dev-path" ] && [ "$i" -lt 50 ]; do
    i=$((i + 1))
    sleep 0.05
done
[ -s "$tmp/uart-dev-path" ] || { echo "test-iap: --device did not publish uart-dev-path"; exit 1; }
kill "$pid" 2>/dev/null || :
wait "$pid" 2>/dev/null || :
pid=
[ ! -e "$tmp/uart-dev-path" ] || { echo "test-iap: --device left uart-dev-path behind after exit"; exit 1; }

echo "test-iap: ok"
