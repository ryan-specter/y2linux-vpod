#!/bin/sh
# test-classic-capture: the volume capture keeps the unit's exact identity and
# the read-only Games_RO corpus. A capture that drops the games cannot be the
# input for a Classic runtime test, and the DBVersion/UpdaterFamilyID values
# are what a sync host reads, so they are asserted rather than left to the
# installer-derived defaults.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

vol=$tmp/vol
out=$tmp/out
mkdir -p "$vol/iPod_Control/Device" "$vol/iPod_Control/iTunes" \
    "$vol/iPod_Control/Games_RO/11004/Executables"

cat > "$vol/iPod_Control/Device/SysInfo" <<'EOF'
pszSerialNumber: 8M8371TA2C7
FirewireGuid: 0x000A2700137F2820
visibleBuildID: 2.0.5
ModelNumStr: xB565
FamilyID: 11
UpdaterFamilyID: 38
EOF

python3 - "$vol/iPod_Control/Device/SysInfoExtended" <<'PY'
import plistlib
import sys

doc = {
    "SerialNumber": "8M8371TA2C7",
    "FireWireGUID": "000A2700137F2820",
    "FamilyID": 11,
    "UpdaterFamilyID": 38,
    "DBVersion": 48,
    "ModelNumStr": "MB565",
    "ProductType": "iPod Classic",
    "VisibleBuildID": "2.0.5",
    "usb_vid": 1452,
    "usb_pid": 4705,
}
with open(sys.argv[1], "wb") as handle:
    plistlib.dump(doc, handle)
PY

printf 'mhbd' > "$vol/iPod_Control/iTunes/iTunesDB"
printf 'game-bytes' > "$vol/iPod_Control/Games_RO/11004/Executables/game.bin"

python3 "$root/tools/classic-reprise-capture" --volume "$vol" --out "$out" \
    > "$tmp/run.txt" 2>&1 || { cat "$tmp/run.txt"; fail "capture failed"; }

[ -f "$out/volume/iPod_Control/Games_RO/11004/Executables/game.bin" ] ||
    fail "Games_RO was not captured"
cmp "$vol/iPod_Control/Games_RO/11004/Executables/game.bin" \
    "$out/volume/iPod_Control/Games_RO/11004/Executables/game.bin" ||
    fail "the game bytes changed"
cmp "$vol/iPod_Control/Device/SysInfo" "$out/volume/iPod_Control/Device/SysInfo" ||
    fail "SysInfo was not copied byte for byte"

python3 - "$out" <<'PY'
import json
import pathlib
import sys

out = pathlib.Path(sys.argv[1])
manifest = json.loads((out / "manifest.json").read_text())
identity = manifest["identity"]
# The volume's SysInfo spells the model "xB565"; the installer profile carries
# "MB565". Both describe the same unit, so the volume path is asserted here.
assert identity["MODEL"] == "XB565", identity
assert identity["SERIAL"] == "8M8371TA2C7", identity
assert identity["GUID"] == "000A2700137F2820", identity
assert identity["FAMILY"] == 11, identity
assert identity["UPDATER"] == 38, identity
assert identity["DB"] == 48, identity
game = "volume/iPod_Control/Games_RO/11004/Executables/game.bin"
entry = next((f for f in manifest["files"] if f["path"] == game), None)
assert entry is not None, [f["path"] for f in manifest["files"]]
assert entry["bytes"] == 10, entry
PY

echo "test-classic-capture: ok"
