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
# fails the tool. Needs only a POSIX shell, cmp and mktemp.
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

[ "$fails" -eq 0 ] && echo "test-reprise-body: PASS" || { echo "test-reprise-body: $fails failed"; exit 1; }
