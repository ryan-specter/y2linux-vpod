#!/bin/sh
# Build the macOS vPod Simulator: production Classic runner, native media
# helper (podium-library), persistent virtual disk, and
# the AppKit/CoreAudio Liquid Glass front end.
#
# Flavour switch:
#   VPOD_STORE_BUILD=0 (default): direct/sideload flavour (RepriseOS + Rockbox)
#   VPOD_STORE_BUILD=1:           App Store flavour (Rockbox-branded + Developer Menu)
#   VPOD_PLAY=1:                  vPod Play — the games-only variety: same runner
#                                 and guest, focused games home, combined catalog,
#                                 host Now Playing. Builds vPod Play.app next to
#                                 the chosen output; pairs with every vPod release.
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
aac_flags=""
aac_libs=""
if [ "$uname_s" = Darwin ]; then
    aac_flags="-DVPOD_HOST_AUDIOTOOLBOX"
    aac_libs="-framework AudioToolbox"
fi
(cd "$root/firmware/runner" &&
    ${CC:-cc} -O3 -g -std=gnu99 -D_FILE_OFFSET_BITS=64 $aac_flags -I. $c_arch_flags \
        acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c \
        dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c \
        dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c \
        hostprof.c image_patch.c interp.c jit.c jobs.c machine.c main.c media.c \
        privtrap.c pv.c rb_root.c s5l8702.c alac.c uartc.c "$bridge" usb_bridge_dwc2.c usb_classic.c usb_role.c \
        vcpu.c vdisk.c video.c vpu.c \
        -lpthread -lm $aac_libs -o "$out/runner-host")

echo "vpod-macos: building native podium-library (iTunesDB + Artwork builder)"
${CC:-cc} -O2 $c_arch_flags -I"$root/firmware/poc" "$root/firmware/poc/podium-library.c" -lm -o "$out/podium-library"

rm -f "$out/iridium-youtube-ctl"

# Copy the bundled extensions that make sense off the Y2 into folder $1.
copy_extensions() {
    mkdir -p "$1"
    for rvx in "$root/firmware/guest/classic-2.0.5/extensions/"*.rvx; do
        [ -f "$rvx" ] || continue
        grep -qx "$(basename "$rvx" .rvx)" "$here/excluded-extensions.txt" || cp "$rvx" "$1/"
    done
}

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
play_flavour=0
if [ "${VPOD_PLAY:-0}" = "1" ]; then
    play_flavour=1
    swift_flags="$swift_flags -DVPOD_PLAY"
fi
stage_dir="$out/staged-firmware"
rm -rf "$stage_dir"
mkdir -p "$stage_dir"
# Firmware inputs live in this tree's firmware/, or in a master checkout beside
# it when the platform branch does not carry the cached firmware files.
fw_root="$root/firmware"
[ -n "${VPOD_FIRMWARE_ROOT:-}" ] && [ -d "${VPOD_FIRMWARE_ROOT}" ] && fw_root="$VPOD_FIRMWARE_ROOT"
if [ ! -f "$fw_root/.cache/rockbox/rockbox.bin" ] && [ -f "$root/../vpod-linux/firmware/.cache/rockbox/rockbox.bin" ]; then
    fw_root="$root/../vpod-linux/firmware"
fi

# A fork body from its pinned zip when no extracted binary is on disk.
extract_rockbox_body() {  # zip -> dest file
    [ -f "$1" ] || return 1
    tmpd=$(mktemp -d "${TMPDIR:-/tmp}/vpod-rockbox-extract.XXXXXX")
    if unzip -qq -o "$1" '.rockbox/rockbox.ipod' -d "$tmpd" 2>/dev/null &&
        [ -f "$tmpd/.rockbox/rockbox.ipod" ]; then
        cp "$tmpd/.rockbox/rockbox.ipod" "$2"
        rm -rf "$tmpd"
        return 0
    fi
    rm -rf "$tmpd"
    return 1
}

# Rockbox and its forks: the default guest of a store build, and one of the
# guests a self-installed build carries.
stage_rockbox() {
    [ -f "$fw_root/.cache/rockbox/rockbox.bin" ] && cp "$fw_root/.cache/rockbox/rockbox.bin" "$stage_dir/rockbox.bin" || true
    [ -f "$fw_root/.cache/rockbox/forks/rockpod-6g/rockbox.bin" ] && cp "$fw_root/.cache/rockbox/forks/rockpod-6g/rockbox.bin" "$stage_dir/rockpod.bin" || true
    [ -f "$stage_dir/rockbox.bin" ] || extract_rockbox_body "$fw_root/.cache/ci-inputs/rockbox-ipod6g-4.0.zip" "$stage_dir/rockbox.bin" || true
    [ -f "$stage_dir/rockpod.bin" ] || extract_rockbox_body "$fw_root/.cache/ci-inputs/rockpod-rockbox-ipod6g.zip" "$stage_dir/rockpod.bin" || true
    [ -f "$stage_dir/podbox.bin" ] || extract_rockbox_body "$fw_root/.cache/ci-inputs/podbox-rockbox-ipod6g.zip" "$stage_dir/podbox.bin" || true
}

# Every variant carries the same firmware payload set (docs/BUNDLING.md). The
# store variant boots Rockbox and does not disclose the Classic payload.
if [ "${VPOD_STORE_BUILD:-0}" = "1" ]; then
    echo "vpod-macos: compiling Swift front end (App Store flavour — Rockbox default, store naming)"
    swift_flags="$swift_flags -DVPOD_STORE_BUILD"
else
    echo "vpod-macos: compiling Swift front end (Direct/Sideload flavour — M14 firmware staging)"
fi
for f in "$root/firmware/guest/classic-2.0.5/reprise.bin" "$root/firmware/guest/classic-2.0.5/osos.bin"; do
    [ -f "$f" ] && cp "$f" "$stage_dir/" || true
done
if [ -d "$root/firmware/guest/classic-2.0.5/extensions" ]; then
    copy_extensions "$stage_dir/extensions"
fi
if [ -f "$fw_root/.cache/classic/qemu/Firmware-38.9.0.5" ]; then
    cp -c "$fw_root/.cache/classic/qemu/Firmware-38.9.0.5" "$stage_dir/Firmware-38.9.0.5" 2>/dev/null || \
        cp "$fw_root/.cache/classic/qemu/Firmware-38.9.0.5" "$stage_dir/Firmware-38.9.0.5"
fi
stage_rockbox
if [ "${VPOD_STORE_BUILD:-0}" = "1" ]; then
    for f in rockbox.bin rockpod.bin podbox.bin; do
        [ -f "$stage_dir/$f" ] || { echo "vpod-macos: store build needs $f (Rockbox and its forks boot by default)" >&2; exit 1; }
    done
fi

# Preinstalled RepriseOS homebrew games (docs/BUNDLING.md): every variant
# stages the set through the shared tool; a store variant gets Freedoom in
# place of Doom and no Apple-owned title. The drive helper installs these
# into /Reprise/Games the first time a guest disk is prepared.
if [ "${VPOD_STORE_BUILD:-0}" = "1" ]; then games_variant=store; else games_variant=direct; fi
if [ -x "$root/tools/games-preinstall" ]; then
    rm -rf "$stage_dir/games-reprise"
    "$root/tools/games-preinstall" --variant "$games_variant" --out "$stage_dir/games-reprise" >/dev/null
fi

swift_sources="$here/Sources/VpodMac/VpodPlay.swift $here/Sources/VpodMac/GamingExtras.swift $here/Sources/VpodMac/AudioEngine.swift $here/Sources/VpodMac/BatteryPassthrough.swift $here/Sources/VpodMac/CalendarSync.swift $here/Sources/VpodMac/HostMicrophone.swift $here/Sources/VpodMac/HostPower.swift $here/Sources/VpodMac/InstallProgress.swift $here/Sources/VpodMac/NowPlaying.swift $here/Sources/VpodMac/NowPlayingCenter.swift $here/Sources/VpodMac/RestartNotice.swift $here/Sources/VpodMac/RockboxForkGuard.swift $here/Sources/VpodMac/TapticClicker.swift $here/Sources/VpodMac/RunnerBridge.swift $here/Sources/VpodMac/Popovers.swift $here/Sources/VpodMac/TrackpadReservation.swift $here/Sources/VpodMac/VpodDirectTouchWheel.swift $here/Sources/VpodMac/SimulatorView.swift $here/Sources/VpodMac/main.swift"
build_swift_target() {
    arch="$1"
    target_out="$2"
    # shellcheck disable=SC2086
    swiftc -O -suppress-warnings -swift-version 5 $swift_flags \
        -target "$arch-apple-macos$macos_min" \
        -framework Cocoa -framework CoreGraphics -framework ImageIO \
        -framework AudioToolbox -framework Accelerate -framework iTunesLibrary -framework MediaPlayer \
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
        -framework AudioToolbox -framework Accelerate -framework iTunesLibrary -framework MediaPlayer \
        $swift_sources -o "$out/vpod-mac"
fi

# podium-video: the VideoToolbox movie decoder the runner spawns for Classic
# movies (PODIUM_VIDEO). macOS only: other hosts use their own helper.
video_swift_sources="$here/Sources/VpodMac/VideoDecoder.swift $here/Sources/podium-video/main.swift"
build_video_helper() {
    arch="$1"
    target_out="$2"
    # shellcheck disable=SC2086
    swiftc -O -suppress-warnings -swift-version 5 \
        -target "$arch-apple-macos$macos_min" \
        -framework AVFoundation -framework VideoToolbox -framework CoreMedia \
        -framework CoreVideo -framework Accelerate \
        $video_swift_sources -o "$target_out"
}
if [ "$uname_s" = Darwin ] && [ "${VPOD_UNIVERSAL:-1}" != 0 ] && [ "$uname_m" = arm64 ]; then
    if build_video_helper arm64 "$out/podium-video-arm64" && build_video_helper x86_64 "$out/podium-video-x86_64"; then
        lipo -create "$out/podium-video-arm64" "$out/podium-video-x86_64" -output "$out/podium-video"
        rm -f "$out/podium-video-arm64" "$out/podium-video-x86_64"
    else
        echo "vpod-macos: universal podium-video build failed; keeping this Mac's architecture" >&2
        build_video_helper "$uname_m" "$out/podium-video"
    fi
elif [ "$uname_s" = Darwin ]; then
    build_video_helper "$uname_m" "$out/podium-video"
fi

chmod +x "$here/vpod-host-ctl" "$here/vpod-install-ctl" "$here/vpod-library-ctl" "$here/vpod-drive-ctl" "$here/vpod-media-ctl"

version="${VPOD_VERSION:-0.10.0}"
if [ "$play_flavour" = "1" ]; then
    if [ "${VPOD_STORE_BUILD:-0}" = "1" ]; then
        app="$out/vPod Play App Store.app"
        app_name="vPod Play"
        app_display="vPod Play — Digital Audio Player"
        app_id="org.vpod.play.macos.store"
        dmg_stem="vPod-Play-App-Store-macOS-universal"
    else
        app="$out/vPod Play.app"
        app_name="vPod Play"
        app_display="vPod Play — Click Wheel and Homebrew Games"
        app_id="org.vpod.play.macos"
        dmg_stem="vPod-Play-macOS-universal"
    fi
else
    if [ "${VPOD_STORE_BUILD:-0}" = "1" ]; then
        app="$out/vPod App Store.app"
        app_name="vPod"
        app_display="vPod — Digital Audio Player"
        app_id="org.vpod.classic.macos.store"
        dmg_stem="vPod-App-Store-macOS-universal"
    else
        app="$out/vPod.app"
        app_name="vPod"
        app_display="vPod — iPod Classic Simulator"
        app_id="org.vpod.classic.macos"
        dmg_stem="vPod-macOS-universal"
    fi
fi
res="$app/Contents/Resources/vpod"
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$res/platform/macos/.build" \
    "$res/firmware/guest/classic-2.0.5" "$res/firmware/poc" "$res/tools"
cp "$out/vpod-mac" "$app/Contents/MacOS/vPod"
chmod +x "$app/Contents/MacOS/vPod"
# Store builds carry the Rockbox zips inside the app: the drive helper installs
# the default Rockbox and its forks from them with no download.
if [ "${VPOD_STORE_BUILD:-0}" = "1" ]; then
    mkdir -p "$res/firmware/.cache/ci-inputs"
    for z in rockbox-ipod6g-4.0.zip rockpod-rockbox-ipod6g.zip podbox-rockbox-ipod6g.zip; do
        [ -f "$fw_root/.cache/ci-inputs/$z" ] && cp "$fw_root/.cache/ci-inputs/$z" "$res/firmware/.cache/ci-inputs/$z"
    done
fi
if [ "$play_flavour" = "1" ] && [ "${VPOD_STORE_BUILD:-0}" != "1" ]; then
    play_rvx="$root/repriseOS-extensions/extensions/play-launcher/build/play-launcher.rvx"
    [ -f "$play_rvx" ] && cp "$play_rvx" "$res/platform/macos/.build/play-launcher.rvx"
    play_usb_rvx="$root/repriseOS-extensions/extensions/play-usb-debug/build/play-usb-debug.rvx"
    [ -f "$play_usb_rvx" ] && cp "$play_usb_rvx" "$res/platform/macos/.build/play-usb-debug.rvx"
fi

for helper in vpod-host-ctl vpod-install-ctl vpod-library-ctl vpod-drive-ctl vpod-media-ctl; do
    cp "$here/$helper" "$res/platform/macos/$helper"
    chmod +x "$res/platform/macos/$helper"
done
cp "$here/excluded-extensions.txt" "$res/platform/macos/"
cp "$out/runner-host" "$out/podium-library" "$res/platform/macos/.build/"
[ -f "$out/podium-video" ] && cp "$out/podium-video" "$res/platform/macos/.build/"
cp -R "$out/staged-firmware" "$res/platform/macos/.build/staged-firmware"
if [ -d "$stage_dir/games-reprise" ]; then
    rm -rf "$res/platform/macos/.build/games-reprise"
    mkdir -p "$res/platform/macos/.build/games-reprise"
    cp "$stage_dir/games-reprise/"*.zip "$stage_dir/games-reprise/preinstall.json" "$res/platform/macos/.build/games-reprise/"
fi
for f in Preferences.seed make-photos.py; do
    [ -f "$root/firmware/poc/$f" ] && cp "$root/firmware/poc/$f" "$res/firmware/poc/$f"
done
mkdir -p "$res/firmware/poc/games"
# Direct builds carry firmware, extensions, the game catalog and network tools;
# store builds carry only local Developer Menu ZIP import helpers.
# Payload set for every variant (docs/BUNDLING.md); store builds get no
# click-wheel catalog, game metadata, icons or online tools.
for f in reprise.bin osos.bin; do
    [ -f "$root/firmware/guest/classic-2.0.5/$f" ] && cp "$root/firmware/guest/classic-2.0.5/$f" "$res/firmware/guest/classic-2.0.5/$f"
done
if [ -d "$root/firmware/guest/classic-2.0.5/extensions" ]; then
    copy_extensions "$res/firmware/guest/classic-2.0.5/extensions"
fi
[ -f "$root/firmware/latest-inputs.json" ] && cp "$root/firmware/latest-inputs.json" "$res/firmware/latest-inputs.json"
if [ "${VPOD_STORE_BUILD:-0}" != "1" ]; then
    [ -f "$root/firmware/poc/games/catalog-clickwheel.tsv" ] &&
        cp "$root/firmware/poc/games/catalog-clickwheel.tsv" "$res/firmware/poc/games/catalog-clickwheel.tsv"
    [ -f "$root/games/clickwheel-games/metadata.json" ] &&
        cp "$root/games/clickwheel-games/metadata.json" "$res/platform/macos/.build/games-metadata.json"
    if [ -d "$root/games/clickwheel-games/assets/icons" ]; then
        mkdir -p "$res/platform/macos/.build/games-icons"
        cp "$root/games/clickwheel-games/assets/icons/"* "$res/platform/macos/.build/games-icons/" 2>/dev/null || true
    fi
    [ -f "$root/firmware/poc/games/homebrew.json" ] &&
        cp "$root/firmware/poc/games/homebrew.json" "$res/platform/macos/.build/games-homebrew.json" || true
    for f in latest-inputs fetch-reprise vpod-update-ctl; do
        [ -f "$root/tools/$f" ] || continue
        cp "$root/tools/$f" "$res/tools/$f"
        chmod +x "$res/tools/$f"
    done
fi
if [ "${VPOD_STORE_BUILD:-0}" = "1" ]; then
    # vPod Play (store): RepriseOS homebrew games list only — no click-wheel
    # archive mirror, no Apple-owned games. The catalogue names the Doom
    # package Freedoom, as the store variant ships it.
    [ -f "$root/firmware/poc/games/homebrew.json" ] && [ -x "$root/tools/games-preinstall" ] &&
        "$root/tools/games-preinstall" --variant store --catalog-json "$res/platform/macos/.build/games-homebrew.json" || true
fi
if [ "${VPOD_STORE_BUILD:-0}" = "1" ] && [ -f "$root/tools/store-copy.json" ]; then
    # vPod Play store boots RepriseOS, so its listing copy says so; a vPod
    # store build boots Rockbox (docs/BUNDLING.md, tools/vpod-store-copy).
    if [ "$play_flavour" = "1" ] && [ -x "$root/tools/vpod-store-copy" ]; then
        "$root/tools/vpod-store-copy" --flavour vpod-play > "$res/store-copy.json"
    else
        cp "$root/tools/store-copy.json" "$res/store-copy.json"
    fi
fi
cp "$root/tools/make-firmware-disk.py" "$res/tools/make-firmware-disk.py"
chmod +x "$res/tools/make-firmware-disk.py"

if [ "${VPOD_STORE_BUILD:-0}" = "1" ]; then
    mic_usage="vPod uses this Mac's microphone as the emulated player's voice-recorder input for Voice Memos."
    cal_usage="vPod reads your Mac calendar to copy events to the emulated player's Calendars app."
else
    mic_usage="vPod uses this Mac's microphone as the emulated iPod's voice-recorder input for Voice Memos."
    cal_usage="vPod reads your Mac calendar to copy events to the emulated iPod's Calendars app."
fi

plist_doctype='<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">'
if [ "${VPOD_STORE_BUILD:-0}" = "1" ]; then plist_doctype=""; fi
cat > "$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
$plist_doctype
<plist version="1.0">
<dict>
    <key>CFBundleDevelopmentRegion</key><string>en</string>
    <key>CFBundleDisplayName</key><string>$app_display</string>
    <key>CFBundleExecutable</key><string>vPod</string>
    <key>CFBundleIdentifier</key><string>$app_id</string>
    <key>CFBundleName</key><string>$app_name</string>
    <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>$version</string>
    <key>CFBundleVersion</key><string>$version</string>
    <key>LSMinimumSystemVersion</key><string>$macos_min</string>
    <key>NSHighResolutionCapable</key><true/>
    <key>NSMicrophoneUsageDescription</key><string>$mic_usage</string>
    <key>NSCalendarsUsageDescription</key><string>$cal_usage</string>
    <key>NSCalendarsFullAccessUsageDescription</key><string>$cal_usage</string>
    <key>NSPrincipalClass</key><string>NSApplication</string>
</dict>
</plist>
PLIST

codesign --force --deep --sign - "$app"

# docs/BUNDLING.md: the bundle must match the firmware bundling policy before
# it is packaged. Direct builds carry the complete firmware set; App Store
# builds carry Rockbox and its forks and the store copy.
bundle_variant=direct
[ "${VPOD_STORE_BUILD:-0}" = "1" ] && bundle_variant=appstore
bundle_flavour=vpod
[ "$play_flavour" = "1" ] && bundle_flavour=vpod-play
if [ -f "$root/tools/check-bundle.py" ]; then
    python3 "$root/tools/check-bundle.py" --target macos --variant "$bundle_variant" --flavour "$bundle_flavour" --path "$app" ||
        { echo "vpod-macos: bundle does not match docs/BUNDLING.md ($bundle_variant/$bundle_flavour)" >&2; exit 1; }
fi

if [ "${VPOD_BUILD_DMG:-1}" != 0 ]; then
    dmg="$out/$dmg_stem-$version.dmg"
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
    hdiutil create -volname "$app_name $version" -srcfolder "$dmg_root" \
        -ov -format UDZO "$dmg" >/dev/null
    rm -rf "$dmg_root"
    codesign --force --sign - "$dmg"
    echo "vpod-macos: built $dmg"
fi

echo "vpod-macos: built $out/vpod-mac and $app"
