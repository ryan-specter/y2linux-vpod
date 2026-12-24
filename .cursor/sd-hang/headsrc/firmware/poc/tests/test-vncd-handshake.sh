#!/bin/sh
# test-vncd-handshake.sh: a stray connection to the VNC port must never stop
# the player. iridium-vncd starts the desktop (and stops the guest) only for a
# client that answers the RFB greeting with its own RFB version.
#
# Cases, all against a real iridium-vncd on loopback ports:
#   1. connect and close at once (a port scan): no desktop request
#   2. a client that answers the greeting with something else: no request
#   3. a VNC viewer: the desktop is requested, the viewer sees one greeting,
#      and its version and later bytes reach x11vnc (a fake on --target)
#   4. x11vnc already running: proxied straight through, no request
# Needs Linux (accept4) with gcc and python3; run it in the vpod-arm image.
set -eu

here=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d)
trap 'kill "$vncd" 2>/dev/null || :; rm -rf "$T"' EXIT INT TERM

gcc -O2 -Wall -Wextra -Werror -o "$T/vncd" "$here/iridium-vncd.c"
mkdir -p "$T/state" "$T/run"
"$T/vncd" --listen 15900 --target 15901 --state "$T/state" --run "$T/run" \
    --next-mode "$T/next-mode" --conduit-pid "$T/none.pid" --no-stop-guest &
vncd=$!
sleep 0.3

python3 - "$T" <<'EOF'
import os, socket, sys, threading, time
T = sys.argv[1]
NEXT, OND = f"{T}/next-mode", f"{T}/run/vnc-ondemand"

def requested():
    return os.path.exists(NEXT) or os.path.exists(OND)

def clear():
    for p in (NEXT, OND):
        if os.path.exists(p):
            os.unlink(p)

def recv_n(s, n, timeout=5):
    s.settimeout(timeout)
    out = b""
    while len(out) < n:
        b = s.recv(n - len(out))
        if not b:
            break
        out += b
    return out

def fail(msg):
    print("FAIL:", msg)
    sys.exit(1)

# 1. a port scan: connect, close
s = socket.create_connection(("127.0.0.1", 15900)); s.close()
time.sleep(0.5)
if requested(): fail("a bare connect requested the desktop")

# 2. a client that is not a VNC viewer
s = socket.create_connection(("127.0.0.1", 15900))
if recv_n(s, 12) != b"RFB 003.008\n": fail("no RFB greeting")
s.sendall(b"GET / HTTP/1.0\r\n\r\n")
time.sleep(0.5)
try:
    still_open = recv_n(s, 1, 2) != b""
except ConnectionResetError:            # closed with our extra bytes unread
    still_open = False
if still_open: fail("a non-VNC client was kept open")
s.close()
if requested(): fail("a non-VNC client requested the desktop")

# 3. a VNC viewer; the fake x11vnc appears once the desktop is requested
seen = {}
def fake_x11vnc(ready):
    l = socket.socket(); l.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    l.bind(("127.0.0.1", 15901)); l.listen(1); ready.set()
    c, _ = l.accept()
    c.sendall(b"RFB 003.008\n")
    seen["version"] = recv_n(c, 12)
    c.sendall(b"\x01\x01")              # one security type: None
    seen["choice"] = recv_n(c, 1)
    c.close(); l.close()

s = socket.create_connection(("127.0.0.1", 15900))
if recv_n(s, 12) != b"RFB 003.008\n": fail("no RFB greeting for the viewer")
s.sendall(b"RFB 003.008\n")
for _ in range(40):
    if requested(): break
    time.sleep(0.05)
if not requested(): fail("a viewer did not request the desktop")
if open(NEXT).read() != "desktop-vnc\n": fail("next-mode is not desktop-vnc")
ready = threading.Event()
t = threading.Thread(target=fake_x11vnc, args=(ready,)); t.start(); ready.wait()
if recv_n(s, 2) != b"\x01\x01": fail("the viewer did not get x11vnc's security types after one greeting")
s.sendall(b"\x01")
t.join(5)
s.close()
if seen.get("version") != b"RFB 003.008\n": fail(f"x11vnc got version {seen.get('version')!r}")
if seen.get("choice") != b"\x01": fail("the viewer's bytes did not reach x11vnc")
clear()

# 4. x11vnc already listening: straight through, nothing requested
l = socket.socket(); l.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
l.bind(("127.0.0.1", 15901)); l.listen(1)
def serve():
    c, _ = l.accept(); c.sendall(b"RFB 003.008\n"); time.sleep(0.3); c.close()
t = threading.Thread(target=serve); t.start()
s = socket.create_connection(("127.0.0.1", 15900))
if recv_n(s, 12) != b"RFB 003.008\n": fail("no greeting through a running x11vnc")
s.close(); t.join(5); l.close()
if requested(): fail("a running x11vnc still requested the desktop")
print("test-vncd-handshake: PASS (scan, non-VNC, viewer, running x11vnc)")
EOF
