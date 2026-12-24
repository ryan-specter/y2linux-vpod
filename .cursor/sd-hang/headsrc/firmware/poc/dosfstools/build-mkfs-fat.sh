#!/bin/sh
# build-mkfs-fat.sh: build a static ARMv7 mkfs.fat for the Y2.
#
# The player formats the vPod's microSD volume as FAT32 itself (Iridium's
# "Set up microSD card" and the factory reset, through iridium-format-vpod),
# and the Y2Linux root filesystem has no mkfs.fat of its own. This builds
# dosfstools' formatter from its pinned release with the pinned Arm toolchain,
# statically, so it runs on the player whatever libc the root filesystem has.
#
# Usage: firmware/poc/dosfstools/build-mkfs-fat.sh
# Needs: the pinned toolchain unpacked under firmware/.cache/tools, curl,
#        make, and sha256sum. Network: the release tarball, once (cached).
# Output: firmware/.cache/dosfstools-build/out/mkfs.fat, copied to
#         firmware/poc/mkfs.fat, the path firmware/install-vpod.py stages.
# Does not build fsck.fat or fatlabel: the player only formats with it.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)               # firmware/poc/dosfstools -> workspace root
CACHE="$ROOT/firmware/.cache"
WORK="$CACHE/dosfstools-build"
OUT="$WORK/out"

VER=4.2
# The release tarball's SHA-256, equal to the checksum Debian publishes for
# the same upstream source.
SHA=64926eebf90092dca21b14259a5301b7b98e7b1943e8a201c7d726084809b527
URL="https://github.com/dosfstools/dosfstools/releases/download/v$VER/dosfstools-$VER.tar.gz"
HOST=arm-none-linux-gnueabihf

TCDIR=$(ls -d "$CACHE"/tools/arm-gnu-toolchain-*-$HOST 2>/dev/null | head -1 || true)
[ -n "$TCDIR" ] || { echo "no pinned toolchain under $CACHE/tools" >&2; exit 1; }

mkdir -p "$WORK" "$OUT"
cd "$WORK"
[ -f "dosfstools-$VER.tar.gz" ] || curl -fsSL -o "dosfstools-$VER.tar.gz" "$URL"
echo "$SHA  dosfstools-$VER.tar.gz" | sha256sum -c
rm -rf "dosfstools-$VER"
tar -xzf "dosfstools-$VER.tar.gz"
cd "dosfstools-$VER"

# The release carries a generated configure script, so no autotools are
# needed.
./configure --host=$HOST --disable-compat-symlinks \
    CC="$TCDIR/bin/$HOST-gcc" \
    CFLAGS="-O2 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard" \
    LDFLAGS="-static" >/dev/null
make -C src mkfs.fat >/dev/null
"$TCDIR/bin/$HOST-strip" -o "$OUT/mkfs.fat" src/mkfs.fat
cp "$OUT/mkfs.fat" "$ROOT/firmware/poc/mkfs.fat"
chmod 755 "$ROOT/firmware/poc/mkfs.fat"
sha256sum "$OUT/mkfs.fat"
