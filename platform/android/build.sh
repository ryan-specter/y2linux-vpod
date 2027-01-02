#!/bin/sh
# Build the dual-ABI Android vPod sideload preview APK (arm64-v8a + armeabi-v7a)
# without Gradle.
#
# Requirements: Android SDK command-line tools, platform android-34,
# build-tools 34.0.0, NDK 26.1.10909125, JDK 17, and the canonical firmware
# sources/caches documented in README.md.
#
# Output: platform/android/.build/vpod-0.10.0.apk (minSdk 21, non-debuggable
# preview signed with a local ignored keystore by default).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$here/.build"
version_name=0.10.2
version_code=1002
# vPod Play flavour (VPOD_PLAY=1): games-only app, RepriseOS default, Play
# store variant = store-play (homebrew catalog on, click-wheel from file only).
play=${VPOD_PLAY:-0}

die() { echo "vpod-android: $*" >&2; exit 1; }

rm -rf "$out/obj" "$out/pkg" "$out/classes" "$out/dex" "$out/assets"
mkdir -p "$out/obj/arm64-v8a" "$out/obj/armeabi-v7a" "$out/classes" "$out/dex" \
    "$out/pkg/lib/arm64-v8a" "$out/pkg/lib/armeabi-v7a" "$out/pkg/assets/extensions"

SDK=${ANDROID_HOME:-/opt/homebrew/share/android-commandlinetools}
BT="$SDK/build-tools/34.0.0"
PLATFORM="$SDK/platforms/android-34/android.jar"
NDK="$SDK/ndk/26.1.10909125"
JAVA_HOME=${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}
JDK="$JAVA_HOME"
TOOLCHAIN=$(ls -d "$NDK/toolchains/llvm/prebuilt/"* 2>/dev/null | head -1)
export JAVA_HOME="$JDK"
export PATH="$JDK/bin:$BT:$PATH"

for f in "$BT/aapt2" "$BT/d8" "$BT/zipalign" "$BT/apksigner" "$PLATFORM" "$NDK" \
    "$JDK/bin/javac" "$TOOLCHAIN/bin/aarch64-linux-android21-clang" \
    "$TOOLCHAIN/bin/armv7a-linux-androideabi21-clang"; do
    [ -e "$f" ] || die "missing $f"
done

# Canonical firmware caches (both flavours: store builds boot Rockbox).
cache_root="$root/firmware/.cache"
if [ ! -d "$cache_root" ]; then
    common_dir=$(git -C "$root" rev-parse --git-common-dir)
    case "$common_dir" in /*) ;; *) common_dir="$root/$common_dir" ;; esac
    cache_root="$(dirname "$common_dir")/firmware/.cache"
fi
FW_RB="$cache_root/rockbox"

# A Rockbox body from its pinned zip when no extracted binary is on disk.
extract_rockbox_body() {  # zip -> dest file
    [ -f "$1" ] || return 1
    tmpd=$(mktemp -d "${TMPDIR:-/tmp}/vpod-rb-extract.XXXXXX")
    if unzip -qq -o "$1" '.rockbox/rockbox.ipod' -d "$tmpd" 2>/dev/null &&
        [ -f "$tmpd/.rockbox/rockbox.ipod" ]; then
        cp "$tmpd/.rockbox/rockbox.ipod" "$2"
        rm -rf "$tmpd"
        return 0
    fi
    rm -rf "$tmpd"
    return 1
}

# Stage firmware from tracked sources plus canonical caches. The old ignored
# platform/android/assets directory is not used, so stale files cannot leak in.
# Every variant (store included) carries the same payload set; a store build
# boots Rockbox and simply does not disclose the Classic payload.
if true; then
    FW_GUEST="$root/firmware/guest/classic-2.0.5"
    stage="$out/assets"
    mkdir -p "$stage/extensions"
    [ -f "$FW_GUEST/reprise.bin" ] || die "missing $FW_GUEST/reprise.bin"
    [ -f "$FW_GUEST/osos.bin" ] || die "missing $FW_GUEST/osos.bin"
    [ -d "$FW_GUEST/extensions" ] || die "missing $FW_GUEST/extensions"
    cp "$FW_GUEST/reprise.bin" "$stage/reprise.bin"
    cp "$FW_GUEST/osos.bin" "$stage/osos.bin"
    # RepriseOS guests need Folder Sync so songs in the vPod drive's Music
    # folder join the library. The rest work without the Y2's host services,
    # USB port, dock or microphone capture. Every other file of the set is
    # listed as retired, so the app moves copies an older APK seeded out of
    # Reprise/Extensions.
    : > "$stage/retired-extensions.txt"
    for f in "$FW_GUEST"/extensions/*.rvx; do
        case "$(basename "$f" .rvx)" in
        album-artists|appearance|better-keyboard|clicker-modes|dsp|equalizer|\
        eu-volume-limit|extension-info|file-info|folder-sync|homebrew|\
        iridium-credits-help|playback-queue)
            cp "$f" "$stage/extensions/" ;;
        *) basename "$f" >> "$stage/retired-extensions.txt" ;;
        esac
    done
    # vPod Play's launcher: inert in a full vPod (no request file), used by
    # the Play shelf to boot straight into an installed game.
    if [ -f "$here/play-launcher.rvx" ]; then
        cp "$here/play-launcher.rvx" "$stage/extensions/play-launcher.rvx"
    else
        echo "vpod-android: warning: play-launcher.rvx missing; vPod Play launches cannot stage the game" >&2
    fi
    # Without a valid Preferences file the guest asks for the language at every start.
    cp "$root/firmware/poc/Preferences.seed" "$stage/Preferences.seed"
    # Preinstalled RepriseOS homebrew games (docs/BUNDLING.md): every variant.
    # A store build stages Freedoom in place of Doom and no Apple-owned title.
    if [ "${VPOD_STORE_BUILD:-0}" = "1" ]; then games_variant=store; else games_variant=direct; fi
    if [ -x "$root/tools/games-preinstall" ]; then
        rm -rf "$stage/games-reprise"
        "$root/tools/games-preinstall" --variant "$games_variant" --out "$stage/games-reprise" >/dev/null
    fi
    [ -f "$FW_RB/rockbox.bin" ] || die "missing Rockbox binary: $FW_RB/rockbox.bin"
    cp "$FW_RB/rockbox.bin" "$stage/rockbox.bin"
    [ -f "$FW_RB/forks/rockpod-6g/rockbox.bin" ] || die "missing RockPod binary: $FW_RB/forks/rockpod-6g/rockbox.bin"
    cp "$FW_RB/forks/rockpod-6g/rockbox.bin" "$stage/rockpod.bin"
    if [ -f "$FW_RB/forks/podbox-6g/rockbox.bin" ]; then
        cp "$FW_RB/forks/podbox-6g/rockbox.bin" "$stage/podbox.bin"
    elif extract_rockbox_body "$cache_root/ci-inputs/podbox-rockbox-ipod6g.zip" "$stage/podbox.bin"; then
        :
    else
        die "missing PodBox input: $cache_root/ci-inputs/podbox-rockbox-ipod6g.zip"
    fi
    # The click-wheel games catalog travels with the sideload build so Get More lists it offline.
    [ -f "$root/firmware/poc/games/catalog-clickwheel.tsv" ] || die "missing games catalog: $root/firmware/poc/games/catalog-clickwheel.tsv"
    cp "$root/firmware/poc/games/catalog-clickwheel.tsv" "$stage/catalog-clickwheel.tsv"
    # RepriseOS and Classic OS need the firmware partition's fonts and resources.
    fw_resource="$cache_root/classic/qemu/Firmware-38.9.0.5"
    [ -f "$fw_resource" ] || die "missing Classic firmware partition (fonts and resources): $fw_resource"
    python3 -c 'import hashlib, sys
with open(sys.argv[1], "rb") as f:
    h = hashlib.sha256()
    for block in iter(lambda: f.read(1024 * 1024), b""): h.update(block)
if h.hexdigest() != "9450c5b51f8785d41c1eef041eac3c7a521d0b325d730f591759b49d041086aa":
    sys.exit("vpod-android: invalid Classic firmware partition checksum")' "$fw_resource"
    cp "$fw_resource" "$stage/classic-rsrc.img"
fi

SRCS="acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c
dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c
disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c image_patch.c
interp.c jit.c jobs.c machine.c main.c media.c privtrap.c pv.c rb_root.c
s5l8702.c alac.c uartc.c usb_bridge_stub.c usb_bridge_dwc2.c usb_classic.c usb_role.c
vcpu.c vdisk.c video.c vpu.c"

# RepriseOS's OS body assembler (shared portable C). Sparse worktrees may
# not check out firmware/poc; use the main worktree's tracked source then.
ASSEMBLE_SRC="$root/firmware/poc/reprise-assemble.c"
if [ ! -f "$ASSEMBLE_SRC" ]; then
    common_dir=$(git -C "$root" rev-parse --git-common-dir)
    case "$common_dir" in /*) ;; *) common_dir="$root/$common_dir" ;; esac
    ASSEMBLE_SRC="$(dirname "$common_dir")/firmware/poc/reprise-assemble.c"
fi
[ -f "$ASSEMBLE_SRC" ] || die "missing firmware/poc/reprise-assemble.c"

build_abi() {
    abi="$1"
    cc="$2"
    extra="$3"
    echo "vpod-android: compiling shared Classic runner for $abi"
    objs=""
    for src in $SRCS; do
        obj="$out/obj/$abi/${src%.c}.o"
        # shellcheck disable=SC2086
        "$cc" -O3 -g -std=gnu99 -DNDEBUG -D_FILE_OFFSET_BITS=64 $extra -I"$root/firmware/runner" \
            -Dmain=vpod_runner_main -fPIC -ffunction-sections -fdata-sections \
            -c "$root/firmware/runner/$src" -o "$obj"
        objs="$objs $obj"
    done
    jniobj="$out/obj/$abi/vpod_jni.o"
    # shellcheck disable=SC2086
    "$cc" -O3 -g -std=gnu99 -DNDEBUG -D_FILE_OFFSET_BITS=64 $extra -I"$root/firmware/runner" \
        -I"$JDK/include" -I"$JDK/include/darwin" -fPIC -ffunction-sections -fdata-sections \
        -c "$here/jni/vpod_jni.c" -o "$jniobj"
    # shellcheck disable=SC2086
    # --no-undefined: a missing symbol would otherwise fail only at app start.
    "$cc" -shared -Wl,--gc-sections -Wl,--no-undefined -o "$out/pkg/lib/$abi/libvpodrunner.so" \
        $objs "$jniobj" -lm -llog -lmediandk -Wl,-soname,libvpodrunner.so
    # The iTunesDB builder runs as its own process. Android only lets an app
    # execute files from its native library folder, named lib*.so.
    "$cc" -O2 -w -D_FILE_OFFSET_BITS=64 -s "$root/firmware/poc/podium-library.c" \
        -lm -o "$out/pkg/lib/$abi/libvpodlibrary.so"
    # On-device RepriseOS body builder for self-update (runs as lib*.so).
    "$cc" -O2 -w -D_FILE_OFFSET_BITS=64 -s "$ASSEMBLE_SRC" \
        -lm -o "$out/pkg/lib/$abi/libvpodassemble.so"
}

build_abi arm64-v8a   "$TOOLCHAIN/bin/aarch64-linux-android21-clang"    ""
build_abi armeabi-v7a "$TOOLCHAIN/bin/armv7a-linux-androideabi21-clang" "-DVPOD_HOST_INTERP"

echo "vpod-android: compiling Java host"
"$JDK/bin/javac" -source 8 -target 8 -Xlint:-options \
    -classpath "$PLATFORM" -d "$out/classes" \
    "$here"/src/org/vpod/classic/*.java
"$BT/d8" --lib "$PLATFORM" --min-api 21 --output "$out/dex" \
    $(find "$out/classes" -name '*.class')

echo "vpod-android: packaging APK"
"$BT/aapt2" link -o "$out/base.apk" -I "$PLATFORM" \
    --manifest "$here/AndroidManifest.xml" \
    --min-sdk-version 21 --target-sdk-version 34 \
    --version-code "$version_code" --version-name "$version_name" --replace-version
cp "$out/base.apk" "$out/unsigned.apk"
cp "$out/dex/classes.dex" "$out/pkg/classes.dex"
# Bundle firmware assets (sideload build VPOD_STORE_BUILD=0).
if [ "${VPOD_STORE_BUILD:-0}" = "0" ]; then
    cp "$out/assets/reprise.bin" "$out/pkg/assets/reprise.bin"
    cp "$out/assets/osos.bin" "$out/pkg/assets/osos.bin"
    cp "$out/assets/rockbox.bin" "$out/pkg/assets/rockbox.bin"
    cp "$out/assets/rockpod.bin" "$out/pkg/assets/rockpod.bin"
    cp "$out/assets/podbox.bin" "$out/pkg/assets/podbox.bin"
    cp "$out/assets/catalog-clickwheel.tsv" "$out/pkg/assets/catalog-clickwheel.tsv"
    [ -f "$root/firmware/poc/games/homebrew.json" ] && cp "$root/firmware/poc/games/homebrew.json" "$out/pkg/assets/homebrew.json"
    cp "$out/assets/classic-rsrc.img" "$out/pkg/assets/classic-rsrc.img"
    cp "$out/assets/Preferences.seed" "$out/assets/retired-extensions.txt" "$out/pkg/assets/"
    cp -R "$out/assets/extensions/." "$out/pkg/assets/extensions/"
    [ "$play" = "1" ] && : > "$out/pkg/assets/play.flavour"
else
    # Store flavour marker: the app reads this to hide the RepriseOS toggle
    # and any bundled-firmware behaviour in store builds (VPOD_STORE_BUILD=1).
    # docs/BUNDLING.md: the store build carries the same payload set plus
    # Rockbox 4.0 stable and its forks as the default guest; no click-wheel
    # catalog and no preinstalled games. RepriseOS appears only after the user
    # imports their own reprise.bin.
    mkdir -p "$out/pkg/assets/extensions"
    : > "$out/pkg/assets/store.flavour"
    [ "$play" = "1" ] && : > "$out/pkg/assets/play.flavour"
    cp "$out/assets/reprise.bin" "$out/pkg/assets/reprise.bin"
    cp "$out/assets/osos.bin" "$out/pkg/assets/osos.bin"
    cp "$out/assets/classic-rsrc.img" "$out/pkg/assets/classic-rsrc.img"
    cp "$out/assets/Preferences.seed" "$out/assets/retired-extensions.txt" "$out/pkg/assets/"
    cp -R "$out/assets/extensions/." "$out/pkg/assets/extensions/"
    [ -f "$here/play-launcher.rvx" ] && cp "$here/play-launcher.rvx" "$out/pkg/assets/extensions/play-launcher.rvx"
    [ -f "$out/assets/rockbox.bin" ] || extract_rockbox_body "$cache_root/ci-inputs/rockbox-ipod6g-4.0.zip" "$out/assets/rockbox.bin" || true
    [ -f "$out/assets/rockpod.bin" ] || extract_rockbox_body "$cache_root/ci-inputs/rockpod-rockbox-ipod6g.zip" "$out/assets/rockpod.bin" || true
    [ -f "$out/assets/podbox.bin" ] || extract_rockbox_body "$cache_root/ci-inputs/podbox-rockbox-ipod6g.zip" "$out/assets/podbox.bin" || true
    for f in rockbox.bin rockpod.bin podbox.bin; do
        [ -f "$out/assets/$f" ] || die "store build needs $f: Rockbox and its forks boot by default"
        cp "$out/assets/$f" "$out/pkg/assets/$f"
    done
    # Store listing copy: the plain store boots Rockbox by default; the
    # vPod Play store variant boots RepriseOS, so it uses the Play copy
    # (tools/vpod-store-copy --flavour vpod-play, docs/BUNDLING.md).
    if [ -x "$root/tools/vpod-store-copy" ]; then
        copy_flavour=vpod
        [ "$play" = "1" ] && copy_flavour=vpod-play
        python3 "$root/tools/vpod-store-copy" --flavour "$copy_flavour" --out "$out/pkg/assets/store-copy.json" ||
            die "could not write store-copy.json"
    elif [ -f "$root/tools/store-copy.json" ]; then
        cp "$root/tools/store-copy.json" "$out/pkg/assets/store-copy.json"
    fi
    # RepriseOS homebrew catalog (store-play lists homebrew games in-app);
    # store variants present Doom as Freedoom, as the preinstalled set does.
    # A sparse worktree may not check out firmware/poc/games, so fall back to
    # the shared repository's copy.
    hb_json="$root/firmware/poc/games/homebrew.json"
    if [ ! -f "$hb_json" ]; then
        hb_common=$(git -C "$root" rev-parse --git-common-dir 2>/dev/null || true)
        case "$hb_common" in
        "") ;;
        /*) ;;
        *) hb_common="$root/$hb_common" ;;
        esac
        [ -n "$hb_common" ] && [ -f "$(dirname "$hb_common")/firmware/poc/games/homebrew.json" ] &&
            hb_json="$(dirname "$hb_common")/firmware/poc/games/homebrew.json"
    fi
    if [ -f "$hb_json" ]; then
        cp "$hb_json" "$out/pkg/assets/homebrew.json"
        if [ -x "$root/tools/games-preinstall" ]; then
            "$root/tools/games-preinstall" --variant store --catalog-json "$out/pkg/assets/homebrew.json" >/dev/null || true
        fi
    else
        die "missing RepriseOS homebrew catalog (firmware/poc/games/homebrew.json)"
    fi
fi
if [ -d "$out/assets/games-reprise" ]; then
    mkdir -p "$out/pkg/assets/games-reprise"
    cp "$out/assets/games-reprise/"*.zip "$out/pkg/assets/games-reprise/"
fi
(cd "$out/pkg" && zip -q -r "$out/unsigned.apk" classes.dex lib assets)
"$BT/zipalign" -f -p 4 "$out/unsigned.apk" "$out/aligned.apk"

KS="${VPOD_ANDROID_KEYSTORE:-$out/debug.keystore}"
KS_PASS="${VPOD_ANDROID_KEYSTORE_PASS:-android}"
KEY_ALIAS="${VPOD_ANDROID_KEY_ALIAS:-androiddebugkey}"
if [ ! -f "$KS" ]; then
    [ -z "${VPOD_ANDROID_KEYSTORE:-}" ] || die "keystore $KS does not exist"
    "$JDK/bin/keytool" -genkeypair -keystore "$KS" -storepass "$KS_PASS" -keypass "$KS_PASS" \
        -alias "$KEY_ALIAS" -dname "CN=Android Debug,O=Android,C=US" \
        -keyalg RSA -keysize 2048 -validity 10000 >/dev/null 2>&1
fi
apk="$out/vpod-$version_name.apk"
"$BT/apksigner" sign --ks "$KS" --ks-pass "pass:$KS_PASS" --key-pass "pass:$KS_PASS" \
    --ks-key-alias "$KEY_ALIAS" --out "$apk" "$out/aligned.apk"
cp "$apk" "$out/vpod-preview.apk"
"$BT/apksigner" verify --verbose "$apk" | head -4
bundle_variant=direct
[ "${VPOD_STORE_BUILD:-0}" = "1" ] && bundle_variant=play
bundle_flavour=vpod
[ "$play" = "1" ] && bundle_flavour=vpod-play
if [ -f "$root/tools/check-bundle.py" ]; then
    python3 "$root/tools/check-bundle.py" --target android --variant "$bundle_variant" --flavour "$bundle_flavour" --path "$apk" ||
        die "bundle does not match docs/BUNDLING.md ($bundle_variant/$bundle_flavour)"
else
    echo "vpod-android: warning: $root/tools/check-bundle.py not found; bundle policy not checked" >&2
fi
echo "vpod-android: built $apk and $out/vpod-preview.apk (arm64-v8a + armeabi-v7a)"
