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
export VPOD_YOUTUBE_CTL="$here/.build/iridium-youtube-ctl"
export IRIDIUM_YT_STATE_DIR="$tmp/yt"
export VPOD_POWEROFF_FLAG="$tmp/poweroff.flag"

echo "1. Checking vpod-host-ctl capability gating..."
feats=$("$here/vpod-host-ctl" features)
echo "$feats" | grep -q '^remote	yes$'
echo "$feats" | grep -q '^youtube	yes$'
echo "$feats" | grep -q '^wireless	no$'

fm=$("$here/vpod-host-ctl" fm-state)
echo "$fm" | grep -q '^available	0$'
echo "$fm" | grep -q '^mode	off$'

bt=$("$here/vpod-host-ctl" bt-state)
echo "$bt" | grep -q '^power	off$'

"$here/vpod-host-ctl" system-poweroff | grep -q '^ok$'
[ -f "$VPOD_POWEROFF_FLAG" ]

echo "2. Checking native iridium-youtube-ctl auth-state..."
"$VPOD_YOUTUBE_CTL" auth-state | grep -q '^signed_in	0'

echo "3. Checking vpod-drive-ctl init & macOS .y2 capability markers..."
python3 "$here/vpod-drive-ctl" init "$VPOD_DISK" | grep -q '"ok": true'

# Verify FAT32 markers: youtube-music has .y2; y2-radio/wifi/bluetooth do NOT.
off=$(python3 -c '
import struct
with open("'"$VPOD_DISK"'", "rb") as f:
    mbr = f.read(512)
lba, _ = struct.unpack_from("<II", mbr, 462+8)
print(lba * 4096)
')
MTOOLS_SKIP_CHECK=1 mdir -i "$VPOD_DISK@@$off" "::/Reprise/Data/Extensions/youtube-music/.y2" >/dev/null
MTOOLS_SKIP_CHECK=1 mdir -i "$VPOD_DISK@@$off" "::/Reprise/Data/Extensions/extension-manager/.y2" >/dev/null
MTOOLS_SKIP_CHECK=1 mdir -i "$VPOD_DISK@@$off" "::/Reprise/Data/Extensions/power-off/.y2" >/dev/null
if MTOOLS_SKIP_CHECK=1 mdir -i "$VPOD_DISK@@$off" "::/Reprise/Data/Extensions/y2-radio/.y2" >/dev/null 2>&1; then
    echo "FAIL: y2-radio .y2 marker must be absent on macOS" >&2
    exit 1
fi
if MTOOLS_SKIP_CHECK=1 mdir -i "$VPOD_DISK@@$off" "::/Reprise/Data/Extensions/wifi/.y2" >/dev/null 2>&1; then
    echo "FAIL: wifi .y2 marker must be absent on macOS" >&2
    exit 1
fi
MTOOLS_SKIP_CHECK=1 mdir -i "$VPOD_DISK@@$off" "::/iPod_Control/Device/Preferences" >/dev/null

echo "4. Checking vpod-install-ctl Get More catalog..."
list_out=$(python3 "$here/vpod-install-ctl" --list extension)
echo "$list_out" | grep -q 'youtube-music'
if echo "$list_out" | grep -q 'y2-radio'; then
    echo "FAIL: y2-radio must be excluded from macOS Get More catalog" >&2
    exit 1
fi

# Live/cached catalog rows must carry versions, authors and download URLs
# (nested package.url / releases / package dict schemas).
python3 - "$VPOD_DATA_DIR/install-cache/catalog-v2.json" <<'PY'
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
PY
export VPOD_REPRISE_EXT_CATALOG="$tmp/ext-cat.json"
export VPOD_REPRISE_HB_CATALOG="$tmp/hb-cat.json"
export VPOD_OWN_PACKAGES="file://$tmp/ownpack"
export VPOD_OWN_CATALOG="$tmp/own-cat.json"
export VPOD_DATA_DIR="$tmp/install-data"
export VPOD_DISK="$tmp/fw-drive"
ext_out=$(python3 "$here/vpod-install-ctl" --list extension)
echo "$ext_out" | grep -q '^extension	alpha	Alpha	2.0	9	-$'
echo "$ext_out" | grep -q '^extension	own	Own	1.0.2	7	-$'
game_out=$(python3 "$here/vpod-install-ctl" --list game)
echo "$game_out" | grep -q '^game	demo	Demo Game	1.2	'
app_out=$(python3 "$here/vpod-install-ctl" --list app)
echo "$app_out" | grep -q '^app	calc	Calc	1.0	'
for spec in 'extension alpha' 'extension own' 'game demo' 'app calc'; do
    set -- $spec
    python3 "$here/vpod-install-ctl" --stage "$1" "$2" | grep -q '^ok$'
done
python3 "$here/vpod-install-ctl" --apply "$VPOD_DISK" | grep -q '^ok	4$'
[ "$(cat "$tmp/fw-drive/Reprise/Extensions/alpha.rvx")" = 'RVX-alpha' ]
[ "$(cat "$tmp/fw-drive/Reprise/Extensions/own.rvx")" = 'RVX-own' ]
[ -f "$tmp/fw-drive/Reprise/Games/demo/Manifest.plist" ]
[ -f "$tmp/fw-drive/Reprise/Apps/calc/run" ]
game_after=$(python3 "$here/vpod-install-ctl" --list game)
echo "$game_after" | grep -q '^game	demo	Demo Game	1.2	.*	installed$'
app_after=$(python3 "$here/vpod-install-ctl" --list app)
echo "$app_after" | grep -q '^app	calc	Calc	1.0	.*	installed$'
unset VPOD_REPRISE_EXT_CATALOG VPOD_REPRISE_HB_CATALOG VPOD_OWN_PACKAGES VPOD_OWN_CATALOG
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

echo "test-macos-host: PASS"
