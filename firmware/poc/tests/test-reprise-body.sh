#!/bin/sh
# test-reprise-body.sh: the RepriseOS volume tools put the guest body at
# /Reprise/Firmware/reprise.bin, which the RepriseOS core needs before it loads
# any extension.
#
# Runs iridium-reprise-sync and iridium-reprise-extensions unchanged against a
# folder standing in for the vPod volume: a stub iridium-vpod "mounts" it by
# replacing the tool's temporary mount point with a link to the folder.
# Checks: the body is copied byte for byte, a second run copies nothing, a run
# with no body writes nothing, and a failed copy leaves no partial file and
# fails the tool. The sync also writes the Extras > Extensions list before
# the guest has made that app's data folder. Needs only a POSIX shell, cmp
# and mktemp.
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
t=$(mktemp -d "${TMPDIR:-/tmp}/reprise-body.XXXXXX") || exit 1
trap 'rm -rf "$t"' EXIT
fails=0
check() { if eval "$2"; then echo "ok: $1"; else echo "FAIL: $1"; fails=$((fails + 1)); fi; }

mkdir -p "$t/vol/Reprise/Extensions" "$t/seed" "$t/bin"
printf 'rvx-a' > "$t/seed/a.rvx"
cp "$t/seed/a.rvx" "$t/vol/Reprise/Extensions/a.rvx"
printf 'body-0.5.5' > "$t/body"
cat > "$t/bin/iridium-vpod" <<EOF
#!/bin/sh
case "\$1" in
    mount) rmdir "\$2" && ln -s "$t/vol" "\$2" ;;
    umount) rm -f "\$2" ;;
esac
EOF
chmod 755 "$t/bin/iridium-vpod"
export IRIDIUM_VPOD="$t/bin/iridium-vpod" IRIDIUM_REPRISE_SEED="$t/seed" \
    IRIDIUM_RVX_BUNDLE="$t/seed" IRIDIUM_REPRISE_BODY="$t/body"
fw="$t/vol/Reprise/Firmware/reprise.bin"

out=$(sh "$here/iridium-reprise-sync" ensure 2>&1); rc=$?
check "sync with matching extensions still installs the body" \
    '[ $rc -eq 0 ] && cmp -s "$t/body" "$fw"'
out=$(sh "$here/iridium-reprise-sync" ensure 2>&1)
check "a second sync copies nothing" '! printf "%s" "$out" | grep -q "installed: the RepriseOS body"'

rm -rf "$t/vol/Reprise/Firmware"
out=$(sh "$here/iridium-reprise-extensions" --install 2>&1); rc=$?
check "installing the extension set installs the body" '[ $rc -eq 0 ] && cmp -s "$t/body" "$fw"'

printf 'body-0.5.6' > "$t/body"
out=$(sh "$here/iridium-reprise-sync" apply 2>&1)
check "a changed body replaces the old copy" 'cmp -s "$t/body" "$fw"'

rm -rf "$t/vol/Reprise/Firmware"
IRIDIUM_REPRISE_BODY="$t/missing" sh "$here/iridium-reprise-sync" ensure >/dev/null 2>&1; rc=$?
check "no installed body writes nothing" '[ $rc -eq 0 ] && [ ! -e "$t/vol/Reprise/Firmware" ]'

: > "$t/vol/Reprise/Firmware"   # a file where the folder must go: mkdir fails
sh "$here/iridium-reprise-sync" ensure >/dev/null 2>&1; rc=$?
check "a failed copy fails the sync" '[ $rc -ne 0 ]'
sh "$here/iridium-reprise-extensions" --install >/dev/null 2>&1; rc=$?
check "a failed copy fails the extension install" '[ $rc -ne 0 ]'
check "no partial body is left behind" '[ ! -e "$fw.new" ]'

# Extras > Extensions reads installed.txt from its data folder, which the guest
# makes only once the app saves something: the sync writes the list anyway,
# on an up-to-date set too, and makes no folder when the app is not installed.
list="$t/vol/Reprise/Data/Extensions/extension-manager/installed.txt"
rm -rf "$t/vol/Reprise/Firmware" "$t/vol/Reprise/Data"
printf 'rvx-m' > "$t/seed/extension-manager.rvx"
cp "$t/seed/extension-manager.rvx" "$t/vol/Reprise/Extensions/"
sh "$here/iridium-reprise-sync" ensure >/dev/null 2>&1; rc=$?
check "an up-to-date set still writes the Extensions list" \
    '[ $rc -eq 0 ] && grep -qx "ext:a.rvx" "$list" && grep -qx "ext:extension-manager.rvx" "$list"'
mkdir -p "$t/vol/Reprise/Games/doom"
sh "$here/iridium-reprise-sync" ensure >/dev/null 2>&1
check "a new game reaches the list on the next run" 'grep -qx "game:doom" "$list"'
check "no temporary list is left behind" '[ ! -e "$list.new" ]'
touch -t 202001010000 "$list" "${list%/*}"
sh "$here/iridium-reprise-sync" ensure >/dev/null 2>&1
check "an unchanged list writes nothing to the volume" \
    '[ -z "$(find "$list" "${list%/*}" -newer "$t/body")" ]'
rm -rf "$t/vol/Reprise/Data"
sh "$here/iridium-reprise-sync" apply >/dev/null 2>&1; rc=$?
check "a full install writes the list and the answer" \
    '[ $rc -eq 0 ] && [ -s "$list" ] && grep -qx "2 extensions installed" "${list%/*}/result.txt"'
# A click-wheel game's folder is its numeric catalog id: the list carries the
# catalog title after a tab, the answers name the game by it, and a count of
# one reads in the singular.
mkdir -p "$t/games" "$t/vol/Reprise/Games/14020"
printf '# kind\tid\tname\tversion\n' > "$t/games/catalog-clickwheel.tsv"
printf 'clickwheel\t14020\tPAC-MAN\t1.1\n' >> "$t/games/catalog-clickwheel.tsv"
export IRIDIUM_GAMES="$t/games"
sh "$here/iridium-reprise-sync" ensure >/dev/null 2>&1
check "a catalog game is listed with its title, homebrew by its folder" \
    'grep -qx "$(printf "game:14020\tPAC-MAN")" "$list" && grep -qx "game:doom" "$list"'
rm -rf "$t/vol/Reprise/Games/doom"
sh "$here/iridium-reprise-extensions" --status >/dev/null 2>&1
check "one game is counted in the singular" \
    'grep -qx "2 extensions, 1 game" "${list%/*}/result.txt"'
printf 'remove-game 14020\n' > "${list%/*}/request"
sh "$here/iridium-reprise-extensions" --process >/dev/null 2>&1
check "a removed game is named by its title and leaves the list" \
    'grep -qx "PAC-MAN removed" "${list%/*}/result.txt" && [ -d "$t/vol/Reprise/Games.removed/14020" ] &&
     ! grep -q "^game:14020" "$list" && [ ! -e "${list%/*}/request" ]'
rm -f "$t/seed/a.rvx" "$t/vol/Reprise/Extensions/a.rvx"
sh "$here/iridium-reprise-sync" apply >/dev/null 2>&1
check "one extension installed reads in the singular" \
    'grep -qx "1 extension installed" "${list%/*}/result.txt"'
rm -rf "$t/vol/Reprise/Data" "$t/seed/extension-manager.rvx" "$t/vol/Reprise/Extensions/extension-manager.rvx"
sh "$here/iridium-reprise-sync" ensure >/dev/null 2>&1
check "without the app no data folder is made" '[ ! -e "$t/vol/Reprise/Data" ]'

# Lock Screen left the set: a card with the set's copy loses it once, and one the
# owner installs afterwards stays.
sed "s/^LOCK_SCREEN=.*/LOCK_SCREEN=$(printf 'old set' | sha256sum | cut -d' ' -f1)/" "$here/iridium-reprise-sync" > "$t/sync"
rm -rf "$t/vol/Reprise/Extensions.removed"
printf 'old set' > "$t/vol/Reprise/Extensions/lock-screen.rvx"
sh "$t/sync" ensure >/dev/null 2>&1
check "the set's Lock Screen leaves the card" '[ ! -e "$t/vol/Reprise/Extensions/lock-screen.rvx" ]'
printf 'old set' > "$t/vol/Reprise/Extensions/lock-screen.rvx"
sh "$t/sync" ensure >/dev/null 2>&1
check "a Lock Screen the owner installs later stays" '[ -e "$t/vol/Reprise/Extensions/lock-screen.rvx" ]'
rm -rf "$t/vol/Reprise/Extensions.removed"
printf 'a newer one' > "$t/vol/Reprise/Extensions/lock-screen.rvx"
sh "$t/sync" ensure >/dev/null 2>&1
check "another version of Lock Screen stays" '[ -e "$t/vol/Reprise/Extensions/lock-screen.rvx" ]'

[ "$fails" -eq 0 ] && echo "test-reprise-body: PASS" || { echo "test-reprise-body: $fails failed"; exit 1; }
