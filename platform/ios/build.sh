#!/bin/sh
# Build vPod for iOS.
#   sh build.sh                 iOS simulator app in .build/vPod.app (needs Xcode)
#   sh build.sh host            host objects in .build/host/ and staged firmware only
#   sh build.sh device          device app (arm64, iOS 15+): sideload / TestFlight
#   sh build.sh altstore        device app signed for AltStore/SideStore: JIT enabled
#   sh build.sh jailbreak       device app for jailbroken devices: JIT enabled
# Firmware is staged in .build/firmware/. VPOD_STORE_BUILD=1 is the App Store
# flavour: Rockbox and its forks are bundled and boot by default, the Classic
# firmware body/resource is never staged, and the Swift side is compiled with
# -DVPOD_STORE_BUILD (docs/BUNDLING.md).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$here/.build"
mode=${1:-sim}
store=${VPOD_STORE_BUILD:-0}
play=${VPOD_PLAY:-0}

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

variant=direct
[ "$store" = 1 ] && variant=appstore
swift_sdk=iphonesimulator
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
device|altstore|jailbreak)
    sdk=$(xcrun -sdk iphoneos --show-sdk-path 2>/dev/null) || die "no iPhoneOS SDK; install Xcode"
    [ -f "$here/Info.plist" ] || die "missing $here/Info.plist"
    target=arm64-apple-ios15.0
    cc="xcrun -sdk iphoneos clang -target $target"
    obj="$out/device"
    jit="-DVPOD_HOST_NO_JIT"
    swift_sdk=iphoneos
    case $mode in
    altstore) [ "$store" = 1 ] || variant=altstore ;;
    jailbreak) [ "$store" = 1 ] || variant=jailbreak ;;
    esac
    ;;
*) die "usage: sh build.sh [host|sim|device|altstore|jailbreak]" ;;
esac

mkdir -p "$obj/o"

# ---- runner ----
srcs="acc armemu cable cpu dev_arc dev_backlight dev_bcm dev_dma dev_dwc2 dev_gpio
dev_i2c dev_i2s dev_ide dev_soc dev_usb disk_extent dock dram_backing frameout hle
hostprof image_patch interp jit jobs machine main media privtrap pv rb_root s5l8702 alac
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
assemble_src=$(need firmware/poc/reprise-assemble.c)
{
    $cc -O2 -w -I"$libdir" -c "$here/vpod-library.c" -o "$obj/library.o"
    $cc -O2 -std=gnu99 -Wall -Wextra -I"$root/firmware/poc" \
        -c "$root/firmware/poc/vpod-calendar.c" -o "$obj/vpod-calendar.o"
    $cc -O2 -w -Dmain=vpod_assemble_main -Dexit=vpod_assemble_exit \
        -c "$assemble_src" -o "$obj/assemble.o"
    $cc -O2 -std=gnu99 -Wall -Wextra -Werror -c "$here/VpodIOS/vpod_assemble_ios.c" \
        -o "$obj/assemble_ios.o"
    $cc -O2 -Wall -c "$here/vpod-inproc.c" -o "$obj/inproc.o"
    $cc -O2 -std=gnu99 -Wall -Wextra -Werror -DVPOD_IN_PROCESS \
        -c "$here/VpodIOS/VpodRunnerBridge.c" -o "$obj/bridge.o"
    case $mode in
    device|altstore|jailbreak)
        $cc -O2 -Wall -Wextra -Werror -c "$here/shim_clear_cache.c" -o "$obj/shim.o" ;;
    esac
}

# ---- firmware ----
stage="$out/firmware"
rm -rf "$stage"
mkdir -p "$stage"
# Every variant carries the same firmware payload set (docs/BUNDLING.md). The
# store variant boots Rockbox and does not disclose the Classic payload; it
# carries no click-wheel catalog and no game metadata.
for f in reprise.bin osos.bin; do
    stage_input "$f" "firmware/guest/classic-2.0.5/$f"
done
stage_input Preferences.seed firmware/poc/Preferences.seed
stage_input Firmware-38.9.0.5 firmware/.cache/classic/qemu/Firmware-38.9.0.5 \
    platform/macos/.build/staged-firmware/Firmware-38.9.0.5 \
    platform/android/.build/assets/classic-rsrc.img
if [ "$store" != 1 ]; then
    # Self-installed builds carry the click-wheel game catalog (Get More works offline).
    if cat=$(find_input firmware/poc/games/catalog-clickwheel.tsv); then cp "$cat" "$stage/catalog-clickwheel.tsv"; fi
fi
mkdir "$stage/extensions"
exts=$(need firmware/guest/classic-2.0.5/extensions)
for rvx in "$exts"/*.rvx; do
    grep -qx "$(basename "$rvx" .rvx)" "$here/excluded-extensions.txt" || cp "$rvx" "$stage/extensions/"
done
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
# Rockbox forks (RockPod, PodBox): a store build boots Rockbox and offers every
# fork (docs/BUNDLING.md); a direct build carries them too.
for pair in "rockpod-rockbox-ipod6g.zip:rockpod.bin" "podbox-rockbox-ipod6g.zip:podbox.bin"; do
    zname=${pair%%:*}; dest=${pair##*:}
    fz=$(find_input "firmware/.cache/ci-inputs/$zname") || continue
    unzip -p "$fz" '.rockbox/rockbox.ipod' > "$stage/$dest" 2>/dev/null || rm -f "$stage/$dest"
done
if [ "$store" = 1 ]; then
    for f in rockbox.bin rockpod.bin podbox.bin; do
        [ -s "$stage/$f" ] || die "a store build needs $f: Rockbox and its forks boot by default"
    done
    store_flavour=vpod
    [ "$play" = 1 ] && store_flavour=vpod-play
    "$root/tools/vpod-store-copy" --flavour "$store_flavour" --out "$stage/store-copy.json" ||
        die "a store build needs tools/vpod-store-copy"
fi
# Preinstalled RepriseOS homebrew games (docs/BUNDLING.md): every variant.
# A store build stages Freedoom in place of Doom and no Apple-owned title.
if [ "$store" = 1 ]; then games_variant=store; else games_variant=direct; fi
if [ -x "$root/tools/games-preinstall" ]; then
    rm -rf "$stage/games-reprise"
    "$root/tools/games-preinstall" --variant "$games_variant" --out "$stage/games-reprise" >/dev/null
fi
# vPod Play store flavour: the RepriseOS homebrew catalog is on (install and
# update in-app) and lists Freedoom in place of Doom; click-wheel games come
# only from a user file, so no click-wheel catalog is staged.
if [ "$store" = 1 ] && [ "$play" = 1 ]; then
    "$root/tools/games-preinstall" --variant store --catalog-json "$stage/games-homebrew.json" >/dev/null ||
        die "a store-play build needs tools/games-preinstall"
fi
# vPod Play launcher and the game metadata used by the Play shelf. The
# launcher is vPod's own open-source extension and is useful in both flavours;
# the click-wheel catalogue metadata is only bundled in sideload/direct builds.
if src=$(find_input repriseOS-extensions/extensions/play-launcher/build/play-launcher.rvx \
        platform/android/play-launcher.rvx platform/windows/play-launcher.rvx \
        platform/alpine-armv7/play-launcher.rvx); then
    cp "$src" "$stage/play-launcher.rvx"
else
    echo "vpod-ios: play-launcher.rvx not found; vPod Play launches are unavailable" >&2
fi
if [ "$store" != 1 ]; then
    if src=$(find_input games/clickwheel-games/metadata.json); then
        cp "$src" "$stage/games-metadata.json"
    fi
fi
rm -rf "$out/src"

if [ "$mode" = host ]; then
    echo "vpod-ios: built $obj and $stage"
    exit 0
fi

# ---- app ----
swift_flags=""
[ "$store" = 1 ] && swift_flags="-DVPOD_STORE_BUILD"
[ "$play" = 1 ] && swift_flags="$swift_flags -DVPOD_PLAY"
if grep -Rqs reservedRegions "$sdk/System/Library/Frameworks/UIKit.framework/"; then
    swift_flags="$swift_flags -DVPOD_DUO_SDK"
fi
app="$out/vPod.app"
rm -rf "$app"
mkdir -p "$app"
# shellcheck disable=SC2086
xcrun -sdk "$swift_sdk" swiftc -swift-version 5 -target "$target" -O \
    $swift_flags -import-objc-header "$here/VpodIOS/VpodRunnerBridge.h" \
    "$here"/VpodIOS/*.swift "$obj"/*.o -framework AudioToolbox -o "$app/vPod"
clone "$stage" "$app/firmware"
cp "$here/Info.plist" "$app/Info.plist"
case $mode in
device|altstore|jailbreak)
    python3 - "$app/Info.plist" "$(xcrun --sdk iphoneos --show-sdk-version)" <<'PLIST'
import plistlib, sys
path, ver = sys.argv[1], sys.argv[2]
with open(path, "rb") as f:
    d = plistlib.load(f)
d["CFBundleSupportedPlatforms"] = ["iPhoneOS"]
d["DTPlatformName"] = "iphoneos"
d["DTPlatformVersion"] = ver
d["DTSDKName"] = "iphoneos" + ver
with open(path, "wb") as f:
    plistlib.dump(d, f)
PLIST
    ;;
esac
if [ "$store" = 1 ]; then
    # Store-safe naming (docs/BUNDLING.md): the guest option is RepriseOS and
    # the store copy never mentions iPod, osos or 2.0.5.
    display_name="vPod — Digital Audio Player"
    [ "$play" = 1 ] && display_name="vPod Play — Digital Audio Player"
    plutil -replace CFBundleDisplayName -string "$display_name" "$app/Info.plist"
    plutil -replace NSAppleMusicUsageDescription -string "vPod copies the songs you choose onto its drive." "$app/Info.plist"
    plutil -replace NSCalendarsUsageDescription -string "vPod reads your calendar to copy events to the Calendars app." "$app/Info.plist"
    plutil -replace NSCalendarsFullAccessUsageDescription -string "vPod reads your calendar to copy events to the Calendars app." "$app/Info.plist"
    [ -f "$stage/store-copy.json" ] && cp "$stage/store-copy.json" "$app/store-copy.json"
fi
if [ "$mode" = altstore ] || [ "$mode" = jailbreak ]; then
    # JIT builds: the runner probes for executable memory at launch and uses
    # the arm64 JIT when the process is entitled (VpodJitProbe).
    ent="$here/entitlements/$mode.plist"
    [ -f "$ent" ] || die "missing $ent"
    codesign --force --sign - --entitlements "$ent" "$app"
elif [ -x /usr/bin/ldid ]; then
    ldid -S "$app/vPod"
else
    codesign --force --sign - "$app"
fi
if [ -f "$root/tools/check-bundle.py" ]; then
    bundle_flavour=vpod
    [ "$play" = 1 ] && bundle_flavour=vpod-play
    python3 "$root/tools/check-bundle.py" --target ios --variant "$variant" --flavour "$bundle_flavour" --path "$app" ||
        die "bundle does not match docs/BUNDLING.md ($variant/$bundle_flavour)"
fi
echo "vpod-ios: built $app (variant $variant)"
