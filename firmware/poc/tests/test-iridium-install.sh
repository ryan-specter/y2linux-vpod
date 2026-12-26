#!/bin/sh
# iridium-install against small catalogs, real zips served from files, and a
# faked vPod volume: listing, info, staging with requirements, apply, remove,
# errors, listing while RepriseOS runs without mounting the volume, and a card
# on which nothing was ever installed.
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

mkdir -p "$tmp/bin" "$tmp/net/assets" "$tmp/net/games/clickwheel-games" "$tmp/net/homebrew" \
    "$tmp/net/own/rockbox" "$tmp/games" "$tmp/seed" "$tmp/own-shipped/rockbox" \
    "$tmp/stage" "$tmp/cache" "$tmp/data" "$tmp/rb-disk/.rockbox/rocks/apps" \
    "$tmp/vol/Reprise/Games" "$tmp/vol/Reprise/Apps" "$tmp/vol/Reprise/Extensions" \
    "$tmp/vol/.rockbox/rocks/apps" "$tmp/build" "$tmp/build/cw" "$tmp/pack" \
    "$tmp/pack/app/Reprise/Apps/calc" "$tmp/pack/Reprise/Games/demo"
cc -std=gnu99 -O2 -Wall -Wextra -Werror -o "$tmp/bin/reprise-assemble" "$poc/reprise-assemble.c"

# Packages: two RVX, a click-wheel game with a Classic (platform 3) manifest,
# a RepriseOS game and an app.
echo "dsp payload" > "$tmp/net/assets/dsp.rvx"
echo "equalizer payload" > "$tmp/net/assets/equalizer.rvx"
printf 'addon-payload' > "$tmp/net/own/rockbox/myaddon.rock"
printf 'myaddon\tMy Add-on\t1.0.0\t%s\t%s\tmyaddon.rock\n' \
    "$(sum "$tmp/net/own/rockbox/myaddon.rock")" "$(sz "$tmp/net/own/rockbox/myaddon.rock")" \
    > "$tmp/net/own/rockbox/catalog-v1.tsv"
# One of our own: its texts stand behind the id, as in a built extension.
printf 'RVX1\001\002\0wifi\0Wi-Fi\0Join a network from Settings.\0000.1.0\0Iridium\0\377code' > "$tmp/seed/wifi.rvx"
cat > "$tmp/build/cw/Manifest.plist" <<'PL'
<plist><dict>
<key>DRM</key><true/>
<key>Verify</key><true/>
<key>PlatformID</key>
<integer>3</integer>
<key>GameMode</key><integer>1</integer>
<key>Supersede</key><true/>
<key>PreviewArtwork</key>
<string>Art/preview.png</string>
<key>LocalizedNames</key><dict><key>fr</key><string>Jeu</string></dict>
<key>Files</key><array><dict><key>Path</key><string>Game.sinfin</string>
<key>Digest2</key><string>00ff</string><key>Verify</key><true/></dict></array>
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
echo '<plist><dict><key>Version</key><string>1.0</string></dict></plist>' > "$tmp/pack/Reprise/Games/demo/Manifest.plist"
echo calc > "$tmp/pack/app/Reprise/Apps/calc/run"
make_zip "$tmp/pack" "$tmp/net/homebrew/demo.zip" Reprise/Games
make_zip "$tmp/pack/app" "$tmp/net/homebrew/calc.zip" Reprise/Apps

for z in "cw	Click Game	cw.zip	Example Games Ltd.	2008-08-25" "old-one	Old Game	cw1.zip	Example Games Ltd.	2007"; do
    file=$(printf '%s' "$z" | cut -f3)
    printf 'clickwheel\t%s\t1.0\t%s\t%s\t%s\t%s\n' "$(printf '%s' "$z" | cut -f1,2)" "$file" \
        "$(sum "$tmp/net/games/clickwheel-games/$file")" "$(sz "$tmp/net/games/clickwheel-games/$file")" "$(printf '%s' "$z" | cut -f4,5)"
done > "$tmp/games/catalog-clickwheel.tsv"
# RepriseOS's list of homebrew: a game with its controls, and an app without a description.
homebrew() { # DEMO-VERSION
    cat <<JSON
{"schema": 1, "entries": [
  {"id": "demo", "name": "Demo Game", "kind": "game", "repo": "Example/demo", "description": "Slide the tiles.",
   "controls": [{"input": "Wheel", "action": "Turn the ship."}, {"input": "Center", "action": "Fire."}],
   "version": "$1", "package": {"url": "https://example.invalid/homebrew/demo.zip", "size": $(sz "$tmp/net/homebrew/demo.zip"), "sha256": "$(sum "$tmp/net/homebrew/demo.zip")"}},
  {"id": "calc", "name": "Calculator", "kind": "app", "repo": "Example/calc",
   "version": "1.0", "package": {"url": "https://example.invalid/homebrew/calc.zip", "size": $(sz "$tmp/net/homebrew/calc.zip"), "sha256": "$(sum "$tmp/net/homebrew/calc.zip")"}}
]}
JSON
}
homebrew 1.0 > "$tmp/games/homebrew.json"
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
    src=
    case "\$url" in
        https://example.invalid/*) src=$tmp/net/\${url#https://example.invalid/} ;;
        file://*) src=\${url#file://} ;;
        https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/*)
            src=$tmp/net/primary-raw/\${url#https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/} ;;
        https://media.githubusercontent.com/media/ryan-specter/y2linux-vpod/main/*)
            src=$tmp/net/primary-media/\${url#https://media.githubusercontent.com/media/ryan-specter/y2linux-vpod/main/} ;;
        https://raw.githubusercontent.com/y1-community/y2linux-vpod/main/*)
            src=$tmp/net/mirror/\${url#https://raw.githubusercontent.com/y1-community/y2linux-vpod/main/} ;;
        https://media.githubusercontent.com/media/y1-community/y2linux-vpod/main/*)
            src=$tmp/net/mirror/\${url#https://media.githubusercontent.com/media/y1-community/y2linux-vpod/main/} ;;
    esac
    if [ -n "\$src" ] && [ -f "\$src" ]; then
        rm -f "\$out"; cp "\$src" "\$out" || exit 1
        total=\$(wc -c < "\$out" | tr -d ' ')
        printf '@download 0 %s %s\n' "\$total" "\$name"
        printf '@download %s %s %s\n' "\$total" "\$total" "\$name"
        exit 0
    fi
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
    IRIDIUM_REPRISE_SEED="$tmp/seed" IRIDIUM_HOMEBREW_CATALOG="file://$tmp/net/homebrew.json" \
    IRIDIUM_REPRISE_BODY="$tmp/body.bin" IRIDIUM_STAGED="$tmp/stage" \
    IRIDIUM_INSTALL_CACHE="$tmp/cache" IRIDIUM_INSTALL_STATE="$tmp/cache/installed-state.tsv" \
    IRIDIUM_GAMES_REPO="file://$tmp/net" IRIDIUM_EXTENSION_CATALOG="file://$tmp/net" \
    IRIDIUM_OWN_PACKAGES="file://$tmp/net/own" IRIDIUM_OWN_CATALOG="file://$tmp/net/own/catalog-v1.json" \
    IRIDIUM_OWN_SHIPPED="$tmp/own-shipped" IRIDIUM_OWN_CACHE="$tmp/cache/own-catalog.json" \
    IRIDIUM_ROCKBOX_CATALOG="file://$tmp/net/own/rockbox/catalog-v1.tsv" \
    IRIDIUM_ROCKBOX_CACHE="$tmp/cache/rockbox-catalog.tsv" \
    IRIDIUM_DATA="$tmp/data" IRIDIUM_RB_DISK="$tmp/rb-disk" \
    IRIDIUM_ROCKBOX_ADDONS="$tmp/missing-addons" \
        sh "$poc/iridium-install" "$@"
}

# The same command with the default public game repository addresses, so the
# y1-community mirror can be exercised without changing the script.
run_default() {
    PATH="$tmp/bin:$PATH" IRIDIUM_VPOD="$tmp/bin/iridium-vpod" IRIDIUM_FETCH="$tmp/bin/iridium-fetch" \
    IRIDIUM_REPRISE_ASSEMBLE="$tmp/bin/reprise-assemble" IRIDIUM_GAMES="$tmp/games" \
    IRIDIUM_REPRISE_SEED="$tmp/seed" IRIDIUM_HOMEBREW_CATALOG="file://$tmp/net/homebrew.json" \
    IRIDIUM_REPRISE_BODY="$tmp/body.bin" IRIDIUM_STAGED="$tmp/stage" \
    IRIDIUM_INSTALL_CACHE="$tmp/cache" IRIDIUM_INSTALL_STATE="$tmp/cache/installed-state.tsv" \
    IRIDIUM_EXTENSION_CATALOG="file://$tmp/net" \
        sh "$poc/iridium-install" "$@"
}

# Listing names everything, with no state yet.
run --list extension > "$tmp/out" || { cat "$tmp/out"; fail "list extensions failed"; }
grep -q "^extension	dsp	DSP	0.2.0	$(sz "$tmp/net/assets/dsp.rvx")	-$" "$tmp/out" || { cat "$tmp/out"; fail "dsp list row"; }
grep -q "^extension	wifi	Wi-Fi	0.1.0	$(sz "$tmp/seed/wifi.rvx")	-$" "$tmp/out" || { cat "$tmp/out"; fail "wifi list row"; }
run --list game > "$tmp/out" || { cat "$tmp/out"; fail "list games failed"; }
grep -q "^game	demo	Demo Game	1.0	" "$tmp/out" || { cat "$tmp/out"; fail "game list row"; }
run --list app > "$tmp/out" || { cat "$tmp/out"; fail "list apps failed"; }
grep -q "^app	calc	Calculator	1.0	" "$tmp/out" || { cat "$tmp/out"; fail "app list row"; }
echo "PASS: list, games and apps from the copy in the firmware while there is no network"

run --info extension dsp > "$tmp/out" || { cat "$tmp/out"; fail "info failed"; }
grep -qx "name	DSP" "$tmp/out" || { cat "$tmp/out"; fail "info name"; }
grep -qx "version	0.2.0" "$tmp/out" || { cat "$tmp/out"; fail "info version"; }
grep -qx "author	RepriseOS contributors" "$tmp/out" || { cat "$tmp/out"; fail "info author"; }
grep -qx "description	Sound effects for your iPod." "$tmp/out" || { cat "$tmp/out"; fail "info description"; }
grep -qx "needs	None" "$tmp/out" || { cat "$tmp/out"; fail "info needs"; }
# Ours, from the file; a click-wheel game, from its iTunes record; homebrew, with
# the controls a new owner needs.
info() { # KIND ID LINE...
    run --info "$1" "$2" > "$tmp/out" || { cat "$tmp/out"; fail "info $1 $2 failed"; }
    what="$1 $2"; shift 2
    for line in "$@"; do grep -qxF "$line" "$tmp/out" || { cat "$tmp/out"; fail "info $what: no line '$line'"; }; done
}
info extension equalizer "needs	DSP"
info extension wifi "name	Wi-Fi" "version	0.1.0" "author	Iridium" "description	Join a network from Settings."
info clickwheel cw "name	Click Game" "author	Example Games Ltd." "icon	game" \
    "description	A click-wheel game from the iTunes Store, released 25 August 2008. You play it with the wheel and the buttons."
info clickwheel old-one \
    "description	A click-wheel game from the iTunes Store, released 2007. You play it with the wheel and the buttons."
info game demo "version	1.0" "description	Slide the tiles. Wheel: Turn the ship. Center: Fire."
info app calc "name	Calculator" "description	"
echo "PASS: info"

# Staging an extension brings its requirement too, and reports progress bytes.
run --stage extension equalizer > "$tmp/out" || { cat "$tmp/out"; fail "stage extension failed"; }
grep -q '^@download [0-9]* [1-9][0-9]* Equalizer$' "$tmp/out" || { cat "$tmp/out"; fail "no progress bytes"; }
[ -f "$tmp/stage/extension/dsp.meta" ] && [ -f "$tmp/stage/extension/equalizer.meta" ] || fail "requirements were not staged"
run --list extension > "$tmp/out" || { cat "$tmp/out"; fail "list extension after stage"; }
grep -q '^extension	equalizer	Equalizer	0.2.1	.*	staged$' "$tmp/out" || fail "staged state not shown"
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
run --stage extension wifi > /dev/null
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
cmp -s "$tmp/seed/wifi.rvx" "$tmp/vol/Reprise/Extensions/wifi.rvx" || fail "an extension from the firmware's own set was not installed"
[ ! -e "$tmp/vol/Reprise/Installing" ] || fail "the work folder stayed on the card"
[ -f "$tmp/vol/Reprise/Games/cw/Game.sinfin" ] || fail "clickwheel not installed"
[ ! -e "$tmp/vol/Reprise/Games/cw/Game.sinf" ] || fail "sinf not removed"
# The iPod software loses its place at a key it does not know, and the game does
# not start: those keys and their values are gone, everything else is as it was.
plain_check() { # FILE
    [ "$(tr -d '\n' < "$1")" = '<plist><dict><key>DRM</key><false/><key>Verify</key><false/><key>PlatformID</key><integer>3</integer><key>LocalizedNames</key><dict><key>fr</key><string>Jeu</string></dict><key>Files</key><array><dict><key>Path</key><string>Game.sinfin</string><key>Verify</key><false/></dict></array></dict></plist>' ] ||
        { cat "$1"; fail "the manifest of $1 is not one the iPod can read"; }
}
plain_check "$tmp/vol/Reprise/Games/cw/Manifest.plist"
# A game that was installed earlier, or copied from a computer, is put right too.
cp "$tmp/build/cw/Manifest.plist" "$tmp/vol/Reprise/Games/cw/Manifest.plist"
run --fix-games "$tmp/vol" > "$tmp/out" || { cat "$tmp/out"; fail "fix-games failed"; }
plain_check "$tmp/vol/Reprise/Games/cw/Manifest.plist"
echo "PASS: game manifests the iPod can read"
[ -f "$tmp/vol/Reprise/Firmware/reprise.bin" ] || fail "body not copied"
grep -q '^game:demo' "$tmp/vol/Reprise/Data/Extensions/extension-manager/installed.txt" || fail "old installed list not written"
run --list extension > "$tmp/out" || { cat "$tmp/out"; fail "list extension after apply"; }
grep -q '^extension	dsp	DSP	0.2.0	.*	installed$' "$tmp/out" || fail "installed state missing"
run --list clickwheel > "$tmp/out" || { cat "$tmp/out"; fail "list clickwheel after apply"; }
grep -q '^clickwheel	cw	Click Game	1.0	.*	installed$' "$tmp/out" || fail "clickwheel state missing"
echo "PASS: apply"

# Listing while RepriseOS runs reads the state file and does not mount.
: > "$tmp/mounts"
: > "$tmp/running"
run --list extension > "$tmp/out" || { cat "$tmp/out"; fail "running list failed"; }
grep -q '^extension	dsp	DSP	0.2.0	.*	installed$' "$tmp/out" || fail "running list lost state"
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
run --list game > "$tmp/out" || { cat "$tmp/out"; fail "list game after remove"; }
grep -q '^game	demo	Demo Game	1.0	.*	-$' "$tmp/out" || fail "state not cleared after remove"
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
run --list extension > "$tmp/out" || { cat "$tmp/out"; fail "list extension for update"; }
grep -q '^extension	dsp	DSP	0.2.0	.*	update$' "$tmp/out" || { cat "$tmp/out"; fail "update state missing"; }
run --stage extension dsp > /dev/null
run --apply > /dev/null
grep -q '^dsp new$' "$tmp/vol/Reprise/Extensions/dsp.rvx" || fail "dsp not updated"
echo "PASS: update"

# A homebrew game is updated by its version, and the new folder replaces the old one.
run --stage game demo > /dev/null && run --apply > /dev/null || fail "demo did not come back"
run --list game > "$tmp/out" || { cat "$tmp/out"; fail "list game after reinstall"; }
grep -q '^game	demo	Demo Game	1.0	.*	installed$' "$tmp/out" || fail "homebrew installed state missing"
rm "$tmp/pack/Reprise/Games/demo/run"
echo demo2 > "$tmp/pack/Reprise/Games/demo/run2"
echo '<plist><dict><key>Version</key><string>1.1</string></dict></plist>' > "$tmp/pack/Reprise/Games/demo/Manifest.plist"
rm "$tmp/net/homebrew/demo.zip"
make_zip "$tmp/pack" "$tmp/net/homebrew/demo.zip" Reprise/Games
homebrew 1.1 > "$tmp/net/homebrew.json"
run --list game > "$tmp/out" || { cat "$tmp/out"; fail "list game for update"; }
grep -q '^game	demo	Demo Game	1.1	.*	update$' "$tmp/out" || { cat "$tmp/out"; fail "homebrew update not offered"; }
run --stage game demo > /dev/null && run --apply > /dev/null || fail "homebrew update failed"
[ -f "$tmp/vol/Reprise/Games/demo/run2" ] && [ ! -e "$tmp/vol/Reprise/Games/demo/run" ] || fail "the old version's files stayed"
run --list game > "$tmp/out" || { cat "$tmp/out"; fail "list game after update"; }
grep -q '^game	demo	Demo Game	1.1	.*	installed$' "$tmp/out" || fail "homebrew update not noted"
echo "PASS: homebrew update by version"

# While RepriseOS runs the lists read what the last mount noted.
rm "$tmp/cache/installed-state.tsv"
run --note-installed "$tmp/vol" || fail "note-installed failed"
: > "$tmp/running"
run --list game > "$tmp/out" || { cat "$tmp/out"; fail "note-installed list failed"; }
grep -q '^game	demo	Demo Game	1.1	.*	installed$' "$tmp/out" || fail "note-installed was not used"
rm "$tmp/running"
echo "PASS: what is installed is noted from a mount"

# A package that arrives whole but cannot be unpacked is dropped, so it does not
# stand in the way of the others for ever.
echo "not a zip" > "$tmp/net/games/clickwheel-games/cw.zip"
awk -F '	' -v OFS='	' -v sha="$(sum "$tmp/net/games/clickwheel-games/cw.zip")" '$2 == "cw" { $6 = sha } { print }' \
    "$tmp/games/catalog-clickwheel.tsv" > "$tmp/games/new" && mv "$tmp/games/new" "$tmp/games/catalog-clickwheel.tsv"
rm -r "$tmp/vol/Reprise/Games/cw"
run --stage clickwheel cw > /dev/null || fail "stage of the bad package"
if run --apply > "$tmp/out" 2>/dev/null; then fail "a bad package was installed"; fi
grep -q "^error	Click Game can't be unpacked. Install it again.$" "$tmp/out" || { cat "$tmp/out"; fail "no sentence for a bad package"; }
[ ! -e "$tmp/stage/clickwheel/cw.meta" ] && [ ! -e "$tmp/vol/Reprise/Installing" ] || fail "the bad package stayed"
run --apply > "$tmp/out" || { cat "$tmp/out"; fail "empty apply failed"; }
grep -q '^ok	Nothing staged$' "$tmp/out" || fail "a bad package blocks the next apply"
echo "PASS: bad package dropped"

# A new owner's card: set up a minute ago, nothing installed, not even the folders.
rm -r "$tmp/vol" "$tmp/cache" "$tmp/stage"
mkdir -p "$tmp/vol/iPod_Control/Device"
make_zip "$tmp/build/cw" "$tmp/net/games/clickwheel-games/new.zip" .
printf 'clickwheel\tcw\tClick Game\t1.0\tnew.zip\t%s\t%s\tExample Games Ltd.\t2007\n' \
    "$(sum "$tmp/net/games/clickwheel-games/new.zip")" "$(sz "$tmp/net/games/clickwheel-games/new.zip")" > "$tmp/games/catalog-clickwheel.tsv"

# Click-wheel games use our repository first. If it serves an LFS pointer (or
# nothing), the y1-community mirror is tried next.
mkdir -p "$tmp/net/primary-raw/games/clickwheel-games" "$tmp/net/mirror/games/clickwheel-games"
printf 'version https://git-lfs.github.com/spec/v1\noid sha256:0000\nsize 1\n' \
    > "$tmp/net/primary-raw/games/clickwheel-games/new.zip"
cp "$tmp/net/games/clickwheel-games/new.zip" "$tmp/net/mirror/games/clickwheel-games/new.zip"
rm -rf "$tmp/stage/clickwheel"
run_default --stage clickwheel cw > "$tmp/out" || { cat "$tmp/out"; fail "mirror fallback for a click-wheel game"; }
[ -f "$tmp/stage/clickwheel/cw.meta" ] && [ -f "$tmp/stage/clickwheel/cw.pkg" ] || fail "mirror fallback did not stage the game"
run_default --unstage clickwheel cw > /dev/null
rm -f "$tmp/net/mirror/games/clickwheel-games/new.zip"
if run_default --stage clickwheel cw > "$tmp/out" 2>&1; then fail "an LFS pointer was staged"; fi
grep -q 'Git LFS pointer' "$tmp/out" || { cat "$tmp/out"; fail "no plain sentence for an LFS pointer"; }
echo "PASS: click-wheel game repository fallback"

for kind in clickwheel game app extension; do
    run --list "$kind" > "$tmp/out" || { cat "$tmp/out"; fail "list $kind on a new card"; }
    [ -s "$tmp/out" ] && ! grep -qv '	-$' "$tmp/out" || { cat "$tmp/out"; fail "a new card shows something installed"; }
done
run --stage clickwheel cw > /dev/null && run --stage game demo > /dev/null &&
    run --stage app calc > /dev/null && run --stage extension equalizer > /dev/null || fail "stage for a new card"
run --apply > "$tmp/out" || { cat "$tmp/out"; fail "apply on a new card"; }
for f in Games/cw/Game.sinfin Games/demo/run2 Apps/calc/run Extensions/equalizer.rvx Extensions/dsp.rvx; do
    [ -f "$tmp/vol/Reprise/$f" ] || fail "a new card has no Reprise/$f"
done
plain_check "$tmp/vol/Reprise/Games/cw/Manifest.plist"
run --list clickwheel > "$tmp/out" || { cat "$tmp/out"; fail "list clickwheel on new card"; }
grep -q '	installed$' "$tmp/out" || fail "a new card does not show its first game"
echo "PASS: first installs on a new card"

# Another empty card, and nobody has listed it: the note still speaks of the last one.
rm -r "$tmp/vol/Reprise/Games/cw"
run --stage clickwheel cw > /dev/null && [ -f "$tmp/stage/clickwheel/cw.pkg" ] ||
    fail "the note about the last card stopped an install"
echo "PASS: a card nobody has looked at yet"

# Rockbox kind: --list usage error, list/info/stage/apply, and backslash fname rejection.
if run --list > "$tmp/out" 2>&1; then fail "--list without kind succeeded"; fi
grep -q 'rockbox' "$tmp/out" || { cat "$tmp/out"; fail "--list usage error omits rockbox"; }
run --list rockbox > "$tmp/out" || { cat "$tmp/out"; fail "list rockbox failed"; }
grep -q '^rockbox	myaddon	My Add-on	1.0.0	' "$tmp/out" || { cat "$tmp/out"; fail "rockbox list row"; }
info rockbox myaddon "name	My Add-on" "version	1.0.0" "state	-"
run --stage rockbox myaddon > "$tmp/out" || { cat "$tmp/out"; fail "stage rockbox failed"; }
[ -f "$tmp/stage/rockbox/myaddon.meta" ] && [ -f "$tmp/stage/rockbox/myaddon.pkg" ] || fail "rockbox stage files missing"
run --list rockbox > "$tmp/out" || { cat "$tmp/out"; fail "list rockbox staged failed"; }
grep -q '^rockbox	myaddon	My Add-on	1.0.0	.*	staged$' "$tmp/out" || fail "rockbox staged state missing"
mkdir -p "$tmp/vol/.rockbox/rocks/apps"
run --apply > "$tmp/out" || { cat "$tmp/out"; fail "apply rockbox failed"; }
cmp -s "$tmp/net/own/rockbox/myaddon.rock" "$tmp/vol/.rockbox/rocks/apps/myaddon.rock" || fail "rockbox add-on not installed on vol"
cmp -s "$tmp/net/own/rockbox/myaddon.rock" "$tmp/rb-disk/.rockbox/rocks/apps/myaddon.rock" || fail "rockbox add-on not installed on rb-disk"

# Reject a backslash fname in stage/rockbox during --apply.
mkdir -p "$tmp/stage/rockbox"
printf 'kind=rockbox\nid=bad\nname=Bad\nfile=foo\\bar.rock\n' > "$tmp/stage/rockbox/bad.meta"
printf 'x' > "$tmp/stage/rockbox/bad.pkg"
if run --apply > "$tmp/out" 2>&1; then fail "backslash rockbox fname was accepted"; fi
grep -q 'Bad Rockbox add-on: bad' "$tmp/out" || { cat "$tmp/out"; fail "no error for backslash rockbox fname"; }
[ ! -e "$tmp/stage/rockbox/bad.meta" ] || fail "bad rockbox meta was not removed"
rm -f "$tmp/stage/rockbox/bad.pkg"
echo "PASS: rockbox listing, staging, and backslash fname rejection"

echo "test-iridium-install: ok"
