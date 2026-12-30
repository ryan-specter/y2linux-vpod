#!/bin/sh
# Build the dual-ABI Android vPod debug APK (arm64-v8a + armeabi-v7a) without Gradle.
#
# Requirements: Android SDK command-line tools, platform android-34,
# build-tools 34.0.0, NDK 26.1.10909125, and JDK 17.
# Output: platform/android/.build/vpod-debug.apk (minSdk 21).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$here/.build"
rm -rf "$out/pkg" "$out/classes" "$out/dex"
mkdir -p "$out/obj/arm64-v8a" "$out/obj/armeabi-v7a" "$out/classes" "$out/dex" \
    "$out/pkg/lib/arm64-v8a" "$out/pkg/lib/armeabi-v7a" "$out/pkg/assets/extensions"

# Stage firmware files from their canonical locations into the bundle assets so
# no host is missing RepriseOS / Classic OS / Rockbox / RockPod (and fonts).
FW_GUEST="$root/firmware/guest/classic-2.0.5"
FW_RB="$root/firmware/.cache/rockbox"
[ -f "$FW_GUEST/reprise.bin" ] && cp -f "$FW_GUEST/reprise.bin" "$here/assets/reprise.bin"
[ -f "$FW_GUEST/osos.bin" ] && cp -f "$FW_GUEST/osos.bin" "$here/assets/osos.bin"
[ -f "$FW_RB/rockbox.bin" ] && cp -f "$FW_RB/rockbox.bin" "$here/assets/rockbox.bin"
[ -f "$FW_RB/forks/rockpod-6g/rockbox.bin" ] && cp -f "$FW_RB/forks/rockpod-6g/rockbox.bin" "$here/assets/rockpod.bin"
[ -d "$FW_GUEST/extensions" ] && cp -r "$FW_GUEST/extensions/." "$here/assets/extensions/"

SDK=${ANDROID_HOME:-/opt/homebrew/share/android-commandlinetools}
BT="$SDK/build-tools/34.0.0"
PLATFORM="$SDK/platforms/android-34/android.jar"
NDK="$SDK/ndk/26.1.10909125"
JAVA_HOME=${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}
JDK="$JAVA_HOME"
TOOLCHAIN=$(ls -d "$NDK/toolchains/llvm/prebuilt/"* | head -1)
export JAVA_HOME="$JDK"
export PATH="$JDK/bin:$BT:$PATH"

for f in "$BT/aapt2" "$BT/d8" "$BT/zipalign" "$BT/apksigner" "$PLATFORM" "$NDK" "$JDK/bin/javac"; do
    [ -e "$f" ] || { echo "vpod-android: missing $f" >&2; exit 1; }
done

SRCS="acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c
dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c
disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c image_patch.c
interp.c jit.c jobs.c machine.c main.c media.c privtrap.c pv.c rb_root.c
s5l8702.c uartc.c usb_bridge_stub.c usb_bridge_dwc2.c usb_classic.c usb_role.c
vcpu.c vdisk.c video.c"

build_abi() {
    abi="$1"
    cc="$2"
    extra="$3"
    echo "vpod-android: compiling shared Classic runner for $abi"
    objs=""
    for src in $SRCS; do
        obj="$out/obj/$abi/${src%.c}.o"
        if [ ! -f "$obj" ] || [ "$root/firmware/runner/$src" -nt "$obj" ] || \
           ([ "$src" = "jit.c" ] && { [ "$root/firmware/runner/jit_arm64.c" -nt "$obj" ] || [ "$root/firmware/runner/jit_x86_64.c" -nt "$obj" ]; }); then
            "$cc" -O3 -g -std=gnu99 -DNDEBUG -D_FILE_OFFSET_BITS=64 $extra -I"$root/firmware/runner" \
                -Dmain=vpod_runner_main -fPIC -ffunction-sections -fdata-sections \
                -c "$root/firmware/runner/$src" -o "$obj"
        fi
        objs="$objs $obj"
    done
    jniobj="$out/obj/$abi/vpod_jni.o"
    "$cc" -O3 -g -std=gnu99 -DNDEBUG -D_FILE_OFFSET_BITS=64 $extra -I"$root/firmware/runner" \
        -I"$JDK/include" -I"$JDK/include/darwin" -fPIC -ffunction-sections -fdata-sections \
        -c "$here/jni/vpod_jni.c" -o "$jniobj"
    "$cc" -shared -Wl,--gc-sections -o "$out/pkg/lib/$abi/libvpodrunner.so" \
        $objs "$jniobj" -lm -llog -Wl,-soname,libvpodrunner.so
}

build_abi arm64-v8a   "$TOOLCHAIN/bin/aarch64-linux-android21-clang"    ""
build_abi armeabi-v7a "$TOOLCHAIN/bin/armv7a-linux-androideabi21-clang" "-DVPOD_HOST_INTERP"

echo "vpod-android: compiling Java host"
"$JDK/bin/javac" -source 8 -target 8 -Xlint:-options \
    -classpath "$PLATFORM" -d "$out/classes" \
    "$here/src/org/vpod/classic/MainActivity.java" \
    "$here/src/org/vpod/classic/VpodView.java" \
    "$here/src/org/vpod/classic/VpodAndroidBridge.java"
"$BT/d8" --lib "$PLATFORM" --min-api 21 --output "$out/dex" \
    $(find "$out/classes" -name '*.class')

echo "vpod-android: packaging APK"
"$BT/aapt2" link -o "$out/base.apk" -I "$PLATFORM" \
    --manifest "$here/AndroidManifest.xml" \
    --min-sdk-version 21 --target-sdk-version 34
cp "$out/base.apk" "$out/unsigned.apk"
cp "$out/dex/classes.dex" "$out/pkg/classes.dex"
# Bundle firmware assets (sideload build VPOD_STORE_BUILD=0: RepriseOS + OSOS + Rockbox + RockPod + Classic rsrc)
if [ "${VPOD_STORE_BUILD:-0}" = "0" ]; then
    cp "$here/assets/reprise.bin" "$out/pkg/assets/reprise.bin"
    cp "$here/assets/osos.bin" "$out/pkg/assets/osos.bin"
    [ -f "$here/assets/rockbox.bin" ] && cp "$here/assets/rockbox.bin" "$out/pkg/assets/rockbox.bin"
    [ -f "$here/assets/rockpod.bin" ] && cp "$here/assets/rockpod.bin" "$out/pkg/assets/rockpod.bin"
    # RepriseOS and Classic OS need the firmware partition's fonts and resources.
    fw_resource="$here/assets/classic-rsrc.img"
    if [ ! -f "$fw_resource" ]; then
        fw_resource="$root/firmware/.cache/classic/qemu/Firmware-38.9.0.5"
    fi
    if [ ! -f "$fw_resource" ]; then
        common_dir=$(git -C "$root" rev-parse --git-common-dir)
        case "$common_dir" in /*) ;; *) common_dir="$root/$common_dir" ;; esac
        fw_resource="$(dirname "$common_dir")/firmware/.cache/classic/qemu/Firmware-38.9.0.5"
    fi
    [ -f "$fw_resource" ] || { echo "vpod-android: missing Classic firmware partition (fonts and resources)" >&2; exit 1; }
    python3 -c 'import hashlib, sys
with open(sys.argv[1], "rb") as f:
    h = hashlib.sha256()
    for block in iter(lambda: f.read(1024 * 1024), b""): h.update(block)
if h.hexdigest() != "9450c5b51f8785d41c1eef041eac3c7a521d0b325d730f591759b49d041086aa":
    sys.exit("vpod-android: invalid Classic firmware partition checksum")' "$fw_resource"
    cp "$fw_resource" "$out/pkg/assets/classic-rsrc.img"
    cp -r "$here/assets/extensions" "$out/pkg/assets/"
fi
(cd "$out/pkg" && zip -q -r "$out/unsigned.apk" classes.dex lib assets)
"$BT/zipalign" -f -p 4 "$out/unsigned.apk" "$out/aligned.apk"

KS="$out/debug.keystore"
if [ ! -f "$KS" ]; then
    "$JDK/bin/keytool" -genkeypair -keystore "$KS" -storepass android -keypass android \
        -alias androiddebugkey -dname "CN=Android Debug,O=Android,C=US" \
        -keyalg RSA -keysize 2048 -validity 10000 >/dev/null 2>&1
fi
"$BT/apksigner" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android \
    --ks-key-alias androiddebugkey --out "$out/vpod-debug.apk" "$out/aligned.apk"
cp "$out/vpod-debug.apk" "$out/vpod-titan2-test.apk"
"$BT/apksigner" verify --verbose "$out/vpod-debug.apk" | head -4
echo "vpod-android: built $out/vpod-debug.apk and $out/vpod-titan2-test.apk (arm64-v8a + armeabi-v7a)"
