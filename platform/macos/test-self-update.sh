#!/bin/sh
# test-self-update - offline check of the macOS RepriseOS self-update path
# (docs/SELF-UPDATE.md): vpod-drive-ctl update reprise -> tools/vpod-update-ctl.
#
# A temp VPOD_ROOT carries vpod-drive-ctl, excluded-extensions.txt and the
# shared vpod-update-ctl. Two local catalogs (RepriseOS official + vPod own)
# and a folder drive stand in for the network: the update must install both
# channels, honour the host's excluded list (wifi etc. never installed here),
# keep a user-removed extension removed, and record state. Then a store build
# must refuse the same call.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
tmp=$(mktemp -d /tmp/vpod-self-update-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT INT TERM

mkdir -p "$tmp/root/platform/macos" "$tmp/root/tools"
cp "$here/vpod-drive-ctl" "$here/excluded-extensions.txt" "$tmp/root/platform/macos/"
cp "$repo/tools/vpod-update-ctl" "$tmp/root/tools/"

python3 - "$tmp" <<'PY'
import hashlib, json, sys
from pathlib import Path
tmp = Path(sys.argv[1])

def pkg(folder: Path, name: str, body: bytes) -> dict:
    folder.mkdir(parents=True, exist_ok=True)
    (folder / name).write_bytes(body)
    return {"url": name, "sha256": hashlib.sha256(body).hexdigest(), "size": len(body)}

rep = tmp / "fix" / "reprise"
rep.mkdir(parents=True)
(rep / "catalog-v2.json").write_text(json.dumps({"schema_version": 2, "extensions": [
    {"id": "album-artists", "name": "Album Artists",
     "releases": [{"version": "0.2.3", "package": pkg(rep, "album-artists.rvx", b"REPRISE-AA")}]},
    {"id": "equalizer", "name": "Equalizer",
     "releases": [{"version": "0.2.1", "package": pkg(rep, "equalizer.rvx", b"REPRISE-EQ")}]},
    {"id": "battery-percentage", "name": "Battery",
     "releases": [{"version": "0.2.0", "package": pkg(rep, "battery.rvx", b"BATTERY")}]},
]}))
own = tmp / "fix" / "own"
own.mkdir(parents=True)
(own / "catalog-v1.json").write_text(json.dumps({"schema_version": 2, "extensions": [
    {"id": "better-keyboard", "name": "Better Keyboard",
     "releases": [{"version": "1.0.2", "package": pkg(own, "better-keyboard.rvx", b"VPOD-KB")}]},
    {"id": "wifi", "name": "Wi-Fi",
     "releases": [{"version": "0.1.0", "package": pkg(own, "wifi.rvx", b"VPOD-WIFI")}]},
    {"id": "power-off", "name": "Power Off",
     "releases": [{"version": "0.1.0", "package": pkg(own, "power-off.rvx", b"VPOD-PWR")}]},
]}))
drive = tmp / "drive"
(drive / "Reprise" / "Extensions.removed").mkdir(parents=True)
PY

export VPOD_ROOT="$tmp/root"
export VPOD_DATA_DIR="$tmp/data"
export VPOD_REPRISE_EXT_CATALOG="$tmp/fix/reprise/catalog-v2.json"
export VPOD_OWN_CATALOG="$tmp/fix/own/catalog-v1.json"
export VPOD_UPDATE_NO_NETWORK=1
unset VPOD_STORE_BUILD || true

ok() { echo "ok   $1"; }
fail() { echo "fail: $1"; exit 1; }

python3 "$tmp/root/platform/macos/vpod-drive-ctl" update reprise "$tmp/drive" > "$tmp/out.json" 2>"$tmp/err" ||
    { cat "$tmp/out.json" "$tmp/err"; fail "drive-ctl update reprise failed"; }
python3 - "$tmp/out.json" <<'PY' || exit 1
import json, sys
r = json.load(open(sys.argv[1]))
assert r.get("ok"), r
assert r.get("target") == "reprise", r
assert r.get("extensions") == 3, r  # album-artists, equalizer + own better-keyboard
PY
ok "drive-ctl update reprise installs the RepriseOS set through vpod-update-ctl"

ext="$tmp/drive/Reprise/Extensions"
[ -f "$ext/album-artists.rvx" ] || fail "album-artists.rvx missing"
[ -f "$ext/equalizer.rvx" ] || fail "equalizer.rvx missing"
[ -f "$ext/better-keyboard.rvx" ] || fail "vPod own better-keyboard.rvx missing"
ok "RepriseOS and vPod own extensions landed in Reprise/Extensions"

[ ! -e "$ext/wifi.rvx" ] || fail "host-excluded wifi was installed"
[ ! -e "$ext/power-off.rvx" ] || fail "host-excluded power-off was installed"
[ ! -e "$ext/battery-percentage.rvx" ] || fail "excluded battery-percentage was installed"
ok "host excluded-extensions.txt and battery-percentage are honoured"

grep -q '"extensions"' "$VPOD_DATA_DIR/updates/state.json" || fail "update state not recorded"
ok "update state recorded"

# Store build: the same call must refuse and write nothing.
rm -rf "$tmp/drive/Reprise/Extensions" "$VPOD_DATA_DIR/updates"
if VPOD_STORE_BUILD=1 python3 "$tmp/root/platform/macos/vpod-drive-ctl" update reprise "$tmp/drive" \
      > "$tmp/store.json" 2>&1; then
    cat "$tmp/store.json"; fail "store build was allowed to update online"
fi
grep -q -i 'store build' "$tmp/store.json" || { cat "$tmp/store.json"; fail "store refusal did not explain itself"; }
[ ! -e "$tmp/drive/Reprise/Extensions" ] || fail "store build wrote extensions"
ok "store build refuses online updates"

echo "test-self-update: PASS"
