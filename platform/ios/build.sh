#!/bin/sh
# Build vPod for iOS.
#   sh build.sh        iOS simulator app in .build/vPod.app (needs Xcode)
#   sh build.sh host   host objects in .build/host/ and staged firmware only
# Firmware is staged in .build/firmware/. VPOD_STORE_BUILD=1 stages only
# Rockbox and compiles the Swift side with -DVPOD_STORE_BUILD.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$here/.build"
mode=${1:-sim}
store=${VPOD_STORE_BUILD:-0}

die() { echo "vpod-ios: $*" >&2; exit 1; }

# Where inputs are looked for: this tree, the main checkout, sibling trees.
main_repo=$(cd "$root/../.." && pwd)
common=$(git -C "$root" rev-parse --path-format=absolute --git-common-dir 2>/dev/null || true)
[ -n "$common" ] && main_repo=$(dirname "$common")
search="$root $main_repo $main_repo/../vpod-port $main_repo/.cache/wt-android"

# Print the first existing path among the relative candidates in every tree.
find_input() {
    for rel in "$@"; do
        for tree in $search; do
            if [ -e "$tree/$rel" ]; then echo "$tree/$rel"; return 0; fi
        done
    done
    # A sparse checkout keeps tracked files only in git.
    for rel in "$@"; do
        if git -C "$root" cat-file -e "HEAD:$rel" 2>/dev/null; then
            mkdir -p "$out/src"
            git -C "$root" archive HEAD "$rel" | tar -x -C "$out/src"
            echo "$out/src/$rel"; return 0
        fi
    done
    return 1
}
need() { find_input "$@" || die "missing input: $*"; }
# APFS clone where possible, so large firmware costs no disk space.
clone() { cp -cR "$1" "$2" 2>/dev/null || cp -R "$1" "$2"; }
stage_input() { name=$1; shift; src=$(need "$@") || exit 1; clone "$src" "$out/firmware/$name"; }

case $mode in
host)
    cc="${CC:-cc}"
    obj="$out/host"
    jit=""
    ;;
sim)
    sdk=$(xcrun -sdk iphonesimulator --show-sdk-path 2>/dev/null) || die "no iOS simulator SDK; install Xcode or run: sh build.sh host"
    [ -f "$here/Info.plist" ] || die "missing $here/Info.plist"
    target=arm64-apple-ios15.0-simulator
    cc="xcrun -sdk iphonesimulator clang -target $target"
    obj="$out/sim"
    jit="-DVPOD_HOST_NO_JIT"    # pthread_jit_write_protect_np does not exist on iOS
    ;;
*) die "usage: sh build.sh [host]" ;;
esac

mkdir -p "$obj/o"

# ---- runner ----
srcs="acc armemu cable cpu dev_arc dev_backlight dev_bcm dev_dma dev_dwc2 dev_gpio
dev_i2c dev_i2s dev_ide dev_soc dev_usb disk_extent dock dram_backing frameout hle
hostprof image_patch interp jit jobs machine main media privtrap pv rb_root s5l8702
uartc usb_bridge_stub usb_bridge_dwc2 usb_classic usb_role vcpu vdisk video vpu"
runner="$root/firmware/runner"
echo "vpod-ios: compiling the runner ($mode)"
newest=$(ls -t "$runner"/*.h "$runner/jit_arm64.c" "$here/vpod-inproc.h" "$here/build.sh" | head -1)
pids="" n=0 objs=""
for s in $srcs; do
    o="$obj/o/$s.o"
    objs="$objs $o"
    if [ -f "$o" ] && [ "$o" -nt "$runner/$s.c" ] && [ "$o" -nt "$newest" ]; then continue; fi
    # shellcheck disable=SC2086
    $cc -O2 -std=gnu99 -w -fno-common -D_FILE_OFFSET_BITS=64 -DVPOD_IN_PROCESS \
        -DVPOD_HOST_AUDIOTOOLBOX -Dmain=vpod_runner_main $jit \
        -include "$here/vpod-inproc.h" -I"$runner" -c "$runner/$s.c" -o "$o" &
    pids="$pids $!"
    n=$((n + 1))
    if [ $n -ge 8 ]; then for p in $pids; do wait "$p" || die "compile failed"; done; pids="" n=0; fi
done
for p in $pids; do wait "$p" || die "compile failed"; done

# One object with the runner's globals in sections of their own, which
# vpod-inproc.c resets before each run. Only two symbols leave it.
# shellcheck disable=SC2086
$cc -r -nostdlib $objs -o "$obj/runner.o" \
    -Wl,-rename_section,__DATA,__data,__DATA,__vpod_data \
    -Wl,-rename_section,__DATA,__bss,__DATA,__vpod_bss \
    -Wl,-rename_section,__DATA,__common,__DATA,__vpod_bss \
    -Wl,-exported_symbol,_vpod_runner_main -Wl,-exported_symbol,_vdisk_close
if otool -l "$obj/runner.o" | grep -A1 'sectname' | grep -B1 'segname __DATA' |
        grep sectname | grep -Ev '__vpod_data|__vpod_bss|__const'; then
    die "runner globals outside the reset sections"
fi

# ---- bridge, shim, library builder ----
lib=$(need firmware/poc/podium-library.c)
libdir=$(dirname "$lib")
if [ "$libdir" = "$out/src/firmware/poc" ]; then
    git -C "$root" archive HEAD firmware/poc/podium-artwork.h firmware/poc/podium-playlists.h \
        firmware/poc/podium-playcounts.h firmware/poc/stb_image.h | tar -x -C "$out/src"
fi
# shellcheck disable=SC2086
{
    $cc -O2 -w -I"$libdir" -c "$here/vpod-library.c" -o "$obj/library.o"
    $cc -O2 -Wall -c "$here/vpod-inproc.c" -o "$obj/inproc.o"
    $cc -O2 -std=gnu99 -Wall -Wextra -Werror -DVPOD_IN_PROCESS \
        -c "$here/VpodIOS/VpodRunnerBridge.c" -o "$obj/bridge.o"
}

# ---- firmware ----
stage="$out/firmware"
rm -rf "$stage"
mkdir -p "$stage"
if [ "$store" != 1 ]; then
    for f in reprise.bin osos.bin; do
        stage_input "$f" "firmware/guest/classic-2.0.5/$f"
    done
    stage_input Preferences.seed firmware/poc/Preferences.seed
    stage_input Firmware-38.9.0.5 firmware/.cache/classic/qemu/Firmware-38.9.0.5 \
        platform/macos/.build/staged-firmware/Firmware-38.9.0.5 \
        platform/android/.build/assets/classic-rsrc.img
    mkdir "$stage/extensions"
    exts=$(need firmware/guest/classic-2.0.5/extensions)
    for rvx in "$exts"/*.rvx; do
        grep -qx "$(basename "$rvx" .rvx)" "$here/excluded-extensions.txt" || cp "$rvx" "$stage/extensions/"
    done
fi
# Only the Classic (ipod6g) build; firmware/.cache/rockbox/rockbox.bin is for the iPod Video.
if zip=$(find_input firmware/.cache/ci-inputs/rockbox-ipod6g-4.0.zip \
        firmware/.cache/rockbox/ipod6g/rockbox-ipod6g-4.0.zip); then
    unzip -q "$zip" '.rockbox/*' -d "$stage"
    cp "$stage/.rockbox/rockbox.ipod" "$stage/rockbox.bin"
elif [ "$store" = 1 ]; then
    die "a store build needs rockbox-ipod6g-4.0.zip (tools/latest-inputs fetch rockbox-6g)"
else
    echo "vpod-ios: no Rockbox archive found; Rockbox left out" >&2
fi
rm -rf "$out/src"

if [ "$mode" = host ]; then
    echo "vpod-ios: built $obj and $stage"
    exit 0
fi

# ---- app ----
swift_flags=""
[ "$store" = 1 ] && swift_flags="-DVPOD_STORE_BUILD"
if grep -Rqs reservedRegions "$sdk/System/Library/Frameworks/UIKit.framework/"; then
    swift_flags="$swift_flags -DVPOD_DUO_SDK"
fi
app="$out/vPod.app"
rm -rf "$app"
mkdir -p "$app"
# shellcheck disable=SC2086
xcrun -sdk iphonesimulator swiftc -swift-version 5 -target "$target" -O \
    $swift_flags -import-objc-header "$here/VpodIOS/VpodRunnerBridge.h" \
    "$here"/VpodIOS/*.swift "$obj"/*.o -framework AudioToolbox -o "$app/vPod"
clone "$stage" "$app/firmware"
cp "$here/Info.plist" "$app/Info.plist"
[ "$store" = 1 ] && plutil -replace CFBundleDisplayName -string "Rockbox UI Simulator" "$app/Info.plist"
codesign --force --sign - "$app"
echo "vpod-ios: built $app"
