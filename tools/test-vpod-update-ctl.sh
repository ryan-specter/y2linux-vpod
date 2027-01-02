#!/bin/sh
# test-vpod-update-ctl - offline check of tools/vpod-update-ctl (docs/SELF-UPDATE.md).
#
# Builds two local catalogs (RepriseOS official + vPod own) with real package
# files and a folder drive, then asserts: install, own-id precedence, excluded
# id never installed, user-removed id stays removed, corrupt package refused
# without touching the installed set, state file, check verb, store refusal.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
ctl="$root/tools/vpod-update-ctl"
tmp=$(mktemp -d /tmp/vpod-update-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT INT TERM

python3 - "$tmp" <<'PY'
import hashlib, json, sys
from pathlib import Path
tmp = Path(sys.argv[1])

def pkg(folder: Path, name: str, body: bytes) -> dict:
    folder.mkdir(parents=True, exist_ok=True)
    (folder / name).write_bytes(body)
    return {"url": name, "sha256": hashlib.sha256(body).hexdigest(), "size": len(body)}

def catalog(path: Path, entries: list) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps({"schema_version": 2, "extensions": entries}, indent=1))

rep = tmp / "fix" / "reprise"
catalog(rep / "catalog-v2.json", [
    {"id": "album-artists", "name": "Album Artists", "releases": [
        {"version": "0.2.3", "package": pkg(rep, "album-artists.rvx", b"REPRISE-AA-0.2.3")}]},
    {"id": "equalizer", "name": "Equalizer", "releases": [
        {"version": "0.2.1", "package": pkg(rep, "equalizer.rvx", b"REPRISE-EQ")}]},
    {"id": "battery-percentage", "name": "Battery", "releases": [
        {"version": "0.2.0", "package": pkg(rep, "battery.rvx", b"BATTERY")}]},
    {"id": "shared", "name": "Shared", "releases": [
        {"version": "0.1.0", "package": pkg(rep, "shared.rvx", b"OFFICIAL-SHARED")}]},
])
own = tmp / "fix" / "own"
catalog(own / "catalog-v1.json", [
    {"id": "shared", "name": "Shared", "releases": [
        {"version": "1.0.0", "package": pkg(own, "shared.rvx", b"VPOD-SHARED")}]},
    {"id": "better-keyboard", "name": "Better Keyboard", "releases": [
        {"version": "1.0.2", "package": pkg(own, "better-keyboard.rvx", b"VPOD-KB")}]},
    {"id": "wifi", "name": "Wi-Fi", "releases": [
        {"version": "0.1.0", "package": pkg(own, "wifi.rvx", b"VPOD-WIFI")}]},
])
# A drive as the guest sees it: one removed extension the user deleted.
drive = tmp / "drive"
(drive / "Reprise" / "Extensions.removed").mkdir(parents=True)
(drive / "Reprise" / "Extensions.removed" / "wifi.rvx").write_bytes(b"removed")
PY

export VPOD_DATA_DIR="$tmp/data"
export VPOD_REPRISE_EXT_CATALOG="$tmp/fix/reprise/catalog-v2.json"
export VPOD_OWN_CATALOG="$tmp/fix/own/catalog-v1.json"
export VPOD_UPDATE_NO_NETWORK=1
unset VPOD_STORE_BUILD || true

ok() { echo "ok   $1"; }
fail() { echo "fail: $1"; exit 1; }

"$ctl" update --disk "$tmp/drive" --release-tag v9.9.9 > "$tmp/out.json" ||
    { cat "$tmp/out.json"; fail "update failed"; }
python3 - "$tmp/out.json" <<'PY' || exit 1
import json, sys
r = json.load(open(sys.argv[1]))
assert r["ok"], r
assert r["extensions"] == 4, r  # album-artists, equalizer, shared, better-keyboard (wifi removed)
assert r["reprise_tag"] == "v9.9.9", r
PY
ok "update stages and applies both channels"

ext="$tmp/drive/Reprise/Extensions"
grep -q 'VPOD-SHARED' "$ext/shared.rvx" || fail "own extension did not replace the RepriseOS one"
grep -q 'REPRISE-AA' "$ext/album-artists.rvx" || fail "RepriseOS extension missing"
grep -q 'VPOD-KB' "$ext/better-keyboard.rvx" || fail "vPod own extension missing"
ok "own ids take precedence over RepriseOS ids"

[ ! -e "$ext/battery-percentage.rvx" ] || fail "excluded battery-percentage was installed"
ok "excluded extension never installed"

[ ! -e "$ext/wifi.rvx" ] || fail "user-removed extension was reinstalled"
ok "a removed extension stays removed"

grep -q '"v9.9.9"' "$VPOD_DATA_DIR/updates/state.json" || fail "state file has no release tag"
grep -q 'better-keyboard' "$VPOD_DATA_DIR/updates/state.json" || fail "state file lists no extensions"
ok "state records the applied release and extension set"

# Second run is idempotent and check reports nothing available.
"$ctl" check --release-tag v9.9.9 > "$tmp/check.json"
python3 - "$tmp/check.json" <<'PY' || exit 1
import json, sys
r = json.load(open(sys.argv[1]))
assert r["ok"] and r["available"] == 0, r
PY
ok "check reports nothing available after an update"

# A corrupt package is refused and the installed set is untouched.
python3 - "$tmp/fix/own/catalog-v1.json" <<'PY'
import json, sys
from pathlib import Path
p = Path(sys.argv[1])
d = json.loads(p.read_text())
d["extensions"][1]["releases"][0]["package"]["sha256"] = "0" * 64
p.write_text(json.dumps(d))
PY
before=$(python3 -c 'import hashlib,sys; print(hashlib.sha256(open(sys.argv[1],"rb").read()).hexdigest())' "$ext/better-keyboard.rvx")
if "$ctl" update --disk "$tmp/drive" --release-tag v9.9.9 > "$tmp/bad.json" 2>&1; then
    cat "$tmp/bad.json"; fail "corrupt package was accepted"
fi
grep -q '"ok": false' "$tmp/bad.json" || { cat "$tmp/bad.json"; fail "corrupt update did not report failure"; }
after=$(python3 -c 'import hashlib,sys; print(hashlib.sha256(open(sys.argv[1],"rb").read()).hexdigest())' "$ext/better-keyboard.rvx")
[ "$before" = "$after" ] || fail "installed set changed after a refused update"
ok "corrupt package refused, installed set untouched"

# Store builds refuse online updates.
if VPOD_STORE_BUILD=1 "$ctl" update --disk "$tmp/drive" --release-tag v9.9.9 > "$tmp/store.json" 2>&1; then
    cat "$tmp/store.json"; fail "store build was allowed to self-update"
fi
grep -q 'store build' "$tmp/store.json" || { cat "$tmp/store.json"; fail "store refusal did not explain itself"; }
ok "store build refuses online updates"

# A local host's excluded list is honoured.
python3 - "$tmp/fix/own/catalog-v1.json" <<'PY'
import json, sys
from pathlib import Path
p = Path(sys.argv[1])
d = json.loads(p.read_text())
d["extensions"][1]["releases"][0]["package"]["sha256"] = __import__("hashlib").sha256(b"VPOD-KB").hexdigest()
p.write_text(json.dumps(d))
PY
echo better-keyboard > "$tmp/excluded.txt"
rm -rf "$tmp/drive/Reprise/Extensions"
VPOD_EXCLUDED_EXTENSIONS="$tmp/excluded.txt" "$ctl" update --disk "$tmp/drive" --release-tag v9.9.9 >/dev/null
[ ! -e "$ext/better-keyboard.rvx" ] || fail "host-excluded extension was installed"
ok "host excluded-extensions file is honoured"

echo "test-vpod-update-ctl: PASS"
