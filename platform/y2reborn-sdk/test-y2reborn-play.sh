#!/bin/sh
# test-y2reborn-play.sh: the Y2 Reborn Get More / Play catalog bridge
# (vpod-y2reborn-install-ctl) offline against synthetic catalogs and a
# temporary folder drive (the Reborn drive is always a folder): combined
# list states, stage with numeric progress, apply into the folder drive,
# Play shelf metadata, catalog refresh, update rows and update-all, local
# zip/.ipg import (Install from File) and removal.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/vpod-y2reborn-play.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

ctl="$here/vpod-y2reborn-install-ctl"
export VPOD_DATA_DIR="$tmp/data"
export VPOD_DISK="$tmp/drive"
export VPOD_STORE_BUILD=0

fail() { echo "FAIL: $*" >&2; exit 1; }

mkdir -p "$tmp/net" "$tmp/drive/Reprise/Extensions" "$tmp/drive/Reprise/Games/shelf"
printf 'RVX-alpha-old' > "$tmp/drive/Reprise/Extensions/alpha.rvx"

python3 - "$tmp" <<'PY'
import hashlib, json, plistlib, sys, zipfile
from pathlib import Path

t = Path(sys.argv[1]); net = t / "net"

def sha(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()

def bundle(path, entries):
    with zipfile.ZipFile(path, "w") as z:
        for name, data in entries.items():
            z.writestr(name, data)

(net / "alpha.rvx").write_bytes(b"RVX-new-alpha")
(net / "ext-cat.json").write_text(json.dumps({"extensions": [
    {"id": "alpha", "name": "Alpha Tool", "version": "2.0", "author": "Ada",
     "package": {"url": f"file://{net}/alpha.rvx", "size": 13, "sha256": sha(net / "alpha.rvx")}},
]}))
(net / "hb-cat.json").write_text(json.dumps({"entries": [
    {"id": "demo", "name": "Demo Game", "kind": "game", "version": "1.2",
     "author": "Community", "description": "A demo homebrew game.",
     "package": {"url": f"file://{net}/demo.zip", "size": 120}},
    {"id": "freedoom", "name": "Freedoom", "kind": "game", "version": "1.3",
     "package": {"url": f"file://{net}/freedoom.zip", "size": 99}},
]}))
(net / "own-cat.json").write_text(json.dumps({"extensions": []}))

demo_manifest = {"GUID": "demo", "Name": "Demo Game", "Version": "1.2",
                 "Publisher": "Demo Dev", "Released": "2026-12-01",
                 "Description": "A demo homebrew game with an installer.",
                 "Files": [{"Path": "demo.eapp", "Size": 4}]}
bundle(net / "demo.zip", {
    "Reprise/Games/demo/Manifest.plist": plistlib.dumps(demo_manifest, fmt=plistlib.FMT_XML),
    "Reprise/Games/demo/demo.eapp": b"EAPP",
    "Reprise/Games/demo/iTunesArtwork": b"\x89PNG\r\n\x1a\n",
})
freedoom_manifest = {"GUID": "freedoom", "Name": "Freedoom", "Version": "1.3", "Files": []}
bundle(net / "freedoom.zip", {
    "Reprise/Games/freedoom/Manifest.plist": plistlib.dumps(freedoom_manifest, fmt=plistlib.FMT_XML),
    "Reprise/Games/freedoom/freedoom.eapp": b"EAPP",
})
# An already installed older copy of Freedoom so update rows appear.
fm = t / "drive/Reprise/Games/freedoom"
fm.mkdir(parents=True)
(fm / "Manifest.plist").write_bytes(plistlib.dumps(
    {"GUID": "freedoom", "Name": "Freedoom", "Version": "1.2", "Files": []}, fmt=plistlib.FMT_XML))
(fm / "freedoom.eapp").write_bytes(b"EAPP")
# A shelf fixture with metadata and artwork.
shelf = t / "drive/Reprise/Games/shelf"
(shelf / "Manifest.plist").write_bytes(plistlib.dumps({
    "GUID": "shelf", "Name": "Shelf Game", "Version": "2.0",
    "Publisher": "Shelf Dev", "Description": "Shelf description", "Files": []}, fmt=plistlib.FMT_XML))
(shelf / "iTunesArtwork").write_bytes(b"PNG")
# Unencrypted click-wheel .ipg bundle for Install from File.
cw_manifest = {"GUID": "99999", "Name": "Wheel Game", "Version": "1.0", "DRM": False,
               "Platforms": [{"PlatformID": 3, "ExecutablePath": "Executable/main.bin"}]}
bundle(t / "wheel.ipg", {
    "Manifest.plist": plistlib.dumps(cw_manifest, fmt=plistlib.FMT_XML),
    "Executable/main.bin": b"bin",
})
# Click-wheel catalog row pointing at a local zip of the same game.
cw_repo = t / "games"
(cw_repo / "games/clickwheel-games").mkdir(parents=True)
bundle(cw_repo / "games/clickwheel-games/wheel.zip", {
    "Manifest.plist": plistlib.dumps(cw_manifest, fmt=plistlib.FMT_XML),
    "Executable/main.bin": b"bin",
})
(net / "cw.tsv").write_text(
    "clickwheel\twheel\tWheel Game\t1.0\twheel.zip\t" + sha(cw_repo / "games/clickwheel-games/wheel.zip")
    + "\t120\tTest Studio\t2008-01-01\n")
PY

export VPOD_REPRISE_EXT_CATALOG="file://$tmp/net/ext-cat.json"
export VPOD_REPRISE_HB_CATALOG="file://$tmp/net/hb-cat.json"
export VPOD_OWN_CATALOG="file://$tmp/net/own-cat.json"
export VPOD_CLICKWHEEL_CATALOG="file://$tmp/net/cw.tsv"
export VPOD_GAMES_REPO="file://$tmp/games"
export VPOD_GAMES_MEDIA="file://$tmp/games"

# 1. Combined catalog list with states.
"$ctl" --catalog-refresh >"$tmp/refresh.out" 2>"$tmp/refresh.err"
grep -q 'refreshing' "$tmp/refresh.err" || fail "catalog refresh emitted no progress"
grep -q '^ok	catalog	' "$tmp/refresh.out" || fail "catalog refresh did not report the item count"
"$ctl" --list all >"$tmp/list.tsv"
grep -q '^extension	alpha	Alpha Tool	2.0	.*	update$' "$tmp/list.tsv" || fail "installed older extension is not marked update"
grep -q '^game	demo	Demo Game	1.2	.*	-$' "$tmp/list.tsv" || fail "demo game missing from list"
grep -q '^game	freedoom	Freedoom	1.3	.*	update$' "$tmp/list.tsv" || fail "freedoom update not reported"
grep -q '^clickwheel	wheel	Wheel Game	1.0	.*	-$' "$tmp/list.tsv" || fail "click-wheel catalog item missing"
# No host-excluded extension leaks into the Reborn list.
if grep -q '^extension	extension-manager	' "$tmp/list.tsv"; then
    fail "extension-manager must stay excluded on Reborn (in-guest Extras owns it)"
fi
echo "PASS: combined Get More catalog and states"

# 2. Stage one game with numeric progress, then apply into the folder drive.
"$ctl" --stage game demo >"$tmp/stage.out" 2>"$tmp/stage.err"
grep -q '^ok$' "$tmp/stage.out" || fail "stage game did not print ok"
grep -q "^PROGRESS	game	demo	" "$tmp/stage.err" || fail "stage emitted no PROGRESS line"
grep -qE "^PROGRESS	.*(staged|downloaded)$" "$tmp/stage.err" || fail "stage emitted no completion progress"
"$ctl" --apply "$tmp/drive" >"$tmp/apply.out" 2>"$tmp/apply.err"
grep -qE '^ok	[1-9][0-9]*$' "$tmp/apply.out" || fail "apply did not report installs"
grep -q '^PROGRESS	apply	all	' "$tmp/apply.err" || fail "apply emitted no progress"
[ -f "$tmp/drive/Reprise/Games/demo/Manifest.plist" ] || fail "demo game was not installed into the folder drive"
[ -f "$tmp/drive/Reprise/Games/demo/demo.eapp" ] || fail "demo game payload missing"
echo "PASS: stage with progress + apply into the folder drive"

# 3. Update rows and update-all: the newer extension copy replaces the old.
"$ctl" --updates >"$tmp/updates.tsv"
grep -q '^extension	alpha	' "$tmp/updates.tsv" || fail "alpha update row missing"
grep -q '^game	freedoom	' "$tmp/updates.tsv" || fail "freedoom update row missing"
"$ctl" --update-all >"$tmp/upall.out" 2>"$tmp/upall.err"
grep -q '^ok	2$' "$tmp/upall.out" || fail "update-all did not stage both updates"
"$ctl" --apply "$tmp/drive" >/dev/null 2>"$tmp/upapply.err"
[ "$(cat "$tmp/drive/Reprise/Extensions/alpha.rvx")" = "RVX-new-alpha" ] || fail "extension update not applied"
grep -q '"version": "1.3"\|1.3' "$tmp/drive/Reprise/Games/freedoom/Manifest.plist" ||
    fail "game update not applied"
"$ctl" --updates >"$tmp/updates2.tsv"
[ ! -s "$tmp/updates2.tsv" ] || fail "updates still listed after update-all: $(cat "$tmp/updates2.tsv")"
echo "PASS: RepriseOS homebrew update rows and update-all"

# 4. Play shelf: installed games with metadata and artwork, sorted by name.
"$ctl" --play-list >"$tmp/play.tsv"
grep -qE '^demo	Demo Game	1.2	Demo Dev	[^	]*	A demo homebrew game with an installer\.	.*iTunesArtwork' "$tmp/play.tsv" ||
    fail "shelf metadata for demo is wrong: $(cat "$tmp/play.tsv")"
grep -q '^shelf	Shelf Game	2.0	Shelf Dev' "$tmp/play.tsv" || fail "shelf fixture missing"
echo "PASS: Play shelf list"

# 5. Install from File: an unencrypted .ipg goes straight into Reprise/Games.
"$ctl" --inspect-file "$tmp/wheel.ipg" >"$tmp/inspect.out"
grep -q '^ok	' "$tmp/inspect.out" || fail "inspect-file refused a valid .ipg"
"$ctl" --install-file "$tmp/wheel.ipg" >/dev/null
"$ctl" --apply "$tmp/drive" >/dev/null 2>&1
[ -f "$tmp/drive/Reprise/Games/99999/Manifest.plist" ] || fail "install-file did not place the game"
echo "PASS: Install from File (.ipg) into the folder drive"

# 6. A broken file is refused before anything reaches the drive.
printf 'not a zip' > "$tmp/junk.zip"
if "$ctl" --install-file "$tmp/junk.zip" >/dev/null 2>&1; then
    fail "install-file accepted a non-zip file"
fi
echo "PASS: invalid Install from File bundle refused"

# 7. Nested zip unwrap (single outer zip wrapping inner .zip) + fork backup.
python3 - "$tmp" <<'PY'
import plistlib, sys, zipfile
from pathlib import Path
t = Path(sys.argv[1])
inner = t / "inner-wrap.zip"
with zipfile.ZipFile(inner, "w") as z:
    z.writestr("Reprise/Games/wrapped/Manifest.plist", plistlib.dumps({
        "GUID": "wrapped", "Name": "Wrapped Game", "Version": "1.0",
        "Files": [{"Path": "wrapped.eapp", "Size": 4}]}, fmt=plistlib.FMT_XML))
    z.writestr("Reprise/Games/wrapped/wrapped.eapp", b"EAPP")
outer = t / "outer-wrap.zip"
with zipfile.ZipFile(outer, "w") as z:
    z.writestr("bundle/inner-wrap.zip", inner.read_bytes())
rb = t / "drive/.rockbox"
rb.mkdir(parents=True, exist_ok=True)
(rb / "config.cfg").write_text("volume: 0\n")
PY
"$ctl" --inspect-file "$tmp/outer-wrap.zip" >"$tmp/wrap.out"
grep -q '^ok	game	wrapped	Wrapped Game$' "$tmp/wrap.out" || fail "nested zip inspect failed: $(cat "$tmp/wrap.out")"
"$ctl" --install-file "$tmp/outer-wrap.zip" >/dev/null
"$ctl" --apply "$tmp/drive" >/dev/null 2>&1
[ -f "$tmp/drive/Reprise/Games/wrapped/Manifest.plist" ] || fail "nested zip did not unpack to Reprise/Games/wrapped"
[ -f "$tmp/drive/Reprise/Games/wrapped/wrapped.eapp" ] || fail "nested zip payload missing"
[ -f "$tmp/data/rockbox/rockbox/backup.json" ] || fail "fork backup.json missing after --apply"
[ -f "$tmp/data/rockbox/rockbox/.rockbox/config.cfg" ] || fail "fork backup copy missing after --apply"
echo "PASS: nested zip unwrap and Rockbox fork backup"

# 8. Removal.
"$ctl" --remove game demo >/dev/null
"$ctl" --apply "$tmp/drive" >/dev/null 2>&1
[ ! -e "$tmp/drive/Reprise/Games/demo" ] || fail "remove did not delete the game folder"
echo "PASS: remove"

echo "test-y2reborn-play: ok"
