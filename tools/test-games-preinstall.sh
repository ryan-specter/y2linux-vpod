#!/bin/sh
# test-games-preinstall - offline check of tools/games-preinstall, the shared
# staging step for the preinstalled RepriseOS homebrew games
# (docs/BUNDLING.md). Every build stages the set (2048 and the rest); a store
# build stages Freedoom in place of Doom and purges Apple-owned titles.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d /tmp/vpod-preinstall-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT INT TERM

tool="$root/tools/games-preinstall"

ok() { echo "ok   $1"; }
fail() { echo "fail: $1"; exit 1; }

# --- direct: the published set, Doom under its published name ----------------
"$tool" --variant direct --out "$tmp/direct" > "$tmp/direct.json"
for g in 2048 bounce dice doom gravity-defied invadrox spacerocks; do
    [ -s "$tmp/direct/$g.zip" ] || fail "direct staging is missing $g.zip"
done
[ ! -e "$tmp/direct/freedoom.zip" ] || fail "direct staging renamed Doom"
unzip -p "$tmp/direct/doom.zip" 'Reprise/Games/reprise-doom/Manifest.plist' |
    grep -q '<string>Doom</string>' || fail "direct Doom manifest is not Doom"
python3 - "$tmp/direct/preinstall.json" <<'PY'
import json, sys
doc = json.load(open(sys.argv[1]))
names = sorted(g["name"] for g in doc["games"])
assert doc["variant"] == "direct", doc
assert names == ["2048", "bounce", "dice", "doom", "gravity-defied", "invadrox", "spacerocks"], names
PY
ok "direct staging carries 2048 and the full homebrew set as published"

# --- store: Freedoom instead of Doom, with the manifest renamed --------------
"$tool" --variant store --out "$tmp/store" > "$tmp/store.json"
for g in 2048 bounce dice freedoom gravity-defied invadrox spacerocks; do
    [ -s "$tmp/store/$g.zip" ] || fail "store staging is missing $g.zip"
done
[ ! -e "$tmp/store/doom.zip" ] || fail "store staging still ships Doom"
unzip -p "$tmp/store/freedoom.zip" 'Reprise/Games/reprise-doom/Manifest.plist' |
    grep -q '<string>Freedoom</string>' || fail "store Freedoom manifest keeps the Doom name"
python3 - "$tmp/store/freedoom.zip" <<'PY'
import sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
names = z.namelist()
assert any(n.endswith("/Manifest.plist") for n in names), names
assert any(n.endswith("freedoom1.wad") for n in names), names
PY
ok "store staging ships Freedoom (manifest name replaced) and no Doom package"

# --- store catalogue: the game list reads Freedoom --------------------------
"$tool" --variant store --catalog-json "$tmp/homebrew-store.json"
"$tool" --variant direct --catalog-json "$tmp/homebrew-direct.json"
python3 - "$tmp/homebrew-store.json" "$tmp/homebrew-direct.json" <<'PY'
import json, sys
store = json.load(open(sys.argv[1]))["entries"]
direct = json.load(open(sys.argv[2]))["entries"]
names = {e["id"]: e["name"] for e in store}
assert names["reprise-doom"] == "Freedoom", names
assert all(e["name"] != "Doom" for e in store), [e["name"] for e in store]
assert {e["id"]: e["name"] for e in direct}["reprise-doom"] == "Doom"
PY
ok "store catalogue names the Doom package Freedoom; direct keeps Doom"

# --- purge-apple: Apple-owned games never stay on a store drive --------------
d="$tmp/drive"
mkdir -p "$d/Reprise/Games/Vortex" "$d/Reprise/Games/2048" "$d/Reprise/Games/iQuiz" \
         "$d/Reprise/Games/klondike" "$d/Reprise/Games/homebrew"
cat > "$d/Reprise/Games/Vortex/Manifest.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>Name</key><string>Vortex</string>
<key>GUID</key><string>12345</string></dict></plist>
PLIST
cp "$d/Reprise/Games/Vortex/Manifest.plist" "$d/Reprise/Games/iQuiz/Manifest.plist"
cp "$d/Reprise/Games/Vortex/Manifest.plist" "$d/Reprise/Games/klondike/Manifest.plist"
cat > "$d/Reprise/Games/homebrew/Manifest.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>Name</key><string>Puzzle</string>
<key>GUID</key><string>55555</string></dict></plist>
PLIST
cp "$d/Reprise/Games/homebrew/Manifest.plist" "$d/Reprise/Games/2048/Manifest.plist"
"$tool" --purge-apple "$d" > "$tmp/purge.json"
python3 - "$tmp/purge.json" "$d" <<'PY'
import json, os, sys
removed = json.load(open(sys.argv[1]))["removed"]
drive = sys.argv[2]
assert sorted(removed) == ["Reprise/Games/Vortex", "Reprise/Games/iQuiz", "Reprise/Games/klondike"], removed
for gone in ("Vortex", "iQuiz", "klondike"):
    assert not os.path.exists(os.path.join(drive, "Reprise/Games", gone)), gone
for kept in ("2048", "homebrew"):
    assert os.path.isdir(os.path.join(drive, "Reprise/Games", kept)), kept
PY
ok "purge-apple removes Vortex, iQuiz and Klondike and keeps homebrew games"

echo "test-games-preinstall: PASS"
