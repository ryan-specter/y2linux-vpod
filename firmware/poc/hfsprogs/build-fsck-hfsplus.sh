#!/bin/sh
# Build a static ARMv7 fsck.hfsplus for the player.
#
# podium-usbd runs `podium-drive check` whenever the player leaves disk mode,
# but the image ships no fsck.hfsplus, so the check is skipped and a volume a
# host pulled without ejecting stays marked dirty (kHFSVolumeUnmountedBit
# clear). macOS then repairs it for a minute on every attach, and Linux mounts
# it read-only. This builds the checker from Apple's diskdev_cmds, Linux port
# 540.1.linux3 (the tarball Debian still carries), with the pinned toolchain.
#
# Usage: build-fsck-hfsplus.sh
# Output: firmware/.cache/hfsprogs-build/out/fsck.hfsplus
#
# The source uses C blocks (-fblocks), which GCC lacks, so clang compiles it
# against the pinned GCC toolchain's sysroot and links with its ld. Three
# source fixes for a current glibc/ARM EABI, applied to a staged copy:
#   * <sys/sysctl.h> is gone from glibc: a stub that fails; fsck_hfs only asks
#     macOS for progress and hw.memsize and already handles the failure (its
#     cache then stays at the small default, which suits the player's RAM);
#   * <uuid/uuid.h>: hfs_format.h needs only the uuid_t type;
#   * three DO_STR print_to_mem() calls pass NULL as a va_list, which ARM EABI
#     rejects (va_list is a struct); DO_STR never reads it.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)              # firmware/poc/hfsprogs -> workspace root
CACHE="$ROOT/firmware/.cache"
WORK="$CACHE/hfsprogs-build"
OUT="$WORK/out"

VER=540.1.linux3
SHA=b01b203a97f9a3bf36a027c13ddfc59292730552e62722d690d33bd5c24f5497
URL="https://deb.debian.org/debian/pool/main/h/hfsprogs/hfsprogs_$VER.orig.tar.gz"

TCDIR=$(ls -d "$CACHE"/tools/arm-gnu-toolchain-*-arm-none-linux-gnueabihf 2>/dev/null | head -1 || true)
[ -n "$TCDIR" ] || { echo "no pinned toolchain under $CACHE/tools" >&2; exit 1; }
command -v clang >/dev/null || { echo "clang is required (-fblocks)" >&2; exit 1; }

# Space-free staging: the workspace path contains spaces.
S=${VPOD_HFS_STAGE:-"$HOME/.cache/vpod-hfs"}
TC="$S/tc"
rm -rf "$S"; mkdir -p "$S/compat/sys" "$S/compat/uuid" "$WORK" "$OUT"
ln -sfn "$TCDIR" "$TC"

cd "$WORK"
[ -f "hfsprogs_$VER.orig.tar.gz" ] || curl -sSLO "$URL"
echo "$SHA  hfsprogs_$VER.orig.tar.gz" | sha256sum -c
tar xf "hfsprogs_$VER.orig.tar.gz" -C "$S"
mv "$S/diskdev_cmds-$VER" "$S/src"

cat > "$S/compat/sys/sysctl.h" <<'H'
#include <errno.h>
#include <stddef.h>
static inline int sysctlbyname(const char *n, void *o, size_t *ol, void *v, size_t vl)
{ (void)n; (void)o; (void)ol; (void)v; (void)vl; errno = ENOSYS; return -1; }
H
echo 'typedef unsigned char uuid_t[16];' > "$S/compat/uuid/uuid.h"
U="$S/src/fsck_hfs.tproj/utilities.c"
sed -i -e '/^void print_to_mem(int type/a static va_list fsck_no_ap; /* DO_STR never reads it */' \
       -e '/print_to_mem(DO_STR/s/, NULL)/, fsck_no_ap)/' "$U"
[ "$(grep -c fsck_no_ap "$U")" = 4 ] || { echo "va_list patch did not apply" >&2; exit 1; }

cd "$S/src"
export CC="clang --target=arm-none-linux-gnueabihf --sysroot=$TC/arm-none-linux-gnueabihf/libc --gcc-toolchain=$TC --ld-path=$TC/bin/arm-none-linux-gnueabihf-ld -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard"
export CFLAGS="-Os -fblocks -I$S/compat -I$S/src/BlocksRunTime -I$S/src/include -D_FILE_OFFSET_BITS=64 -DLINUX=1 -DBSD=1 -DDEBUG_BUILD=0 -DVERSION=\\\"$VER\\\" -Wno-everything"
export LDFLAGS="-static -L$S/src/BlocksRunTime"
export AR="$TC/bin/arm-none-linux-gnueabihf-ar"
make -s -C BlocksRunTime -f Makefile.lnx
make -s -C fsck_hfs.tproj -f Makefile.lnx
"$TC/bin/arm-none-linux-gnueabihf-strip" -o "$OUT/fsck.hfsplus" fsck_hfs.tproj/fsck_hfs
file "$OUT/fsck.hfsplus" | grep -q 'ARM.*statically linked' || { echo "not a static ARM binary" >&2; exit 1; }
md5sum "$OUT/fsck.hfsplus"
