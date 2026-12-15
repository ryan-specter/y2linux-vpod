#!/bin/sh
# Checks the game bundle installer where no player is needed.
#
# Builds real .ipg archives (the zip with Manifest.plist that iTunes delivers),
# installs them into both supported layouts, and checks the list, verify,
# replace, remove and path-traversal behaviour. Runs the tool with the system
# shell and tools the player ships (unzip, sha256sum, sed, awk), so a failure
# here is also a portability failure.
#
# Usage: sh firmware/poc/tests/test-games.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
tool="$poc/podium-games"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

# ---- a bundle in the shape iTunes downloads -------------------------------
# Four games: encrypted, one-line unencrypted, DRM-only and missing-executable.
python3 - "$tmp" <<'PY'
import os, sys, zipfile

root = sys.argv[1]

def plist(name, guid, path, drm, one_line=False):
    drm_tag = "true" if drm else "false"
    if one_line:
        return (f'<plist version="1.0"><dict><key>name</key><string>{name}</string>'
                f'<key>GUID</key><string>{guid}</string><key>Version</key><string>1.1</string>'
                f'<key>ExecutablePath</key><string>{path}</string>'
                f'<key>DRM</key><{drm_tag}/></dict></plist>')
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>name</key>
    <string>{name}</string>
    <key>GUID</key>
    <string>{guid}</string>
    <key>Version</key>
    <string>1.1</string>
    <key>ExecutablePath</key>
    <string>{path}</string>
    <key>DRM</key>
    <{drm_tag}/>
</dict>
</plist>
"""

def bundle(path, name, guid, drm, one_line=False):
    with zipfile.ZipFile(path, "w") as z:
        z.writestr("Manifest.plist",
                   plist(name, guid, "Executables/game.bin", drm, one_line))
        z.writestr("Executables/game.bin", b"\x00" * 64)
        z.writestr("iTunesArtwork", b"jpeg")
        if drm:
            z.writestr("Executables/game.sinf", b"signature")

bundle(os.path.join(root, "zuma.ipg"), "Zuma", "com.popcap.zuma", True)
# A one-line plist (no whitespace between tags) must parse as well.
bundle(os.path.join(root, "bejeweled.ipg"), "Bejeweled", "com.popcap.bejeweled", False, True)
# DRM true without a .sinf is still an encrypted bundle.
bundle(os.path.join(root, "drmonly.ipg"), "DrmOnly", "com.example.drmonly", True)
# No ExecutablePath: install and verify must both refuse it.
noexe = '<plist><dict><key>name</key><string>NoExe</string><key>GUID</key><string>com.example.noexe</string></dict></plist>'
with zipfile.ZipFile(os.path.join(root, "noexe.ipg"), "w") as z:
    z.writestr("Manifest.plist", noexe)
with open(os.path.join(root, "noexe.plist"), "w") as f:
    f.write(noexe)

# A deliberately hostile archive: a member may not escape the volume.
with zipfile.ZipFile(os.path.join(root, "slip.ipg"), "w") as z:
    z.writestr("Manifest.plist", plist("Slip", "com.example.slip", "x.bin", False))
    z.writestr("../escaped", b"no")

# An executable path may not climb out of the game directory.
with zipfile.ZipFile(os.path.join(root, "unsafe.ipg"), "w") as z:
    z.writestr("Manifest.plist",
               plist("Unsafe", "com.example.unsafe", "../Manifest.plist", False))

# A bundle path with spaces must survive the shell quoting.
bundle(os.path.join(root, "with space.ipg"), "Spaced", "com.example.spaced", False)

# A multi-executable encrypted bundle (Spore's shape): three executables, three
# signatures and a signed manifest sidecar.
with zipfile.ZipFile(os.path.join(root, "spore.ipg"), "w") as z:
    z.writestr("Manifest.plist", plist("Spore Origins", "15010",
               "Executables/Spore_9955890.bin", True))
    z.writestr("Manifest.plist.p7b", b"manifest-signature")
    for n in ("Spore_9955889", "Spore_9955890", "Spore_9955892"):
        z.writestr(f"Executables/{n}.bin", f"original-{n}".encode())
        z.writestr(f"Executables/{n}.sinf", f"sinf-{n}".encode())
PY

sh -n "$tool" || fail "podium-games has a syntax error"

# ---- classic layout -------------------------------------------------------
classic="$tmp/classic"
mkdir -p "$classic/iPod_Control"
"$tool" --root "$classic" --layout classic install "$tmp/zuma.ipg" > "$tmp/out" \
    || fail "install into the classic layout failed"
grep -q "installed Zuma as com.popcap.zuma (encrypted)" "$tmp/out" \
    || fail "encrypted install was not reported as encrypted"
[ -f "$classic/iPod_Control/Games_RO/com.popcap.zuma/Manifest.plist" ] \
    || fail "classic game folder is missing"
[ -f "$classic/iPod_Control/Games_RO/com.popcap.zuma/Executables/game.sinf" ] \
    || fail "the signature was not copied"
[ ! -e "$classic/iPod_Control/Games" ] || fail "classic install used the video directory"

"$tool" --root "$classic" --layout classic list > "$tmp/list" || fail "classic list failed"
grep -q "Zuma	com.popcap.zuma	yes" "$tmp/list" || fail "classic list misses Zuma as encrypted"
"$tool" --root "$classic" --layout classic verify > "$tmp/verify" \
    || fail "classic verify failed"
grep -q "ok   Zuma \[com.popcap.zuma\] encrypted" "$tmp/verify" \
    || fail "classic verify does not report the game"
grep -q "encrypted" "$tmp/verify" || fail "classic verify hides encryption"

# Replacing needs --force, and then succeeds.
set +e
"$tool" --root "$classic" --layout classic install "$tmp/zuma.ipg" > "$tmp/re" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "reinstall without --force exited $rc, expected 1"
grep -q "already installed" "$tmp/re" || fail "reinstall refusal has no reason"
"$tool" --root "$classic" --layout classic --force install "$tmp/zuma.ipg" > /dev/null \
    || fail "forced reinstall failed"

# ---- video layout ---------------------------------------------------------
video="$tmp/video"
mkdir -p "$video/iPod_Control"
"$tool" --root "$video" --layout video install "$tmp/bejeweled.ipg" > "$tmp/out" \
    || fail "install into the video layout failed"
grep -q "unencrypted" "$tmp/out" || fail "plain game was reported as encrypted"
[ -f "$video/iPod_Control/Games/com.popcap.bejeweled/Manifest.plist" ] \
    || fail "video game folder is missing"
[ ! -e "$video/iPod_Control/Games_RO" ] || fail "video install used the classic directory"
# The one-line Manifest.plist is parsed, not just the pretty-printed one.
"$tool" --root "$video" list > "$tmp/list" || fail "video list failed"
grep -q "Bejeweled	com.popcap.bejeweled	no" "$tmp/list" \
    || fail "one-line Manifest.plist did not parse"
"$tool" --root "$video" --layout video verify > /dev/null || fail "video verify failed"

# DRM true with no .sinf still reports encrypted.
"$tool" --root "$classic" --layout classic install "$tmp/drmonly.ipg" > /dev/null \
    || fail "DRM-only bundle install failed"
"$tool" --root "$classic" --layout classic list > "$tmp/list" || fail "classic list failed"
grep -q "DrmOnly	com.example.drmonly	yes" "$tmp/list" \
    || fail "DRM-only bundle was not reported as encrypted"
"$tool" --root "$classic" --layout classic remove com.example.drmonly > /dev/null \
    || fail "DRM-only remove failed"

# An install without ExecutablePath is refused before anything is written.
set +e
"$tool" --root "$classic" --layout classic install "$tmp/noexe.ipg" > "$tmp/noexe.out" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "install without ExecutablePath exited $rc, expected 1"
grep -q "has no ExecutablePath" "$tmp/noexe.out" || fail "refusal has no ExecutablePath reason"
[ ! -e "$classic/iPod_Control/Games_RO/com.example.noexe" ] || fail "noexe was installed"

# verify refuses a tree that has no ExecutablePath, even if it is present on disk.
badroot="$tmp/badroot"
mkdir -p "$badroot/iPod_Control/Games_RO/com.example.noexe"
cp "$tmp/noexe.plist" "$badroot/iPod_Control/Games_RO/com.example.noexe/Manifest.plist"
set +e
"$tool" --root "$badroot" --layout classic verify > "$tmp/noexe.verify" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "verify without ExecutablePath exited $rc, expected 1"
grep -q "has no ExecutablePath" "$tmp/noexe.verify" || fail "verify hides a missing ExecutablePath"

# ---- auto layout follows the volume --------------------------------------
"$tool" --root "$classic" list > "$tmp/auto" || fail "auto list failed"
grep -q "Zuma" "$tmp/auto" || fail "auto layout did not find the classic game"
"$tool" --root "$video" list > "$tmp/auto" || fail "auto list failed"
grep -q "Bejeweled" "$tmp/auto" || fail "auto layout did not find the video game"

# ---- auto needs evidence, and --layout resolves it -----------------------
empty="$tmp/emptyroot"
mkdir "$empty"
set +e
"$tool" --root "$empty" install "$tmp/bejeweled.ipg" > "$tmp/empty.out" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "ambiguous auto layout exited $rc, expected 1"
grep -q "cannot tell the model" "$tmp/empty.out" || fail "ambiguous layout has no reason"
"$tool" --root "$empty" --layout video install "$tmp/with space.ipg" > /dev/null \
    || fail "install with a space in the bundle path failed"
[ -d "$empty/iPod_Control/Games/com.example.spaced" ] || fail "spaced install is missing"

# ---- auto layout follows the captured Classic identity -------------------
# The real profile is the unit's own identity; a fresh volume has no directory
# to infer from, so this is the path that must choose Games_RO.
autoid="$tmp/autoid"
mkdir "$autoid"
printf 'real\n' > "$tmp/games-id"
PODIUM_IDENTITY_FILE="$tmp/games-id" "$tool" --root "$autoid" install "$tmp/bejeweled.ipg" > /dev/null \
    || fail "auto layout from a real identity failed"
[ -d "$autoid/iPod_Control/Games_RO/com.popcap.bejeweled" ] \
    || fail "real identity did not select the Classic games directory"
[ ! -e "$autoid/iPod_Control/Games" ] || fail "real identity used the Video directory"

# ---- an executable path may not climb out of the bundle ------------------
set +e
"$tool" --root "$classic" --layout classic install "$tmp/unsafe.ipg" > "$tmp/unsafe.out" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "unsafe ExecutablePath exited $rc, expected 1"
grep -q "unsafe ExecutablePath" "$tmp/unsafe.out" || fail "unsafe path refusal has no reason"
[ ! -e "$classic/iPod_Control/Games_RO/com.example.unsafe" ] || fail "unsafe bundle was installed"

# ---- a crash between the two renames is recovered -----------------------
gdir="$video/iPod_Control/Games"
mv "$gdir/com.popcap.bejeweled" "$gdir/.com.popcap.bejeweled.old.999"
set +e
"$tool" --root "$video" --layout video install "$tmp/bejeweled.ipg" > "$tmp/recover.out" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "recovery install exited $rc, expected 1 (already installed)"
grep -q "already installed" "$tmp/recover.out" || fail "recovery did not restore the old game"
[ -d "$gdir/com.popcap.bejeweled" ] || fail "the old game was not put back"
[ ! -e "$gdir/.com.popcap.bejeweled.old.999" ] || fail "the recovered backup was left behind"
"$tool" --root "$video" --layout video verify > /dev/null || fail "restored game does not verify"
"$tool" --root "$video" --layout video --force install "$tmp/bejeweled.ipg" > /dev/null \
    || fail "forced install after recovery failed"
[ ! -e "$gdir/.com.popcap.bejeweled.old.999" ] || fail "a backup was left after --force"

# ---- a folder is accepted as well as a zip -------------------------------
mkdir "$tmp/folder"
(cd "$tmp/folder" && unzip -q "$tmp/bejeweled.ipg")
"$tool" --root "$classic" --layout classic install "$tmp/folder" > /dev/null \
    || fail "installing an unpacked folder failed"
[ -d "$classic/iPod_Control/Games_RO/com.popcap.bejeweled" ] \
    || fail "folder install is missing"

# ---- a folder of downloads installs every bundle in one pass -------------
mkdir "$tmp/downloads" "$tmp/batch"
cp "$tmp/zuma.ipg" "$tmp/bejeweled.ipg" "$tmp/downloads/"
"$tool" --root "$tmp/batch" --layout classic install "$tmp/downloads" > "$tmp/batch.out" \
    || fail "batch install failed"
[ -d "$tmp/batch/iPod_Control/Games_RO/com.popcap.zuma" ] \
    || fail "batch install missed Zuma"
[ -d "$tmp/batch/iPod_Control/Games_RO/com.popcap.bejeweled" ] \
    || fail "batch install missed Bejeweled"
grep -q "installed Zuma" "$tmp/batch.out" || fail "batch install did not report Zuma"
grep -q "installed Bejeweled" "$tmp/batch.out" || fail "batch install did not report Bejeweled"

# ---- a folder without a bundle is refused --------------------------------
mkdir "$tmp/nothing"
set +e
"$tool" --root "$tmp/batch" --layout classic install "$tmp/nothing" > "$tmp/nothing.out" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "empty folder exited $rc, expected 1"
grep -q "holds no .ipg bundles" "$tmp/nothing.out" || fail "empty folder refusal has no reason"

# ---- hostile paths are refused and nothing escapes -----------------------
set +e
"$tool" --root "$classic" --layout classic install "$tmp/slip.ipg" > "$tmp/slip.out" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "zip-slip install exited $rc, expected 1"
grep -q "parent-relative path" "$tmp/slip.out" || fail "zip-slip refusal has no reason"
[ ! -e "$tmp/escaped" ] || fail "a zip member escaped the volume"

# ---- fetch, patch and restore use a digest-checked catalog --------------
# The catalog payload is a local file:// tree, so this checks the network-free
# path and the same digest rule the player uses. The original is saved first so
# restore can be compared byte for byte.
cp "$classic/iPod_Control/Games_RO/com.popcap.zuma/Executables/game.bin" \
    "$tmp/zuma.original"
mkdir -p "$tmp/catalog-base/com.popcap.zuma/Executables" "$tmp/catalog" "$tmp/ledger"
printf 'patched payload\n' > "$tmp/catalog-base/com.popcap.zuma/Executables/game.bin"
if command -v sha256sum >/dev/null 2>&1; then
    payload_sha=$(sha256sum "$tmp/catalog-base/com.popcap.zuma/Executables/game.bin" \
        | awk '{ print $1 }')
else
    payload_sha=$(shasum -a 256 "$tmp/catalog-base/com.popcap.zuma/Executables/game.bin" \
        | awk '{ print $1 }')
fi
printf 'com.popcap.zuma\tZuma\t1.0\tExecutables/game.bin\t%s\n' "$payload_sha" \
    > "$tmp/catalog-base/catalog.tsv"

PODIUM_GAME_BASE="file://$tmp/catalog-base" \
    "$tool" --root "$classic" --layout classic --catalog "$tmp/catalog" fetch \
    > "$tmp/fetch.out" || fail "catalog fetch failed"
grep -q "fetched com.popcap.zuma" "$tmp/fetch.out" || fail "fetch did not report Zuma"
cmp "$tmp/catalog-base/com.popcap.zuma/Executables/game.bin" \
    "$tmp/catalog/com.popcap.zuma/Executables/game.bin" \
    || fail "fetch wrote a different payload"

"$tool" --root "$classic" --layout classic --catalog "$tmp/catalog" status \
    > "$tmp/status" || fail "status failed"
grep -q "Zuma.*encrypted.*ready" "$tmp/status" || fail "status does not mark Zuma ready"

# `refresh` is the one command a sync runs: fetch, then patch. It must do
# both with the catalog it was given.
PODIUM_GAME_BASE="file://$tmp/catalog-base" \
    "$tool" --root "$classic" --layout classic --catalog "$tmp/catalog" \
    --ledger "$tmp/ledger" refresh > "$tmp/patch.out" || fail "refresh failed"
grep -q "fetched com.popcap.zuma" "$tmp/patch.out" || fail "refresh did not fetch Zuma"
grep -q "patched com.popcap.zuma" "$tmp/patch.out" || fail "refresh did not report Zuma"
cmp "$tmp/catalog-base/com.popcap.zuma/Executables/game.bin" \
    "$classic/iPod_Control/Games_RO/com.popcap.zuma/Executables/game.bin" \
    || fail "patch did not install the catalog payload"

# A cable-only sync has no network: the cached catalog and payload still patch.
"$tool" --root "$classic" --layout classic --ledger "$tmp/ledger" restore \
    > "$tmp/restore.out" || fail "restore failed"
PODIUM_GAME_BASE="file://$tmp/no-network" \
    "$tool" --root "$classic" --layout classic --catalog "$tmp/catalog" \
    --ledger "$tmp/ledger" refresh > "$tmp/offline.out" 2>&1 || fail "offline refresh failed"
grep -q "using the cached catalog" "$tmp/offline.out" || fail "offline refresh did not report the cache"
grep -q "patched com.popcap.zuma" "$tmp/offline.out" || fail "offline refresh did not use the cache"
[ ! -e "$classic/iPod_Control/Games_RO/com.popcap.zuma/Executables/game.sinf" ] \
    || fail "patch left the signature in place"
grep -q '<false/>' "$classic/iPod_Control/Games_RO/com.popcap.zuma/Manifest.plist" \
    || fail "patch did not clear the DRM flag"
[ -f "$tmp/ledger/com.popcap.zuma/Executables/game.bin" ] \
    || fail "patch did not keep the original executable"

"$tool" --root "$classic" --layout classic --catalog "$tmp/catalog" status \
    > "$tmp/status" || fail "status after patch failed"
grep -q "Zuma.*plain.*-" "$tmp/status" || fail "status still marks patched Zuma encrypted"

"$tool" --root "$classic" --layout classic --ledger "$tmp/ledger" restore \
    > "$tmp/restore.out" || fail "restore failed"
grep -q "restored com.popcap.zuma" "$tmp/restore.out" || fail "restore did not report Zuma"
cmp "$tmp/zuma.original" \
    "$classic/iPod_Control/Games_RO/com.popcap.zuma/Executables/game.bin" \
    || fail "restore did not put the original executable back"
[ -f "$classic/iPod_Control/Games_RO/com.popcap.zuma/Executables/game.sinf" ] \
    || fail "restore did not put the signature back"
grep -q '<true/>' "$classic/iPod_Control/Games_RO/com.popcap.zuma/Manifest.plist" \
    || fail "restore did not put the DRM flag back"

# ---- multi-executable bundle: every payload, signature and legacy ledger --
# restore brings all three originals and the signed manifest back, even when
# an older ledger entry has no original.tsv.
spore="$tmp/spore"
mkdir -p "$spore/iPod_Control"
"$tool" --root "$spore" --layout classic install "$tmp/spore.ipg" > /dev/null \
    || fail "Spore-shaped bundle install failed"
mkdir -p "$tmp/spore-base/15010/Executables" "$tmp/spore-catalog" "$tmp/spore-ledger"
: > "$tmp/spore-base/catalog.tsv"
for n in Spore_9955889 Spore_9955890 Spore_9955892; do
    printf 'patched-%s\n' "$n" > "$tmp/spore-base/15010/Executables/$n.bin"
    if command -v sha256sum >/dev/null 2>&1; then
        sha=$(sha256sum "$tmp/spore-base/15010/Executables/$n.bin" | awk '{ print $1 }')
    else
        sha=$(shasum -a 256 "$tmp/spore-base/15010/Executables/$n.bin" | awk '{ print $1 }')
    fi
    printf '15010\tSpore Origins\t1.2\tExecutables/%s.bin\t%s\n' "$n" "$sha" \
        >> "$tmp/spore-base/catalog.tsv"
done
PODIUM_GAME_BASE="file://$tmp/spore-base" \
    "$tool" --root "$spore" --layout classic --catalog "$tmp/spore-catalog" \
    --ledger "$tmp/spore-ledger" refresh > "$tmp/spore.out" \
    || fail "multi-executable refresh failed"
grep -q "patched 15010" "$tmp/spore.out" || fail "multi-executable refresh did not patch"
[ "$(grep -c "patched 15010" "$tmp/spore.out")" = 3 ] \
    || fail "multi-executable refresh did not patch all three executables"
for n in Spore_9955889 Spore_9955890 Spore_9955892; do
    cmp "$tmp/spore-base/15010/Executables/$n.bin" \
        "$spore/iPod_Control/Games_RO/15010/Executables/$n.bin" \
        || fail "$n was not replaced"
    [ ! -e "$spore/iPod_Control/Games_RO/15010/Executables/$n.sinf" ] \
        || fail "$n.sinf was left after the patch"
done
[ -f "$tmp/spore-ledger/15010/Manifest.plist.p7b" ] \
    || fail "the ledger did not keep the signed manifest"
for n in Spore_9955889 Spore_9955890 Spore_9955892; do
    [ -f "$tmp/spore-ledger/15010/Executables/$n.sinf" ] \
        || fail "the ledger did not keep $n.sinf"
done
# An older ledger entry on the card has the originals but no original.tsv.
rm "$tmp/spore-ledger/15010/original.tsv"
"$tool" --root "$spore" --layout classic --ledger "$tmp/spore-ledger" restore \
    > "$tmp/spore-restore.out" || fail "legacy ledger restore failed"
grep -q "restored 15010" "$tmp/spore-restore.out" \
    || fail "legacy ledger restore did not report the game"
for n in Spore_9955889 Spore_9955890 Spore_9955892; do
    printf 'original-%s' "$n" > "$tmp/spore-orig"
    cmp "$tmp/spore-orig" "$spore/iPod_Control/Games_RO/15010/Executables/$n.bin" \
        || fail "legacy restore did not put $n back"
    printf 'sinf-%s' "$n" > "$tmp/spore-orig"
    cmp "$tmp/spore-orig" "$spore/iPod_Control/Games_RO/15010/Executables/$n.sinf" \
        || fail "legacy restore did not put $n.sinf back"
done
[ "$(cat "$spore/iPod_Control/Games_RO/15010/Manifest.plist.p7b")" = manifest-signature ] \
    || fail "legacy restore did not put Manifest.plist.p7b back"
grep -q '<true/>' "$spore/iPod_Control/Games_RO/15010/Manifest.plist" \
    || fail "legacy restore did not restore the DRM flag"

# A missing payload in a multi-executable bundle must not leave the manifest
# marked unencrypted while one executable is still encrypted.
missing_src="$tmp/spore-base/15010/Executables/Spore_9955892.bin"
missing_cache="$tmp/spore-catalog/15010/Executables/Spore_9955892.bin"
mv "$missing_src" "$missing_src.hold"
[ ! -e "$missing_cache" ] || mv "$missing_cache" "$missing_cache.hold"
PODIUM_GAME_BASE="file://$tmp/spore-base" \
    "$tool" --root "$spore" --layout classic --catalog "$tmp/spore-catalog" \
    --ledger "$tmp/spore-ledger" refresh > "$tmp/spore-missing.out" 2>&1 \
    || fail "partial multi-executable refresh failed"
grep -q "incomplete catalog payload; manifest stays DRM true" "$tmp/spore-missing.out" \
    || fail "partial refresh did not refuse to mark the bundle unencrypted"
grep -q '<true/>' "$spore/iPod_Control/Games_RO/15010/Manifest.plist" \
    || fail "partial refresh changed DRM to false"
mv "$missing_src.hold" "$missing_src"
[ ! -e "$missing_cache.hold" ] || mv "$missing_cache.hold" "$missing_cache"
"$tool" --root "$spore" --layout classic --ledger "$tmp/spore-ledger" restore \
    > /dev/null || fail "restore after partial refresh failed"

# The ledger shape an older build left on the card: no original.tsv, no
# Manifest.plist.p7b, and the Executables tree nested one level too deep.
PODIUM_GAME_BASE="file://$tmp/spore-base" \
    "$tool" --root "$spore" --layout classic --catalog "$tmp/spore-catalog" \
    --ledger "$tmp/spore-ledger" refresh > /dev/null \
    || fail "second multi-executable refresh failed"
sled="$tmp/spore-ledger/15010"
mkdir -p "$sled/Executables/Executables"
for f in "$sled"/Executables/Spore_*; do
    [ -f "$f" ] || continue
    mv "$f" "$sled/Executables/Executables/" || fail "cannot reshape the ledger"
done
rm "$sled/original.tsv" "$sled/Manifest.plist.p7b"
"$tool" --root "$spore" --layout classic --ledger "$tmp/spore-ledger" restore \
    > "$tmp/spore-nested.out" || fail "nested legacy ledger restore failed"
grep -q "restored 15010" "$tmp/spore-nested.out" \
    || fail "nested legacy restore did not report the game"
for n in Spore_9955889 Spore_9955890 Spore_9955892; do
    printf 'original-%s' "$n" > "$tmp/spore-orig"
    cmp "$tmp/spore-orig" "$spore/iPod_Control/Games_RO/15010/Executables/$n.bin" \
        || fail "nested legacy restore did not put $n back"
    printf 'sinf-%s' "$n" > "$tmp/spore-orig"
    cmp "$tmp/spore-orig" "$spore/iPod_Control/Games_RO/15010/Executables/$n.sinf" \
        || fail "nested legacy restore did not put $n.sinf back"
done
[ ! -e "$spore/iPod_Control/Games_RO/15010/Executables/Executables" ] \
    || fail "nested legacy restore left an Executables/Executables directory"
grep -q '<true/>' "$spore/iPod_Control/Games_RO/15010/Manifest.plist" \
    || fail "nested legacy restore did not restore the DRM flag"

# ---- verification notices a missing executable ---------------------------
rm "$classic/iPod_Control/Games_RO/com.popcap.zuma/Executables/game.bin"
set +e
"$tool" --root "$classic" --layout classic verify > "$tmp/bad" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "verify of a damaged game exited $rc, expected 1"
grep -q "executable Executables/game.bin is missing" "$tmp/bad" \
    || fail "verify does not name the missing executable"

# ---- remove by GUID, name and directory ---------------------------------
"$tool" --root "$classic" --layout classic remove Zuma > "$tmp/rm" || fail "remove by name failed"
[ ! -e "$classic/iPod_Control/Games_RO/com.popcap.zuma" ] || fail "Zuma was not removed"
"$tool" --root "$classic" --layout classic remove com.popcap.bejeweled > /dev/null \
    || fail "remove by GUID failed"
"$tool" --root "$classic" --layout classic list > "$tmp/empty" || fail "list after remove failed"
if [ -s "$tmp/empty" ]; then fail "list is not empty after removing both games"; fi

echo "test-games: all checks passed"
