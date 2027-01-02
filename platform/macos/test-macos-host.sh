#!/bin/sh
# test-macos-host.sh: automated self-check for the macOS vPod Simulator host
# bridge, capability gating, virtual drive Finder mount/unmount, folder-to-
# iTunesDB sync, photo database sync, and Developer Menu zip detection.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
export PATH="/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:$PATH"

tmp=$(mktemp -d /tmp/vpod-mac-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

export VPOD_ROOT="$root"
export VPOD_DATA_DIR="$tmp/data"
export VPOD_DISK="$tmp/vpod-drive.img"
export VPOD_POWEROFF_FLAG="$tmp/poweroff.flag"

echo "1. Checking vpod-host-ctl capability gating..."
feats=$("$here/vpod-host-ctl" features)
echo "$feats" | grep -q '^remote	yes$'
echo "$feats" | grep -q '^youtube	no$'
echo "$feats" | grep -q '^wireless	no$'

fm=$("$here/vpod-host-ctl" fm-state)
echo "$fm" | grep -q '^available	0$'
echo "$fm" | grep -q '^mode	off$'

bt=$("$here/vpod-host-ctl" bt-state)
echo "$bt" | grep -q '^power	off$'

"$here/vpod-host-ctl" system-poweroff | grep -q '^ok$'
[ -f "$VPOD_POWEROFF_FLAG" ]

echo "2-3. Checking vpod-drive-ctl init and the extension set..."
python3 "$here/vpod-drive-ctl" init "$VPOD_DISK" | grep -q '"ok": true'

off=$(python3 -c '
import struct
with open("'"$VPOD_DISK"'", "rb") as f:
    mbr = f.read(512)
lba, _ = struct.unpack_from("<II", mbr, 462+8)
print(lba * 4096)
')
exts=$(MTOOLS_SKIP_CHECK=1 mdir -b -i "$VPOD_DISK@@$off" "::/Reprise/Extensions")
echo "$exts" | grep -q 'equalizer.rvx'
# Unencrypted click-wheel games need the Homebrew extension and the RepriseOS body.
echo "$exts" | grep -q '/homebrew.rvx'
MTOOLS_SKIP_CHECK=1 mdir -i "$VPOD_DISK@@$off" "::/Reprise/Firmware/reprise.bin" >/dev/null
for gone in youtube-music extension-manager power-off y2-radio wifi; do
    if echo "$exts" | grep -q "/$gone.rvx"; then
        echo "FAIL: $gone must not be installed on macOS" >&2
        exit 1
    fi
done
MTOOLS_SKIP_CHECK=1 mdir -i "$VPOD_DISK@@$off" "::/iPod_Control/Device/Preferences" >/dev/null

echo "4. Checking vpod-install-ctl Get More catalog..."
list_out=$(python3 "$here/vpod-install-ctl" --list extension)
echo "$list_out" | grep -q 'equalizer'
if echo "$list_out" | grep -qE 'y2-radio|youtube-music'; then
    echo "FAIL: Y2 extensions must be excluded from macOS Get More catalog" >&2
    exit 1
fi

# Live/cached catalog rows must carry versions, authors and download URLs
# (nested package.url / releases / package dict schemas).
python3 - "$VPOD_DATA_DIR/install-cache/catalog-v3.json" <<'PY'
import json, sys
from pathlib import Path
p = Path(sys.argv[1])
if not p.is_file():
    sys.exit(0)  # offline: local seed catalog is used
items = json.loads(p.read_text())
for kind in ("extension", "game", "app"):
    for it in (x for x in items if x["kind"] == kind):
        if not it.get("url"):
            raise SystemExit(f"no URL for {kind} {it['id']}")
        if not it.get("version"):
            raise SystemExit(f"no version for {kind} {it['id']}")
        if kind != "extension" and it["id"] in ("2048", "dice"):
            if not it["url"].startswith("https://github.com/RepriseOS/homebrew/"):
                raise SystemExit(f"bad homebrew URL for {it['id']}: {it['url']}")
PY

# Offline synthetic catalogs + zips verify staging/apply for extensions, games and apps.
mkdir -p "$tmp/ownpack" "$tmp/fw-drive"
printf 'RVX-alpha' > "$tmp/fw-drive/alpha.rvx"
printf 'RVX-own' > "$tmp/ownpack/own.rvx"
python3 - "$tmp" <<'PY'
import json, sys, zipfile
from pathlib import Path
t = Path(sys.argv[1])
(t / "ext-cat.json").write_text(json.dumps({"extensions": [
    {"id": "alpha", "name": "Alpha", "version": "2.0", "author": "Ada",
     "category": "system", "description": "Alpha ext",
     "package": {"url": f"file://{t}/fw-drive/alpha.rvx", "size": 9}},
    {"id": "beta", "name": "Beta", "version": "1.0", "requires": ["alpha"],
     "package": {"url": f"file://{t}/fw-drive/alpha.rvx", "size": 9}},
    {"id": "bad", "name": "Bad", "version": "1.0",
     "package": {"url": f"file://{t}/fw-drive/alpha.rvx", "size": 9, "sha256": "0" * 64}},
]}))
(t / "own-cat.json").write_text(json.dumps({"extensions": [
    {"id": "own", "name": "Own", "author": "Ryan", "description": "Own ext",
     "releases": [{"version": "1.0.2", "package": {"url": "own.rvx", "size": 7}}]},
]}))
(t / "hb-cat.json").write_text(json.dumps({"entries": [
    {"id": "demo", "name": "Demo Game", "kind": "game", "version": "1.2",
     "package": {"url": f"file://{t}/demo.zip", "size": 100}},
    {"id": "calc", "name": "Calc", "kind": "app", "version": "1.0",
     "package": {"url": f"file://{t}/calc.zip", "size": 100}},
]}))
for zname, folder in (("demo.zip", "Reprise/Games/demo"), ("calc.zip", "Reprise/Apps/calc")):
    with zipfile.ZipFile(t / zname, "w") as zf:
        zf.writestr(f"{folder}/Manifest.plist", "<plist><dict/></plist>")
        zf.writestr(f"{folder}/run", "x")
# Click-wheel game: manifest with unknown keys and DRM/Verify set, plus .sinf.
import hashlib, plistlib
repo = t / "cw-repo"
(repo / "firmware/poc/games").mkdir(parents=True)
(repo / "games/clickwheel-games").mkdir(parents=True)
manifest = {"GUID": "99999", "Name": "Test Game", "Version": "1.0", "DRM": True,
            "Verify": True, "Supersede": "x",
            "Platforms": [{"PlatformID": 1, "ExecutablePath": "old.bin"},
                          {"PlatformID": 3, "ExecutablePath": "Executable/main.bin",
                           "Verify": True, "DRM": True, "GameMode": "x"}]}
cwzip = repo / "games/clickwheel-games/Test Game 1.0 [99999].zip"
with zipfile.ZipFile(cwzip, "w") as zf:
    zf.writestr("Manifest.plist", plistlib.dumps(manifest, fmt=plistlib.FMT_XML))
    zf.writestr("Manifest.plist.p7b", "p7b")
    zf.writestr("Executable/main.sinf", "sinf")
    zf.writestr("Executable/main.bin", "bin")
    zf.writestr("._junk", "junk")
    zf.writestr(".DS_Store", "ds")
(repo / "firmware/poc/games/catalog-clickwheel.tsv").write_text(
    "# kind\tid\tname\tversion\tfile\tsha256\tsize\tpublisher\treleased\n"
    f"clickwheel\t99999\tTest Game\t1.0\tTest Game 1.0 [99999].zip\t"
    f"{hashlib.sha256(cwzip.read_bytes()).hexdigest()}\t{cwzip.stat().st_size}\tTest Publisher\t2008-01-02\n")
PY
export VPOD_REPRISE_EXT_CATALOG="$tmp/ext-cat.json"
export VPOD_REPRISE_HB_CATALOG="$tmp/hb-cat.json"
export VPOD_OWN_PACKAGES="file://$tmp/ownpack"
export VPOD_OWN_CATALOG="$tmp/own-cat.json"
export VPOD_GAMES_REPO="file://$tmp/cw-repo"
export VPOD_DATA_DIR="$tmp/install-data"
export VPOD_DISK="$tmp/fw-drive"
ext_out=$(python3 "$here/vpod-install-ctl" --list extension)
echo "$ext_out" | grep -q '^extension	alpha	Alpha	2.0	9	-$'
echo "$ext_out" | grep -q '^extension	own	Own	1.0.2	7	-$'
game_out=$(python3 "$here/vpod-install-ctl" --list game)
echo "$game_out" | grep -q '^game	demo	Demo Game	1.2	'
app_out=$(python3 "$here/vpod-install-ctl" --list app)
echo "$app_out" | grep -q '^app	calc	Calc	1.0	'
if python3 "$here/vpod-install-ctl" --stage extension bad >/dev/null; then
    echo "FAIL: a package with a wrong checksum was staged" >&2
    exit 1
fi
# beta brings alpha, its dependency, and the game brings homebrew.
for spec in 'extension beta' 'extension own' 'game demo' 'app calc'; do
    set -- $spec
    python3 "$here/vpod-install-ctl" --stage "$1" "$2" | grep -q '^ok$'
done
python3 "$here/vpod-install-ctl" --apply "$VPOD_DISK" | grep -q '^ok	6$'
[ "$(cat "$tmp/fw-drive/Reprise/Extensions/alpha.rvx")" = 'RVX-alpha' ]
[ "$(cat "$tmp/fw-drive/Reprise/Extensions/own.rvx")" = 'RVX-own' ]
[ -f "$tmp/fw-drive/Reprise/Games/demo/Manifest.plist" ]
[ -f "$tmp/fw-drive/Reprise/Apps/calc/run" ]
game_after=$(python3 "$here/vpod-install-ctl" --list game)
echo "$game_after" | grep -q '^game	demo	Demo Game	1.2	.*	installed$'
app_after=$(python3 "$here/vpod-install-ctl" --list app)
echo "$app_after" | grep -q '^app	calc	Calc	1.0	.*	installed$'
python3 "$here/vpod-install-ctl" --remove extension alpha | grep -q '^ok$'
python3 "$here/vpod-install-ctl" --apply "$VPOD_DISK" | grep -q '^ok	1$'
[ -f "$tmp/fw-drive/Reprise/Extensions.removed/alpha.rvx" ]
# Click-wheel games: listed, staged from the catalog, installed for Homebrew
# with unknown manifest keys removed and DRM/Verify/signature files cleared.
cw_out=$(python3 "$here/vpod-install-ctl" --list clickwheel)
echo "$cw_out" | grep -q '^clickwheel	99999	Test Game	1.0	'
python3 "$here/vpod-install-ctl" --info clickwheel 99999 | grep -q '^author	Test Publisher$'
python3 "$here/vpod-install-ctl" --stage clickwheel 99999 | grep -q '^ok$'
python3 "$here/vpod-install-ctl" --apply "$VPOD_DISK" | grep -q '^ok	1$'
python3 - "$tmp/fw-drive/Reprise/Games/99999/Manifest.plist" <<'PY'
import plistlib, sys
from pathlib import Path
d = plistlib.loads(Path(sys.argv[1]).read_bytes())
assert d["DRM"] is False and d["Verify"] is False and "Supersede" not in d, d
p3 = [p for p in d["Platforms"] if p["PlatformID"] == 3][0]
assert p3["Verify"] is False and p3["DRM"] is False and "GameMode" not in p3, p3
root = Path(sys.argv[1]).parent
assert (root / "Executable/main.bin").is_file()
assert not list(root.rglob("*.sinf")) and not (root / "Manifest.plist.p7b").exists()
assert not list(root.rglob("._*")) and not list(root.rglob(".DS_Store"))
PY
[ "$(python3 "$here/vpod-install-ctl" --list clickwheel | cut -f6)" = installed ]
python3 "$here/vpod-install-ctl" --remove clickwheel 99999 | grep -q '^ok$'
python3 "$here/vpod-install-ctl" --apply "$VPOD_DISK" | grep -q '^ok	1$'
[ ! -e "$tmp/fw-drive/Reprise/Games/99999" ]
unset VPOD_REPRISE_EXT_CATALOG VPOD_REPRISE_HB_CATALOG VPOD_OWN_PACKAGES VPOD_OWN_CATALOG VPOD_GAMES_REPO
export VPOD_DATA_DIR="$tmp/data"
export VPOD_DISK="$tmp/vpod-drive.img"

echo "5. Checking Folder-to-iTunesDB + Photo Database sync..."
mkdir -p "$tmp/music" "$tmp/photos"
# Generate a short musical harmonic chord MP3 with ID3 tags + a real JPEG photo.
ffmpeg -y -f lavfi -i "sine=frequency=440:duration=2" \
    -metadata title="Midnight Drive" -metadata artist="vPod Acoustic" \
    -metadata album="Classic Sessions" -ar 44100 -ac 2 -b:a 192k \
    "$tmp/music/midnight-drive.mp3" >/dev/null 2>&1
ffmpeg -y -f lavfi -i "testsrc=size=640x480:duration=1" -frames:v 1 \
    "$tmp/photos/sample.jpg" >/dev/null 2>&1

sync_json=$(python3 "$here/vpod-drive-ctl" sync "$VPOD_DISK" --music "$tmp/music" --photos "$tmp/photos")
echo "$sync_json"
echo "$sync_json" | grep -q '"tracks": 1'
echo "$sync_json" | grep -q '"photos": 1'
MTOOLS_SKIP_CHECK=1 mdir -i "$VPOD_DISK@@$off" "::/iPod_Control/iTunes/iTunesDB" >/dev/null
MTOOLS_SKIP_CHECK=1 mdir -i "$VPOD_DISK@@$off" "::/Photos/Photo Database" >/dev/null

echo "6. Checking hdiutil Finder mount & unmount round-trip..."
mnt_json=$(python3 "$here/vpod-drive-ctl" mount "$VPOD_DISK")
echo "$mnt_json"
mp=$(echo "$mnt_json" | python3 -c 'import json,sys; print(json.load(sys.stdin)["mountpoint"])')
[ -f "$mp/iPod_Control/iTunes/iTunesDB" ]
umnt_json=$(python3 "$here/vpod-drive-ctl" unmount "$VPOD_DISK")
echo "$umnt_json"
echo "$umnt_json" | grep -q '"was_mounted": true'

echo "7. Checking guest preparation (reprise, osos, rockbox)..."
python3 "$here/vpod-drive-ctl" prepare-guest reprise "$VPOD_DISK" | grep -q 'reprise.bin'
python3 "$here/vpod-drive-ctl" prepare-guest osos "$VPOD_DISK" | grep -q 'osos.bin'
python3 "$here/vpod-drive-ctl" prepare-guest rockbox "$VPOD_DISK" | grep -q 'rockbox.ipod'
echo "7c. RepriseOS toggle off routes the iPod Classic entry at the stock body..."
VPOD_REPRISEOS=0 python3 "$here/vpod-drive-ctl" prepare-guest reprise "$VPOD_DISK" | grep -q 'osos.bin'
VPOD_REPRISEOS=0 python3 "$here/vpod-drive-ctl" prepare-guest reprise "$VPOD_DISK" | grep -q '"system": "reprise"'

echo "7b. Checking the folder drive: signed library, Import, removed extensions..."
fd="$tmp/folder"
mkdir -p "$fd/Reprise/Extensions"
: > "$fd/.vpod-folder-drive"
: > "$fd/Reprise/Extensions/youtube-music.rvx"
python3 "$here/vpod-drive-ctl" prepare-guest reprise "$fd" | grep -q '"PODIUM_GUID"'
[ ! -e "$fd/Reprise/Extensions/youtube-music.rvx" ]
[ -f "$fd/Reprise/Extensions.removed/youtube-music.rvx" ]
cp "$tmp/music/midnight-drive.mp3" "$fd/Import/midnight-drive.MP3"
mv "$fd/Reprise/Extensions/equalizer.rvx" "$fd/Reprise/Extensions.removed/"
python3 "$here/vpod-drive-ctl" unmount "$fd" | grep -q '"ok": true'
python3 "$here/vpod-drive-ctl" prepare-guest reprise "$fd" >/dev/null
[ ! -e "$fd/Reprise/Extensions/equalizer.rvx" ]
[ ! -e "$fd/Import/midnight-drive.MP3" ]
# mhbd + 0x30 is the hashing scheme: 1 means signed for the GUID. The track
# path must end in lower case or the guest never starts it.
python3 -c 'import sys; d=open(sys.argv[1],"rb").read(); sys.exit(d[0x30] != 1 or "drive.mp3".encode("utf-16le") not in d)' "$fd/iPod_Control/iTunes/iTunesDB"
python3 "$here/vpod-drive-ctl" install-games "$root/games/reprise/2048.zip" "$fd" | grep -q '"ok": true'
[ -f "$fd/Reprise/Games/2048/Manifest.plist" ]
[ -f "$fd/Reprise/Extensions/homebrew.rvx" ]
# A click-wheel game zip without a Reprise/Games parent goes to Reprise/Games/<GUID>
# with the Y2 manifest fix, so the Homebrew extension can start it.
python3 - "$tmp/cw.zip" <<'PY'
import plistlib, sys, zipfile
m = {"GUID": "99998", "Name": "CW", "Version": "1.0", "DRM": True, "Verify": True,
     "Supersede": "x", "Platforms": [{"PlatformID": 3, "ExecutablePath": "run.bin"}]}
with zipfile.ZipFile(sys.argv[1], "w") as z:
    z.writestr("Manifest.plist", plistlib.dumps(m, fmt=plistlib.FMT_XML))
    z.writestr("run.sinf", "sinf")
    z.writestr("run.bin", "bin")
PY
python3 "$here/vpod-drive-ctl" install-games "$tmp/cw.zip" "$fd" | grep -q '"ok": true'
[ -f "$fd/Reprise/Games/99998/Manifest.plist" ] && [ -f "$fd/Reprise/Games/99998/run.bin" ]
[ ! -e "$fd/Reprise/Games/99998/run.sinf" ]
python3 -c 'import plistlib,sys; d=plistlib.loads(open(sys.argv[1],"rb").read()); sys.exit(not (d["DRM"] is False and d["Verify"] is False and "Supersede" not in d))' "$fd/Reprise/Games/99998/Manifest.plist"

echo "7c. Checking that a first start keeps what is on the drive..."
"$here/test-drive-safety.sh"

echo "7d. Checking that the runner bridge's memory stays flat..."
"$here/test-bridge-memory.sh"

echo "7e. Checking host battery passthrough JSON and the opt-out toggle..."
"$here/test-battery-passthrough.sh"

echo "8. Checking multi-finger button combos in Trackpad Wheel Mode..."
"$here/test-trackpad-combo.sh"

echo "9. Checking the Mac microphone path into the runner's accessory/I2S capture..."
"$here/test-mic-path.sh"

echo "10. Checking the guest restart/stop notice contract (copy, policy, staged install)..."
"$here/test-restart-notices.sh"

echo "11. Checking Rockbox fork folders, backups, fork identity and real-iPod handling..."
"$here/test-rockbox-forks.sh"

echo "12. Checking the toolbar firmware-name drag handle (click vs drag)..."
"$here/test-toolbar-drag.sh"

echo "13. Checking drive-loss fail-soft: vanish watcher, clean stop, re-onboarding..."
"$here/test-drive-recovery.sh"

echo "14. Checking Get More catalog states and Games > Install from File (zip/.ipg)..."
"$here/test-get-more.sh"

echo "15. Checking media integration: guest volume mapping, media-key routing, Now Playing metadata..."
"$here/test-media.sh"

echo "16. Checking calendar .ics import/sync into the drive Calendars folder..."
"$here/test-calendar.sh"

echo "17. Checking the vPod Play main window catalogue join and install phases..."
"$here/test-preinstall-games.sh"
"$here/test-play-catalog.sh"

echo "18. Checking the shared install-progress contract (bytes + ETA, docs/INSTALL-PROGRESS.md)..."
"$here/../../tools/test-install-progress.sh"

echo "test-macos-host: PASS"
