#!/bin/sh
# Build the macOS vPod Simulator: production Classic runner, native media/YouTube
# helpers (podium-library, iridium-youtube-ctl), persistent virtual disk, and
# the AppKit/CoreAudio Liquid Glass front end.
#
# Flavour switch:
#   VPOD_STORE_BUILD=0 (default): direct/sideload flavour (RepriseOS + Rockbox)
#   VPOD_STORE_BUILD=1:           App Store flavour (Rockbox-branded + Developer Menu)
#
# Outputs go to platform/macos/.build.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="${VPOD_OUT_DIR:-$here/.build}"
mkdir -p "$out"

export PATH="/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:$PATH"

# Build for macOS 13 Ventura and newer on both Apple Silicon and Intel.
# Set VPOD_UNIVERSAL=0 to build only this Mac's architecture.
macos_min="${VPOD_MACOS_MIN:-13.0}"
uname_s=$(uname -s)
uname_m=$(uname -m)
c_arch_flags=""
if [ "$uname_s" = Darwin ]; then
    c_arch_flags="-mmacosx-version-min=$macos_min"
    if [ "${VPOD_UNIVERSAL:-1}" != 0 ]; then
        c_arch_flags="-arch arm64 -arch x86_64 $c_arch_flags"
    fi
fi

echo "vpod-macos: building the production Classic runner for this host"
bridge=usb_bridge.c
case $uname_s in Linux) ;; *) bridge=usb_bridge_stub.c ;; esac
(cd "$root/firmware/runner" &&
    ${CC:-cc} -O3 -g -std=gnu99 -D_FILE_OFFSET_BITS=64 -I. $c_arch_flags \
        acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c \
        dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c \
        dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c \
        hostprof.c image_patch.c interp.c jit.c jobs.c machine.c main.c media.c \
        privtrap.c pv.c rb_root.c s5l8702.c uartc.c "$bridge" usb_bridge_dwc2.c usb_classic.c usb_role.c \
        vcpu.c vdisk.c video.c \
        -lpthread -lm -o "$out/runner-host")

echo "vpod-macos: building native podium-library (iTunesDB + Artwork builder)"
${CC:-cc} -O2 $c_arch_flags -I"$root/firmware/poc" "$root/firmware/poc/podium-library.c" -lm -o "$out/podium-library"

echo "vpod-macos: building native iridium-youtube-ctl (YouTube Music helper)"
${CC:-cc} -O2 $c_arch_flags -I"$root/firmware/poc" "$root/firmware/poc/iridium-youtube-ctl.c" -lm -o "$out/iridium-youtube-ctl"

if [ ! -f "$out/disk.img" ]; then
    if [ "$out" != "$here/.build" ] && [ -f "$here/.build/disk.img" ]; then
        echo "vpod-macos: reusing the existing Classic firmware disk seed"
        cp -c "$here/.build/disk.img" "$out/disk.img" 2>/dev/null || cp "$here/.build/disk.img" "$out/disk.img"
    else
        echo "vpod-macos: building the Classic firmware disk"
        python3 "$root/tools/make-firmware-disk.py" "$out/disk.img" --minimal-data \
            --rvx "$root/firmware/guest/classic-2.0.5/extensions" >"$out/disk.log" 2>&1 ||
            { cat "$out/disk.log"; echo "vpod-macos: firmware disk build failed" >&2; exit 1; }
    fi
fi

swift_flags=""
stage_dir="$out/staged-firmware"
rm -rf "$stage_dir"
mkdir -p "$stage_dir"
if [ "${VPOD_STORE_BUILD:-0}" = "1" ]; then
    echo "vpod-macos: compiling Swift front end (App Store Rockbox flavour — Apple-binary-free)"
    swift_flags="-DVPOD_STORE_BUILD"
    # Stage only open-source Rockbox builds when present; never bundle proprietary Apple firmware.
    for rb in "$root/firmware/.cache/rockbox/rockbox.bin" "$root/firmware/.cache/rockbox/forks/rockpod-6g/rockbox.bin"; do
        [ -f "$rb" ] && cp "$rb" "$stage_dir/" || true
    done
else
    echo "vpod-macos: compiling Swift front end (Direct/Sideload flavour — M14 firmware staging)"
    # Stage canonical firmware files per firmware/stage-manifest.json for offline boot.
    for f in "$root/firmware/guest/classic-2.0.5/reprise.bin" "$root/firmware/guest/classic-2.0.5/osos.bin"; do
        [ -f "$f" ] && cp "$f" "$stage_dir/" || true
    done
    if [ -d "$root/firmware/guest/classic-2.0.5/extensions" ]; then
        cp -R "$root/firmware/guest/classic-2.0.5/extensions" "$stage_dir/extensions"
    fi
    if [ -f "$root/firmware/.cache/classic/qemu/Firmware-38.9.0.5" ]; then
        cp -c "$root/firmware/.cache/classic/qemu/Firmware-38.9.0.5" "$stage_dir/Firmware-38.9.0.5" 2>/dev/null || \
            cp "$root/firmware/.cache/classic/qemu/Firmware-38.9.0.5" "$stage_dir/Firmware-38.9.0.5"
    fi
    [ -f "$root/firmware/.cache/rockbox/rockbox.bin" ] && cp "$root/firmware/.cache/rockbox/rockbox.bin" "$stage_dir/rockbox.bin" || true
    [ -f "$root/firmware/.cache/rockbox/forks/rockpod-6g/rockbox.bin" ] && cp "$root/firmware/.cache/rockbox/forks/rockpod-6g/rockbox.bin" "$stage_dir/rockpod.bin" || true
fi

swift_sources="$here/Sources/VpodMac/AudioEngine.swift $here/Sources/VpodMac/RunnerBridge.swift $here/Sources/VpodMac/Popovers.swift $here/Sources/VpodMac/SimulatorView.swift $here/Sources/VpodMac/main.swift"
build_swift_target() {
    arch="$1"
    target_out="$2"
    # shellcheck disable=SC2086
    swiftc -O -suppress-warnings -swift-version 5 $swift_flags \
        -target "$arch-apple-macos$macos_min" \
        -framework Cocoa -framework CoreGraphics -framework ImageIO \
        -framework AudioToolbox -framework Accelerate -framework iTunesLibrary \
        $swift_sources -o "$target_out"
}

if [ "$uname_s" = Darwin ] && [ "${VPOD_UNIVERSAL:-1}" != 0 ] && [ "$uname_m" = arm64 ]; then
    if build_swift_target arm64 "$out/vpod-mac-arm64" && build_swift_target x86_64 "$out/vpod-mac-x86_64"; then
        lipo -create "$out/vpod-mac-arm64" "$out/vpod-mac-x86_64" -output "$out/vpod-mac"
        rm -f "$out/vpod-mac-arm64" "$out/vpod-mac-x86_64"
    else
        echo "vpod-macos: universal Swift build failed; keeping this Mac's architecture" >&2
        build_swift_target "$uname_m" "$out/vpod-mac"
    fi
elif [ "$uname_s" = Darwin ]; then
    build_swift_target "$uname_m" "$out/vpod-mac"
else
    # shellcheck disable=SC2086
    swiftc -O -suppress-warnings -swift-version 5 $swift_flags \
        -framework Cocoa -framework CoreGraphics -framework ImageIO \
        -framework AudioToolbox -framework Accelerate -framework iTunesLibrary \
        $swift_sources -o "$out/vpod-mac"
fi

chmod +x "$here/vpod-host-ctl" "$here/vpod-install-ctl" "$here/vpod-library-ctl" "$here/vpod-drive-ctl"

version="${VPOD_VERSION:-0.10.0}"
app="$out/vPod.app"
res="$app/Contents/Resources/vpod"
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$res/platform/macos/.build" \
    "$res/firmware/guest/classic-2.0.5" "$res/firmware/poc" "$res/tools"
cp "$out/vpod-mac" "$app/Contents/MacOS/vPod"
chmod +x "$app/Contents/MacOS/vPod"
for helper in vpod-host-ctl vpod-install-ctl vpod-library-ctl vpod-drive-ctl; do
    cp "$here/$helper" "$res/platform/macos/$helper"
    chmod +x "$res/platform/macos/$helper"
done
cp "$out/runner-host" "$out/podium-library" "$out/iridium-youtube-ctl" "$res/platform/macos/.build/"
cp -R "$out/staged-firmware" "$res/platform/macos/.build/staged-firmware"
for f in reprise.bin osos.bin; do
    [ -f "$root/firmware/guest/classic-2.0.5/$f" ] && cp "$root/firmware/guest/classic-2.0.5/$f" "$res/firmware/guest/classic-2.0.5/$f"
done
if [ -d "$root/firmware/guest/classic-2.0.5/extensions" ]; then
    cp -R "$root/firmware/guest/classic-2.0.5/extensions" "$res/firmware/guest/classic-2.0.5/extensions"
fi
for f in Preferences.seed make-photos.py; do
    [ -f "$root/firmware/poc/$f" ] && cp "$root/firmware/poc/$f" "$res/firmware/poc/$f"
done
[ -f "$root/firmware/latest-inputs.json" ] && cp "$root/firmware/latest-inputs.json" "$res/firmware/latest-inputs.json"
for f in make-firmware-disk.py latest-inputs fetch-reprise; do
    cp "$root/tools/$f" "$res/tools/$f"
    chmod +x "$res/tools/$f"
done

cat > "$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleDevelopmentRegion</key><string>en</string>
    <key>CFBundleDisplayName</key><string>vPod — iPod Classic Simulator</string>
    <key>CFBundleExecutable</key><string>vPod</string>
    <key>CFBundleIdentifier</key><string>org.vpod.classic.macos</string>
    <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
    <key>CFBundleName</key><string>vPod</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>$version</string>
    <key>CFBundleVersion</key><string>$version</string>
    <key>LSMinimumSystemVersion</key><string>$macos_min</string>
    <key>NSHighResolutionCapable</key><true/>
    <key>NSPrincipalClass</key><string>NSApplication</string>
</dict>
</plist>
PLIST

codesign --force --deep --sign - "$app"

if [ "${VPOD_BUILD_DMG:-1}" != 0 ]; then
    dmg="$out/vPod-macOS-universal-$version.dmg"
    dmg_root="$out/dmg-root"
    rm -rf "$dmg_root" "$dmg"
    mkdir -p "$dmg_root"
    cp -R "$app" "$dmg_root/vPod.app"
    ln -s /Applications "$dmg_root/Applications"
    cat > "$dmg_root/README.txt" <<'TXT'
Move vPod.app to Applications and open it.

This preview build is ad-hoc signed, not notarized. On first launch, right-click
vPod.app and choose Open, or clear the download quarantine:
  xattr -dr com.apple.quarantine /Applications/vPod.app

vPod runs entirely on this Mac. Its drive is a folder in
~/Library/Application Support/vPod/Drive and its free space follows that disk.
TXT
    hdiutil create -volname "vPod Classic $version" -srcfolder "$dmg_root" \
        -ov -format UDZO "$dmg" >/dev/null
    rm -rf "$dmg_root"
    codesign --force --sign - "$dmg"
    echo "vpod-macos: built $dmg"
fi

echo "vpod-macos: built $out/vpod-mac and $app"
