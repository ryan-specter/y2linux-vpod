#!/bin/sh
# Build the stock kernel modules Iridium needs but the Y2Linux kernel does
# not ship: loop.ko (the vPod drive's music volume for Reborn and the
# desktop) and uinput.ko (the desktop's wheel pointer, the test keypad).
#
# They are built from the same kernel version and configuration as the
# player's kernel (6.18.56 with the release's metadata/kernel.config and its
# patches), with the same Arm GNU toolchain as the other modules, so their
# version magic matches ("6.18.56-y2linux-1.0.0-beta.9.3.42 SMP ARMv7"). The
# kernel has no module versioning or signing, so nothing else must match.
# The configuration only gains the two modules (and the block-device menu
# that loop sits in); nothing built into the kernel changes.
#
# Usage: firmware/poc/kmod/kernel/build-modules.sh RELEASE_DIR PATCH_DIR WORK_DIR
#   RELEASE_DIR  the unpacked Y2Linux first-install folder (metadata/kernel.config)
#   PATCH_DIR    the Y2 kernel patches (*.patch, applied in name order)
#   WORK_DIR     where linux-6.18.56 is unpacked and built
# Output: WORK_DIR/linux-6.18.56/drivers/block/loop.ko and
#         WORK_DIR/linux-6.18.56/drivers/input/misc/uinput.ko
#
# Hosts without bc: kernel/time/timeconst.bc is evaluated by timeconst.py
# (next to this script) through a bc stand-in on PATH.
set -eu
RELEASE=$1 PATCHES=$2 WORK=$3
HERE=$(cd "$(dirname "$0")" && pwd)
TC=$(ls -d "$HERE"/../../../.cache/tools/arm-gnu-toolchain-13.3.rel1-*/bin | head -1)
SHA=4633bbda2ab95eaf2a7af4041236451d6759c72e6946265531af4b3aacefbf89
mkdir -p "$WORK/bin"
cd "$WORK"
[ -f linux-6.18.56.tar.xz ] || curl -sSLO https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.18.56.tar.xz
echo "$SHA  linux-6.18.56.tar.xz" | sha256sum -c
[ -d linux-6.18.56 ] || { tar xf linux-6.18.56.tar.xz; cd linux-6.18.56; for p in "$PATCHES"/*.patch; do patch -p1 -s < "$p"; done; cd ..; }
if ! command -v bc >/dev/null; then
    printf '#!/bin/sh\nexec python3 %s/timeconst.py "$(cat | tr -dc 0-9)"\n' "$HERE" > bin/bc
    chmod +x bin/bc
fi
export PATH="$TC:$WORK/bin:$PATH"
cd linux-6.18.56
cp "$RELEASE/metadata/kernel.config" .config
scripts/config -e BLK_DEV -m BLK_DEV_LOOP --set-val BLK_DEV_LOOP_MIN_COUNT 8 -m INPUT_UINPUT
M="ARCH=arm CROSS_COMPILE=arm-none-linux-gnueabihf-"
make $M olddefconfig
make $M -j"$(nproc)" modules_prepare
make $M M=drivers/block KBUILD_MODPOST_WARN=1 obj-m=loop.o modules
make $M M=drivers/input/misc KBUILD_MODPOST_WARN=1 obj-m=uinput.o modules
for m in drivers/block/loop.ko drivers/input/misc/uinput.ko; do
    arm-none-linux-gnueabihf-strip --strip-debug "$m"
    modinfo -F vermagic "$m"
done
