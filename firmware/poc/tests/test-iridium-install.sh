#!/bin/sh
# iridium-install against a small catalog, real zips served from files, and a
# faked vPod volume: listing, info, staging with requirements, apply, remove,
# errors, and listing while RepriseOS runs without mounting the volume.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
poc=$(CDPATH= cd -- "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
sum() { sha256sum "$1" | cut -c1-64; }
sz() { wc -c < "$1" | tr -d ' '; }
# zip is not in the ARM build image; python3 is. Make the same archive either way.
make_zip() {
    d=$1 out=$2; shift 2
    if command -v zip >/dev/null 2>&1; then
        (cd "$d" && zip -q -r "$out" "$@")
    else
        python3 - "$d" "$out" "$@" <<'PYZIP'
import os, sys, zipfile
d, out, names = sys.argv[1], sys.argv[2], sys.argv[3:]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for name in names:
        path = os.path.join(d, name)
        if os.path.isdir(path):
            for root, _, files in os.walk(path):
                for f in sorted(files):
                    full = os.path.join(root, f)
                    z.write(full, os.path.relpath(full, d))
        else:
            z.write(path, name)
PYZIP
    fi
}

mkdir -p "$tmp/bin" "$tmp/net/assets" "$tmp/net/games/clickwheel-games" "$tmp/net/games/reprise" "$tmp/net/games/apps" "$tmp/games" "$tmp/bundle" "$tmp/seed" \
    "$tmp/stage" "$tmp/cache" "$tmp/vol/Reprise/Games" "$tmp/vol/Reprise/Apps" \
    "$tmp/vol/Reprise/Extensions" "$tmp/build" "$tmp/build/cw" "$tmp/pack" "$tmp/pack/app/Reprise/Apps/calc" \
    "$tmp/pack/Reprise/Games/demo"
cc -std=gnu99 -O2 -Wall -Wextra -Werror -o "$tmp/bin/reprise-assemble" "$poc/reprise-assemble.c"

# Packages: two RVX, a click-wheel game with a Classic (platform 3) manifest,
# a RepriseOS game and an app.
echo "dsp payload" > "$tmp/net/assets/dsp.rvx"
echo "equalizer payload" > "$tmp/net/assets/equalizer.rvx"
echo "wifi payload" > "$tmp/bundle/wifi.rvx"
cat > "$tmp/build/cw/Manifest.plist" <<'PL'
<plist><dict>
<key>DRM</key><true/>
<key>Verify</key><true/>
<key>PlatformID</key>
<integer>3</integer>
</dict></plist>
PL
echo game > "$tmp/build/cw/Game.sinfin"
: > "$tmp/build/cw/Game.sinf"
make_zip "$tmp/build/cw" "$tmp/net/games/clickwheel-games/cw.zip" .
# A platform-1-only zip must be refused.
sed 's/<integer>3<\/integer>/<integer>1<\/integer>/' "$tmp/build/cw/Manifest.plist" > "$tmp/build/cw/Manifest1.plist"
(mv "$tmp/build/cw/Manifest1.plist" "$tmp/build/cw/Manifest.plist" && make_zip "$tmp/build/cw" "$tmp/net/games/clickwheel-games/cw1.zip" Manifest.plist && \
    sed 's/<integer>1<\/integer>/<integer>3<\/integer>/' "$tmp/build/cw/Manifest.plist" > "$tmp/build/cw/Manifest1.plist" && mv "$tmp/build/cw/Manifest1.plist" "$tmp/build/cw/Manifest.plist")
echo demo > "$tmp/pack/Reprise/Games/demo/run"
echo calc > "$tmp/pack/app/Reprise/Apps/calc/run"
make_zip "$tmp/pack" "$tmp/net/games/reprise/reprise.zip" Reprise/Games
make_zip "$tmp/pack/app" "$tmp/net/games/apps/app.zip" Reprise/Apps

printf 'clickwheel\tcw\tClick Game\t1.0\tcw.zip\t%s\t%s\n' "$(sum "$tmp/net/games/clickwheel-games/cw.zip")" "$(sz "$tmp/net/games/clickwheel-games/cw.zip")" > "$tmp/games/catalog-clickwheel.tsv"
printf 'clickwheel\told-one\tOld Game\t1.0\tcw1.zip\t%s\t%s\n' "$(sum "$tmp/net/games/clickwheel-games/cw1.zip")" "$(sz "$tmp/net/games/clickwheel-games/cw1.zip")" >> "$tmp/games/catalog-clickwheel.tsv"
printf 'reprise\tdemo\tDemo Game\t1.0\treprise.zip\t%s\t%s\n' "$(sum "$tmp/net/games/reprise/reprise.zip")" "$(sz "$tmp/net/games/reprise/reprise.zip")" > "$tmp/games/catalog-reprise.tsv"
printf 'app\tcalc\tCalculator\t1.0\tapp.zip\t%s\t%s\n' "$(sum "$tmp/net/games/apps/app.zip")" "$(sz "$tmp/net/games/apps/app.zip")" > "$tmp/games/catalog-apps.tsv"
cat > "$tmp/net/catalog-v2.json" <<JSON
{
  "schema_version": 2,
  "extensions": [
    {
      "id": "dsp",
      "name": "DSP",
      "description": "Sound effects for your iPod.",
      "author": "RepriseOS contributors",
      "releases": [
        {"version": "0.2.0", "firmware_id": "660eb6ff", "requires": [], "prerelease": false,
         "package": {"url": "assets/dsp.rvx", "sha256": "$(sum "$tmp/net/assets/dsp.rvx")", "size": $(sz "$tmp/net/assets/dsp.rvx")}}
      ]
    },
    {
      "id": "equalizer",
      "name": "Equalizer",
      "description": "Tone control & presets.",
      "author": "RepriseOS contributors",
      "releases": [
        {"version": "0.2.1", "firmware_id": "660eb6ff", "requires": ["dsp"], "prerelease": false,
         "package": {"url": "assets/equalizer.rvx", "sha256": "$(sum "$tmp/net/assets/equalizer.rvx")", "size": $(sz "$tmp/net/assets/equalizer.rvx")}}
      ]
    }
  ]
}
JSON

cat > "$tmp/bin/iridium-vpod" <<STUB
#!/bin/sh
case "\$1" in
mount) echo "\$3" >> "$tmp/mounts"; rmdir "\$2" && ln -s "$tmp/vol" "\$2" ;;
umount) rm "\$2" && mkdir "\$2" ;;
esac
STUB
cat > "$tmp/bin/pidof" <<STUB
#!/bin/sh
[ -f "$tmp/running" ] || exit 1
case "\$1" in runner-y2|podium-emulator) exit 0 ;; esac
exit 1
STUB
cat > "$tmp/bin/iridium-fetch" <<STUB
#!/bin/sh
out=\$1; size=\$2; name=\$3; shift 3
for url in "\$@"; do
    case "\$url" in
        file://*)
            src=\${url#file://}
            if [ -f "\$src" ]; then
                rm -f "\$out"; cp "\$src" "\$out" || exit 1
                total=\$(wc -c < "\$out" | tr -d ' ')
                printf '@download 0 %s %s\n' "\$total" "\$name"
                printf '@download %s %s %s\n' "\$total" "\$total" "\$name"
                exit 0
            fi ;;
    esac
done
rm -f "\$out"; exit 1
STUB
cat > "$tmp/bin/unzip" <<'STUB'
#!/bin/sh
[ "$1" = "-oq" ] && shift
archive=$1; shift
dest=.
[ "${1:-}" = "-d" ] && { dest=$2; shift 2; }
python3 - "$archive" "$dest" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as z:
    z.extractall(sys.argv[2])
PY
STUB
chmod 755 "$tmp/bin"/*

run() {
    PATH="$tmp/bin:$PATH" IRIDIUM_VPOD="$tmp/bin/iridium-vpod" IRIDIUM_FETCH="$tmp/bin/iridium-fetch" \
    IRIDIUM_REPRISE_ASSEMBLE="$tmp/bin/reprise-assemble" IRIDIUM_GAMES="$tmp/games" \
    IRIDIUM_RVX_BUNDLE="$tmp/bundle" IRIDIUM_REPRISE_SEED="$tmp/seed" \
    IRIDIUM_REPRISE_BODY="$tmp/body.bin" IRIDIUM_STAGED="$tmp/stage" \
    IRIDIUM_INSTALL_CACHE="$tmp/cache" IRIDIUM_INSTALL_STATE="$tmp/cache/installed-state.tsv" \
    IRIDIUM_GAMES_REPO="file://$tmp/net" IRIDIUM_EXTENSION_CATALOG="file://$tmp/net" \
        sh "$poc/iridium-install" "$@"
}

# Listing names everything, with no state yet.
run --list extension > "$tmp/out" || { cat "$tmp/out"; fail "list extensions failed"; }
grep -q "^extension	dsp	DSP	0.2.0	$(sz "$tmp/net/assets/dsp.rvx")	-$" "$tmp/out" || { cat "$tmp/out"; fail "dsp list row"; }
grep -q "^extension	wifi	Wi-Fi	vPod	$(sz "$tmp/bundle/wifi.rvx")	-$" "$tmp/out" || { cat "$tmp/out"; fail "wifi list row"; }
run --list game > "$tmp/out" || { cat "$tmp/out"; fail "list games failed"; }
grep -q "^game	demo	Demo Game	1.0	" "$tmp/out" || { cat "$tmp/out"; fail "game list row"; }
run --list app > "$tmp/out" || { cat "$tmp/out"; fail "list apps failed"; }
grep -q "^app	calc	Calculator	1.0	" "$tmp/out" || { cat "$tmp/out"; fail "app list row"; }
echo "PASS: list"

run --info extension dsp > "$tmp/out" || { cat "$tmp/out"; fail "info failed"; }
grep -qx "name	DSP" "$tmp/out" || { cat "$tmp/out"; fail "info name"; }
grep -qx "version	0.2.0" "$tmp/out" || { cat "$tmp/out"; fail "info version"; }
grep -qx "author	RepriseOS contributors" "$tmp/out" || { cat "$tmp/out"; fail "info author"; }
grep -qx "description	Sound effects for your iPod." "$tmp/out" || { cat "$tmp/out"; fail "info description"; }
grep -qx "needs	None" "$tmp/out" || { cat "$tmp/out"; fail "info needs"; }
run --info extension equalizer | grep -qx "needs	dsp" || fail "info dependency"
echo "PASS: info"

# Staging an extension brings its requirement too, and reports progress bytes.
run --stage extension equalizer > "$tmp/out" || { cat "$tmp/out"; fail "stage extension failed"; }
grep -q '^@download [0-9]* [1-9][0-9]* Equalizer$' "$tmp/out" || { cat "$tmp/out"; fail "no progress bytes"; }
[ -f "$tmp/stage/extension/dsp.meta" ] && [ -f "$tmp/stage/extension/equalizer.meta" ] || fail "requirements were not staged"
run --list extension | grep -q '^extension	equalizer	Equalizer	0.2.1	.*	staged$' || fail "staged state not shown"
run --unstage extension equalizer > /dev/null
[ ! -f "$tmp/stage/extension/equalizer.meta" ] && [ -f "$tmp/stage/extension/dsp.meta" ] || fail "unstage removed the wrong item"
echo "PASS: stage and unstage"

# A damaged download fails with one sentence and leaves nothing staged.
run --unstage extension dsp > /dev/null
cp "$tmp/net/assets/dsp.rvx" "$tmp/dsp.good"
echo broken > "$tmp/net/assets/dsp.rvx"
if run --stage extension dsp > "$tmp/out" 2>&1; then fail "damaged package staged"; fi
grep -q '^error	' "$tmp/out" || { cat "$tmp/out"; fail "no error sentence"; }
[ ! -f "$tmp/stage/extension/dsp.meta" ] || fail "damaged package left a stage"
mv "$tmp/dsp.good" "$tmp/net/assets/dsp.rvx"
echo "PASS: damaged package refused"

# Stage everything and apply with the guest stopped.
printf 'body' > "$tmp/body.bin"
echo "old dsp" > "$tmp/seed/dsp.rvx"
run --stage extension equalizer > /dev/null
run --stage game demo > /dev/null
run --stage clickwheel cw > /dev/null
run --stage app calc > /dev/null
# apply refuses while the guest runs.
: > "$tmp/running"
if run --apply > "$tmp/out" 2>&1; then fail "apply ran while guest was on"; fi
grep -q 'Close RepriseOS' "$tmp/out" || { cat "$tmp/out"; fail "no close message"; }
rm "$tmp/running"
: > "$tmp/mounts"
run --apply > "$tmp/out" || { cat "$tmp/out"; fail "apply failed"; }
grep -q '^installed Equalizer$' "$tmp/out" || { cat "$tmp/out"; fail "no installed line"; }
[ -f "$tmp/vol/Reprise/Extensions/equalizer.rvx" ] && [ -f "$tmp/vol/Reprise/Extensions/dsp.rvx" ] || fail "extensions not installed"
grep -q '^dsp payload$' "$tmp/vol/Reprise/Extensions/dsp.rvx" || fail "dsp content wrong"
grep -q '^dsp payload$' "$tmp/seed/dsp.rvx" || fail "shipped extension seed not updated"
[ -f "$tmp/vol/Reprise/Games/demo/run" ] || fail "game not unpacked"
[ -f "$tmp/vol/Reprise/Apps/calc/run" ] || fail "app not unpacked"
[ -f "$tmp/vol/Reprise/Games/cw/Game.sinfin" ] || fail "clickwheel not installed"
[ ! -e "$tmp/vol/Reprise/Games/cw/Game.sinf" ] || fail "sinf not removed"
grep -q '<false/>' "$tmp/vol/Reprise/Games/cw/Manifest.plist" || fail "DRM not cleared"
[ -f "$tmp/vol/Reprise/Firmware/reprise.bin" ] || fail "body not copied"
grep -q '^game:demo' "$tmp/vol/Reprise/Data/Extensions/extension-manager/installed.txt" || fail "old installed list not written"
run --list extension | grep -q '^extension	dsp	DSP	0.2.0	.*	installed$' || fail "installed state missing"
run --list clickwheel | grep -q '^clickwheel	cw	Click Game	1.0	.*	installed$' || fail "clickwheel state missing"
echo "PASS: apply"

# Listing while RepriseOS runs reads the state file and does not mount.
: > "$tmp/mounts"
: > "$tmp/running"
run --list extension | grep -q '^extension	dsp	DSP	0.2.0	.*	installed$' || fail "running list lost state"
[ ! -s "$tmp/mounts" ] || fail "listing while running mounted the volume"
rm "$tmp/running"
echo "PASS: list while running"

# A platform-1-only click-wheel game fails cleanly and does not install.
run --stage clickwheel old-one > /dev/null
if run --apply > "$tmp/out" 2>&1; then fail "platform-1 game installed"; fi
grep -q 'platform 3' "$tmp/out" || { cat "$tmp/out"; fail "no platform-3 error"; }
[ ! -e "$tmp/vol/Reprise/Games/old-one" ] || fail "bad clickwheel game left files"
[ -f "$tmp/stage/clickwheel/old-one.meta" ] || fail "failed item was not kept for retry"
run --unstage clickwheel old-one > /dev/null

# Removing moves the installed folder aside and clears its state.
run --remove game demo > /dev/null
run --apply > "$tmp/out" || { cat "$tmp/out"; fail "remove apply failed"; }
grep -q '^removed demo$' "$tmp/out" || { cat "$tmp/out"; fail "no removed line"; }
[ ! -e "$tmp/vol/Reprise/Games/demo" ] || fail "removed game still present"
[ -d "$tmp/vol/Reprise/Games.removed/demo" ] || fail "removed game not kept aside"
run --list game | grep -q '^game	demo	Demo Game	1.0	.*	-$' || fail "state not cleared after remove"
echo "PASS: remove"

# Updates compare the installed hash: stage a new build, see Update, apply.
echo "dsp new" > "$tmp/net/assets/dsp.rvx"
python3 - "$tmp/net" <<'PY'
import json,sys,hashlib,os
d=sys.argv[1]; p=os.path.join(d,'assets','dsp.rvx')
sha=hashlib.sha256(open(p,'rb').read()).hexdigest(); size=os.path.getsize(p)
path=os.path.join(d,'catalog-v2.json'); j=json.load(open(path))
for e in j['extensions']:
    if e['id']=='dsp':
        e['releases'][0]['package']['sha256']=sha; e['releases'][0]['package']['size']=size
with open(path,'w') as f: json.dump(j,f,indent=2)
PY
rm -f "$tmp/cache/catalog-v2.json"
run --list extension | grep -q '^extension	dsp	DSP	0.2.0	.*	update$' || { run --list extension; fail "update state missing"; }
run --stage extension dsp > /dev/null
run --apply > /dev/null
grep -q '^dsp new$' "$tmp/vol/Reprise/Extensions/dsp.rvx" || fail "dsp not updated"
echo "PASS: update"

echo "test-iridium-install: ok"
