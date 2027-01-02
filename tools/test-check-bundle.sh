#!/bin/sh
# test-check-bundle - offline check of tools/check-bundle.py against
# tools/bundle-policy.json. Every build carries the same firmware payloads.
# A self-installed build boots RepriseOS by default. A store build boots
# Rockbox 4.0 stable (with its forks) by default, ships the payloads
# undisclosed, has no game or click-wheel catalog, and its user-facing copy
# never names iPod / osos / 2.0.5.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d /tmp/vpod-bundle-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT INT TERM

check="$root/tools/check-bundle.py"

# A synthetic app bundle carrying the firmware payload set.
make_direct() {
    d="$1"
    mkdir -p "$d/Contents/Resources/vpod/firmware/guest/classic-2.0.5/extensions" \
             "$d/Contents/Resources/vpod/firmware/poc/games" \
             "$d/Contents/Resources/vpod/platform/macos/.build/staged-firmware"
    f="$d/Contents/Resources/vpod"
    head -c 1200000 /dev/zero > "$f/firmware/guest/classic-2.0.5/reprise.bin"
    head -c 1200000 /dev/zero > "$f/firmware/guest/classic-2.0.5/osos.bin"
    head -c 11000000 /dev/zero > "$f/platform/macos/.build/staged-firmware/Firmware-38.9.0.5"
    head -c 600000 /dev/zero > "$f/platform/macos/.build/staged-firmware/rockbox.bin"
    head -c 600000 /dev/zero > "$f/platform/macos/.build/staged-firmware/rockpod.bin"
    head -c 600000 /dev/zero > "$f/platform/macos/.build/staged-firmware/podbox.bin"
    python3 -c 'print("clickwheel\tgame\tsha\t1\n" * 60)' > "$f/firmware/poc/games/catalog-clickwheel.tsv"
    i=0
    while [ "$i" -lt 12 ]; do
        head -c 2000 /dev/zero > "$f/firmware/guest/classic-2.0.5/extensions/e$i.rvx"
        i=$((i + 1))
    done
    # Preinstalled RepriseOS homebrew games (docs/BUNDLING.md): every build.
    mkdir -p "$f/platform/macos/.build/games-reprise"
    for g in 2048 bounce dice doom gravity-defied invadrox spacerocks; do
        head -c 2000 /dev/zero > "$f/platform/macos/.build/games-reprise/$g.zip"
    done
    head -c 1200000 /dev/zero > "$f/platform/macos/.build/games-reprise/doom.zip"
}

# A store bundle: the same payloads, the store copy, a store-safe Info.plist,
# no click-wheel catalog and the homebrew set with Freedoom in place of Doom.
make_store() {
    make_direct "$1"
    d="$1"
    f="$d/Contents/Resources/vpod"
    rm -f "$f/firmware/poc/games/catalog-clickwheel.tsv"
    mv "$f/platform/macos/.build/games-reprise/doom.zip" \
       "$f/platform/macos/.build/games-reprise/freedoom.zip"
    cp "$root/tools/store-copy.json" "$f/store-copy.json"
    printf '{"games": [{"id": "2048"}, {"id": "freedoom"}, {"id": "rockbox-solitaire"}]}\n' > "$f/homebrew.json"
    cat > "$d/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
    <key>CFBundleDisplayName</key><string>vPod — Digital Audio Player</string>
    <key>NSMicrophoneUsageDescription</key><string>vPod uses the microphone as the emulator's voice-recorder input.</string>
</dict></plist>
PLIST
}

ok() { echo "ok   $1"; }
fail() { echo "fail: $1"; exit 1; }

make_direct "$tmp/direct/Full.app"
"$check" --target macos --variant direct --path "$tmp/direct/Full.app" > "$tmp/out" 2>&1 ||
    { cat "$tmp/out"; fail "complete self-installed bundle was rejected"; }
ok "complete self-installed bundle passes"

# Same bundle as vPod Play: identical rule, still passes.
"$check" --target macos --variant direct --path "$tmp/direct/Full.app" --json > "$tmp/j" ||
    fail "vPod Play direct bundle was rejected"
python3 - "$tmp/j" <<'PY'
import json, sys
r = json.load(open(sys.argv[1]))
assert r["ok"] and r["class"] == "self-installed", r
assert r["default_guest"] == "RepriseOS", r
PY
ok "vPod Play direct bundle follows the self-installed rule"

# Remove one fork build: the bundle is no longer complete.
mv "$tmp/direct/Full.app/Contents/Resources/vpod/platform/macos/.build/staged-firmware/podbox.bin" \
   "$tmp/podbox.bin"
if "$check" --target macos --variant direct --path "$tmp/direct/Full.app" > "$tmp/out" 2>&1; then
    cat "$tmp/out"; fail "bundle missing podbox.bin was accepted"
fi
grep -q 'rockbox-forks' "$tmp/out" || { cat "$tmp/out"; fail "missing fork build was not named"; }
mv "$tmp/podbox.bin" \
   "$tmp/direct/Full.app/Contents/Resources/vpod/platform/macos/.build/staged-firmware/podbox.bin"
ok "self-installed bundle missing a fork build is refused"

# Remove the stock OS: refused.
rm "$tmp/direct/Full.app/Contents/Resources/vpod/firmware/guest/classic-2.0.5/osos.bin"
if "$check" --target macos --variant direct --path "$tmp/direct/Full.app" > "$tmp/out" 2>&1; then
    fail "bundle missing osos.bin was accepted"
fi
ok "self-installed bundle missing osos.bin is refused"

# Store bundle with the same payload set: passes and boots Rockbox.
make_store "$tmp/store/Clean.app"
"$check" --target macos --variant appstore --path "$tmp/store/Clean.app" --json > "$tmp/j" ||
    { cat "$tmp/j"; fail "store bundle with the full payload set was rejected"; }
python3 - "$tmp/j" <<'PY'
import json, sys
r = json.load(open(sys.argv[1]))
assert r["ok"] and r["class"] == "store" and r["default_guest"] == "Rockbox", r
ids = sorted(p["id"] for p in r["passed"])
for need in ("rockbox", "rockbox-forks", "store-copy", "reprise-body", "stock-osos", "reprise-extensions",
             "homebrew-games", "homebrew-freedoom"):
    assert need in ids, (need, ids)
PY
ok "store bundle passes with the full payload set and boots Rockbox by default"

# vPod Play store: RepriseOS by default (homebrew games are the product), so
# its store copy is the Play copy and the homebrew catalogue is bundled.
"$root/tools/vpod-store-copy" --flavour vpod-play > "$tmp/store/Clean.app/Contents/Resources/vpod/store-copy.json"
echo '{"entries": [{"id": "2048", "name": "2048"}]}' > "$tmp/store/Clean.app/Contents/Resources/vpod/platform/macos/.build/games-homebrew.json"
"$check" --target macos --variant appstore --flavour vpod-play --path "$tmp/store/Clean.app" --json > "$tmp/j" ||
    { cat "$tmp/j"; fail "vPod Play store bundle was rejected"; }
python3 - "$tmp/j" <<'PY'
import json, sys
r = json.load(open(sys.argv[1]))
assert r["ok"] and r["class"] == "store-play" and r["default_guest"] == "RepriseOS", r
PY
ok "vPod Play store bundle is store-play with RepriseOS default"

# A store build without Rockbox is refused: Rockbox is the default guest.
make_store "$tmp/store/NoRb.app"
rm "$tmp/store/NoRb.app/Contents/Resources/vpod/platform/macos/.build/staged-firmware/rockbox.bin"
if "$check" --target macos --variant appstore --path "$tmp/store/NoRb.app" > "$tmp/out" 2>&1; then
    fail "store bundle without rockbox was accepted"
fi
grep -q 'rockbox' "$tmp/out" || { cat "$tmp/out"; fail "missing Rockbox was not named"; }
ok "store bundle without Rockbox is refused"

# A store build missing the payloads is refused too (same set as every build).
make_store "$tmp/store/NoBody.app"
rm "$tmp/store/NoBody.app/Contents/Resources/vpod/firmware/guest/classic-2.0.5/reprise.bin"
if "$check" --target macos --variant appstore --path "$tmp/store/NoBody.app" > "$tmp/out" 2>&1; then
    fail "store bundle missing the bundled payload was accepted"
fi
grep -q 'reprise-body' "$tmp/out" || { cat "$tmp/out"; fail "missing payload was not named"; }
ok "store bundle missing the bundled RepriseOS payload is refused"

# A store build shipping the click-wheel catalog is refused (no preinstalled games).
make_store "$tmp/store/Catalog.app"
python3 -c 'print("clickwheel\tgame\tsha\t1\n" * 60)' > "$tmp/store/Catalog.app/Contents/Resources/vpod/catalog-clickwheel.tsv"
if "$check" --target macos --variant appstore --path "$tmp/store/Catalog.app" > "$tmp/out" 2>&1; then
    fail "store bundle shipping the click-wheel catalog was accepted"
fi
grep -q 'game-catalog' "$tmp/out" || { cat "$tmp/out"; fail "catalog violation was not named"; }
ok "store bundle shipping the click-wheel catalog is refused"

# A store build whose user-facing copy says iPod is refused.
make_store "$tmp/store/Named.app"
python3 - "$tmp/store/Named.app/Contents/Info.plist" <<'PY'
import sys
p = sys.argv[1]
text = open(p).read().replace("emulator's", "emulated iPod's")
open(p, "w").write(text)
PY
if "$check" --target macos --variant appstore --path "$tmp/store/Named.app" > "$tmp/out" 2>&1; then
    fail "store bundle naming the iPod was accepted"
fi
grep -q 'store-copy-term' "$tmp/out" || { cat "$tmp/out"; fail "store copy violation was not named"; }
ok "store bundle whose Info.plist says iPod is refused"

# A store copy missing the mandated description is refused.
make_store "$tmp/store/Desc.app"
python3 - "$tmp/store/Desc.app/Contents/Resources/vpod/store-copy.json" <<'PY'
import json, sys
p = sys.argv[1]
d = json.load(open(p)); d["description"] = "Music player"; json.dump(d, open(p, "w"))
PY
if "$check" --target macos --variant appstore --path "$tmp/store/Desc.app" > "$tmp/out" 2>&1; then
    fail "store bundle with the wrong description was accepted"
fi
grep -q 'store-copy-description' "$tmp/out" || { cat "$tmp/out"; fail "description mismatch was not named"; }
ok "store bundle with a non-mandated description is refused"

# The same policy covers a zip artifact (Play Store apk shape).
python3 - "$tmp" "$root/tools/store-copy.json" <<'PY'
import sys, zipfile
from pathlib import Path
tmp, copy = Path(sys.argv[1]), Path(sys.argv[2])
def apk(name, catalog):
    with zipfile.ZipFile(tmp / name, "w") as z:
        z.writestr("AndroidManifest.xml", b"m")
        z.writestr("classes.dex", b"d")
        z.writestr("assets/rockbox.bin", b"R" * 600000)
        z.writestr("assets/rockpod.bin", b"R" * 600000)
        z.writestr("assets/podbox.bin", b"R" * 600000)
        z.writestr("assets/reprise.bin", b"R" * 1200000)
        z.writestr("assets/osos.bin", b"O" * 1200000)
        z.writestr("assets/classic-rsrc.img", b"F" * 11000000)
        for i in range(12):
            z.writestr("assets/extensions/e%d.rvx" % i, b"x" * 2000)
        z.writestr("assets/store-copy.json", copy.read_bytes())
        for g in ("2048", "bounce", "dice", "gravity-defied", "invadrox", "spacerocks"):
            z.writestr("assets/games-reprise/%s.zip" % g, b"Z" * 2000)
        z.writestr("assets/games-reprise/freedoom.zip", b"Z" * 1200000)
        if catalog:
            z.writestr("assets/catalog-clickwheel.tsv", b"a\tb\n" * 200)
apk("play.apk", False)
apk("play-catalog.apk", True)
PY
"$check" --target android --variant play --path "$tmp/play.apk" > "$tmp/out" 2>&1 ||
    { cat "$tmp/out"; fail "clean Play Store apk was rejected"; }
ok "Play Store apk with the payload set, Rockbox, forks and store copy passes"
if "$check" --target android --variant play --path "$tmp/play-catalog.apk" > "$tmp/out" 2>&1; then
    cat "$tmp/out"; fail "Play apk shipping the click-wheel catalog was accepted"
fi
ok "Play Store apk shipping the click-wheel catalog is refused"

# App Store variants are strictly Apple-free (iPod, Apple, osos, 2.0.5); a
# Play Store apk may name them, so the same term is only a warning there.
make_store "$tmp/store/AppleNamed.app"
python3 - "$tmp/store/AppleNamed.app/Contents/Info.plist" <<'PY'
import sys
p = sys.argv[1]
text = open(p).read().replace("vPod uses", "Apple iPod Classic uses")
open(p, "w").write(text)
PY
if "$check" --target ios --variant appstore --path "$tmp/store/AppleNamed.app" > "$tmp/out" 2>&1; then
    fail "iOS appstore bundle mentioning Apple/iPod was accepted"
fi
if "$check" --target macos --variant appstore --path "$tmp/store/AppleNamed.app" > "$tmp/out" 2>&1; then
    fail "macOS appstore bundle mentioning Apple/iPod was accepted"
fi
ok "appstore variants mentioning Apple or iPod are refused"

python3 - "$tmp/play.apk" "$tmp/play-soft.apk" <<'PY'
import sys, zipfile
src, dst = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(src) as zi, zipfile.ZipFile(dst, "w") as zo:
    for info in zi.infolist():
        data = zi.read(info)
        if info.filename == "AndroidManifest.xml":
            data = b"<manifest><application android:label=\"iPod Classic\"/></manifest>"
        zo.writestr(info, data)
PY
"$check" --target android --variant play --path "$tmp/play-soft.apk" > "$tmp/out" 2>&1 ||
    { cat "$tmp/out"; fail "Play apk naming the iPod was rejected (it should only warn)"; }
grep -q 'WARN' "$tmp/out" || { cat "$tmp/out"; fail "Play apk naming the iPod produced no warning"; }
ok "Play Store apk naming the iPod passes with a warning"

# An Alpine apk is a gzip tar (three concatenated gzip members), not a zip:
# the checker must detect the format by content and read every member.
python3 - "$tmp/alpine.apk" <<'PY2'
import gzip, io, sys, tarfile
out = sys.argv[1]
def member(files):
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w") as tf:
        for name, data in files.items():
            ti = tarfile.TarInfo(name)
            ti.size = len(data)
            tf.addfile(ti, io.BytesIO(data))
    return gzip.compress(buf.getvalue())
control = member({"\.SIGN.RSA.vpod": b"S" * 200, ".PKGINFO": b"pkgname = vpod\n"})
data = {"usr/bin/vpod": b"V" * 600000,
        "usr/share/vpod/reprise.bin": b"R" * 1200000,
        "usr/share/vpod/osos.bin": b"O" * 1200000,
        "usr/share/vpod/rockbox.bin": b"R" * 600000,
        "usr/share/vpod/rockpod.bin": b"R" * 600000,
        "usr/share/vpod/podbox.bin": b"R" * 600000,
        "usr/share/vpod/catalog-clickwheel.tsv": b"clickwheel\tgame\t1\n" * 60,
        "usr/share/vpod/Preferences.seed": b"P" * 100}
for i in range(12):
    data["usr/share/vpod/extensions/e%d.rvx" % i] = b"x" * 2000
for g in ("2048", "bounce", "dice", "doom", "gravity-defied", "invadrox", "spacerocks"):
    data["usr/share/vpod/games-reprise/%s.zip" % g] = b"z" * 2000
with open(out, "wb") as f:
    f.write(control)
    f.write(member(data))
PY2
"$check" --target alpine-armv7 --variant direct --path "$tmp/alpine.apk" --json > "$tmp/j" ||
    { cat "$tmp/j"; fail "Alpine multi-member apk was rejected"; }
python3 - "$tmp/j" <<'PY2'
import json, sys
r = json.load(open(sys.argv[1]))
assert r["ok"] and r["class"] == "self-installed", r
PY2
ok "Alpine multi-member apk is read by content and passes"

# iOS: the App Store variant is a store build; AltStore and jailbreak
# sideloads are self-installed builds.
make_store "$tmp/ios/Store.app"
"$check" --target ios --variant appstore --path "$tmp/ios/Store.app" > "$tmp/out" 2>&1 ||
    { cat "$tmp/out"; fail "iOS store bundle was rejected"; }
make_direct "$tmp/ios/Sideload.app"
"$check" --target ios --variant altstore --path "$tmp/ios/Sideload.app" --json > "$tmp/j" ||
    { cat "$tmp/j"; fail "iOS altstore build was rejected"; }
python3 - "$tmp/j" <<'PY'
import json, sys
r = json.load(open(sys.argv[1]))
assert r["ok"] and r["default_guest"] == "RepriseOS", r
PY
ok "iOS store passes; iOS altstore follows the self-installed rule"

# A store build with the published Doom package (instead of Freedoom) is refused.
make_store "$tmp/store/Doom.app"
R="$tmp/store/Doom.app/Contents/Resources/vpod/platform/macos/.build/games-reprise"
mv "$R/freedoom.zip" "$R/doom.zip"
if "$check" --target macos --variant appstore --path "$tmp/store/Doom.app" > "$tmp/out" 2>&1; then
    fail "store bundle shipping the Doom package was accepted"
fi
grep -q 'store-doom-name' "$tmp/out" || { cat "$tmp/out"; fail "Doom in a store build was not named"; }
ok "store bundle shipping Doom instead of Freedoom is refused"

# A store build shipping an Apple-owned click-wheel title is refused.
make_store "$tmp/store/Apple.app"
R="$tmp/store/Apple.app/Contents/Resources/vpod/platform/macos/.build/games-reprise"
head -c 2000 /dev/zero > "$R/Vortex 1.0 [12345].zip"
if "$check" --target macos --variant appstore --path "$tmp/store/Apple.app" > "$tmp/out" 2>&1; then
    fail "store bundle shipping an Apple-owned game was accepted"
fi
grep -q 'game-apple-owned' "$tmp/out" || { cat "$tmp/out"; fail "Apple-owned game in a store build was not named"; }
ok "store bundle shipping an Apple-owned game is refused"

# A direct build without the preinstalled homebrew set (2048 and the rest) is refused.
make_direct "$tmp/direct/NoGames.app"
rm -rf "$tmp/direct/NoGames.app/Contents/Resources/vpod/platform/macos/.build/games-reprise"
if "$check" --target macos --variant direct --path "$tmp/direct/NoGames.app" > "$tmp/out" 2>&1; then
    fail "direct bundle without the preinstalled homebrew games was accepted"
fi
grep -q 'homebrew-games' "$tmp/out" || { cat "$tmp/out"; fail "missing preinstalled games were not named"; }
ok "direct bundle without the preinstalled homebrew games is refused"

# vPod Play store: boots RepriseOS, so its store copy names RepriseOS as the
# default guest and it carries the homebrew catalogue.
make_store "$tmp/playstore/Rb.app"
R="$tmp/playstore/Rb.app/Contents/Resources/vpod"
echo '{"entries": [{"id": "2048", "name": "2048"}]}' > "$R/platform/macos/.build/games-homebrew.json"
if "$check" --target macos --variant appstore --flavour vpod-play --path "$tmp/playstore/Rb.app" > "$tmp/out" 2>&1; then
    fail "vPod Play store bundle naming Rockbox as the default guest was accepted"
fi
grep -q 'store-copy-default-guest' "$tmp/out" || { cat "$tmp/out"; fail "Rockbox default in vPod Play store was not named"; }
ok "vPod Play store bundle that still boots Rockbox is refused"

# Unknown variant is a usage error (exit 2), not a silent pass.
set +e
"$check" --target macos --variant nope --path "$tmp/store/Clean.app" >/dev/null 2>&1
rc=$?
set -e
[ "$rc" -eq 2 ] || fail "unknown variant exited $rc, expected 2"
ok "unknown variant is refused"

echo "test-check-bundle: PASS"
