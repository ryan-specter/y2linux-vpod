#!/bin/sh
# Checks that a built guest disk carries a game library and its auth file.
#
# Builds a disk with a synthetic two-game volume (the shape of a real iPod
# backup: iPod_Control/Games_RO plus iPod_Control/iTunes/IC-Info.sidb), then
# reads the files back through mtools. Also checks that an empty library is
# refused before the image is written and that both accepted source layouts
# resolve to the same tree.
#
# Needs the Classic firmware cache under firmware/.cache/classic; without it
# the build cannot run and the test skips, like the other Classic checks.
#
# Usage: sh firmware/poc/tests/test-games-disk.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
cd "$root"

if [ ! -f firmware/.cache/classic/qemu/Firmware-38.9.0.5 ] \
    || [ ! -f firmware/.cache/classic/classic-disk.img ]; then
    echo "test-games-disk: SKIP (firmware/.cache/classic is not populated)"
    exit 0
fi
for tool in mmd mcopy mtype; do
    if ! command -v "$tool" > /dev/null; then
        echo "test-games-disk: SKIP ($tool is not installed)"
        exit 0
    fi
done

# The image is 364 MB; the project cache has room where /tmp may not.
mkdir -p firmware/.cache
tmp=$(mktemp -d firmware/.cache/test-games-disk.XXXXXX)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

# ---- a backup of a real volume, with two games and the auth file ----------
vol="$tmp/volume"
alpha="$vol/iPod_Control/Games_RO/com.example.alpha"
beta="$vol/iPod_Control/Games_RO/com.example.beta"
mkdir -p "$alpha/Executables" "$beta" "$vol/iPod_Control/iTunes"
printf '<plist><dict><key>name</key><string>Alpha</string></dict></plist>\n' \
    > "$alpha/Manifest.plist"
printf '\001\002\003\004\005\006\007\010' > "$alpha/Executables/game.bin"
printf '<plist><dict><key>name</key><string>Beta</string></dict></plist>\n' \
    > "$beta/Manifest.plist"
printf 'not-a-real-auth-file\n' > "$vol/iPod_Control/iTunes/IC-Info.sidb"

CLASSIC_DISK_JSON=1 python3 tools/make-firmware-disk.py "$tmp/disk.img" \
    --no-rvx --games "$vol" > "$tmp/build.out" \
    || fail "building a disk with --games failed"
grep -q '"games": 2' "$tmp/build.out" || fail "build did not report two games"
grep -q '"licence": true' "$tmp/build.out" || fail "build did not report the auth file"
grep -q "2 bundle(s) in /iPod_Control/Games_RO with IC-Info.sidb" "$tmp/build.out" \
    || fail "build summary does not name the games and auth file"
offset=$(sed -n 's/.*"data_offset": \([0-9][0-9]*\).*/\1/p' "$tmp/build.out")
[ -n "$offset" ] || fail "build did not report the data offset"
disk="$tmp/disk.img@@$offset"

mdir -i "$disk" ::/iPod_Control/Games_RO > "$tmp/dir" \
    || fail "Games_RO is missing from the built disk"
grep -q "com.example.alpha" "$tmp/dir" || fail "Alpha is missing from Games_RO"
grep -q "com.example.beta" "$tmp/dir" || fail "Beta is missing from Games_RO"
mtype -i "$disk" "::/iPod_Control/Games_RO/com.example.alpha/Executables/game.bin" \
    > "$tmp/game" || fail "Alpha's executable cannot be read back"
cmp -s "$tmp/game" "$alpha/Executables/game.bin" \
    || fail "Alpha's executable changed during the copy"
mtype -i "$disk" "::/iPod_Control/iTunes/IC-Info.sidb" > "$tmp/licence" \
    || fail "IC-Info.sidb is not in iPod_Control/iTunes"
cmp -s "$tmp/licence" "$vol/iPod_Control/iTunes/IC-Info.sidb" \
    || fail "the auth file changed during the copy"

# ---- the Games_RO folder itself is an accepted source --------------------
# Reuse the path: the image is deliberately large and the check above already
# read everything it needs from the first copy.
CLASSIC_DISK_JSON=1 python3 tools/make-firmware-disk.py "$tmp/disk.img" \
    --no-rvx --games "$vol/iPod_Control/Games_RO" > "$tmp/bare.out" \
    || fail "building from a bare Games_RO folder failed"
grep -q '"games": 2' "$tmp/bare.out" || fail "bare folder build missed a game"
grep -q '"licence": false' "$tmp/bare.out" \
    || fail "bare folder build invented an auth file"

# ---- an empty library is refused before an image exists ------------------
mkdir "$tmp/empty"
set +e
CLASSIC_DISK_JSON=1 python3 tools/make-firmware-disk.py "$tmp/empty.img" \
    --no-rvx --games "$tmp/empty" > "$tmp/empty.out" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "empty library exited $rc, expected 1"
grep -q "holds no game bundle" "$tmp/empty.out" \
    || fail "empty library refusal has no reason"
[ ! -e "$tmp/empty.img" ] || fail "an image was written for an empty library"

echo "test-games-disk: all checks passed"
