#!/bin/sh
# iridium-extension-catalog and iridium-fetch against a small catalog served
# from files, with the vPod volume faked:
#  - list names each extension and says Installed, Update or nothing;
#  - get installs an extension and what it needs, and forgets that it was once
#    removed; an extension we ship in the image is updated there too;
#  - a package that does not match its SHA-256 changes nothing;
#  - update touches only what is installed, never our own extensions;
#  - defaults updates installed extensions, installs new defaults and Folder
#    Sync, skips removed extensions and ignores bad ids;
#  - every download reports bytes for the progress bar.
# The real catalog's shape is covered by its first lines, kept below as a
# hand-made file with the same members (escapes, prereleases, other firmware).
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
poc=$(CDPATH= cd -- "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
sum() { sha256sum "$1" | cut -c1-64; }

mkdir -p "$tmp/bin" "$tmp/net/assets" "$tmp/vol/Reprise/Extensions" "$tmp/vol/Reprise/Extensions.removed" "$tmp/seed"
cc -std=gnu99 -O2 -Wall -Wextra -Werror -o "$tmp/bin/reprise-assemble" "$poc/reprise-assemble.c"
for id in dsp equalizer folder-sync lock-screen usb-debug; do echo "new $id" > "$tmp/net/assets/$id.rvx"; done
rel() {     # rel ID VERSION PRERELEASE FIRMWARE REQUIRES
    printf '{"version":"%s","api":"2.21","firmware_id":"%s","requires":[%s],"prerelease":%s,' "$2" "$4" "$5" "$3"
    printf '"changelog":"Fixes \\"x\\"\\nand\\u2019s","package":{"url":"assets/%s.rvx","sha256":"%s","size":%s}}' \
        "$1" "$(sum "$tmp/net/assets/$1.rvx")" "$(wc -c < "$tmp/net/assets/$1.rvx" | tr -d ' ')"
}
{
    printf '{"schema_version":2,"revision":1,"extensions":['
    printf '{"id":"dsp","name":"DSP","releases":[%s]},' "$(rel dsp 0.2.0 false 660eb6ff '')"
    printf '{"id":"equalizer","name":"Equalizer","releases":[%s,%s]},' \
        "$(rel equalizer 0.9.0 true 660eb6ff '')" "$(rel equalizer 0.2.1 false 660eb6ff '"dsp"')"
    printf '{"id":"folder-sync","name":"Folder Sync","releases":[%s]},' "$(rel folder-sync 0.1.7 false 660eb6ff '')"
    printf '{"id":"lock-screen","name":"Lock Screen","releases":[%s]},' "$(rel lock-screen 1.2.0 false 660eb6ff '')"
    printf '{"id":"usb-debug","name":"USB Debug","releases":[%s]},' "$(rel usb-debug 0.2.0 false 660eb6ff '')"
    printf '{"id":"nano","name":"Other iPod","releases":[%s]},' "$(rel dsp 1.0.0 false deadbeef '')"
    printf '{"id":"../evil","name":"Bad","releases":[%s]}]}' "$(rel dsp 1.0.0 false 660eb6ff '')"
} > "$tmp/net/catalog-v2.json"

# The vPod volume: mount shows it at the asked folder, umount takes it away.
cat > "$tmp/bin/iridium-vpod" <<STUB
#!/bin/sh
case "\$1" in
mount) rmdir "\$2" && ln -s "$tmp/vol" "\$2"; echo "\$3" >> "$tmp/mounts" ;;
umount) rm "\$2" && mkdir "\$2" ;;
esac
STUB
printf '#!/bin/sh\n[ "$1" != runner-y2 ] && [ "$1" != podium-emulator ] || exit 1\n' > "$tmp/bin/pidof"
printf '#!/bin/sh\necho "$@" >> "%s/manager"\n' "$tmp" > "$tmp/bin/manager"
chmod 755 "$tmp/bin"/*

echo "new dsp" > "$tmp/vol/Reprise/Extensions/dsp.rvx"
echo "old lock" > "$tmp/vol/Reprise/Extensions/lock-screen.rvx"
echo "ours" > "$tmp/vol/Reprise/Extensions/wifi.rvx"
echo "old lock" > "$tmp/seed/lock-screen.rvx"
echo gone > "$tmp/vol/Reprise/Extensions.removed/equalizer.rvx"

run() {
    PATH="$tmp/bin:$PATH" IRIDIUM_VPOD="$tmp/bin/iridium-vpod" IRIDIUM_FETCH="$poc/iridium-fetch" \
    IRIDIUM_REPRISE_ASSEMBLE="$tmp/bin/reprise-assemble" IRIDIUM_REPRISE_EXTENSIONS="$tmp/bin/manager" \
    IRIDIUM_REPRISE_SEED="$tmp/seed" IRIDIUM_EXTENSION_CATALOG="file://$tmp/net" \
        sh "$poc/iridium-extension-catalog" "$@"
}

run list "$tmp/list.tsv" > "$tmp/out" 2>&1 || { cat "$tmp/out"; fail "list failed"; }
printf 'dsp\tDSP\t0.2.0\tInstalled\nequalizer\tEqualizer\t0.2.1\t\nfolder-sync\tFolder Sync\t0.1.7\t\nlock-screen\tLock Screen\t1.2.0\tUpdate\nusb-debug\tUSB Debug\t0.2.0\t\n' > "$tmp/want.tsv"
cmp -s "$tmp/want.tsv" "$tmp/list.tsv" || { cat "$tmp/list.tsv"; fail "the list is wrong"; }
grep -q '^@download [0-9]* [1-9][0-9]* the extension list$' "$tmp/out" || { cat "$tmp/out"; fail "the download reports no bytes"; }
grep -q rw "$tmp/mounts" && fail "listing mounted the iPod for writing"
echo "PASS: the list and its states"

run get equalizer > "$tmp/out" 2>&1 || { cat "$tmp/out"; fail "get failed"; }
tail -n 1 "$tmp/out" | grep -qx "ok: Equalizer is installed." || { cat "$tmp/out"; fail "no answer"; }
[ "$(cat "$tmp/vol/Reprise/Extensions/equalizer.rvx")" = "new equalizer" ] || fail "equalizer is not on the iPod"
[ ! -e "$tmp/vol/Reprise/Extensions.removed/equalizer.rvx" ] || fail "a reinstalled extension still counts as removed"
grep -q "Downloading\|@download.*DSP" "$tmp/out" && fail "downloaded a requirement that was already there"
echo "PASS: one extension"

rm "$tmp/vol/Reprise/Extensions/dsp.rvx" "$tmp/vol/Reprise/Extensions/equalizer.rvx"
run get equalizer > "$tmp/out" 2>&1 || { cat "$tmp/out"; fail "get with a requirement failed"; }
[ -f "$tmp/vol/Reprise/Extensions/dsp.rvx" ] || fail "what the extension needs was not installed"
echo "PASS: what it needs comes with it"

run update > "$tmp/out" 2>&1 || { cat "$tmp/out"; fail "update failed"; }
[ "$(cat "$tmp/vol/Reprise/Extensions/lock-screen.rvx")" = "new lock-screen" ] || fail "lock-screen was not updated"
[ "$(cat "$tmp/seed/lock-screen.rvx")" = "new lock-screen" ] || fail "the next start would put the old one back"
[ "$(cat "$tmp/vol/Reprise/Extensions/wifi.rvx")" = ours ] || fail "our own extension was touched"
[ ! -e "$tmp/vol/Reprise/Extensions/usb-debug.rvx" ] || fail "update installed something new"
grep -q -- "--status" "$tmp/manager" || fail "the iPod's own list was not refreshed"
echo "PASS: update"

# defaults: the release's default set plus Folder Sync, one removal respected.
printf 'old dsp' > "$tmp/vol/Reprise/Extensions/dsp.rvx"
rm -f "$tmp/vol/Reprise/Extensions/lock-screen.rvx"
echo gone > "$tmp/vol/Reprise/Extensions.removed/lock-screen.rvx"
printf '{"api":131093,"minimum_sdk":131084,"firmware_id":1712240383,' > "$tmp/policy.json"
printf '"defaults":["usb-debug","lock-screen","dsp","../evil","missing"]}\n' >> "$tmp/policy.json"
run defaults "$tmp/policy.json" > "$tmp/out" 2>&1 || { cat "$tmp/out"; fail "defaults failed"; }
[ "$(cat "$tmp/vol/Reprise/Extensions/dsp.rvx")" = "new dsp" ] || fail "defaults did not update an installed extension"
[ "$(cat "$tmp/vol/Reprise/Extensions/usb-debug.rvx")" = "new usb-debug" ] || fail "defaults did not install a new default"
[ "$(cat "$tmp/vol/Reprise/Extensions/folder-sync.rvx")" = "new folder-sync" ] || fail "defaults did not install Folder Sync"
[ ! -e "$tmp/vol/Reprise/Extensions/lock-screen.rvx" ] || fail "defaults installed an extension the owner removed"
[ -e "$tmp/vol/Reprise/Extensions.removed/lock-screen.rvx" ] || fail "defaults cleared a removal"
[ "$(cat "$tmp/vol/Reprise/Extensions/wifi.rvx")" = ours ] || fail "defaults touched our own extension"
rm -f "$tmp/vol/Reprise/Extensions/usb-debug.rvx" "$tmp/vol/Reprise/Extensions/folder-sync.rvx"
echo "PASS: defaults"

echo tampered > "$tmp/net/assets/usb-debug.rvx"
run get usb-debug > "$tmp/out" 2>&1 && fail "a damaged package was accepted"
grep -q "error: USB Debug was damaged on the way" "$tmp/out" || { cat "$tmp/out"; fail "no reason given"; }
[ ! -e "$tmp/vol/Reprise/Extensions/usb-debug.rvx" ] || fail "a damaged package reached the iPod"
rm "$tmp/net/catalog-v2.json"
run list "$tmp/list2.tsv" > "$tmp/out" 2>&1 && fail "an unreachable catalog was accepted"
grep -q "error: Couldn't reach RepriseOS" "$tmp/out" || { cat "$tmp/out"; fail "no reason for being offline"; }
echo "PASS: damaged and unreachable"

# The second address is tried when the first does not answer.
echo mirror > "$tmp/net/file"
sh "$poc/iridium-fetch" "$tmp/got" 0 "Game" "file://$tmp/net/none" "file://$tmp/net/file" > "$tmp/out" || fail "the mirror was not used"
[ "$(cat "$tmp/got")" = mirror ] || fail "the mirror's file is wrong"
sh "$poc/iridium-fetch" "$tmp/got" 0 "Game" "file://$tmp/net/none" > "$tmp/out" && fail "a failed download exits 0"
[ ! -e "$tmp/got" ] || fail "a failed download left a file"
echo "test-extension-catalog: ok"
