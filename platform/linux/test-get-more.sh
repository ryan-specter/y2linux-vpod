#!/bin/sh
# test-get-more.sh: the macOS Get More catalog states and the Games > Install
# from File… flow, offline against synthetic catalogs and a temporary folder
# drive: update/staged/installed states, local unencrypted zip and .ipg game
# bundles accepted the way the RepriseOS homebrew installer accepts a package,
# encrypted and unsafe bundles refused before anything is staged, and the
# choose -> stage -> pending -> apply path end to end.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d /tmp/vpod-getmore-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

export VPOD_ROOT="$here/../.."
export VPOD_DATA_DIR="$tmp/data"
export VPOD_STORE_BUILD=0

mkdir -p "$tmp/net" "$tmp/drive/Reprise/Extensions" "$tmp/drive/Reprise/Games/demo"
printf 'old-alpha' > "$tmp/drive/Reprise/Extensions/alpha.rvx"
printf 'RVX-new-alpha' > "$tmp/net/alpha.rvx"
printf 'RVX-own' > "$tmp/net/own.rvx"
mkdir -p "$tmp/ownpack"
printf 'RVX-own' > "$tmp/ownpack/own.rvx"

python3 - "$tmp" <<'PY'
import hashlib, io, json, plistlib, sys, zipfile
from pathlib import Path

t = Path(sys.argv[1])
net = t / "net"

def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()

def bundle(path, entries):
    with zipfile.ZipFile(path, "w") as z:
        for name, data in entries.items():
            z.writestr(name, data)

# Catalog extension alpha has a newer package than what is on the drive.
(net / "ext-cat.json").write_text(json.dumps({"extensions": [
    {"id": "alpha", "name": "Alpha", "version": "2.0", "author": "Ada",
     "package": {"url": f"file://{net}/alpha.rvx", "size": 13, "sha256": sha(net / "alpha.rvx")}},
]}))
(net / "own-cat.json").write_text(json.dumps({"extensions": [
    {"id": "own", "name": "Own", "author": "Ryan",
     "releases": [{"version": "1.0.2", "package": {"url": "own.rvx", "size": 7}}]},
]}))
(net / "hb-cat.json").write_text(json.dumps({"entries": [
    {"id": "demo", "name": "Demo Game", "kind": "game", "version": "1.2",
     "package": {"url": f"file://{net}/demo.zip", "size": 100}},
    {"id": "calc", "name": "Calc", "kind": "app", "version": "1.0",
     "package": {"url": f"file://{net}/calc.zip", "size": 100}},
]}))

# RepriseOS homebrew package: Reprise/Games/demo with a matching manifest.
demo_manifest = {"GUID": "demo", "Name": "Demo Game", "Version": "1.2",
                 "Files": [{"Path": "demo.eapp", "Size": 4}]}
demo_zip = t / "demo.zip"
bundle(demo_zip, {
    "Reprise/Games/demo/Manifest.plist": plistlib.dumps(demo_manifest, fmt=plistlib.FMT_XML),
    "Reprise/Games/demo/demo.eapp": "EAPP",
})
calc_manifest = {"GUID": "calc", "Name": "Calc", "Version": "1.0",
                 "Files": [{"Path": "calc.eapp", "Size": 3}]}
bundle(t / "calc.zip", {
    "Reprise/Apps/calc/Manifest.plist": plistlib.dumps(calc_manifest, fmt=plistlib.FMT_XML),
    "Reprise/Apps/calc/calc.eapp": "APP",
})
bad_files = {"GUID": "demo", "Name": "Demo Game", "Version": "1.2",
             "Files": [{"Path": "other.eapp", "Size": 4}]}
bundle(t / "bad-files.zip", {
    "Reprise/Games/demo/Manifest.plist": plistlib.dumps(bad_files, fmt=plistlib.FMT_XML),
    "Reprise/Games/demo/demo.eapp": "EAPP",
})
bad_id = {"GUID": "other", "Name": "Demo Game", "Version": "1.2",
          "Files": [{"Path": "demo.eapp", "Size": 4}]}
bundle(t / "bad-id.zip", {
    "Reprise/Games/demo/Manifest.plist": plistlib.dumps(bad_id, fmt=plistlib.FMT_XML),
    "Reprise/Games/demo/demo.eapp": "EAPP",
})

# Unencrypted click-wheel .ipg (Manifest.plist at the root, platform 3).
cw_manifest = {"GUID": "99999", "Name": "Test Game", "Version": "1.0", "DRM": False,
               "Platforms": [{"PlatformID": 3, "ExecutablePath": "Executable/main.bin"}]}
bundle(t / "test.ipg", {
    "Manifest.plist": plistlib.dumps(cw_manifest, fmt=plistlib.FMT_XML),
    "Executable/main.bin": "bin",
})
# vPod Play shelf fixture: a homebrew game with instilled metadata and artwork.
shelf = t / "drive/Reprise/Games/shelf"
shelf.mkdir(parents=True)
(shelf / "Manifest.plist").write_bytes(plistlib.dumps({
    "GUID": "shelf", "Name": "Shelf Game", "Version": "2.0",
    "Publisher": "Shelf Dev", "Description": "Shelf description", "Files": [],
}, fmt=plistlib.FMT_XML))
(shelf / "iTunesArtwork").write_bytes(b"PNG")
# Fake latest RepriseOS release: one core extension blob plus a body.
blob = b"RVX-new-core"
bsha = hashlib.sha256(blob).hexdigest()
zbuf = io.BytesIO()
with zipfile.ZipFile(zbuf, "w") as z:
    z.writestr("manifest.json", json.dumps({
        "version": "0.5.5",
        "components": {"extensions": {"files": {"new_core": bsha}}},
    }))
    z.writestr(f"{bsha}.blob", blob)
(t / "repriseos-classic.zip").write_bytes(zbuf.getvalue())
(t / "reprise-sums").write_text(f"{bsha}  {bsha}.blob\n")
(t / "reprise-api.json").write_text(json.dumps({
    "tag_name": "v9.9.9",
    "assets": [
        {"name": "repriseos-classic.zip", "browser_download_url": f"file://{t}/repriseos-classic.zip"},
        {"name": "SHA256SUMS", "browser_download_url": f"file://{t}/reprise-sums"},
    ],
}))
(t / "reprise-body.bin").write_bytes(b"REPRISE-BODY-NEW")
# Click-wheel catalog row for the same unencrypted bundle, so its state shows.
(repo := net / "cw-repo")
(repo / "firmware/poc/games").mkdir(parents=True)
(repo / "games/clickwheel-games").mkdir(parents=True)
(repo / "games/clickwheel-games/Test Game 1.0 [99999].zip").write_bytes((t / "test.ipg").read_bytes())
cw = repo / "games/clickwheel-games/Test Game 1.0 [99999].zip"
(repo / "firmware/poc/games/catalog-clickwheel.tsv").write_text(
    "# kind\tid\tname\tversion\tfile\tsha256\tsize\tpublisher\treleased\n"
    f"clickwheel\t99999\tTest Game\t1.0\tTest Game 1.0 [99999].zip\t{sha(cw)}\t{cw.stat().st_size}\tTest Publisher\t2008-01-02\n")
# Encrypted shapes: a signature file, DRM true, a signed manifest sidecar.
bundle(t / "enc-sinf.ipg", {
    "Manifest.plist": plistlib.dumps(cw_manifest, fmt=plistlib.FMT_XML),
    "Executable/main.bin": "bin",
    "Executable/main.sinf": "sig",
})
drm = dict(cw_manifest, DRM=True)
bundle(t / "enc-drm.ipg", {
    "Manifest.plist": plistlib.dumps(drm, fmt=plistlib.FMT_XML),
    "Executable/main.bin": "bin",
})
bundle(t / "enc-p7b.ipg", {
    "Manifest.plist": plistlib.dumps(cw_manifest, fmt=plistlib.FMT_XML),
    "Manifest.plist.p7b": "p7b",
    "Executable/main.bin": "bin",
})
# Refused shapes: traversal, no manifest, no classic executable, missing exe.
bundle(t / "slip.zip", {
    "../evil": "x",
    "Manifest.plist": plistlib.dumps(cw_manifest, fmt=plistlib.FMT_XML),
    "Executable/main.bin": "bin",
})
bundle(t / "nomanifest.zip", {"Reprise/Games/demo/demo.eapp": "EAPP"})
video = {"GUID": "5", "Name": "Video Game", "Version": "1.0", "DRM": False,
         "Platforms": [{"PlatformID": 1, "ExecutablePath": "main.bin"}]}
bundle(t / "video.ipg", {
    "Manifest.plist": plistlib.dumps(video, fmt=plistlib.FMT_XML),
    "main.bin": "bin",
})
noexe = {"GUID": "6", "Name": "No Exe", "Version": "1.0", "DRM": False,
         "Platforms": [{"PlatformID": 3}]}
bundle(t / "noexe.ipg", {
    "Manifest.plist": plistlib.dumps(noexe, fmt=plistlib.FMT_XML),
    "Manifest.plist.bak": "x",
})
(t / "plain.txt").write_text("not a zip")
(t / "drive/Reprise/Games/demo/Manifest.plist").write_bytes(
    plistlib.dumps({"GUID": "demo", "Name": "Demo Game", "Version": "1.0",
                    "Files": [{"Path": "demo.eapp", "Size": 4}]}, fmt=plistlib.FMT_XML))
(t / "drive/Reprise/Games/demo/demo.eapp").write_text("EAPP")
PY

export VPOD_REPRISE_EXT_CATALOG="$tmp/net/ext-cat.json"
export VPOD_REPRISE_HB_CATALOG="$tmp/net/hb-cat.json"
export VPOD_OWN_PACKAGES="file://$tmp/ownpack"
export VPOD_OWN_CATALOG="$tmp/net/own-cat.json"
export VPOD_GAMES_REPO="file://$tmp/net/cw-repo"
export VPOD_DISK="$tmp/drive"
export VPOD_REPRISE_API="file://$tmp/reprise-api.json"
export VPOD_REPRISE_BODY_URL="file://$tmp/reprise-body.bin"

ctl="python3 $here/vpod-install-ctl"

# ---- catalog states -------------------------------------------------------
out=$($ctl --list extension)
echo "$out" | grep -q '^extension	alpha	Alpha	2.0	13	update$' || { echo "$out"; echo "FAIL: installed extension with a newer catalog package is not Update" >&2; exit 1; }
echo "$out" | grep -q '^extension	own	Own	1.0.2	7	-$'
out=$($ctl --list game)
echo "$out" | grep -q '^game	demo	Demo Game	1.2	[0-9]*	update$' || { echo "$out"; echo "FAIL: installed game with an older manifest version is not Update" >&2; exit 1; }
echo "ok   update state for extensions (checksum) and games (manifest version)"

$ctl --stage extension alpha | grep -q '^ok$'
out=$($ctl --list extension)
echo "$out" | grep -q '^extension	alpha	Alpha	2.0	13	staged$'
echo "ok   staged state while a newer package waits for the restart"

$ctl --apply "$tmp/drive" | grep -q '^ok	1$'
out=$($ctl --list extension)
echo "$out" | grep -q '^extension	alpha	Alpha	2.0	13	installed$'
echo "ok   apply installs the update and the state becomes installed"

# ---- update-all stages installed extensions with newer catalog packages ----
printf 'old-alpha' > "$tmp/drive/Reprise/Extensions/alpha.rvx"
$ctl --update-all | grep -q '^ok\t1$'
out=$($ctl --list extension)
echo "$out" | grep -q '^extension\talpha\tAlpha\t2.0\t13\tstaged$'
$ctl --apply "$tmp/drive" | grep -q '^ok\t1$'
out=$($ctl --list extension)
echo "$out" | grep -q '^extension\talpha\tAlpha\t2.0\t13\tinstalled$'
echo "ok   update-all stages and applies newer installed extension updates"

# ---- refresh-catalog picks up newly listed RepriseOS homebrew games ----
python3 - "$tmp/net/hb-cat.json" <<'PY'
import json, sys
from pathlib import Path
p = Path(sys.argv[1])
d = json.loads(p.read_text())
d["entries"].append({"id": "fresh", "name": "Fresh Homebrew", "kind": "game",
                     "version": "0.1",
                     "package": {"url": "file:///nonexistent/fresh.zip", "size": 10}})
p.write_text(json.dumps(d))
PY
$ctl --refresh-catalog | grep -q '^ok$'
out=$($ctl --list game)
echo "$out" | grep -q '^game	fresh	Fresh Homebrew	0.1	10	-$' || { echo "$out"; echo "FAIL: refresh-catalog did not pick up the newly listed homebrew game" >&2; exit 1; }
echo "ok   refresh-catalog picks up newly listed RepriseOS homebrew games"

# ---- an unreachable catalog keeps the cached rows (offline fallback) ----
VPOD_REPRISE_HB_CATALOG="$tmp/net/missing.json" $ctl --refresh-catalog >/dev/null
out=$($ctl --list game)
echo "$out" | grep -q '^game	fresh	Fresh Homebrew	' || { echo "$out"; echo "FAIL: offline refresh dropped cached homebrew rows" >&2; exit 1; }
echo "ok   offline refresh-catalog keeps cached homebrew rows"

# ---- vPod Play shelf metadata listing ----
$ctl --play-list > "$tmp/play.tsv"
grep -q "$(printf 'shelf\tShelf Game\t2.0\tShelf Dev\t\tShelf description\t%s/drive/Reprise/Games/shelf/iTunesArtwork' "$tmp")" "$tmp/play.tsv" || { cat "$tmp/play.tsv"; echo "FAIL: play-list metadata row missing" >&2; exit 1; }
echo "ok   play-list lists installed games with name, version, developer, description and icon"

# ---- inspect-file acceptance and refusals ---------------------------------
$ctl --inspect-file "$tmp/demo.zip" | grep -q '^ok	game	demo	Demo Game$'
$ctl --inspect-file "$tmp/calc.zip" | grep -q '^ok	app	calc	Calc$'
$ctl --inspect-file "$tmp/test.ipg" | grep -q '^ok	clickwheel	99999	Test Game$'
echo "ok   inspect-file accepts a RepriseOS homebrew package and an unencrypted .ipg"

expect_refused() {
    file="$1"
    why="$2"
    if out=$($ctl --inspect-file "$tmp/$file" 2>&1); then
        echo "$out"
        echo "FAIL: $file was accepted" >&2
        exit 1
    fi
    printf '%s' "$out" | grep -q "$why" || { echo "$out"; echo "FAIL: $file refused without the reason ($why)" >&2; exit 1; }
    if out=$($ctl --install-file "$tmp/$file" 2>&1); then
        echo "$out"
        echo "FAIL: $file was staged" >&2
        exit 1
    fi
}
expect_refused enc-sinf.ipg 'encrypted'
expect_refused enc-drm.ipg 'encrypted'
expect_refused enc-p7b.ipg 'encrypted'
expect_refused slip.zip 'unsafe path'
expect_refused nomanifest.zip 'Manifest.plist'
expect_refused video.ipg 'no iPod classic executable'
expect_refused noexe.ipg 'no iPod classic executable'
expect_refused bad-files.zip 'does not match its Manifest.plist'
expect_refused bad-id.zip 'does not match its Manifest.plist'
expect_refused plain.txt 'not a zip or .ipg game bundle'
[ -z "$($ctl --pending)" ] || { echo "FAIL: a refused file left something staged" >&2; exit 1; }
echo "ok   encrypted, unsafe, mismatched and non-game files are refused before staging"

# ---- choose -> stage -> pending -> apply ----------------------------------
$ctl --install-file "$tmp/demo.zip" | grep -q '^ok	game	demo	Demo Game$'
$ctl --install-file "$tmp/test.ipg" | grep -q '^ok	clickwheel	99999	Test Game$'
pending=$($ctl --pending)
printf '%s' "$pending" | grep -q "$(printf '^demo\tgame\tinstall\tDemo Game$')"
printf '%s' "$pending" | grep -q "$(printf '^99999\tclickwheel\tinstall\tTest Game$')"
echo "ok   install-file stages both bundles and --pending names them"

$ctl --apply "$tmp/drive" | grep -q '^ok	2$'
[ -f "$tmp/drive/Reprise/Games/demo/Manifest.plist" ]
[ -f "$tmp/drive/Reprise/Games/99999/Executable/main.bin" ]
python3 - "$tmp/drive/Reprise/Games/99999/Manifest.plist" <<'PY'
import plistlib, sys
from pathlib import Path
d = plistlib.loads(Path(sys.argv[1]).read_bytes())
assert d.get("DRM", False) is False and d.get("Verify", False) is False, d
PY
out=$($ctl --list clickwheel)
echo "$out" | grep -q '^clickwheel	99999	Test Game	1.0	[0-9]*	installed$'
out=$($ctl --list game)
echo "$out" | grep -q '^game	demo	Demo Game	1.2	[0-9]*	installed$'
echo "ok   apply installs the local homebrew game and the unencrypted .ipg"

$ctl --remove game demo | grep -q '^ok$'
$ctl --apply "$tmp/drive" | grep -q '^ok	1$'
[ ! -e "$tmp/drive/Reprise/Games/demo" ]
echo "ok   removing the local game restores the catalog state"

# ---- Store build manual firmware import ----
python3 - "$tmp" <<'PY2'
import sys, zipfile
from pathlib import Path
t = Path(sys.argv[1])
with zipfile.ZipFile(t / "firmware.zip", "w") as z:
    z.writestr("reprise.bin", "REPRISE-MANUAL")
    z.writestr("README.txt", "ignored")
PY2
VPOD_STORE_BUILD=1 $ctl --install-firmware "$tmp/firmware.zip" | grep -q '^ok\tfirmware\treprise.bin$'
[ "$(cat "$tmp/data/reprise.bin")" = "REPRISE-MANUAL" ]
echo "ok   store build imports a local firmware ZIP into the host data folder"

# ---- self-update: RepriseOS body + core extensions + our extensions ----
mkdir -p "$tmp/drive/Reprise/Firmware"
printf 'REPRISE-BODY-OLD' > "$tmp/drive/Reprise/Firmware/reprise.bin"
printf 'old-alpha' > "$tmp/drive/Reprise/Extensions/alpha.rvx"
$ctl --update-reprise | tail -1 | grep -q '^ok\treprise\tv9.9.9\t1 extensions updated$'
[ "$(cat "$tmp/drive/Reprise/Firmware/reprise.bin")" = "REPRISE-BODY-NEW" ]
[ "$(cat "$tmp/drive/.vpod/backup/reprise.bin")" = "REPRISE-BODY-OLD" ]
[ "$(cat "$tmp/drive/Reprise/Extensions/new-core.rvx")" = "RVX-new-core" ]
[ "$(cat "$tmp/drive/Reprise/Extensions/alpha.rvx")" = "RVX-new-alpha" ]
[ "$(cat "$tmp/drive/Reprise/Version/repriseos")" = "v9.9.9" ]
echo "ok   update-reprise replaces the body, installs core extensions and applies our extension updates"
if VPOD_STORE_BUILD=1 $ctl --update-reprise >/dev/null 2>&1; then
    echo "FAIL: store build allowed an online RepriseOS update" >&2
    exit 1
fi
echo "ok   store build refuses online RepriseOS updates"
if VPOD_STORE_BUILD=1 $ctl --refresh-catalog >/dev/null 2>&1; then
    echo "FAIL: store build allowed an online catalog refresh" >&2
    exit 1
fi
echo "ok   store build refuses online catalog refresh"

# ---- nested zip unwrap + store Doom -> Freedoom rename ----
python3 - "$tmp" <<'PY3'
import plistlib, sys, zipfile
from pathlib import Path
t = Path(sys.argv[1])
cw_manifest = {"GUID": "33030", "Name": "Nested Game", "Version": "1.0", "DRM": False,
               "Platforms": [{"PlatformID": 3, "ExecutablePath": "Executable/main.bin"}]}
inner = t / "inner-cw.zip"
with zipfile.ZipFile(inner, "w") as z:
    z.writestr("Game/Manifest.plist", plistlib.dumps(cw_manifest, fmt=plistlib.FMT_XML))
    z.writestr("Game/Executable/main.bin", b"bin")
with zipfile.ZipFile(t / "wrapped-cw.zip", "w") as z:
    z.writestr("__MACOSX/._junk", b"x")
    z.writestr("Wrap/inner.zip", inner.read_bytes())
PY3
$ctl --inspect-file "$tmp/wrapped-cw.zip" | grep -q '^ok\tclickwheel\t33030\tNested Game$'
$ctl --install-file "$tmp/wrapped-cw.zip" >/dev/null
$ctl --apply "$tmp/drive" >/dev/null
[ -f "$tmp/drive/Reprise/Games/33030/Manifest.plist" ]
[ -f "$tmp/drive/Reprise/Games/33030/Executable/main.bin" ]
echo "ok   nested zip unwrap installs to exact Reprise/Games/<id>/Manifest.plist"
python3 - "$here/vpod-install-ctl" <<'PY4'
import importlib.machinery, importlib.util, os, sys
from pathlib import Path
spec = importlib.util.spec_from_loader("ctl", importlib.machinery.SourceFileLoader("ctl", sys.argv[1]))
ctl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ctl)
os.environ["VPOD_STORE_BUILD"] = "1"
assert ctl._store_display_name("Doom") == "Freedoom"
os.environ["VPOD_STORE_BUILD"] = "0"
assert ctl._store_display_name("Doom") == "Doom"
PY4
echo "ok   store build renames Doom to Freedoom"

echo "test-get-more: PASS"
