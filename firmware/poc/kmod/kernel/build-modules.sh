#!/bin/sh
# Build the kernel modules Iridium needs but the Y2Linux kernel does not ship:
# the vPod drive's music volume, the Unicode name table HFS+ loads by name,
# HFS+ itself, the desktop's wheel pointer, the guest's own USB controller
# bridge, the accessory HID and USB Audio Class 1 gadget functions, the debug
# probe, and USB/IP's vUDC (the guest's USB presented to a computer over the
# network) with the host driver that makes a vUDC bindable. The set is not
# listed here: KMOD plus UNSHIPPED in firmware/install-vpod.py owns it.
#
# They are built from the same kernel version and configuration as the
# player's kernel (the release's metadata/kernel.config and any patches) so
# their version magic matches ("6.18.71-y2linux-<ver> SMP ...").
# The kernel has no module versioning or signing, so matching the release's
# kernel.config keeps every module loadable across Y2Linux upgrades.
#
# Usage: firmware/poc/kmod/kernel/build-modules.sh RELEASE_DIR PATCH_DIR WORK_DIR
#   RELEASE_DIR  the unpacked Y2Linux first-install folder
#                (metadata/kernel-inputs.lock.json + metadata/kernel.config)
#   PATCH_DIR    optional folder of Y2 kernel patches (*.patch, applied in order)
#   WORK_DIR     where the kernel source is unpacked and modules are built
# Output: WORK_DIR/out/*.ko. The set is not listed here: KMOD plus UNSHIPPED
# in firmware/install-vpod.py is the one owner, and
# firmware/poc/tests/test-kmod-set.py fails when this script's copy list and
# that set differ.
#
# Hosts without bc: kernel/time/timeconst.bc is evaluated by timeconst.py
# (next to this script) through a bc stand-in on PATH.
set -eu
RELEASE=$(cd "$1" && pwd)
PATCHES=$2
case "$PATCHES" in /*) ;; *) PATCHES=$(pwd)/$PATCHES ;; esac
mkdir -p "$3"
WORK=$(cd "$3" && pwd)
HERE=$(cd "$(dirname "$0")" && pwd)
KMOD_ROOT=$(cd "$HERE/.." && pwd)
CACHE_DIR=$(cd "$HERE/../../.." && pwd)/.cache
# The kernel source follows the release, not a pin here:
# metadata/kernel-inputs.lock.json records the exact source archive the
# release's kernel was built from (name, upstream URL, sha256), so the
# vermagic always matches the kernel the package ships and an upstream
# kernel bump needs no edit in this file. A caller that hands over a folder
# without that metadata falls back to the pinned set below (the version the
# newest release round verified).
KVER=6.18.71
KURL=https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.18.71.tar.xz
SHA=d11c81147c62c5e79497a5b21c53e157cc76ffca768b677f52d8433664896536
LOCK=$RELEASE/metadata/kernel-inputs.lock.json
if [ -f "$LOCK" ] && command -v python3 >/dev/null 2>&1; then
    if k=$(python3 - "$LOCK" <<'PY'
import json, sys
for e in json.load(open(sys.argv[1])).get("base_archives", []):
    if e["name"].startswith("linux-") and e["name"].endswith(".tar.xz"):
        print(e["name"], e["url"], e["sha256"])
        break
PY
) && [ "$(printf '%s\n' "$k" | wc -l)" = 3 ]; then
        KVER=$(printf '%s\n' "$k" | sed -n 's/^linux-\(.*\)\.tar\.xz$/\1/p')
        KURL=$(printf '%s\n' "$k" | sed -n '2p')
        SHA=$(printf '%s\n' "$k" | sed -n '3p')
        echo "build-modules: kernel source follows the release: linux-$KVER"
    fi
fi

# Prefer pinned Arm GNU toolchain in .cache/tools; fall back to CROSS_COMPILE
# or Debian's arm-linux-gnueabihf- when absent.
TC=$(ls -d "$CACHE_DIR"/tools/arm-gnu-toolchain-*/bin 2>/dev/null | head -1 || true)
if [ -n "${CROSS_COMPILE:-}" ]; then
    CC_PREFIX=$CROSS_COMPILE
elif [ -n "$TC" ] && [ -x "$TC/arm-none-linux-gnueabihf-gcc" ]; then
    export PATH="$TC:$PATH"
    CC_PREFIX=arm-none-linux-gnueabihf-
else
    CC_PREFIX=arm-linux-gnueabihf-
fi

mkdir -p "$WORK/bin" "$WORK/out"
cd "$WORK"
if [ ! -f "linux-$KVER.tar.xz" ]; then
    curl -sSLO "$KURL"
fi
echo "$SHA  linux-$KVER.tar.xz" | sha256sum -c
if [ ! -d "linux-$KVER" ]; then
    tar xf "linux-$KVER.tar.xz"
    if [ -d "$PATCHES" ]; then
        cd "linux-$KVER"
        for p in "$PATCHES"/*.patch; do
            [ -e "$p" ] || continue
            patch -p1 -s < "$p"
        done
        cd ..
    fi
fi

if ! command -v bc >/dev/null 2>&1; then
    # The workspace path may contain spaces; quote the helper's interpreter
    # argument or the kernel's timeconst step splits it into separate words.
    printf '#!/bin/sh\nexec python3 "%s/timeconst.py" "$(cat | tr -dc 0-9)"\n' "$HERE" > "$WORK/bin/bc"
    chmod +x "$WORK/bin/bc"
fi
export PATH="$WORK/bin:$PATH"

cd "$WORK/linux-$KVER"
# Iridium's own fixes to the modules built here (never to the player's kernel).
# A kept work folder may already carry them: apply each one once.
for p in "$HERE"/patches/*.patch; do
    if patch -p1 -s -f -R --dry-run < "$p" >/dev/null 2>&1; then
        echo "already applied: $(basename "$p")"
    else
        patch -p1 -s -N < "$p" || { echo "cannot apply $(basename "$p")" >&2; exit 1; }
        echo "applied: $(basename "$p")"
    fi
done
cp "$RELEASE/metadata/kernel.config" .config
scripts/config -e BLK_DEV -m BLK_DEV_LOOP --set-val BLK_DEV_LOOP_MIN_COUNT 8 \
               -m HFSPLUS_FS \
               -m INPUT_UINPUT -e USB_GADGET -m USB_RAW_GADGET \
               -m USBIP_CORE -m USBIP_VUDC -m USBIP_VHCI_HCD -m USBIP_HOST

M="ARCH=arm CROSS_COMPILE=$CC_PREFIX"
make $M olddefconfig
make $M -j"$(nproc)" modules_prepare
make $M M=drivers/block KBUILD_MODPOST_WARN=1 obj-m=loop.o modules
# The release kernel has no HFS+; an external module registers the same
# filesystem type and lets a Mac-formatted vPod volume mount here.
make $M M=fs/hfsplus KBUILD_MODPOST_WARN=1 obj-m=hfsplus.o modules
# hfsplus loads the UTF-8 NLS table by name. NLS is built in, but UTF-8 is
# a module in this kernel config; without it every HFS+ mount fails at the
# superblock step with "unable to load nls for utf8".
make $M M=fs/nls KBUILD_MODPOST_WARN=1 obj-m=nls_utf8.o modules
make $M M=drivers/input/misc KBUILD_MODPOST_WARN=1 obj-m=uinput.o modules
make $M M=drivers/usb/gadget/legacy KBUILD_MODPOST_WARN=1 obj-m=raw_gadget.o modules
# USB/IP's virtual UDC: a gadget (the guest's raw-gadget bridge) binds to it
# like a real port, and a computer attaches it over TCP with "usbip attach".
# usbip-host is the driver that makes the vUDC bindable: without it the daemon
# has nothing to export and "usbip bind" fails with "device with the specified
# bus ID does not exist".
make $M M=drivers/usb/usbip KBUILD_MODPOST_WARN=1 modules

# Build gadget function and y2_udebug modules in WORK so the source tree stays clean.
rm -rf "$WORK/gadget" "$WORK/y2_udebug"
mkdir -p "$WORK/gadget" "$WORK/y2_udebug"
cp "$KMOD_ROOT/gadget/Makefile" "$WORK/gadget/"
cp drivers/usb/gadget/function/f_hid.c \
   drivers/usb/gadget/function/f_uac1.c \
   drivers/usb/gadget/function/u_audio.c "$WORK/gadget/"
cp "$KMOD_ROOT/y2_udebug/Makefile" "$KMOD_ROOT/y2_udebug/y2_udebug.c" "$WORK/y2_udebug/"

make $M M="$WORK/gadget" KBUILD_MODPOST_WARN=1 modules
make $M M="$WORK/y2_udebug" KBUILD_MODPOST_WARN=1 modules

cp drivers/block/loop.ko \
   fs/nls/nls_utf8.ko \
   fs/hfsplus/hfsplus.ko \
   drivers/input/misc/uinput.ko \
   drivers/usb/gadget/legacy/raw_gadget.ko \
   drivers/usb/usbip/usbip-core.ko \
   drivers/usb/usbip/usbip-vudc.ko \
   drivers/usb/usbip/usbip-host.ko \
   drivers/usb/usbip/vhci-hcd.ko \
   "$WORK/gadget/usb_f_hid.ko" \
   "$WORK/gadget/usb_f_uac1.ko" \
   "$WORK/y2_udebug/y2_udebug.ko" \
   "$WORK/out/"

for m in "$WORK"/out/*.ko; do
    "${CC_PREFIX}strip" --strip-debug "$m"
    printf '%s: ' "$(basename "$m")"
    # The host may have no modinfo (macOS): read the string the module stores.
    "${CC_PREFIX}strings" "$m" | sed -n 's/^vermagic=//p' | head -1
done
