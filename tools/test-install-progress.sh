#!/bin/sh
# test-install-progress - the shared install-progress contract
# (docs/INSTALL-PROGRESS.md), checked against this tree's vpod-install-ctl:
#   1. a record carries pct, phase, bytes done/total and an ETA (-1 unknown),
#      with pct clamped and the first two fields unchanged for older hosts;
#   2. a real HTTP download reports growing byte counts, the server's
#      Content-Length as total, and an ETA inside the DOWNLOADING slice;
#   3. without VPOD_PROGRESS_FILE nothing is written.
# VPOD_INSTALL_CTL points the test at another tree's tool; the default is
# this repo's macOS host copy, else the Linux host copy when present.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ctl=${VPOD_INSTALL_CTL:-}
if [ -z "$ctl" ]; then
    for cand in "$here/../platform/macos/vpod-install-ctl" "$here/../platform/linux/vpod-install-ctl"; do
        if [ -f "$cand" ]; then ctl=$cand; break; fi
    done
fi
[ -n "$ctl" ] && [ -f "$ctl" ] || { echo "FAIL no vpod-install-ctl to test"; exit 1; }
tmp=$(mktemp -d /tmp/vpod-install-progress.XXXXXX)
trap 'rm -rf "$tmp"' EXIT INT TERM

CTL="$ctl" TMP="$tmp" python3 - <<'PY'
import http.server
import importlib.machinery
import importlib.util
import os
import socketserver
import threading
import time
from pathlib import Path

ctl_path = os.environ["CTL"]
tmp = Path(os.environ["TMP"])
# Keep the module import off the real host state folder.
os.environ["VPOD_DATA_DIR"] = str(tmp / "data")
os.environ["VPOD_PROGRESS_FILE"] = str(tmp / "progress")

loader = importlib.machinery.SourceFileLoader("vpod_install_ctl", ctl_path)
spec = importlib.util.spec_from_loader(loader.name, loader)
mod = importlib.util.module_from_spec(spec)
loader.exec_module(mod)

pfile = Path(os.environ["VPOD_PROGRESS_FILE"])
records = []
real_progress = mod.progress


def collecting(percent, phase, done=-1, total=-1, eta=-1):
    records.append((percent, phase, done, total, eta))
    real_progress(percent, phase, done, total, eta)


mod.progress = collecting

# 1. Record shape: pct, phase and the byte/eta fields, clamped, atomically.
mod.progress(42, "DOWNLOADING", 1024, 2048, 30)
assert pfile.read_text() == "42\tDOWNLOADING\t1024\t2048\t30\n", pfile.read_text()
mod.progress(250, "INSTALLING")
assert pfile.read_text() == "100\tINSTALLING\t-1\t-1\t-1\n", pfile.read_text()
mod.progress(-4, "INSTALLING")
assert pfile.read_text().startswith("0\tINSTALLING\t")
# A host that only reads the first two fields keeps working.
cols = pfile.read_text().split("\t")
assert cols[0] == "0" and cols[1] == "INSTALLING"

# 3. Without the variable nothing is written.
before = pfile.read_text()
del os.environ["VPOD_PROGRESS_FILE"]
mod.progress(9, "DOWNLOADING", 1, 2, 3)
assert pfile.read_text() == before
os.environ["VPOD_PROGRESS_FILE"] = str(pfile)

# 2. A real download: byte counts grow, total is the Content-Length, an ETA
# exists while data flows, and the percent stays in the DOWNLOADING slice.
payload = b"vPod-install-progress-test\n" * (256 * 1024)  # ~6.8 MB


class SlowHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        for i in range(0, len(payload), 65536):
            self.wfile.write(payload[i:i + 65536])
            self.wfile.flush()
            time.sleep(0.02)

    def log_message(self, *args):
        pass


srv = socketserver.TCPServer(("127.0.0.1", 0), SlowHandler)
port = srv.server_address[1]
threading.Thread(target=srv.serve_forever, daemon=True).start()
try:
    records.clear()
    dst = tmp / "package.zip"
    mod.download_to(f"http://127.0.0.1:{port}/package.zip", dst, 30, "vPod-test/1")
finally:
    srv.shutdown()
    srv.server_close()
assert dst.read_bytes() == payload
dl = [r for r in records if r[1] == "DOWNLOADING"]
assert dl, records
assert len(dl) > 2, dl
assert dl[0][3] == len(payload), dl[0]
mid = dl[len(dl) // 2]
assert 0 < mid[2] < len(payload), mid
pct, phase, done, total, eta = dl[-1]
assert done == len(payload) and total == len(payload), dl[-1]
assert 5 <= pct <= 55, dl[-1]
assert eta >= 0, dl[-1]

print("ok   record shape: pct phase done total eta, clamped, atomic")
print("ok   download carries byte counts, total and an ETA")
print("ok   no VPOD_PROGRESS_FILE: nothing written")
PY

echo "test-install-progress: PASS ($ctl)"
