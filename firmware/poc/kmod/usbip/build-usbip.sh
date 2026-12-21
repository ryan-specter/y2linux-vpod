#!/bin/sh
# Build the USB/IP userspace the player needs, from source, for this kernel.
#
# The player's image has the kernel half of USB/IP (usbip-core, usbip-vudc)
# but no userspace: no usbipd, and no libudev, which the kernel's usbip tools
# link against. This script produces static `usbip` and `usbipd` binaries with
# the same pinned toolchain the kernel modules are built with, so they run on
# the player with no libraries at all.
#
# Usage: build-usbip.sh [KERNEL_TREE]
#   KERNEL_TREE  unpacked kernel source (default firmware/.cache/kmod-build/linux-6.18.56)
# Output: firmware/.cache/usbip-build/out/{usbip,usbipd}
#
# Three host quirks this handles, all observed:
#   * automake's dependency-tracking bootstrap fails on this host, so
#     configure runs with --disable-dependency-tracking;
#   * this workspace's path contains spaces, and autoconf refuses a spaced
#     srcdir, so the source is staged under a space-free temp path;
#   * the pinned toolchain also lives under that spaced path, which makes
#     configure emit a broken `LD = ...` line, so each tool program is passed
#     explicitly through a space-free symlink.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)           # the workspace root (firmware/poc/kmod/usbip)
CACHE="$ROOT/firmware/.cache"
KERNEL=${1:-"$CACHE/kmod-build/linux-6.18.56"}
WORK="$CACHE/usbip-build"
OUT="$WORK/out"

# libudev-zero is the sysfs-only implementation of the libudev API: USB/IP's
# tools need the API, not systemd. Pinned by digest, fetched like the kernel
# tarball, never committed.
UDEV_VER=1.0.5
UDEV_SHA=bf4372f79ddbe6b0e266a3d2994ffac7018a7edf4f87632aecb5176565d96138

# The toolchain the kernel modules are built with; fall back to Debian's.
TC=$(ls -d "$CACHE"/tools/arm-gnu-toolchain-*/bin 2>/dev/null | head -1 || true)
if [ -n "${CROSS_COMPILE:-}" ]; then
	PREFIX=$CROSS_COMPILE
elif [ -n "$TC" ] && [ -x "$TC/arm-none-linux-gnueabihf-gcc" ]; then
	ln -sfn "$TC" /tmp/vpod-usbip-tc
	PREFIX=/tmp/vpod-usbip-tc/arm-none-linux-gnueabihf-
else
	PREFIX=arm-linux-gnueabihf-
fi
# configure wants the bare triple (arm-none-linux-gnueabihf), not the full
# compiler path that CROSS_COMPILE carries.
TRIPLE=$(basename "$PREFIX"); TRIPLE=${TRIPLE%-}
export PATH="$(dirname "$PREFIX"):$PATH"

mkdir -p "$WORK" "$OUT"
cd "$WORK"
if [ ! -f "libudev-zero-$UDEV_VER.tar.gz" ]; then
	curl -sSL -o "libudev-zero-$UDEV_VER.tar.gz" \
		"https://github.com/illiliti/libudev-zero/archive/refs/tags/$UDEV_VER.tar.gz"
fi
echo "$UDEV_SHA  libudev-zero-$UDEV_VER.tar.gz" | sha256sum -c
[ -d "libudev-zero-$UDEV_VER" ] || tar xf "libudev-zero-$UDEV_VER.tar.gz"
(
	cd "libudev-zero-$UDEV_VER"
	# libudev-zero enumerates only /sys/dev/block and /sys/dev/char
	# (udev_enumerate.c, udev_enumerate_scan_devices), i.e. devices with a
	# device number. A UDC has none, so `usbipd --device` (which matches
	# subsystem "udc") listed no vUDC and every attach of usbip-vudc.0 got
	# "Device not found". Add the udc class as a third root; entries there are
	# symlinks, which udev_device_new_from_syspath() resolves with realpath().
	# Idempotent: an already-patched tree is left alone.
	grep -q '"/sys/class/udc"' udev_enumerate.c ||
		sed -i 's|{ "/sys/dev/block", "/sys/dev/char", NULL }|{ "/sys/dev/block", "/sys/dev/char", "/sys/class/udc", NULL }|' udev_enumerate.c
	grep -q '"/sys/class/udc"' udev_enumerate.c
	make libudev.a CC="${PREFIX}gcc"
)

# Space-free staging for both the dependency and the kernel's usbip tools.
# Honour TMPDIR: /tmp is a RAM tmpfs here and can be full. Must be space-free.
S=${TMPDIR:-/tmp}/vpod-usbip
rm -rf "$S"
mkdir -p "$S/deps/include" "$S/deps/lib" "$S/build"
ln -sf "$WORK/libudev-zero-$UDEV_VER/udev.h" "$S/deps/include/libudev.h"
cp "$WORK/libudev-zero-$UDEV_VER/libudev.a" "$S/deps/lib/"
cp -a "$KERNEL/tools/usb/usbip" "$S/src"

cd "$S/src"
[ -f configure ] || ./autogen.sh > "$S/autogen.log" 2>&1
cd "$S/build"
# --enable-vudc matters: without it usbipd cannot serve a UDC, and a client's
# attach to usbip-vudc.0 is answered "Device not found" even though the gadget
# is bound. The player exports its own gadget, so the daemon needs it.
"$S/src/configure" --host="$TRIPLE" --disable-shared --enable-static \
	--enable-vudc --disable-dependency-tracking \
	CC="${PREFIX}gcc" LD="${PREFIX}ld" AR="${PREFIX}ar" RANLIB="${PREFIX}ranlib" \
	NM="${PREFIX}nm" STRIP="${PREFIX}strip" \
	CPPFLAGS="-I$S/deps/include" LDFLAGS="-static -L$S/deps/lib" \
	> "$S/configure.log" 2>&1 || { tail -20 "$S/configure.log" >&2; exit 1; }
make -j4 > "$S/make.log" 2>&1 || { tail -20 "$S/make.log" >&2; exit 1; }

for f in usbip usbipd; do
	"${PREFIX}strip" -s "$S/build/src/$f"
	install -m 755 "$S/build/src/$f" "$OUT/$f"
done
sha256sum "$OUT/usbip" "$OUT/usbipd"
file "$OUT/usbipd"
